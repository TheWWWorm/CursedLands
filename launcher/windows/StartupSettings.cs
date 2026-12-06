using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;

namespace CursedLands.Launcher
{
    // EIOptions.cfg is the game's shared source of truth. Only fields changed in
    // this form are merged; other options, bindings, comments and automatic
    // (absent) choices survive. Recovery and probes always use a separate file.
    internal sealed class StartupSettings
    {
        public readonly Dictionary<string, object> Metadata;
        public readonly string PathName;
        private readonly string fallbackPath;
        public static readonly string[] Keys = { "renderer", "upscaler", "upscale_quality", "frame_generation", "path_tracing", "ray_reconstruction" };
        private static readonly Dictionary<string, int> Limits = new Dictionary<string, int> { { "renderer", 1 }, { "upscaler", 4 }, { "upscale_quality", 4 }, { "frame_generation", 3 } };
        public StartupSettings(string folder, string userData, string fallback = null)
        {
            PathName = Path.Combine(userData, "EIOptions.cfg");
            fallbackPath = fallback;
            string metadata = Path.Combine(folder, "launcher-settings.json");
            Metadata = File.Exists(metadata) ? Data.Parse(File.ReadAllText(metadata)) : new Dictionary<string, object>();
        }
        public static Dictionary<string, object> Validate(Dictionary<string, object> choices)
        {
            if (choices.Count != Keys.Length || Keys.Any(key => !choices.ContainsKey(key))) throw new InvalidDataException("Invalid graphics settings.");
            var result = new Dictionary<string, object>();
            foreach (string key in Keys)
            {
                object value = choices[key];
                if (Limits.ContainsKey(key))
                {
                    if (!(value is int || value is long || value is decimal || value is double || value is float)) throw new InvalidDataException("Invalid graphics choice.");
                    double number = Convert.ToDouble(value, CultureInfo.InvariantCulture);
                    if (double.IsNaN(number) || double.IsInfinity(number) || Math.Floor(number) != number || number < 0 || number > Limits[key] || key == "renderer" && number != 1)
                        throw new InvalidDataException("Invalid graphics choice.");
                    result[key] = (int)number;
                }
                else { if (!(value is bool)) throw new InvalidDataException("Invalid graphics switch."); result[key] = value; }
            }
            if (Data.Number(result, "upscaler") != 2 && Data.Number(result, "upscale_quality") > 3) result["upscale_quality"] = 3;
            return result;
        }
        public static Dictionary<string, int> ParseOptions(string text)
        {
            var values = new Dictionary<string, int>(StringComparer.Ordinal);
            foreach (string line in Regex.Split(text, "\r\n|\n|\r"))
            {
                int split = line.IndexOf('='), value;
                if (split > 0 && int.TryParse(line.Substring(split + 1).Trim(), NumberStyles.Integer, CultureInfo.InvariantCulture, out value))
                    values[line.Substring(0, split).Trim()] = value;
            }
            return values;
        }
        private static int Get(Dictionary<string, int> values, string key, int fallback = 0)
        { int value; return values.TryGetValue(key, out value) ? value : fallback; }
        private static Dictionary<string, object> View(Dictionary<string, int> values)
        {
            int dlss = Get(values, "rtx_upscaling"), fsr = Get(values, "fsr_upscaling");
            int upscaler = dlss > 0 ? 2 : fsr == 2 ? 4 : fsr > 0 ? 1 :
                !values.ContainsKey("rtx_upscaling") && !values.ContainsKey("fsr_upscaling") ? 3 : 0;
            return new Dictionary<string, object> {
                { "renderer", 1 }, { "upscaler", upscaler },
                { "upscale_quality", dlss > 0 ? Math.Min(4, dlss - 1) : Math.Max(0, Math.Min(3, Get(values, "fsr_quality", 1))) },
                { "frame_generation", Get(values, "rtx_frame_generation") > 0 ? 1 : Get(values, "fsr_frame_generation") > 0 ? Math.Min(3, Get(values, "fsr_frame_generation") + 1) : 0 },
                { "path_tracing", values.ContainsKey("pt_mode") ? Get(values, "pt_mode") > 0 : Get(values, "lighting_mode") >= 2 },
                { "ray_reconstruction", Get(values, "pt_ray_reconstruction", 2) != 0 }
            };
        }
        public static string Merge(string original, IDictionary<string, int?> changes)
        {
            string newline = original.Contains("\r\n") ? "\r\n" : "\n";
            var found = new HashSet<string>();
            var lines = Regex.Split(original, "\r\n|\n|\r").ToList();
            for (int i = lines.Count - 1; i >= 0; --i)
            {
                int split = lines[i].IndexOf('=');
                string name = split > 0 ? lines[i].Substring(0, split).Trim() : "";
                int? value;
                if (!changes.TryGetValue(name, out value)) continue;
                if (!value.HasValue || !found.Add(name)) lines.RemoveAt(i);
                else lines[i] = lines[i].Substring(0, split + 1) + value.Value.ToString(CultureInfo.InvariantCulture);
            }
            foreach (var pair in changes)
                if (pair.Value.HasValue && !found.Contains(pair.Key)) {
                    if (lines.Count > 0 && lines[lines.Count - 1] == "") lines.RemoveAt(lines.Count - 1);
                    lines.Add(pair.Key + "=" + pair.Value.Value.ToString(CultureInfo.InvariantCulture)); lines.Add("");
                }
            return string.Join(newline, lines);
        }
        public string ReadText()
        {
            string source = File.Exists(PathName) ? PathName : fallbackPath;
            if (source == null || !File.Exists(source)) return "";
            if (new FileInfo(source).Length > 4 * 1024 * 1024) throw new InvalidDataException("Settings are too large. They were left unchanged.");
            return File.ReadAllText(source, new UTF8Encoding(false, true));
        }
        public string ChangedText(Dictionary<string, object> choices)
        {
            var selected = Validate(choices);
            string original = ReadText();
            var values = ParseOptions(original);
            var prior = View(values);
            var changes = new Dictionary<string, int?>();
            Func<string, bool> changed = key => !object.Equals(prior[key], selected[key]);
            int upscaler = Data.Number(selected, "upscaler");
            if (changed("upscaler") || changed("upscale_quality"))
            {
                if (upscaler == 3) { changes["rtx_upscaling"] = null; changes["fsr_upscaling"] = null; }
                else {
                    changes["rtx_upscaling"] = upscaler == 2 ? Data.Number(selected, "upscale_quality") + 1 : 0;
                    changes["fsr_upscaling"] = upscaler == 1 ? 1 : upscaler == 4 ? 2 : 0;
                    if (upscaler == 1 || upscaler == 4) changes["fsr_quality"] = Math.Min(3, Data.Number(selected, "upscale_quality"));
                    if (upscaler == 0) changes["q_aa"] = 5;
                }
            }
            if (changed("frame_generation"))
            {
                int frames = Data.Number(selected, "frame_generation");
                changes["rtx_frame_generation"] = frames == 1 ? 1 : 0;
                changes["fsr_frame_generation"] = frames > 1 ? frames - 1 : 0;
            }
            if (changed("path_tracing")) changes["pt_mode"] = Data.Flag(selected, "path_tracing") ? 1 : 0;
            if (changed("ray_reconstruction")) changes["pt_ray_reconstruction"] = Data.Flag(selected, "ray_reconstruction") ? 1 : 0;
            return Merge(original, changes);
        }
        public void PrepareProfile()
        {
            // Unreal only migrates a legacy package when it contains SaveGames.
            // Preserve a settings-only installation too, before cached Play can
            // point the game at an otherwise missing global options file.
            if (!File.Exists(PathName) && fallbackPath != null && File.Exists(fallbackPath)) {
                string text = ReadText();
                CopyLocator(fallbackPath, PathName);
                Data.AtomicWrite(PathName, text);
            }
        }
        public Dictionary<string, object> TryRequest(string action, Dictionary<string, object> choices)
        {
            if (action != "read" && action != "validate" && action != "write") throw new ArgumentException("Unknown settings action.");
            string original = ReadText();
            var values = View(ParseOptions(original));
            if (action != "read") {
                string merged = ChangedText(choices);
                values = View(ParseOptions(merged));
                if (action == "write" && merged != original) {
                    if (!File.Exists(PathName) && fallbackPath != null) CopyLocator(fallbackPath, PathName);
                    Data.AtomicWrite(PathName, merged);
                }
            }
            return new Dictionary<string, object> {
                { "protocol", 1 }, { "ok", true }, { "settings", values }, { "compiled", new { nvidia = true, amd = true } },
                { "version", Data.Text(Metadata, "version") }, { "recovery", false }, { "settings_route", "native" },
                { "arguments", new[] { "-D3D12", "-EIOptionsFile=" + PathName } }
            };
        }
        public string Isolated(string destination, Dictionary<string, object> choices, bool recovery)
        {
            string text;
            if (recovery) {
                try { text = ReadText(); }
                catch (InvalidDataException) { text = ""; }
                catch (IOException) { text = ""; }
                catch (DecoderFallbackException) { text = ""; }
                catch (UnauthorizedAccessException) { text = ""; }
            } else text = choices == null ? ReadText() : ChangedText(choices);
            if (recovery) text = Merge(text, new Dictionary<string, int?> {
                { "pt_mode", 0 }, { "lighting_mode", 0 }, { "rtx_upscaling", 0 }, { "fsr_upscaling", 0 },
                { "rtx_frame_generation", 0 }, { "fsr_frame_generation", 0 }, { "pt_ray_reconstruction", 0 }, { "q_aa", 4 }
            });
            Data.AtomicWrite(destination, text);
            try { CopyLocator(File.Exists(PathName) || fallbackPath == null ? PathName : fallbackPath, destination); }
            catch (IOException) { if (!recovery) throw; }
            catch (UnauthorizedAccessException) { if (!recovery) throw; }
            return destination;
        }
        private static void CopyLocator(string source, string destination)
        {
            string locator = Path.Combine(Path.GetDirectoryName(source), Path.GetFileNameWithoutExtension(source) + "-GameFolder.txt");
            string target = Path.Combine(Path.GetDirectoryName(destination), Path.GetFileNameWithoutExtension(destination) + "-GameFolder.txt");
            if (File.Exists(locator) && !File.Exists(target)) {
                Directory.CreateDirectory(Path.GetDirectoryName(target)); File.Copy(locator, target);
            }
        }
    }
}
