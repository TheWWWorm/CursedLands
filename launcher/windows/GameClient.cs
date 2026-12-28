using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace CursedLands.Launcher
{
    internal sealed class GameClient
    {
        public readonly Installation Installation;
        public readonly string UserData;
        public readonly bool CustomDirectory;
        // The game's own "Keep saves in the game folder" (GitHub #372): the folder whose marker holds the choice.
        // The game picks and moves its files itself, so it gets this folder and no profile switches.
        public readonly string PortableHome = "";
        public const string PortableMarker = "portable-saves.txt";
        public GameClient(Installation installation)
        {
            Installation = installation;
            string isolated = Environment.GetEnvironmentVariable("CURSED_LANDS_USER_DIR");
            string portable = installation.HasGame ? Path.Combine(installation.Folder("game"), "CursedLandsUE", "Saved") : "";
            // Staging moves Resources/Installed to Engine/Build; use the exact
            // marker FApp::IsInstalled reads in a packaged Development game.
            string marker = installation.HasGame ? Path.Combine(installation.Folder("game"), "Engine", "Build", "InstalledProjectBuild.txt") : "";
            string retained = Data.Text(installation.State, "profile_path");
            CustomDirectory = !string.IsNullOrEmpty(isolated) || retained != "" ||
                portable != "" && !File.Exists(marker);
            if (!string.IsNullOrEmpty(isolated)) UserData = Path.Combine(Path.GetFullPath(isolated), "Saved");
            else if (retained != "") UserData = Installation.Inside(installation.Root, retained);
            else if (CustomDirectory) {
                UserData = portable;
                // Updates retain this installation's existing portable profile.
                var next = new Dictionary<string, object>(installation.State);
                next["profile_path"] = portable.Substring(installation.Root.Length + 1).Replace('\\', '/');
                installation.Save(next);
            } else {
                UserData = Path.Combine(Environment.GetEnvironmentVariable("LOCALAPPDATA") ?? Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "CursedLandsUE", "Saved");
                PortableHome = FindPortableHome(portable == "" ? "" : Path.GetDirectoryName(portable));
                // Until the game has moved them, "entering" still means the files in the user folder.
                if (PortableHome != "" && !PortableState(PortableHome).StartsWith("entering", StringComparison.Ordinal)) UserData = Path.Combine(PortableHome, "Saved");
            }
        }
        // An update unpacks into a new folder; the saves stay in the one they were turned portable in.
        private string FindPortableHome(string active)
        {
            string kept = Data.Text(Installation.State, "portable_home"), home = "";
            if (active != "" && File.Exists(Path.Combine(active, PortableMarker))) home = active;
            else if (kept != "" && File.Exists(Path.Combine(Installation.Inside(Installation.Root, kept), PortableMarker))) home = Installation.Inside(Installation.Root, kept);
            string relative = home == "" ? "" : home.Substring(Installation.Root.Length + 1).Replace('\\', '/');
            if (relative == kept) return home;
            var next = new Dictionary<string, object>(Installation.State);
            if (relative == "") next.Remove("portable_home"); else next["portable_home"] = relative;
            Installation.Save(next);
            return home;
        }
        private static string PortableState(string home)
        {
            string word = File.ReadAllText(Path.Combine(home, PortableMarker)).Split('\n')[0].Trim();
            return word == "on" || word == "leaving" ? word : "entering";
        }
        private GraphicsAdapter[] adapters;
        public GraphicsAdapter[] Adapters { get { return adapters ?? (adapters = GraphicsAdapter.Read()); } }
        public GraphicsAdapter Adapter { get { return GraphicsAdapter.Select(Adapters, SelectedGpu); } }
        private string GpuFile { get { return Path.Combine(UserData, "launcher-gpu.json"); } }
        private Dictionary<string, object> gpu;
        private Dictionary<string, object> GpuState {
            get {
                if (gpu != null) return gpu;
                try { gpu = Data.Parse(File.ReadAllText(GpuFile)); } catch (IOException) { } catch (ArgumentException) { } catch (InvalidOperationException) { }
                return gpu ?? (gpu = new Dictionary<string, object>());
            }
        }
        public string SelectedGpu { get { string id = Data.Text(GpuState, "selected"); return Adapters.Any(adapter => adapter.Id == id) ? id : "auto"; } }
        public void SelectGpu(string id)
        {
            if (id != "auto" && !Adapters.Any(adapter => adapter.Id == id)) throw new ArgumentException("That graphics adapter is no longer available.");
            GpuState["selected"] = id; Data.AtomicWrite(GpuFile, Data.Json(GpuState));
        }
        public Dictionary<string, int> EngineIndices()
        {
            var result = new Dictionary<string, int>();
            if (Data.Text(GpuState, "signature") != GraphicsAdapter.Signature(Adapters) || !GpuState.ContainsKey("engine")) return result;
            foreach (var pair in Data.Object(GpuState["engine"])) result[pair.Key] = Convert.ToInt32(pair.Value);
            return result;
        }
        public void SaveEngineIndices(Dictionary<string, int> indices)
        {
            GpuState["signature"] = GraphicsAdapter.Signature(Adapters);
            GpuState["engine"] = indices.ToDictionary(pair => pair.Key, pair => (object)pair.Value);
            Data.AtomicWrite(GpuFile, Data.Json(GpuState));
        }
        public int? LaunchIndex()
        {
            var adapter = Adapter;
            if (adapter == null) return null;
            int known; return EngineIndices().TryGetValue(adapter.Id, out known) ? known : adapter.Index;
        }
        public object GpuChoices()
        {
            var preferred = GraphicsAdapter.Prefer(Adapters);
            return new { selected = SelectedGpu, automatic = preferred == null ? "" : preferred.Name,
                adapters = Adapters.Select(adapter => new { id = adapter.Id, name = adapter.Name, discrete = adapter.Type == 2, integrated = adapter.Type == 1 }).ToArray() };
        }
        private StartupSettings startup;
        public StartupSettings Startup { get { return startup ?? (startup = new StartupSettings(Installation.Folder("game"), UserData,
            CustomDirectory || PortableHome != "" ? null : Path.Combine(Installation.Folder("game"), "CursedLandsUE", "Saved", "EIOptions.cfg"))); } }
        public string SettingsStamp() { return File.Exists(Startup.PathName) ? Data.Hash(Startup.PathName) : "missing"; }
        public Dictionary<string, object> Prepare(Dictionary<string, object> response)
        { response["settings_stamp"] = SettingsStamp(); response["game_path"] = Installation.Game; return response; }
        public bool CanReuse(Dictionary<string, object> prepared, Dictionary<string, object> settings)
        {
            if (Data.Text(prepared, "game_path") != Installation.Game || Data.Text(prepared, "settings_stamp") != SettingsStamp() || !prepared.ContainsKey("settings")) return false;
            var saved = Data.Object(prepared["settings"]);
            return settings.Count == saved.Count && settings.All(pair => saved.ContainsKey(pair.Key) && object.Equals(saved[pair.Key], pair.Value));
        }
        public static bool Running()
        {
            foreach (var process in Process.GetProcesses())
                using (process) { try { if (process.ProcessName.StartsWith("CursedLandsUE", StringComparison.OrdinalIgnoreCase) && !process.HasExited) return true; } catch (InvalidOperationException) { } }
            return false;
        }
        private delegate bool WindowVisitor(IntPtr window, IntPtr data);
        [DllImport("user32.dll")] private static extern bool EnumWindows(WindowVisitor visitor, IntPtr data);
        [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
        [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr window);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetClassName(IntPtr window, StringBuilder name, int maximum);
        public static IntPtr GameWindow(int processId)
        {
            // Unreal's splash is a different top-level window in the same
            // process. MainWindowHandle may identify it long before the game.
            IntPtr result = IntPtr.Zero;
            EnumWindows((window, ignored) => {
                uint owner; GetWindowThreadProcessId(window, out owner);
                if (owner != processId || !IsWindowVisible(window)) return true;
                var name = new StringBuilder(128); GetClassName(window, name, name.Capacity);
                if (name.ToString() != "UnrealWindow") return true;
                result = window; return false;
            }, IntPtr.Zero);
            return result;
        }
        [DllImport("user32.dll")] private static extern IntPtr GetWindow(IntPtr window, uint relation);
        [DllImport("user32.dll", EntryPoint = "GetWindowLongW")] private static extern int GetWindowLong(IntPtr window, int index);
        public static bool OnTaskbar(int processId)
        {
            // The shell's rule for a taskbar button: WS_EX_APPWINDOW, or an
            // unowned window that is neither a tool window (Unreal's splash in
            // a packaged game) nor WS_EX_NOACTIVATE.
            bool found = false;
            EnumWindows((window, ignored) => {
                uint owner; GetWindowThreadProcessId(window, out owner);
                if (owner != processId || !IsWindowVisible(window)) return true;
                int style = GetWindowLong(window, -20);
                found = (style & 0x40000) != 0 || (style & 0x08000080) == 0 && GetWindow(window, 4) == IntPtr.Zero;
                return !found;
            }, IntPtr.Zero);
            return found;
        }
        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct ProcessEntry
        {
            public int Size, Usage, Id; public UIntPtr Heap; public int Module, Threads, Parent, Priority, Flags;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)] public string Name;
        }
        [DllImport("kernel32.dll")] private static extern IntPtr CreateToolhelp32Snapshot(uint flags, uint process);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] private static extern bool Process32FirstW(IntPtr snapshot, ref ProcessEntry entry);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] private static extern bool Process32NextW(IntPtr snapshot, ref ProcessEntry entry);
        [DllImport("kernel32.dll")] private static extern bool CloseHandle(IntPtr handle);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] private static extern bool QueryFullProcessImageNameW(IntPtr process, uint flags, StringBuilder name, ref int size);
        public static string ImagePath(Process process)
        {
            var name = new StringBuilder(32768); int size = name.Capacity;
            return QueryFullProcessImageNameW(process.Handle, 0, name, ref size) ? name.ToString() : "";
        }
        // The game starts itself again to apply mods, a rules profile or newly
        // imported files: the same executable, as a child of the process that
        // then ends. Returns that child, or null when the game really closed.
        // The caller still holds the ended process, so its ID was not reused.
        public static Process Restarted(Process ended, string image, DateTime started)
        {
            IntPtr snapshot = CreateToolhelp32Snapshot(2, 0);
            if (snapshot == (IntPtr)(-1)) return null;
            try {
                var entry = new ProcessEntry { Size = Marshal.SizeOf(typeof(ProcessEntry)) };
                for (bool more = Process32FirstW(snapshot, ref entry); more; more = Process32NextW(snapshot, ref entry)) {
                    if (entry.Parent != ended.Id) continue;
                    Process child = null;
                    try {
                        child = Process.GetProcessById(entry.Id);
                        // Opening the handle now keeps the exit code readable.
                        if (image != "" && string.Equals(ImagePath(child), image, StringComparison.OrdinalIgnoreCase) && child.StartTime >= started && !child.HasExited) return child;
                    } catch (ArgumentException) { } catch (InvalidOperationException) { } catch (System.ComponentModel.Win32Exception) { }
                    if (child != null) child.Dispose();
                }
            } finally { CloseHandle(snapshot); }
            return null;
        }
        public string[] ProfileArguments()
        {
            // Stable save directory across game updates and rollback. An explicit
            // profile isolates tests; neither recovery nor a probe relocates saves.
            if (PortableHome != "") return new[] { "-EIPortableHome=" + PortableHome };
            var arguments = new List<string> { "-EIOptionsFile=" + Startup.PathName };
            if (CustomDirectory) arguments.Add("-UserDir=" + Directory.GetParent(UserData).FullName);
            return arguments.ToArray();
        }
        public string[] LaunchArguments(Dictionary<string, object> response, int? index)
        {
            return GraphicsAdapter.Arguments(new[] { "-D3D12" }.Concat(ProfileArguments()), index);
        }
        public string RecoveryOptions()
        {
            string path = Path.Combine(UserData, "Launcher", "Recovery", Guid.NewGuid().ToString("N"), "EIOptions.cfg");
            return Startup.Isolated(path, null, true);
        }
        public Task<Dictionary<string, object>> Request(string action, Dictionary<string, object> settings, CancellationToken token, string[] arguments = null)
        {
            token.ThrowIfCancellationRequested();
            return action == "probe" ? Probe(settings, token, arguments) : Task.FromResult(Startup.TryRequest(action, settings));
        }
        private async Task<Dictionary<string, object>> Probe(Dictionary<string, object> settings, CancellationToken token, string[] arguments)
        {
            string id = DateTime.UtcNow.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N");
            string directory = Path.Combine(UserData, "Launcher", "Probes", id);
            string options = Path.Combine(directory, "Saved", "EIOptions.cfg");
            Startup.Isolated(options, settings, false);
            var test = new Dictionary<string, int?> { { "confine_mouse", 0 }, { "show_fps", 1 }, { "volume_sfx", 0 }, { "volume_stream", 0 }, { "volume_voice", 0 }, { "auto_graphics", 0 }, { "movies", 0 } };
            Data.AtomicWrite(options, StartupSettings.Merge(File.ReadAllText(options), test));
            string logs = Path.Combine(UserData, "Logs", "Launcher"); Directory.CreateDirectory(logs);
            string resultPath = Path.Combine(logs, id + ".json"), logPath = Path.Combine(logs, id + ".log");
            var args = (arguments ?? new[] { "-D3D12" }).Where(arg => !arg.StartsWith("-UserDir=", StringComparison.OrdinalIgnoreCase) && !arg.StartsWith("-EIOptionsFile=", StringComparison.OrdinalIgnoreCase)).ToList();
            args.AddRange(new[] { "-UserDir=" + directory, "-EIOptionsFile=" + options, "-EILauncherProbe=" + resultPath, "-abslog=" + logPath,
                "-RenderOffscreen", "-windowed", "-ResX=640", "-ResY=360", "-nosound", "-unattended", "-NoSplash", "-EINoStartMovies", "-EINoGfxDetect" });
            try {
                int code = await HiddenDesktop.Run(Installation.Game, Data.Arguments(args), Installation.Folder("game"), token, 120, "graphics test");
                if (!File.Exists(resultPath)) throw new InvalidOperationException("This game build does not provide the launcher graphics check. Play and recovery remain available.");
                var result = Data.Parse(File.ReadAllText(resultPath));
                if (code != 0 || !Data.Flag(result, "ok") || Data.Number(result, "protocol") != 1 || !Data.Flag(result, "drawn"))
                    throw new InvalidOperationException(Data.Text(result, "error") != "" ? Data.Text(result, "error") : "The graphics process ended unexpectedly. Check the diagnostic logs.");
                var problems = new List<string>();
                int upscaler = Data.Number(settings, "upscaler");
                if (Data.Text(result, "api") != "D3D12") problems.Add("DirectX 12 did not initialize.");
                if (upscaler == 2 && !Data.Flag(result, "dlss_supported")) problems.Add("NVIDIA DLSS is unavailable on this configuration.");
                if (upscaler == 1 && !Data.Flag(result, "fsr_sr3") || upscaler == 4 && !Data.Flag(result, "fsr_sr4")) problems.Add("The selected AMD FSR version is unavailable.");
                if (Data.Flag(settings, "path_tracing") && !Data.Flag(result, "path_tracing")) problems.Add("Hardware path tracing is unavailable.");
                if (Data.Number(settings, "frame_generation") > 0 && !(Data.Number(settings, "frame_generation") == 1 ? Data.Flag(result, "nvidia_fg") : Data.Number(settings, "frame_generation") == 3 ? Data.Flag(result, "fsr_fg4") : Data.Flag(result, "fsr_fg3"))) problems.Add("Frame generation is unavailable on this configuration.");
                if (Data.Flag(settings, "ray_reconstruction") && Data.Flag(settings, "path_tracing") && upscaler == 2 && !Data.Flag(result, "dlss_rr_supported")) problems.Add("Ray reconstruction is unavailable on this configuration.");
                result["supported"] = problems.Count == 0; result["problems"] = problems.ToArray(); result["method"] = "d3d12";
                result["features"] = new { upscaling = upscaler == 2 ? Data.Flag(result, "dlss_supported") : Data.Flag(result, "fsr_sr3"),
                    frame_generation = upscaler == 2 ? Data.Flag(result, "nvidia_fg") : Data.Flag(result, "fsr_fg3"),
                    ray_reconstruction = upscaler == 2 && Data.Flag(result, "dlss_rr_supported") };
                return result;
            } finally {
                // A fixed, newly-created isolated probe directory; evidence lives
                // under Logs/Launcher. Never delete the player's real profile.
                if (Directory.Exists(directory)) { Installation.RejectLinks(directory); Directory.Delete(directory, true); }
            }
        }
    }

    // Graphics probes need a real window, but the player should not see it.
    // A private desktop in the interactive window station keeps GPU rendering
    // and readback working while nothing appears on screen or in the taskbar.
    internal static class HiddenDesktop
    {
        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct StartupInfo
        {
            public int Size; public string Reserved, Desktop, Title;
            public int X, Y, Width, Height, Columns, Rows, Fill, Flags;
            public short Show, Reserved2Size; public IntPtr Reserved2, Input, Output, Error;
        }
        [StructLayout(LayoutKind.Sequential)]
        private struct ProcessInformation { public IntPtr Process, Thread; public int ProcessId, ThreadId; }
        [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)] private static extern IntPtr CreateDesktopW(string name, IntPtr device, IntPtr mode, int flags, uint access, IntPtr attributes);
        [DllImport("user32.dll", SetLastError = true)] private static extern bool CloseDesktop(IntPtr desktop);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] private static extern bool CreateProcessW(string application, StringBuilder commandLine, IntPtr processAttributes, IntPtr threadAttributes, bool inherit, uint flags, IntPtr environment, string directory, ref StartupInfo startup, out ProcessInformation information);
        [DllImport("kernel32.dll")] private static extern uint WaitForSingleObject(IntPtr handle, uint milliseconds);
        [DllImport("kernel32.dll")] private static extern bool GetExitCodeProcess(IntPtr process, out uint code);
        [DllImport("kernel32.dll")] private static extern bool TerminateProcess(IntPtr process, uint code);
        [DllImport("kernel32.dll")] private static extern bool CloseHandle(IntPtr handle);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] private static extern IntPtr CreateJobObjectW(IntPtr attributes, string name);
        [DllImport("kernel32.dll")] private static extern bool SetInformationJobObject(IntPtr job, int informationClass, ref JobLimits limits, uint size);
        [DllImport("kernel32.dll")] private static extern bool AssignProcessToJobObject(IntPtr job, IntPtr process);
        [DllImport("kernel32.dll")] private static extern uint ResumeThread(IntPtr thread);
        [StructLayout(LayoutKind.Sequential)]
        private struct BasicLimits {
            public long ProcessTime, JobTime; public uint Flags;
            public UIntPtr MinWorkingSet, MaxWorkingSet; public uint ActiveProcesses;
            public UIntPtr Affinity; public uint Priority, Scheduling;
        }
        [StructLayout(LayoutKind.Sequential)]
        private struct IoCounters { public ulong ReadOps, WriteOps, OtherOps, ReadBytes, WriteBytes, OtherBytes; }
        [StructLayout(LayoutKind.Sequential)]
        private struct JobLimits {
            public BasicLimits Basic; public IoCounters Io;
            public UIntPtr ProcessMemory, JobMemory, PeakProcessMemory, PeakJobMemory;
        }
        private const uint DesktopAccess = 0x01FF | 0x000F0000; // DESKTOP_ALL_ACCESS
        private const uint CreateNoWindowFlag = 0x08000000, UnicodeEnvironment = 0x00000400;
        private const int UseShowWindow = 0x1;

        public static Task<int> Run(string executable, string arguments, string directory, CancellationToken token, int timeoutSeconds, string label)
        {
            return Task.Run(() =>
            {
                string name = "Cursed LandsLauncherProbe-" + Guid.NewGuid().ToString("N");
                IntPtr desktop = CreateDesktopW(name, IntPtr.Zero, IntPtr.Zero, 0, DesktopAccess, IntPtr.Zero);
                IntPtr job = CreateJobObjectW(IntPtr.Zero, null);
                try
                {
                    // Own every probe descendant, including a crash reporter. A
                    // suspended start closes the race before assignment to the job.
                    var limits = new JobLimits { Basic = new BasicLimits { Flags = 0x2000 } };
                    if (job == IntPtr.Zero || !SetInformationJobObject(job, 9, ref limits, (uint)Marshal.SizeOf(typeof(JobLimits))))
                        throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
                    // Fall back to the visible desktop rather than fail the check.
                    var startup = new StartupInfo { Desktop = desktop == IntPtr.Zero ? null : "WinSta0\\" + name, Flags = UseShowWindow, Show = desktop == IntPtr.Zero ? (short)7 : (short)0 };
                    startup.Size = Marshal.SizeOf(typeof(StartupInfo));
                    ProcessInformation process;
                    if (!CreateProcessW(executable, new StringBuilder(Data.Quote(executable) + " " + arguments), IntPtr.Zero, IntPtr.Zero, false, CreateNoWindowFlag | UnicodeEnvironment | 0x00000004, IntPtr.Zero, directory, ref startup, out process))
                        throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
                    try
                    {
                        if (!AssignProcessToJobObject(job, process.Process) || ResumeThread(process.Thread) == 0xffffffff) {
                            TerminateProcess(process.Process, 1);
                            throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
                        }
                        var clock = Stopwatch.StartNew();
                        try
                        {
                            while (WaitForSingleObject(process.Process, 200) != 0)
                            {
                                token.ThrowIfCancellationRequested();
                                if (clock.Elapsed.TotalSeconds > timeoutSeconds) throw new TimeoutException("The game did not finish its " + label + " within " + timeoutSeconds + " seconds.");
                            }
                        }
                        finally { if (WaitForSingleObject(process.Process, 0) != 0) { TerminateProcess(process.Process, 1); WaitForSingleObject(process.Process, 5000); } }
                        uint code; GetExitCodeProcess(process.Process, out code);
                        return unchecked((int)code);
                    }
                    finally { CloseHandle(process.Thread); CloseHandle(process.Process); }
                }
                finally { if (job != IntPtr.Zero) CloseHandle(job); if (desktop != IntPtr.Zero) CloseDesktop(desktop); }
            });
        }
    }
}
