using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Runtime.InteropServices;

namespace CursedLands.Launcher
{
    // Enumerate DXGI for Unreal's D3D12 RHI. Never pass a Vulkan device index.
    internal sealed class GraphicsAdapter
    {
        public int Index;
        public uint Type, Vendor, Device, Api, Driver;
        public string Name, Id, DriverVersion;
        public string Key { get { return Id + ":" + Index + ":" + Vendor + ":" + Device + ":" + Name + ":" + DriverVersion; } }
        private static string DriverIdentity(uint vendor, uint device)
        {
            var versions = new List<string>();
            try {
                using (var display = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}")) {
                    if (display == null) return "";
                    string match = "ven_" + vendor.ToString("x4") + "&dev_" + device.ToString("x4");
                    foreach (string name in display.GetSubKeyNames())
                        using (var entry = display.OpenSubKey(name)) {
                            if (entry == null || Convert.ToString(entry.GetValue("MatchingDeviceId", "")).IndexOf(match, StringComparison.OrdinalIgnoreCase) < 0) continue;
                            string version = Convert.ToString(entry.GetValue("DriverVersion", ""));
                            if (version != "") versions.Add(version + ":" + Convert.ToString(entry.GetValue("DriverDate", "")));
                        }
                }
            } catch (System.Security.SecurityException) { } catch (UnauthorizedAccessException) { }
            return string.Join("|", versions.Distinct().OrderBy(value => value));
        }
        public static GraphicsAdapter Prefer(IEnumerable<GraphicsAdapter> adapters)
        { return adapters.OrderBy(gpu => gpu.Type == 2 ? 0 : gpu.Type == 1 ? 1 : 2).ThenBy(gpu => gpu.Index).FirstOrDefault(); }
        public static GraphicsAdapter Select(GraphicsAdapter[] adapters, string id)
        { return adapters.FirstOrDefault(gpu => gpu.Id == id) ?? Prefer(adapters); }
        public static void Identify(IList<GraphicsAdapter> adapters)
        {
            var seen = new Dictionary<string, int>();
            foreach (var gpu in adapters) {
                if (!string.IsNullOrEmpty(gpu.Id)) continue;
                string id = gpu.Vendor.ToString("x4") + ":" + gpu.Device.ToString("x4") + ":" + gpu.Name;
                int count; seen.TryGetValue(id, out count); seen[id] = count + 1;
                gpu.Id = count == 0 ? id : id + "#" + (count + 1);
            }
        }
        public static string Signature(IEnumerable<GraphicsAdapter> adapters) { return string.Join("|", adapters.Select(gpu => gpu.Key)); }
        public static int[] Candidates(GraphicsAdapter target, GraphicsAdapter[] adapters, IDictionary<string, int> known)
        { int index; return new[] { known.TryGetValue(target.Id, out index) ? index : target.Index, target.Index }.Concat(adapters.Select(gpu => gpu.Index)).Distinct().ToArray(); }
        public static bool Learn(IDictionary<string, int> known, GraphicsAdapter[] adapters, int index, string reported)
        {
            var matches = adapters.Where(gpu => gpu.Name == reported).ToArray();
            if (matches.Length != 1) return false;
            foreach (var stale in known.Where(pair => pair.Value == index && pair.Key != matches[0].Id).Select(pair => pair.Key).ToList()) known.Remove(stale);
            known[matches[0].Id] = index; return true;
        }
        public static string[] Arguments(IEnumerable<string> arguments, int? index)
        {
            var result = arguments.ToList();
            if (index != null) result.Add("-graphicsadapter=" + index.Value.ToString(CultureInfo.InvariantCulture));
            return result.ToArray();
        }
        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct Description
        {
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Name;
            public uint Vendor, Device, Subsystem, Revision;
            public UIntPtr DedicatedVideo, DedicatedSystem, SharedSystem;
            public uint LuidLow; public int LuidHigh; public uint Flags;
        }
        [DllImport("dxgi.dll")] private static extern int CreateDXGIFactory1(ref Guid iid, out IntPtr factory);
        [UnmanagedFunctionPointer(CallingConvention.StdCall)] private delegate int Enumerate(IntPtr factory, uint index, out IntPtr adapter);
        [UnmanagedFunctionPointer(CallingConvention.StdCall)] private delegate int Describe(IntPtr adapter, out Description description);
        private static T Method<T>(IntPtr instance, int slot) where T : class
        { return Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(Marshal.ReadIntPtr(instance), slot * IntPtr.Size), typeof(T)) as T; }
        public static GraphicsAdapter[] Read()
        {
            IntPtr factory = IntPtr.Zero;
            try {
                var iid = new Guid("770aae78-f26f-4dba-a829-253c83d1b387");
                if (CreateDXGIFactory1(ref iid, out factory) < 0) return new GraphicsAdapter[0];
                var enumerate = Method<Enumerate>(factory, 12);
                var result = new List<GraphicsAdapter>();
                for (uint index = 0; index < 64; index++) {
                    IntPtr adapter;
                    if (enumerate(factory, index, out adapter) < 0) break;
                    try {
                        Description d;
                        if (Method<Describe>(adapter, 10)(adapter, out d) < 0 || (d.Flags & 2) != 0) continue;
                        result.Add(new GraphicsAdapter { Index = (int)index, Name = d.Name, Vendor = d.Vendor, Device = d.Device,
                            Type = d.DedicatedVideo.ToUInt64() >= 512UL * 1024 * 1024 ? 2u : 1u, Api = 12, Driver = 0,
                            Id = d.LuidHigh.ToString("x8") + ":" + d.LuidLow.ToString("x8"), DriverVersion = DriverIdentity(d.Vendor, d.Device) });
                    } finally { Marshal.Release(adapter); }
                }
                return result.ToArray();
            } catch (DllNotFoundException) { return new GraphicsAdapter[0]; }
            catch (EntryPointNotFoundException) { return new GraphicsAdapter[0]; }
            finally { if (factory != IntPtr.Zero) Marshal.Release(factory); }
        }
    }
}
