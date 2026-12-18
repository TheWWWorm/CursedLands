using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

namespace CursedLands.Launcher
{
    // Fixture for launcher/electron/check-tray.cjs, never distributed. It stands
    // in for the game, with the window classes and styles Unreal 5.8 uses, and
    // reports which processes own a taskbar button or the tray icon.
    internal static class TrayCheck
    {
        private delegate IntPtr WindowProcedure(IntPtr window, uint message, IntPtr wide, IntPtr data);
        private delegate bool WindowVisitor(IntPtr window, IntPtr data);
        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct WindowClass { public uint Style; public WindowProcedure Procedure; public int ClassExtra, WindowExtra; public IntPtr Instance, Icon, Cursor, Background; public string Menu, Name; }
        [StructLayout(LayoutKind.Sequential)]
        private struct Message { public IntPtr Window; public uint Id; public IntPtr Wide, Data; public uint Time; public int X, Y, Private; }
        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct StartupInfo
        {
            public int Size; public string Reserved, Desktop, Title;
            public int X, Y, Width, Height, Columns, Rows, Fill, Flags;
            public short Show, Reserved2Size; public IntPtr Reserved2, Input, Output, Error;
        }
        [StructLayout(LayoutKind.Sequential)]
        private struct ProcessInformation { public IntPtr Process, Thread; public int ProcessId, ThreadId; }
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] private static extern bool CreateProcessW(string application, StringBuilder commandLine, IntPtr processAttributes, IntPtr threadAttributes, bool inherit, uint flags, IntPtr environment, string directory, ref StartupInfo startup, out ProcessInformation information);
        [StructLayout(LayoutKind.Sequential)]
        private struct IconIdentifier { public int Size; public IntPtr Window; public uint Id; public Guid Guid; }
        [StructLayout(LayoutKind.Sequential)]
        private struct Area { public int Left, Top, Right, Bottom; }
        [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)] private static extern ushort RegisterClassW(ref WindowClass value);
        [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)] private static extern IntPtr CreateWindowExW(uint extended, string name, string title, uint style, int x, int y, int width, int height, IntPtr parent, IntPtr menu, IntPtr instance, IntPtr data);
        [DllImport("user32.dll")] private static extern IntPtr DefWindowProcW(IntPtr window, uint message, IntPtr wide, IntPtr data);
        [DllImport("user32.dll")] private static extern bool ShowWindow(IntPtr window, int command);
        [DllImport("user32.dll")] private static extern bool DestroyWindow(IntPtr window);
        [DllImport("user32.dll")] private static extern bool PeekMessageW(out Message message, IntPtr window, uint first, uint last, uint remove);
        [DllImport("user32.dll")] private static extern IntPtr DispatchMessageW(ref Message message);
        [DllImport("user32.dll")] private static extern bool PostMessageW(IntPtr window, uint message, IntPtr wide, IntPtr data);
        [DllImport("user32.dll")] private static extern bool EnumWindows(WindowVisitor visitor, IntPtr data);
        [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
        [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr window);
        [DllImport("user32.dll")] private static extern IntPtr GetWindow(IntPtr window, uint relation);
        [DllImport("user32.dll", EntryPoint = "GetWindowLongW")] private static extern int GetWindowLong(IntPtr window, int index);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetClassNameW(IntPtr window, StringBuilder name, int maximum);
        [DllImport("shell32.dll")] private static extern int Shell_NotifyIconGetRect(ref IconIdentifier icon, out Area area);
        private const uint AppWindow = 0x40000, ToolWindow = 0x80, NoActivate = 0x8000000, Popup = 0x80000000, Overlapped = 0x00CA0000;
        private static readonly WindowProcedure Procedure = DefWindowProcW;

        private static int Main(string[] args)
        {
            if (args.Length == 3 && args[0] == "--observe") return Observe(int.Parse(args[1]), args[2]);
            if (args.Length == 2 && args[0] == "--tray-click") return ClickTray(int.Parse(args[1]));
            string probe = args.FirstOrDefault(arg => arg.StartsWith("-EILauncherProbe="));
            return probe != null ? Probe(probe.Substring(17), args) : Play(args);
        }

        private static IntPtr Open(string name, uint extended, uint style)
        {
            var value = new WindowClass { Procedure = Procedure, Name = name, Background = (IntPtr)6 };
            RegisterClassW(ref value);
            // Never takes the focus from the person at the desktop.
            IntPtr window = CreateWindowExW(extended, name, "Cursed Lands launcher check", style, 24, 24, 280, 120, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
            if (window == IntPtr.Zero) throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
            ShowWindow(window, 4);
            return window;
        }
        private static void Pump(Func<bool> done)
        {
            var clock = Stopwatch.StartNew();
            while (!done() && clock.ElapsedMilliseconds < 60000) {
                Message message;
                while (PeekMessageW(out message, IntPtr.Zero, 0, 0, 1)) DispatchMessageW(ref message);
                Thread.Sleep(10);
            }
        }
        // The first line of plan.txt is this start: steps "splash:MS",
        // "other:MS" (a taskbar window of another class), "game" (until the
        // check creates the file "close"), "restart" and "exit:CODE".
        private static int Play(string[] args)
        {
            string executable = Process.GetCurrentProcess().MainModule.FileName, folder = Path.GetDirectoryName(executable);
            string plan = Path.Combine(folder, "plan.txt"), close = Path.Combine(folder, "close");
            var lines = File.ReadAllLines(plan);
            File.WriteAllLines(plan, lines.Skip(1).ToArray());
            foreach (string step in lines[0].Split(' '))
            {
                string name = step.Split(':')[0]; int value = step.Contains(":") ? int.Parse(step.Split(':')[1]) : 0;
                if (name == "exit") return value;
                if (name == "restart") {
                    // As EIMods::Restart: the same executable and command line,
                    // while the first process is still closing.
                    // FPlatformProcess::CreateProc passes none of its handles on,
                    // so the launcher's service sees the first process end.
                    var startup = new StartupInfo { Size = Marshal.SizeOf(typeof(StartupInfo)) }; ProcessInformation started;
                    if (!CreateProcessW(executable, new StringBuilder(Data.Quote(executable) + " " + Data.Arguments(args)), IntPtr.Zero, IntPtr.Zero, false, 0x208, IntPtr.Zero, folder, ref startup, out started))
                        throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
                    Thread.Sleep(400); return 0;
                }
                // WindowsPlatformSplash.cpp and WindowsWindow.cpp.
                IntPtr window = name == "splash" ? Open("SplashScreenClass", ToolWindow, Popup) :
                    name == "other" ? Open("EarlyGameWindow", AppWindow, Popup) : Open("UnrealWindow", AppWindow, Overlapped);
                var clock = Stopwatch.StartNew();
                if (name == "game") { Pump(() => File.Exists(close)); File.Delete(close); }
                else Pump(() => clock.ElapsedMilliseconds >= value);
                DestroyWindow(window);
            }
            return 0;
        }
        private static int Probe(string report, string[] args)
        {
            IntPtr window = Open("UnrealWindow", AppWindow, Overlapped);
            var clock = Stopwatch.StartNew(); Pump(() => clock.ElapsedMilliseconds >= 800); DestroyWindow(window);
            string index = (args.FirstOrDefault(arg => arg.StartsWith("-graphicsadapter=")) ?? "=-1").Split('=')[1];
            var adapter = GraphicsAdapter.Read().FirstOrDefault(gpu => gpu.Index.ToString() == index);
            File.WriteAllText(report, Data.Json(new { ok = true, protocol = 1, drawn = true, api = "D3D12", adapter = adapter == null ? "" : adapter.Name }));
            return 0;
        }

        // The shell's documented rule for a taskbar button. Written out here so
        // that a fault in the launcher's own copy cannot hide itself.
        private static bool Button(IntPtr window)
        {
            uint style = unchecked((uint)GetWindowLong(window, -20));
            return IsWindowVisible(window) && ((style & AppWindow) != 0 || (style & (ToolWindow | NoActivate)) == 0 && GetWindow(window, 4) == IntPtr.Zero);
        }
        private static string ClassName(IntPtr window) { var name = new StringBuilder(128); GetClassNameW(window, name, name.Capacity); return name.ToString(); }
        private static bool Icon(IntPtr window, out uint id)
        {
            for (id = 1; id < 16; id++) {
                var icon = new IconIdentifier { Size = Marshal.SizeOf(typeof(IconIdentifier)), Window = window, Id = id }; Area area;
                if (Shell_NotifyIconGetRect(ref icon, out area) == 0) return true;
            }
            return false;
        }
        private static int ClickTray(int launcher)
        {
            bool clicked = false;
            EnumWindows((window, ignored) => {
                uint owner, id; GetWindowThreadProcessId(window, out owner);
                if (owner != launcher || ClassName(window) != "Electron_NotifyIconHostWindow" || !Icon(window, out id)) return true;
                // The shell's own notification, without moving the pointer.
                PostMessageW(window, 0x8001, (IntPtr)id, (IntPtr)0x201); PostMessageW(window, 0x8001, (IntPtr)id, (IntPtr)0x202);
                clicked = true; return false;
            }, IntPtr.Zero);
            return clicked ? 0 : 1;
        }
        private static int Observe(int launcher, string game)
        {
            bool stop = false;
            new Thread(() => { Console.In.ReadToEnd(); stop = true; }) { IsBackground = true }.Start();
            var owners = new Dictionary<uint, bool>(); string last = "";
            while (!stop)
            {
                bool launcherButton = false, tray = false; var windows = new List<string>();
                EnumWindows((window, ignored) => {
                    uint owner, id; GetWindowThreadProcessId(window, out owner);
                    if (owner == launcher) {
                        if (Button(window)) launcherButton = true;
                        if (ClassName(window) == "Electron_NotifyIconHostWindow" && Icon(window, out id)) tray = true;
                        return true;
                    }
                    if (!IsWindowVisible(window)) return true;
                    bool ours;
                    if (!owners.TryGetValue(owner, out ours)) {
                        try { using (var process = Process.GetProcessById((int)owner)) ours = process.ProcessName.StartsWith("CursedLandsUE") && string.Equals(process.MainModule.FileName, game, StringComparison.OrdinalIgnoreCase); }
                        catch (ArgumentException) { } catch (InvalidOperationException) { } catch (System.ComponentModel.Win32Exception) { }
                        owners[owner] = ours;
                    }
                    if (ours) windows.Add(owner + ":" + ClassName(window) + (Button(window) ? ":taskbar" : ""));
                    return true;
                }, IntPtr.Zero);
                string state = Data.Json(new { launcher = launcherButton, tray = tray, game = windows });
                if (state != last) { last = state; Console.WriteLine(Data.Json(new { time = (long)(DateTime.UtcNow - new DateTime(1970, 1, 1)).TotalMilliseconds, launcher = launcherButton, tray = tray, game = windows })); Console.Out.Flush(); }
                Thread.Sleep(15);
            }
            return 0;
        }
    }
}
