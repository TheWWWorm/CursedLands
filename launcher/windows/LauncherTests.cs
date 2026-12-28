using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace CursedLands.Launcher
{
    internal static class LauncherTests
    {
        private static int passed;
        private static void Check(bool condition, string message) { if (!condition) throw new Exception(message); passed++; }
        private static void Reject(Action action, string message)
        {
            bool rejected = false; try { action(); } catch { rejected = true; }
            Check(rejected, message);
        }
        private static int Main(string[] args)
        {
            if (args.Length > 0 && args[0] == "--adapters") { Console.WriteLine(Data.Json(GraphicsAdapter.Read())); return 0; }
            if (args.Length > 0 && args[0] == "--echo") { Console.OutputEncoding = new UTF8Encoding(false); Console.Write(Data.Json(args.Skip(1).ToArray())); return 0; }
            if (args.Length > 1 && args[0] == "--sleep") { File.WriteAllText(args[1], Process.GetCurrentProcess().Id.ToString()); Thread.Sleep(30000); return 0; }
            if (args.Length > 1 && args[0] == "--tree") {
                using (var child = Process.Start(new ProcessStartInfo(System.Reflection.Assembly.GetExecutingAssembly().Location, Data.Arguments(new[] { "--sleep", args[1] })) { UseShellExecute = false, CreateNoWindow = true })) child.WaitForExit();
                return 0;
            }
            if (args.Length > 1 && args[0] == "--restart") {
                Process.Start(new ProcessStartInfo(System.Reflection.Assembly.GetExecutingAssembly().Location, Data.Arguments(new[] { "--sleep", args[1] })) { UseShellExecute = false, CreateNoWindow = true }).Dispose();
                return 7;
            }
            string scratch = Path.Combine(Path.GetTempPath(), "cursed-lands-launcher-tests-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(scratch);
            string priorProfile = Environment.GetEnvironmentVariable("CURSED_LANDS_USER_DIR");
            string priorLocal = Environment.GetEnvironmentVariable("LOCALAPPDATA");
            Environment.SetEnvironmentVariable("CURSED_LANDS_USER_DIR", null);
            Environment.SetEnvironmentVariable("LOCALAPPDATA", Path.Combine(scratch, "local app data"));
            try
            {
                Run(scratch).GetAwaiter().GetResult();
                Console.WriteLine("Launcher checks: " + passed + " passed (signatures, downloads, extraction, activation, rollback and process arguments).");
                return 0;
            }
            catch (Exception error) { Console.Error.WriteLine(error); return 1; }
            finally
            {
                Environment.SetEnvironmentVariable("CURSED_LANDS_USER_DIR", priorProfile);
                Environment.SetEnvironmentVariable("LOCALAPPDATA", priorLocal);
                if (!Path.GetFullPath(scratch).StartsWith(Path.Combine(Path.GetTempPath(), "cursed-lands-launcher-tests-"), StringComparison.OrdinalIgnoreCase)) throw new Exception("Unexpected test directory.");
                Installation.RejectLinks(scratch); Directory.Delete(scratch, true);
            }
        }
        private sealed class QuietProgress : IProgress<string> { public void Report(string value) { } }
        private sealed class Percentages : IProgress<int> { public readonly List<int> Values = new List<int>(); public void Report(int value) { Values.Add(value); } }
        private sealed class FakeDownload : HttpMessageHandler
        {
            public Dictionary<string, byte[]> Files;
            public string Fail = "";
            protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken token)
            {
                token.ThrowIfCancellationRequested();
                string path = request.RequestUri.AbsolutePath;
                if (path.Contains(Fail) && Fail != "") throw new HttpRequestException("Simulated interrupted download.");
                return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { RequestMessage = request, Content = new ByteArrayContent(Files[path]) });
            }
        }
        private static string Package(string scratch, string name, string version)
        {
            string folder = Path.Combine(scratch, name + "-" + version); Directory.CreateDirectory(folder);
            string runtime = name == "launcher" ? Path.Combine(folder, "launcher", version) : folder;
            Directory.CreateDirectory(runtime);
            File.WriteAllText(Path.Combine(runtime, "package.json"), Data.Json(new { protocol = 1, component = name, version = version }));
            if (name == "game") {
                string bin = Path.Combine(folder, "CursedLandsUE", "Binaries", "Win64");
                string packs = Path.Combine(folder, "CursedLandsUE", "Content", "Paks");
                Directory.CreateDirectory(bin); Directory.CreateDirectory(packs);
                File.WriteAllText(Path.Combine(folder, "CursedLandsUE.exe"), "fixture bootstrap");
                File.WriteAllText(Path.Combine(bin, "CursedLandsUE.exe"), "fixture executable");
                File.WriteAllText(Path.Combine(packs, "CursedLandsUE.pak"), "fixture pack");
            }
            else {
                File.WriteAllText(Path.Combine(runtime, "Launcher.exe"), "fixture runtime");
                File.WriteAllText(Path.Combine(folder, "Cursed Lands Launcher.exe"), "fixture bootstrap");
                File.WriteAllText(Path.Combine(folder, "current.json"), Data.Json(new { schema = 1, launcher = new { version = version, path = "launcher/" + version } }));
            }
            string zip = folder + ".zip"; ZipFile.CreateFromDirectory(folder, zip); return zip;
        }
        private static string Signed(Dictionary<string, object> manifest, RSACryptoServiceProvider rsa)
        {
            byte[] payload = Encoding.UTF8.GetBytes(Data.Json(manifest));
            return Data.Json(new { payload = Convert.ToBase64String(payload), signature = Convert.ToBase64String(rsa.SignData(payload, CryptoConfig.MapNameToOID("SHA256"))) });
        }
        private static Process Self(params string[] arguments)
        {
            return Process.Start(new ProcessStartInfo(System.Reflection.Assembly.GetExecutingAssembly().Location, Data.Arguments(arguments)) { UseShellExecute = false, CreateNoWindow = true });
        }
        // CL-821: the launcher stays in the notification area through a restart.
        private static void GameProcesses(string scratch)
        {
            string marker = Path.Combine(scratch, "restarted.pid");
            using (var first = Self("--restart", marker))
            {
                string image = GameClient.ImagePath(first); DateTime started = first.StartTime;
                first.WaitForExit();
                using (var second = GameClient.Restarted(first, image, started))
                {
                    Check(second != null && first.ExitCode == 7, "A restarted game is followed to its new process.");
                    Check(GameClient.Restarted(first, image + "x", started) == null && GameClient.Restarted(first, image, DateTime.Now.AddMinutes(1)) == null,
                        "Another program, or an unrelated older child, is not the restarted game.");
                    for (int attempt = 0; attempt < 100 && (!File.Exists(marker) || new FileInfo(marker).Length == 0); attempt++) Thread.Sleep(50);
                    Check(File.ReadAllText(marker) == second.Id.ToString(), "The followed process is the one the game started.");
                    second.Kill(); second.WaitForExit();
                    Check(second.ExitCode == -1, "The exit code of a followed process is readable.");
                }
                Check(GameClient.Restarted(first, image, started) == null, "A game whose restart has ended is closed.");
            }
            int self = Process.GetCurrentProcess().Id;
            Check(!GameClient.OnTaskbar(self), "A process without windows has no taskbar button.");
            foreach (bool button in new[] { false, true })
                using (var form = new System.Windows.Forms.Form { ShowInTaskbar = button, FormBorderStyle = button ? System.Windows.Forms.FormBorderStyle.FixedSingle : System.Windows.Forms.FormBorderStyle.FixedToolWindow,
                    StartPosition = System.Windows.Forms.FormStartPosition.Manual, Location = new System.Drawing.Point(-20000, -20000) })
                {
                    form.Show();
                    Check(GameClient.OnTaskbar(self) == button, "Only a window with a taskbar button counts: " + button);
                    Check(GameClient.GameWindow(self) == IntPtr.Zero, "Another window class is not the game window.");
                }
        }
        private static async Task Run(string scratch)
        {
            // On its own thread: a form leaves a synchronization context behind,
            // on which the awaits below would never continue.
            await Task.Run(() => GameProcesses(scratch));
            // CL-603: real Unreal payloads exceed MAX_PATH in update staging,
            // even when the final installation root itself is a valid short path.
            string longRoot = Path.Combine(scratch, "installation with spaces");
            string longStage = Path.Combine(longRoot, "staging", "long-path");
            string longContent = Path.Combine(longStage, "content");
            string longEntry = "Engine/Plugins/" + new string('a', 80) + "/" + new string('b', 80) + "/provider.bin";
            string longFile = Path.Combine(longContent, longEntry.Replace('/', Path.DirectorySeparatorChar));
            Check(longFile.Length > 300, "The extraction regression crosses the legacy Windows path limit.");
            string longArchive = Path.Combine(scratch, "long-path.zip");
            using (var zip = ZipFile.Open(longArchive, ZipArchiveMode.Create))
            using (var writer = new StreamWriter(zip.CreateEntry(longEntry).Open())) writer.Write("nested game payload");
            Updates.Extract(longArchive, longContent, CancellationToken.None);
            Check(File.ReadAllText(longFile) == "nested game payload", "Deeply nested package files extract intact.");
            Data.AtomicWrite(longFile, "updated payload");
            Check(File.ReadAllText(longFile) == "updated payload", "Atomic updates also support long paths.");
            Updates.RemoveStage(longRoot, longStage);
            Check(!Directory.Exists(longStage), "Long-path update staging is removed safely.");
            string descendant = Path.Combine(scratch, "probe-child.pid");
            using (var cancelTree = new CancellationTokenSource()) {
                var job = HiddenDesktop.Run(System.Reflection.Assembly.GetExecutingAssembly().Location, Data.Arguments(new[] { "--tree", descendant }), scratch, cancelTree.Token, 10, "child-process regression");
                for (int attempt = 0; attempt < 100 && !File.Exists(descendant) && !job.IsCompleted; attempt++) await Task.Delay(50);
                Check(File.Exists(descendant), "The hidden probe fixture started its child.");
                int childPid = int.Parse(File.ReadAllText(descendant));
                cancelTree.Cancel();
                bool interruptedTree = false;
                try { await job; } catch (OperationCanceledException) { interruptedTree = true; }
                bool stopped = false;
                try { using (var child = Process.GetProcessById(childPid)) stopped = child.WaitForExit(5000); } catch (ArgumentException) { stopped = true; }
                Check(interruptedTree && stopped, "Cancelling a probe terminates its owned process tree.");
            }
            string startupFolder = Path.Combine(scratch, "profile with spaces"); Directory.CreateDirectory(startupFolder);
            string preferences = Path.Combine(startupFolder, "EIOptions.cfg");
            var startup = new StartupSettings(startupFolder, startupFolder);
            var defaults = Data.Object(startup.TryRequest("read", null)["settings"]);
            Check(Data.Number(defaults, "upscaler") == 3 && !File.Exists(preferences), "Reading new settings preserves the game's automatic upscaler choice.");
            string originalSettings = "# Player preferences\r\nlanguage=1\r\nvolume_sfx=37\r\nbind_action=123\r\nunknown_future=987\r\npt_mode=2\r\npt_ray_reconstruction=2\r\n";
            File.WriteAllText(preferences, originalSettings, new UTF8Encoding(false));
            var selected = Data.Object(startup.TryRequest("read", null)["settings"]);
            startup.TryRequest("write", selected);
            Check(File.ReadAllText(preferences) == originalSettings, "No-op save must preserve bytes, missing auto keys and an advanced PT preset.");
            selected["upscaler"] = 2; selected["upscale_quality"] = 2; selected["frame_generation"] = 1;
            var nativeResult = startup.TryRequest("write", selected);
            var kept = StartupSettings.ParseOptions(File.ReadAllText(preferences));
            Check(kept["language"] == 1 && kept["volume_sfx"] == 37 && kept["bind_action"] == 123 && kept["unknown_future"] == 987, "Graphics writes preserve other preferences and unknown keys.");
            Check(kept["rtx_upscaling"] == 3 && kept["fsr_upscaling"] == 0 && kept["rtx_frame_generation"] == 1 && kept["fsr_frame_generation"] == 0, "DLSS choice maps to the game's real quality/provider keys.");
            Check(kept["pt_mode"] == 2 && kept["pt_ray_reconstruction"] == 2, "Unchanged PT quality and automatic RR survive other edits.");
            Check(File.ReadAllText(preferences).StartsWith("# Player preferences\r\n") && File.ReadAllText(preferences).Contains("\r\n"), "Comments and CRLF survive.");
            Check(((string[])nativeResult["arguments"]).Contains("-EIOptionsFile=" + preferences) && ((string[])nativeResult["arguments"]).Contains("-D3D12"), "Native launch arguments use the actual Unreal profile and DirectX 12.");
            selected["upscaler"] = 4; selected["frame_generation"] = 3;
            startup.TryRequest("write", selected);
            kept = StartupSettings.ParseOptions(File.ReadAllText(preferences));
            Check(kept["fsr_upscaling"] == 2 && kept["fsr_frame_generation"] == 2 && kept["rtx_upscaling"] == 0 && kept["rtx_frame_generation"] == 0, "FSR 4 selects matching providers and clears NVIDIA ownership.");
            string unchanged = File.ReadAllText(preferences);
            selected["renderer"] = 0.5;
            Reject(() => startup.TryRequest("write", selected), "Fractional renderer accepted.");
            Check(File.ReadAllText(preferences) == unchanged, "Rejected write changed preferences.");
            selected["renderer"] = 1; selected["upscaler"] = 3; selected["frame_generation"] = 0;
            startup.TryRequest("write", selected);
            kept = StartupSettings.ParseOptions(File.ReadAllText(preferences));
            Check(!kept.ContainsKey("rtx_upscaling") && !kept.ContainsKey("fsr_upscaling"), "Automatic removes explicit vendor overrides.");
            File.WriteAllText(Path.Combine(startupFolder, "EIOptions-GameFolder.txt"), "C:\\Games\\Evil Islands");
            string recovery = Path.Combine(scratch, "recovery", "EIOptions.cfg");
            string playerHash = Data.Hash(preferences);
            startup.Isolated(recovery, null, true);
            var recovered = StartupSettings.ParseOptions(File.ReadAllText(recovery));
            Check(recovered["fsr_frame_generation"] == 0 && recovered["rtx_frame_generation"] == 0 && recovered["pt_mode"] == 0 && recovered["rtx_upscaling"] == 0 && recovered["fsr_upscaling"] == 0, "Recovery disables the early FSR swapchain and vendor/PT features in its own file.");
            Check(Data.Hash(preferences) == playerHash && File.ReadAllText(Path.Combine(Path.GetDirectoryName(recovery), "EIOptions-GameFolder.txt")) == "C:\\Games\\Evil Islands", "Recovery leaves player settings untouched and carries original-data discovery.");
            byte[] validSettings = File.ReadAllBytes(preferences);
            File.WriteAllBytes(preferences, new byte[] { 0xff, 0xfe, 0xff });
            string brokenHash = Data.Hash(preferences);
            startup.Isolated(recovery, null, true);
            Check(StartupSettings.ParseOptions(File.ReadAllText(recovery))["pt_mode"] == 0 && Data.Hash(preferences) == brokenHash, "Recovery works with malformed settings without repairing or replacing the player's file.");
            File.WriteAllBytes(preferences, new byte[4 * 1024 * 1024 + 1]);
            brokenHash = Data.Hash(preferences);
            startup.Isolated(recovery, null, true);
            Check(StartupSettings.ParseOptions(File.ReadAllText(recovery))["pt_mode"] == 0 && Data.Hash(preferences) == brokenHash, "Recovery also works with oversized settings while preserving the original file.");
            File.WriteAllBytes(preferences, validSettings);
            string duplicates = StartupSettings.Merge("a=1\r\nfsr_upscaling=1\r\nfsr_upscaling=2\r\nother=text\r\n", new Dictionary<string, int?> { { "fsr_upscaling", 0 } });
            Check(duplicates.Split(new[] { "fsr_upscaling=" }, StringSplitOptions.None).Length == 2 && duplicates.Contains("other=text"), "Merging replaces duplicate owned keys without damaging unknown text.");
            File.WriteAllText(preferences, "rtx_upscaling=2\nfsr_upscaling=0\nfsr_frame_generation=1\nrtx_frame_generation=0\nlighting_mode=3\n");
            var mixed = Data.Object(startup.TryRequest("read", null)["settings"]);
            Check(Data.Number(mixed, "frame_generation") == 2 && Data.Flag(mixed, "path_tracing"), "DLSS with FSR frame generation and legacy PT are represented faithfully.");
            string mixedSource = File.ReadAllText(preferences);
            startup.TryRequest("write", mixed);
            Check(File.ReadAllText(preferences) == mixedSource, "No-op saves preserve legacy path tracing and mixed providers.");
            mixed["upscale_quality"] = 2;
            startup.TryRequest("write", mixed);
            Check(StartupSettings.ParseOptions(File.ReadAllText(preferences))["fsr_frame_generation"] == 1, "Changing DLSS quality preserves independent FSR frame generation.");
            mixed["path_tracing"] = false;
            string isolatedLegacy = Path.Combine(scratch, "legacy-probe", "EIOptions.cfg");
            startup.Isolated(isolatedLegacy, mixed, false);
            Check(StartupSettings.ParseOptions(File.ReadAllText(isolatedLegacy))["pt_mode"] == 0 && !StartupSettings.ParseOptions(File.ReadAllText(preferences)).ContainsKey("pt_mode"), "An isolated baseline probe disables legacy PT without rewriting the player file.");
            var integrated = new GraphicsAdapter { Index = 0, Type = 1, Vendor = 0x1002, Name = "AMD integrated" };
            var discrete = new GraphicsAdapter { Index = 1, Type = 2, Vendor = 0x10de, Name = "NVIDIA discrete" };
            var software = new GraphicsAdapter { Index = 2, Type = 4, Name = "Software" };
            discrete.DriverVersion = "first"; string oldDriverKey = discrete.Key;
            discrete.DriverVersion = "second";
            Check(oldDriverKey != discrete.Key, "A driver-only update invalidates the capability fingerprint.");
            Check(GraphicsAdapter.Prefer(new[] { integrated, discrete }) == discrete, "AMD integrated + NVIDIA discrete must select the discrete DXGI device.");
            integrated.Vendor = 0x8086; discrete.Vendor = 0x1002;
            Check(GraphicsAdapter.Prefer(new[] { discrete, integrated }) == discrete, "Intel integrated + AMD discrete must select the discrete GPU regardless of vendor/order.");
            Check(GraphicsAdapter.Prefer(new[] { software, integrated }) == integrated, "Integrated hardware must outrank software rendering.");
            Check(GraphicsAdapter.Prefer(new GraphicsAdapter[0]) == null, "Missing DXGI devices must leave recovery available.");
            Check(GraphicsAdapter.Arguments(new[] { "-D3D12" }, 1).SequenceEqual(new[] { "-D3D12", "-graphicsadapter=1" }), "The selected GPU index must be sent to the game and probe.");
            Check(GraphicsAdapter.Arguments(new[] { "-D3D12", "-EINoRT" }, 1).Contains("-graphicsadapter=1"), "Recovery must stay on the selected DirectX adapter.");
            Check(!GraphicsAdapter.Arguments(new[] { "-D3D12" }, null).Any(arg => arg.StartsWith("-graphicsadapter=")), "An unverified automatic choice must let the engine pick.");
            // Hybrid laptop seen in the field: this host enumerates AMD then NVIDIA,
            // while the game process (with vendor SDK interposers) reverses them.
            var amd = new GraphicsAdapter { Index = 0, Type = 1, Vendor = 0x1002, Device = 0x15bf, Name = "AMD Radeon 780M Graphics" };
            var nvidia = new GraphicsAdapter { Index = 1, Type = 2, Vendor = 0x10de, Device = 0x2717, Name = "NVIDIA GeForce RTX 4090 Laptop GPU" };
            var hybrid = new[] { amd, nvidia }; GraphicsAdapter.Identify(hybrid);
            Check(amd.Id == "1002:15bf:AMD Radeon 780M Graphics" && nvidia.Id != amd.Id, "Adapters need identities that do not depend on enumeration order.");
            Check(GraphicsAdapter.Select(hybrid, "auto") == nvidia && GraphicsAdapter.Select(hybrid, amd.Id) == amd && GraphicsAdapter.Select(hybrid, "gone") == nvidia, "Either GPU can be chosen; unknown choices fall back to automatic.");
            var engine = new Dictionary<string, int>();
            Check(GraphicsAdapter.Candidates(nvidia, hybrid, engine).SequenceEqual(new[] { 1, 0 }), "Without a verified index, try this host's index first and then every other index.");
            Check(GraphicsAdapter.Learn(engine, hybrid, 1, amd.Name) && engine[amd.Id] == 1, "A probe that reports another adapter teaches the game's numbering.");
            Check(GraphicsAdapter.Learn(engine, hybrid, 0, nvidia.Name) && engine[nvidia.Id] == 0, "The second probe finds the requested adapter.");
            Check(GraphicsAdapter.Candidates(nvidia, hybrid, engine)[0] == 0 && GraphicsAdapter.Candidates(amd, hybrid, engine)[0] == 1, "Learned game indices are tried first.");
            Check(GraphicsAdapter.Learn(engine, hybrid, 0, amd.Name) && engine[amd.Id] == 0 && !engine.ContainsKey(nvidia.Id), "A changed index replaces stale mappings.");
            var twins = new[] { new GraphicsAdapter { Index = 0, Type = 2, Vendor = 0x10de, Device = 1, Name = "Twin" }, new GraphicsAdapter { Index = 1, Type = 2, Vendor = 0x10de, Device = 1, Name = "Twin" } };
            GraphicsAdapter.Identify(twins);
            Check(twins[0].Id != twins[1].Id && !GraphicsAdapter.Learn(engine, twins, 0, "Twin"), "Identical GPUs stay distinct and are not mislearned by name.");
            string[] arguments = { "", "space here", "quote\"here", @"C:\folder with spaces\", @"a\""b", "日本語" };
            using (var child = Process.Start(new ProcessStartInfo(System.Reflection.Assembly.GetExecutingAssembly().Location,
                Data.Arguments(new[] { "--echo" }.Concat(arguments))) { UseShellExecute = false, RedirectStandardOutput = true, CreateNoWindow = true, StandardOutputEncoding = Encoding.UTF8 }))
            {
                string actual = child.StandardOutput.ReadToEnd(); child.WaitForExit();
                var decoded = (object[])new System.Web.Script.Serialization.JavaScriptSerializer().DeserializeObject(actual);
                Check(decoded.Select(Convert.ToString).SequenceEqual(arguments), "Windows command-line quoting changed arguments.");
            }
            foreach (string path in new[] { "../outside", "game/../../outside", @"C:\outside", "game/file:stream", "game/CON.txt", "game/file.", "game//file" })
                Reject(() => Installation.Inside(scratch, path), "Unsafe path accepted: " + path);
            Check(Installation.Inside(scratch, "game/1.0.0/Cursed Lands.exe").StartsWith(scratch), "Valid path rejected.");
            string traversal = Path.Combine(scratch, "traversal.zip");
            using (var zip = ZipFile.Open(traversal, ZipArchiveMode.Create)) using (var writer = new StreamWriter(zip.CreateEntry("../escaped").Open())) writer.Write("bad");
            Reject(() => Updates.Extract(traversal, Path.Combine(scratch, "extract"), CancellationToken.None), "Archive path traversal accepted.");
            Check(!File.Exists(Path.Combine(scratch, "escaped")), "Archive escaped destination.");
            string duplicate = Path.Combine(scratch, "duplicate.zip");
            using (var zip = ZipFile.Open(duplicate, ZipArchiveMode.Create)) { zip.CreateEntry("file"); zip.CreateEntry("FILE"); }
            Reject(() => Updates.Extract(duplicate, Path.Combine(scratch, "duplicate"), CancellationToken.None), "Duplicate Windows archive path accepted.");

            string root = Path.Combine(scratch, "installed"); Directory.CreateDirectory(root);
            foreach (string name in new[] { "game", "launcher" })
            {
                string archive = Package(scratch, name, "1.0.0");
                Updates.Extract(archive, name == "launcher" ? root : Path.Combine(root, name, "1.0.0"), CancellationToken.None);
            }
            File.WriteAllText(Path.Combine(root, "current.json"), Data.Json(new { schema = 1, game = new { version = "1.0.0", path = "game/1.0.0" }, launcher = new { version = "1.0.0", path = "launcher/1.0.0" } }));
            File.WriteAllText(Path.Combine(root, "save.fixture"), "keep this");
            var installation = new Installation(root);
            string portableSaved = Path.Combine(installation.Folder("game"), "CursedLandsUE", "Saved");
            var freshPortable = new GameClient(installation);
            Check(freshPortable.CustomDirectory && freshPortable.UserData == portableSaved && !Directory.Exists(portableSaved), "A fresh non-installed package selects its portable save directory before the first game run.");
            var installedFixture = new Dictionary<string, object>(installation.State); installedFixture.Remove("profile_path"); installation.Save(installedFixture);
            Directory.CreateDirectory(portableSaved);
            File.WriteAllText(Path.Combine(portableSaved, "EIOptions.cfg"), "volume_sfx=17\n");
            File.WriteAllText(Path.Combine(portableSaved, "EIOptions-GameFolder.txt"), "original data location");
            string marker = Path.Combine(installation.Folder("game"), "Engine", "Build", "InstalledProjectBuild.txt");
            Directory.CreateDirectory(Path.GetDirectoryName(marker)); File.WriteAllText(marker, "installed");
            var installedClient = new GameClient(installation);
            Check(installedClient.UserData == Path.Combine(Environment.GetEnvironmentVariable("LOCALAPPDATA"), "CursedLandsUE", "Saved") &&
                !installedClient.ProfileArguments().Any(arg => arg.StartsWith("-UserDir=")), "Installed games retain Unreal's standard profile and save migration path.");
            var fallbackChoices = Data.Object(installedClient.Startup.TryRequest("read", null)["settings"]);
            Check(installedClient.Startup.ReadText() == "volume_sfx=17\n", "The first installed launch reads package-local options before Unreal migrates them.");
            installedClient.Startup.TryRequest("write", fallbackChoices);
            Check(!File.Exists(installedClient.Startup.PathName), "A no-op save leaves profile migration to the game.");
            installedClient.Startup.PrepareProfile();
            Check(File.ReadAllText(installedClient.Startup.PathName) == "volume_sfx=17\n", "Normal Play migrates a settings-only legacy profile before reusing prepared state.");
            installedClient.Startup.PrepareProfile();
            Check(File.ReadAllText(installedClient.Startup.PathName) == "volume_sfx=17\n", "Preparing an existing profile is idempotent.");
            fallbackChoices["upscaler"] = 0;
            installedClient.Startup.TryRequest("write", fallbackChoices);
            Check(File.ReadAllText(installedClient.Startup.PathName).Contains("volume_sfx=17") && File.ReadAllText(Path.Combine(portableSaved, "EIOptions.cfg")) == "volume_sfx=17\n", "Editing first-run graphics preserves the legacy options and unrelated preferences.");
            Check(File.ReadAllText(Path.Combine(installedClient.UserData, "EIOptions-GameFolder.txt")) == "original data location", "First-run graphics edits also retain the original game data locator.");
            // GitHub #372: the game's own portable saves. The marker beside the game decides, the game moves the files.
            string portableHome = Path.GetDirectoryName(portableSaved), portableMarker = Path.Combine(portableHome, GameClient.PortableMarker);
            File.WriteAllText(portableMarker, "entering\n\n");
            var entering = new GameClient(installation);
            Check(entering.UserData == installedClient.UserData && entering.ProfileArguments().SequenceEqual(new[] { "-EIPortableHome=" + portableHome }), "Before the move the launcher edits the current options and leaves the folder to the game.");
            File.WriteAllText(portableMarker, "on\n" + portableSaved + "\n");
            var portableOn = new GameClient(installation);
            Check(portableOn.UserData == portableSaved && !portableOn.CustomDirectory && portableOn.ProfileArguments().SequenceEqual(new[] { "-EIPortableHome=" + portableHome }), "Portable saves: launcher and game share the options in the game folder.");
            var updatedState = new Dictionary<string, object>(installation.State);
            string laterGame = Path.Combine(root, "game", "9.0.0"), laterMarker = Path.Combine(laterGame, "Engine", "Build", "InstalledProjectBuild.txt");
            Updates.Extract(Package(scratch, "game", "9.0.0"), laterGame, CancellationToken.None);
            Directory.CreateDirectory(Path.GetDirectoryName(laterMarker)); File.WriteAllText(laterMarker, "installed");
            var beforeUpdate = updatedState["game"]; updatedState["game"] = new Dictionary<string, object> { { "version", "9.0.0" }, { "path", "game/9.0.0" } };
            installation.Save(updatedState);
            var afterUpdate = new GameClient(installation);
            Check(afterUpdate.UserData == portableSaved && afterUpdate.ProfileArguments().SequenceEqual(new[] { "-EIPortableHome=" + portableHome }), "An update to a new folder keeps the portable saves.");
            updatedState = new Dictionary<string, object>(installation.State); updatedState["game"] = beforeUpdate; installation.Save(updatedState);
            Directory.Delete(laterGame, true); File.Delete(portableMarker);
            var portableOff = new GameClient(installation);
            Check(portableOff.UserData == installedClient.UserData && portableOff.PortableHome == "" && Data.Text(installation.State, "portable_home") == "", "Turned off, the launcher returns to the user folder.");
            Environment.SetEnvironmentVariable("CURSED_LANDS_USER_DIR", Path.Combine(scratch, "isolated profile"));
            var isolatedClient = new GameClient(installation);
            Check(isolatedClient.CustomDirectory && isolatedClient.UserData == Path.Combine(scratch, "isolated profile", "Saved") && isolatedClient.Startup.ReadText() == "", "An explicit QA profile never imports the player's settings.");
            Environment.SetEnvironmentVariable("CURSED_LANDS_USER_DIR", null);
            File.Delete(marker);
            var portableClient = new GameClient(installation);
            Check(portableClient.UserData == portableSaved && portableClient.ProfileArguments().Any(arg => arg.StartsWith("-UserDir=")), "An existing portable profile is kept and explicitly selected.");
            var manifest = new Dictionary<string, object> { { "schema", 1 } };
            var downloads = new Dictionary<string, byte[]>();
            foreach (string name in new[] { "game", "launcher" })
            {
                string archive = Package(scratch, name, "2.0.0");
                string url = "https://github.com/TheWWWorm/CursedLands/releases/download/v2.0.0/" + name + ".zip";
                manifest[name] = new Dictionary<string, object> { { "version", "2.0.0" }, { "url", url }, { "sha256", Data.Hash(archive) }, { "size", new FileInfo(archive).Length } };
                downloads[new Uri(url).AbsolutePath] = File.ReadAllBytes(archive);
            }
            using (var rsa = new RSACryptoServiceProvider(3072))
            {
                rsa.PersistKeyInCsp = false;
                string signed = Signed(manifest, rsa);
                var release = Release.Verify(signed, rsa.ToXmlString(false));
                Check(release.Newer(installation, "game"), "New game version not recognized.");
                var bad = Data.Parse(signed); bad["payload"] = Convert.ToBase64String(Encoding.UTF8.GetBytes("{}"));
                Reject(() => Release.Verify(Data.Json(bad), rsa.ToXmlString(false)), "Modified signed metadata accepted.");
                using (var wrong = new RSACryptoServiceProvider(3072)) { wrong.PersistKeyInCsp = false; Reject(() => Release.Verify(signed, wrong.ToXmlString(false)), "Wrong signing key accepted."); }
                var gameAsset = Data.Object(manifest["game"]); string realUrl = Data.Text(gameAsset, "url");
                gameAsset["url"] = "https://example.com/evil.zip";
                Reject(() => Release.Verify(Signed(manifest, rsa), rsa.ToXmlString(false)), "Foreign download host accepted.");
                gameAsset["url"] = "https://github.com/TheWWWorm/Demiurges/releases/download/v2.0.0/game.zip";
                Reject(() => Release.Verify(Signed(manifest, rsa), rsa.ToXmlString(false)), "Another game\'s update endpoint accepted.");
                gameAsset["url"] = realUrl;
                bool interrupted = false;
                try { await Updates.Install(installation, release, CancellationToken.None, new QuietProgress(), () => new HttpClient(new FakeDownload { Files = downloads, Fail = "launcher.zip" })); }
                catch (HttpRequestException) { interrupted = true; }
                Check(interrupted, "Download interruption not reported.");
                Check(Data.Text(new Installation(root).Component("game"), "version") == "1.0.0", "Partial update replaced active game.");
                Check(!Directory.EnumerateDirectories(Path.Combine(root, "staging")).Any(), "Interrupted update left download staging behind.");
                byte[] original = downloads[new Uri(realUrl).AbsolutePath];
                byte[] corrupt = (byte[])original.Clone(); corrupt[corrupt.Length / 2] ^= 0x80;
                downloads[new Uri(realUrl).AbsolutePath] = corrupt;
                bool corruptRejected = false;
                try { await Updates.Install(installation, release, CancellationToken.None, new QuietProgress(), () => new HttpClient(new FakeDownload { Files = downloads })); }
                catch (InvalidDataException) { corruptRejected = true; }
                Check(corruptRejected, "Corrupted download accepted.");
                Check(Data.Text(new Installation(root).Component("game"), "version") == "1.0.0", "Corrupt update replaced active game.");
                downloads[new Uri(realUrl).AbsolutePath] = original;
                var cancellation = new CancellationTokenSource(); cancellation.Cancel();
                bool cancelled = false;
                try { await Updates.Install(installation, release, cancellation.Token, new QuietProgress(), () => new HttpClient(new FakeDownload { Files = downloads })); }
                catch (OperationCanceledException) { cancelled = true; }
                Check(cancelled && Data.Text(new Installation(root).Component("launcher"), "version") == "1.0.0", "Cancelled update changed active launcher.");
                var percentages = new Percentages();
                bool restart = await Updates.Install(installation, release, CancellationToken.None, new QuietProgress(), () => new HttpClient(new FakeDownload { Files = downloads }), percentages);
                Check(percentages.Values.First() == 0 && percentages.Values.Last() == 100 && percentages.Values.SequenceEqual(percentages.Values.OrderBy(x => x)), "Combined download progress must rise monotonically across both packages.");
                Check(restart, "Launcher update did not request restart.");
                var active = new Installation(root);
                Check(new GameClient(active).UserData == portableSaved && File.ReadAllText(Path.Combine(portableSaved, "EIOptions.cfg")) == "volume_sfx=17\n", "Updates keep the same existing portable saves and settings directory.");
                Check(Data.Text(active.Component("game"), "version") == "2.0.0" && Data.Text(active.Component("launcher"), "version") == "2.0.0", "Update did not activate both components.");
                Check(File.Exists(Path.Combine(active.Folder("launcher"), "Launcher.exe")), "Bootstrap cannot resolve updated launcher.");
                Check(!release.Newer(active, "game"), "Installed version incorrectly considered outdated.");
                active.Rollback();
                Check(Data.Text(active.Component("game"), "version") == "1.0.0" && Data.Text(active.Component("launcher"), "version") == "2.0.0", "Rollback changed the wrong component.");
                Check(File.ReadAllText(Path.Combine(root, "save.fixture")) == "keep this", "Update or rollback touched user files.");

                string freshRoot = Path.Combine(scratch, "standalone");
                Updates.Extract(Path.Combine(scratch, "launcher-1.0.0.zip"), freshRoot, CancellationToken.None);
                string freshState = File.ReadAllText(Path.Combine(freshRoot, "current.json"));
                File.WriteAllText(Path.Combine(freshRoot, "save.fixture"), "keep this too");
                var fresh = new Installation(freshRoot);
                Check(!fresh.HasGame && File.Exists(Path.Combine(fresh.Folder("launcher"), "Launcher.exe")), "Standalone launcher must open without a game component.");
                Check(release.Newer(fresh, "game"), "Missing game must be offered for first installation.");
                Reject(() => fresh.Rollback(), "First installation must not offer a nonexistent rollback.");
                bool freshInterrupted = false;
                try { await Updates.Install(fresh, release, CancellationToken.None, new QuietProgress(), () => new HttpClient(new FakeDownload { Files = downloads, Fail = "launcher.zip" })); }
                catch (HttpRequestException) { freshInterrupted = true; }
                Check(freshInterrupted && !new Installation(freshRoot).HasGame && File.ReadAllText(Path.Combine(freshRoot, "current.json")) == freshState, "Failed first installation must not activate a partially downloaded release.");
                downloads[new Uri(realUrl).AbsolutePath] = corrupt;
                bool freshCorrupt = false;
                try { await Updates.Install(fresh, release, CancellationToken.None, new QuietProgress(), () => new HttpClient(new FakeDownload { Files = downloads })); }
                catch (InvalidDataException) { freshCorrupt = true; }
                Check(freshCorrupt && !fresh.HasGame, "First game download must pass checksum verification.");
                downloads[new Uri(realUrl).AbsolutePath] = original;
                bool freshCancelled = false;
                try { await Updates.Install(fresh, release, cancellation.Token, new QuietProgress(), () => new HttpClient(new FakeDownload { Files = downloads })); }
                catch (OperationCanceledException) { freshCancelled = true; }
                Check(freshCancelled && File.ReadAllText(Path.Combine(freshRoot, "current.json")) == freshState, "Cancelling first installation must preserve the standalone launcher.");
                var firstProgress = new Percentages();
                bool firstRestart = await Updates.Install(fresh, release, CancellationToken.None, new QuietProgress(), () => new HttpClient(new FakeDownload { Files = downloads }), firstProgress);
                fresh = new Installation(freshRoot);
                Check(firstRestart && fresh.HasGame && Data.Text(fresh.Component("game"), "version") == "2.0.0", "Retry must install the first game and update the launcher together.");
                Check(!File.Exists(Path.Combine(fresh.Folder("launcher"), "current.json")) && File.Exists(Path.Combine(fresh.Folder("launcher"), "Launcher.exe")), "Updates must activate only the runtime from the same public launcher bundle.");
                Check(File.ReadAllText(Path.Combine(freshRoot, "Cursed Lands Launcher.exe")) == "fixture bootstrap", "Updates must preserve the stable entry point.");
                Check(!fresh.State.ContainsKey("previous_game") && firstProgress.Values.Last() == 100, "First installation must complete without inventing a previous game.");
                Check(!release.Newer(fresh, "game") && File.ReadAllText(Path.Combine(freshRoot, "save.fixture")) == "keep this too", "First installation must be recognized and preserve unrelated files.");
                File.Delete(Path.Combine(fresh.Folder("game"), "CursedLandsUE", "Content", "Paks", "CursedLandsUE.pak"));
                Check(!fresh.HasGame && release.Newer(fresh, "game"), "An incomplete game must allow reinstalling the same published version.");
                bool repairRestart = await Updates.Install(fresh, release, CancellationToken.None, new QuietProgress(), () => new HttpClient(new FakeDownload { Files = downloads, Fail = "launcher.zip" }));
                Check(!repairRestart && fresh.HasGame && !fresh.State.ContainsKey("previous_game"), "Reinstall must fetch only the missing game and avoid an unusable rollback.");
            }
            using (var input = new MemoryStream(new byte[5]))
            using (var output = new MemoryStream())
            {
                bool rejected = false;
                try { await Updates.CopyBounded(input, output, 4, CancellationToken.None, null); } catch (InvalidDataException) { rejected = true; }
                Check(rejected, "Oversize download accepted.");
            }
        }
    }
}
