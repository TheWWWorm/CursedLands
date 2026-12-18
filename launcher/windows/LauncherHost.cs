using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

[assembly: AssemblyVersion("1.0.1.0")]
[assembly: AssemblyFileVersion("1.0.1.0")]
[assembly: AssemblyTitle("Cursed Lands Launcher Host")]

namespace CursedLands.Launcher
{
    internal static class LauncherHost
    {
        private static readonly object OutputLock = new object();
        private static void Send(string type, object data)
        {
            lock (OutputLock) { Console.WriteLine(Data.Json(new { type = type, data = data })); Console.Out.Flush(); }
        }
        private sealed class Progress : IProgress<string> { public void Report(string value) { Send("progress", value); } }
        private sealed class Percentage : IProgress<int> { public void Report(int value) { Send("update-progress", value); } }
        private static int Main(string[] args)
        {
            Console.InputEncoding = new UTF8Encoding(false); Console.OutputEncoding = new UTF8Encoding(false);
            try
            {
                if (args.Length != 2 || args[0] != "--root") throw new ArgumentException("An installation root is required.");
                var input = Data.Parse(Console.ReadLine());
                using (var cancellation = new CancellationTokenSource())
                {
                    // Closing stdin also cancels a helper, but never kills a game
                    // already launched for the player.
                    Task.Run(() => { string line = Console.ReadLine(); if (line == null || line == "cancel") cancellation.Cancel(); });
                    var result = Run(new Installation(args[1]), input, cancellation.Token).GetAwaiter().GetResult();
                    Send("result", result);
                }
                return 0;
            }
            catch (Exception error) { Send("error", error is OperationCanceledException ? "Operation cancelled." : error.Message); return 1; }
        }
        private static void Idle()
        {
            if (GameClient.Running()) throw new InvalidOperationException("Close the running game before changing settings, testing graphics or installing an update.");
        }
        private static object State(Installation installation)
        {
            return new { game = installation.HasGame ? Data.Text(installation.Component("game"), "version") : null, launcher = Data.Text(installation.Component("launcher"), "version"),
                canRollback = installation.HasGame && installation.State.ContainsKey("previous_game"), installed = installation.HasGame, running = GameClient.Running() };
        }
        private static async Task<Dictionary<string, object>> Probe(GameClient game, Dictionary<string, object> settings, CancellationToken token)
        {
            Send("progress", "Testing your selected graphics configuration…");
            var prepared = await game.Request("validate", settings, token);
            var target = game.Adapter;
            if (target == null) return await game.Request("probe", settings, token, game.LaunchArguments(prepared, null));
            // The game may number DXGI adapters differently from this process,
            // so verify which adapter each index really selects and remember it.
            var engine = game.EngineIndices();
            Exception failure = null;
            foreach (int index in GraphicsAdapter.Candidates(target, game.Adapters, engine))
            {
                Dictionary<string, object> result;
                try { result = await game.Request("probe", settings, token, game.LaunchArguments(prepared, index)); }
                catch (OperationCanceledException) { throw; }
                catch (Exception error) { failure = failure ?? error; continue; }
                if (Data.Text(result, "method") != "d3d12") return result;
                string reported = Data.Text(result, "adapter");
                if (GraphicsAdapter.Learn(engine, game.Adapters, index, reported)) game.SaveEngineIndices(engine);
                if (reported == target.Name) { result["gpu_index"] = index; return result; }
            }
            throw failure ?? new InvalidOperationException("The game could not render with " + target.Name + ". Choose another graphics adapter or use recovery mode.");
        }
        private static string HardwareKey(GameClient game)
        {
            var parts = new List<string> { "cursed-lands-capabilities-v1", Environment.OSVersion.ToString(), game.Adapter == null ? "automatic" : game.Adapter.Key };
            string signature = game.Startup.Metadata == null ? "" : Data.Text(game.Startup.Metadata, "graphics_signature");
            parts.Add(signature != "" ? signature : game.Installation.Game + ":" + new FileInfo(game.Installation.Game).Length + ":" + new FileInfo(game.Installation.Game).LastWriteTimeUtc.Ticks);
            parts.AddRange(game.Adapters.Select(adapter => adapter.Key));
            parts.Add(Convert.ToString(Microsoft.Win32.Registry.GetValue(@"HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\GraphicsDrivers", "HwSchMode", "default")));
            return string.Join("|", parts);
        }
        private static Dictionary<string, object> CachedCapabilities(GameClient game, string key)
        {
            if (game.Adapter == null || string.IsNullOrEmpty(game.Adapter.DriverVersion)) return null;
            try {
                var file = Data.Parse(File.ReadAllText(Path.Combine(game.UserData, "launcher-capabilities.json")));
                if (Data.Text(file, "key") == key) return file;
                if (file.ContainsKey("entries")) return ((object[])file["entries"]).Select(Data.Object).FirstOrDefault(entry => Data.Text(entry, "key") == key);
            } catch (IOException) { } catch (ArgumentException) { } catch (InvalidOperationException) { }
            return null;
        }
        // One entry per graphics environment, so switching adapters and back
        // does not repeat a completed check.
        private static void SaveCapabilities(string cache, object entry)
        {
            var value = Data.Object(Data.Parse(Data.Json(entry)));
            var entries = new List<object> { value };
            try {
                var file = Data.Parse(File.ReadAllText(cache));
                if (file.ContainsKey("entries")) entries.AddRange(((object[])file["entries"]).Select(Data.Object).Where(old => Data.Text(old, "key") != Data.Text(value, "key")).Take(7));
            } catch (IOException) { } catch (ArgumentException) { } catch (InvalidOperationException) { } catch (InvalidCastException) { }
            Data.AtomicWrite(cache, Data.Json(new { entries = entries }));
        }
        private static Dictionary<string, object> CompleteCapabilities(Dictionary<string, object> entry)
        {
            if (entry == null || !Data.Flag(entry, "complete")) return null;
            var result = Data.Object(entry["capabilities"]);
            result["cached"] = true;
            return result;
        }
        private static async Task<object> Capabilities(GameClient game, Dictionary<string, object> compiled, CancellationToken token)
        {
            string key = HardwareKey(game);
            var prior = CompleteCapabilities(CachedCapabilities(game, key));
            if (prior != null) return prior;
            Idle();
            Send("graphics-check", new { phase = "checking", vendor = "DirectX 12", adapter = game.Adapter == null ? "" : game.Adapter.Name });
            // One isolated viewport obtains all actual in-game SDK facts.
            var choices = new Dictionary<string, object> { { "renderer", 1 }, { "upscaler", 0 }, { "upscale_quality", 1 },
                { "frame_generation", 0 }, { "path_tracing", false }, { "ray_reconstruction", false } };
            var result = await Probe(game, choices, token);
            var capabilities = new {
                adapter = Data.Text(result, "adapter"), api = Data.Text(result, "api"), cached = false,
                gpu_index = result.ContainsKey("gpu_index") ? (object)Data.Number(result, "gpu_index") : null,
                gpu = game.Adapter == null ? "" : game.Adapter.Id,
                discrete = game.Adapter != null && game.Adapter.Type == 2,
                forward = Data.Flag(result, "drawn") && Data.Text(result, "api") == "D3D12",
                path_tracing = Data.Flag(result, "path_tracing"),
                vendors = new {
                    nvidia = new { upscaling = Data.Flag(result, "dlss_supported"), frame_generation = Data.Flag(result, "nvidia_fg"), ray_reconstruction = Data.Flag(result, "dlss_rr_supported") },
                    amd = new { upscaling = Data.Flag(result, "fsr_sr3"), frame_generation = Data.Flag(result, "fsr_fg3"), ray_reconstruction = false, upscaler_name = "AMD FSR 3.1" },
                    amd4 = new { upscaling = Data.Flag(result, "fsr_sr4"), frame_generation = Data.Flag(result, "fsr_fg4"), ray_reconstruction = false, upscaler_name = "AMD FSR 4" }
                }
            };
            token.ThrowIfCancellationRequested();
            SaveCapabilities(Path.Combine(game.UserData, "launcher-capabilities.json"), new { key = key, complete = true, capabilities = capabilities });
            return capabilities;
        }
        // Reports one game process until it ends, then returns the process that
        // replaced it, if any.
        private static Process Watch(Process process)
        {
            string image = GameClient.ImagePath(process);
            DateTime started = process.StartTime;
            Send("game-started", new { pid = process.Id });
            bool taskbar = false, windowShown = false;
            while (!process.WaitForExit(50))
            {
                // Any taskbar window of the game sends the launcher to the tray;
                // game-window is the real Unreal window.
                if (!taskbar && GameClient.OnTaskbar(process.Id)) { taskbar = true; Send("game-taskbar", new { pid = process.Id }); }
                if (!windowShown) {
                    IntPtr window = GameClient.GameWindow(process.Id);
                    if (window != IntPtr.Zero) { windowShown = true; Send("game-window", new { pid = process.Id, handle = window.ToInt64() }); }
                }
            }
            return GameClient.Restarted(process, image, started);
        }
        private static async Task<object> Run(Installation installation, Dictionary<string, object> input, CancellationToken token)
        {
            var game = new GameClient(installation);
            string action = Data.Text(input, "action");
            if (action == "paths") return new { logs = Path.Combine(game.UserData, "Logs") };
            if (action == "initialize")
            {
                if (!installation.HasGame) return new { state = State(installation), preferences = (object)null, capabilities = (object)null, gpus = game.GpuChoices() };
                try {
                    var response = game.Prepare(await game.Request("read", null, token));
                    return new { state = State(installation), preferences = response, capabilities = CompleteCapabilities(CachedCapabilities(game, HardwareKey(game))), gpus = game.GpuChoices() };
                } catch (OperationCanceledException) { throw; }
                catch (Exception error) { return new { state = State(installation), preferences = (object)null, error = error.Message, gpus = game.GpuChoices() }; }
            }
            if (action == "state") return State(installation);
            if (action == "gpu")
            {
                Idle();
                game.SelectGpu(Data.Text(input, "gpu"));
                return new { gpus = game.GpuChoices(), capabilities = installation.HasGame ? CompleteCapabilities(CachedCapabilities(game, HardwareKey(game))) : null };
            }
            if (!installation.HasGame && action != "check" && action != "install")
                throw new InvalidOperationException("Install Cursed Lands before changing graphics settings or playing.");
            if (action == "read")
            {
                var response = await game.Request("read", null, token);
                if (GameClient.Running()) response["recovery"] = false;
                return game.Prepare(response);
            }
            if (action == "check")
            {
                var release = await Updates.Check(token);
                return new { game = Data.Text(Data.Object(release.Manifest["game"]), "version"), launcher = Data.Text(Data.Object(release.Manifest["launcher"]), "version"),
                    available = release.Newer(installation, "game") || release.Newer(installation, "launcher"), gameAvailable = release.Newer(installation, "game"), launcherAvailable = release.Newer(installation, "launcher") };
            }
            if (action == "capabilities") return await Capabilities(game, Data.Object(input["compiled"]), token);
            Idle();
            if (action == "install")
            {
                var release = await Updates.Check(token);
                bool restart = await Updates.Install(installation, release, token, new Progress(), null, new Percentage());
                return new { restart = restart, state = State(installation) };
            }
            if (action == "rollback") { installation.Rollback(); return State(installation); }
            if (action == "save") return game.Prepare(await game.Request("write", Data.Object(input["settings"]), token));
            if (action == "probe") return await Probe(game, Data.Object(input["settings"]), token);
            if (action != "play" && action != "safe") throw new ArgumentException("Unknown launcher action.");
            string[] arguments;
            string recoveryFile = null;
            if (action == "safe") {
                recoveryFile = game.RecoveryOptions();
                arguments = GraphicsAdapter.Arguments(new[] { "-D3D12", "-EIRender=raster", "-EINoRT", "-EINoGfxDetect", "-EIOptionsFile=" + recoveryFile }
                    .Concat(game.ProfileArguments().Where(argument => !argument.StartsWith("-EIOptionsFile=", StringComparison.OrdinalIgnoreCase))), game.LaunchIndex());
            }
            else
            {
                game.Startup.PrepareProfile();
                var settings = Data.Object(input["settings"]);
                var response = input.ContainsKey("prepared") ? Data.Object(input["prepared"]) : new Dictionary<string, object>();
                bool fast = response.Count > 0 && game.CanReuse(response, settings);
                if (!fast) response = game.Prepare(await game.Request("write", settings, token));
                arguments = game.LaunchArguments(response, game.LaunchIndex());
                Send("prepared", response);
                Send("launch-route", fast ? "cached" : Data.Text(response, "settings_route") == "native" ? "native-settings" : "settings-write");
            }
            token.ThrowIfCancellationRequested();
            try {
                var process = Process.Start(new ProcessStartInfo(installation.Game, Data.Arguments(arguments)) {
                    WorkingDirectory = installation.Folder("game"), UseShellExecute = false, CreateNoWindow = true,
                    RedirectStandardOutput = true, RedirectStandardError = true
                });
                process.BeginOutputReadLine(); process.BeginErrorReadLine();
                return await Task.Run(() => {
                    // Follow the game through its own restarts, so that only its
                    // real end brings the launcher back.
                    while (true)
                    {
                        Process ended = process;
                        using (ended)
                        {
                            process = Watch(ended);
                            if (process == null) return new { exitCode = ended.ExitCode };
                        }
                    }
                });
            } finally {
                if (recoveryFile != null) {
                    string directory = Path.GetDirectoryName(recoveryFile);
                    Installation.RejectLinks(directory); Directory.Delete(directory, true);
                }
            }
        }
    }
}
