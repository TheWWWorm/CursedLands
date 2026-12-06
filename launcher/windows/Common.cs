using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using System.Web.Script.Serialization;

// Every native executable requires .NET 4.8. The framework compiler does not
// emit this attribute itself; without it the runtime selects .NET 4.0 quirks,
// including MAX_PATH failures for real Unreal files in update staging.
[assembly: System.Runtime.Versioning.TargetFramework(".NETFramework,Version=v4.8", FrameworkDisplayName = ".NET Framework 4.8")]

namespace CursedLands.Launcher
{
    internal static class Data
    {
        public static Dictionary<string, object> Object(object value)
        {
            var result = value as Dictionary<string, object>;
            if (result == null) throw new InvalidDataException("Expected a JSON object.");
            return result;
        }
        public static Dictionary<string, object> Parse(string text)
        {
            return Object(new JavaScriptSerializer { MaxJsonLength = 1024 * 1024, RecursionLimit = 32 }.DeserializeObject(text));
        }
        public static string Json(object value) { return new JavaScriptSerializer().Serialize(value); }
        public static string Text(Dictionary<string, object> obj, string key)
        {
            object value;
            return obj.TryGetValue(key, out value) && value is string ? (string)value : "";
        }
        public static bool Flag(Dictionary<string, object> obj, string key)
        {
            object value;
            return obj.TryGetValue(key, out value) && value is bool && (bool)value;
        }
        public static int Number(Dictionary<string, object> obj, string key)
        {
            object value;
            return obj.TryGetValue(key, out value) ? Convert.ToInt32(value) : 0;
        }
        public static Version Version(string value)
        {
            if (!Regex.IsMatch(value, @"^\d{1,5}\.\d{1,5}\.\d{1,5}$")) throw new InvalidDataException("Invalid release version.");
            return new Version(value);
        }
        public static void AtomicWrite(string path, string content)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path)));
            string temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                using (var stream = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                {
                    byte[] bytes = new UTF8Encoding(false).GetBytes(content);
                    stream.Write(bytes, 0, bytes.Length);
                    stream.Flush(true);
                }
                if (File.Exists(path)) File.Replace(temp, path, path + ".bak", true);
                else File.Move(temp, path);
            }
            finally { if (File.Exists(temp)) File.Delete(temp); }
        }
        public static string Hash(string path)
        {
            using (var stream = File.OpenRead(path))
            using (var sha = SHA256.Create())
                return BitConverter.ToString(sha.ComputeHash(stream)).Replace("-", "").ToLowerInvariant();
        }
        // Windows command-line quoting, including trailing slashes and quotes.
        public static string Quote(string text)
        {
            var result = new StringBuilder("\"");
            int slashes = 0;
            foreach (char character in text)
            {
                if (character == '\\') { slashes++; continue; }
                result.Append('\\', character == '"' ? slashes * 2 + 1 : slashes);
                result.Append(character);
                slashes = 0;
            }
            result.Append('\\', slashes * 2);
            return result.Append('"').ToString();
        }
        public static string Arguments(IEnumerable<string> args) { return string.Join(" ", args.Select(Quote)); }
    }

    internal sealed class Installation
    {
        public readonly string Root;
        public Dictionary<string, object> State;
        public Installation(string root)
        {
            Root = Path.GetFullPath(root).TrimEnd(Path.DirectorySeparatorChar);
            RejectLinks(Root);
            State = Data.Parse(File.ReadAllText(Path.Combine(Root, "current.json")));
            if (Data.Number(State, "schema") != 1) throw new InvalidDataException("Unsupported installation format.");
            // A standalone launcher has no game component until installation succeeds.
            if (State.ContainsKey("game")) Component("game");
            Component("launcher");
        }
        public Dictionary<string, object> Component(string name)
        {
            var part = Data.Object(State[name]);
            Data.Version(Data.Text(part, "version"));
            string relative = Data.Text(part, "path");
            if (!relative.StartsWith(name + "/", StringComparison.Ordinal)) throw new InvalidDataException("Invalid component directory.");
            Inside(Root, relative);
            return part;
        }
        public string Folder(string name) { return Inside(Root, Data.Text(Component(name), "path")); }
        public static string GameExecutable(string folder)
        {
            string bin = Path.Combine(folder, "CursedLandsUE", "Binaries", "Win64");
            foreach (string name in new[] { "CursedLandsUE.exe", "CursedLandsUE-Win64-Shipping.exe" })
                if (File.Exists(Path.Combine(bin, name))) return Path.Combine(bin, name);
            return Path.Combine(bin, "CursedLandsUE.exe");
        }
        public string Game { get { return GameExecutable(Folder("game")); } }
        public static bool CompleteGame(string folder)
        {
            string packs = Path.Combine(folder, "CursedLandsUE", "Content", "Paks");
            return File.Exists(GameExecutable(folder)) && File.Exists(Path.Combine(folder, "CursedLandsUE.exe")) &&
                Directory.Exists(packs) && (Directory.EnumerateFiles(packs, "*.pak").Any() || Directory.EnumerateFiles(packs, "*.utoc").Any());
        }
        public bool HasGame { get { return State.ContainsKey("game") && CompleteGame(Folder("game")); } }
        public void Save(Dictionary<string, object> state)
        {
            Data.AtomicWrite(Path.Combine(Root, "current.json"), Data.Json(state));
            State = state;
        }
        public void Rollback()
        {
            object previous;
            if (!State.TryGetValue("previous_game", out previous)) throw new InvalidOperationException("No previous game version is installed.");
            var next = new Dictionary<string, object>(State);
            next["game"] = previous;
            next["previous_game"] = State["game"];
            var part = Data.Object(previous);
            string folder = Inside(Root, Data.Text(part, "path"));
            ValidatePackage(folder, "game", Data.Text(part, "version"));
            Save(next);
        }
        public static string Inside(string root, string relative)
        {
            if (string.IsNullOrEmpty(relative) || Path.IsPathRooted(relative)) throw new InvalidDataException("Invalid package path.");
            string normalized = relative.Replace('\\', '/');
            foreach (string segment in normalized.Split('/'))
            {
                if (segment.Length == 0 || segment == "." || segment == ".." || segment.EndsWith(".") || segment.EndsWith(" ") ||
                    segment.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
                    Regex.IsMatch(segment, @"^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])($|\.)", RegexOptions.IgnoreCase))
                    throw new InvalidDataException("Unsafe package path: " + relative);
            }
            string boundary = Path.GetFullPath(root).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
            string path = Path.GetFullPath(Path.Combine(boundary, normalized.Replace('/', Path.DirectorySeparatorChar)));
            if (!path.StartsWith(boundary, StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException("Package path escapes installation.");
            RejectLinks(path);
            return path;
        }
        public static void RejectLinks(string path)
        {
            for (string part = Path.GetFullPath(path); !string.IsNullOrEmpty(part); part = Path.GetDirectoryName(part))
                if ((File.Exists(part) || Directory.Exists(part)) && (File.GetAttributes(part) & FileAttributes.ReparsePoint) != 0)
                    throw new InvalidDataException("Installation paths cannot contain links or junctions.");
        }
        public static void ValidatePackage(string folder, string component, string version)
        {
            var receipt = Data.Parse(File.ReadAllText(Path.Combine(folder, "package.json")));
            if (Data.Number(receipt, "protocol") != 1 || Data.Text(receipt, "component") != component || Data.Text(receipt, "version") != version)
                throw new InvalidDataException("Package does not match the release metadata.");
            if (component == "game" ? !CompleteGame(folder) : !File.Exists(Path.Combine(folder, "Launcher.exe")))
                throw new InvalidDataException("Package is incomplete.");
        }
    }

    internal sealed class Release
    {
        public const string Feed = "https://github.com/TheWWWorm/CursedLands/releases/latest/download/launcher-update.json";
        public Dictionary<string, object> Manifest;
        public static Release Verify(string envelope, string publicKey)
        {
            var signed = Data.Parse(envelope);
            byte[] payload = Convert.FromBase64String(Data.Text(signed, "payload"));
            byte[] signature = Convert.FromBase64String(Data.Text(signed, "signature"));
            if (payload.Length > 65536) throw new InvalidDataException("Release metadata is too large.");
            using (var rsa = new RSACryptoServiceProvider())
            {
                rsa.PersistKeyInCsp = false;
                rsa.FromXmlString(publicKey);
                if (!rsa.VerifyData(payload, CryptoConfig.MapNameToOID("SHA256"), signature))
                    throw new InvalidDataException("The update signature could not be verified.");
            }
            var manifest = Data.Parse(Encoding.UTF8.GetString(payload));
            if (Data.Number(manifest, "schema") != 1) throw new InvalidDataException("Unsupported update format.");
            foreach (string name in new[] { "game", "launcher" })
            {
                var part = Data.Object(manifest[name]);
                Data.Version(Data.Text(part, "version"));
                var url = new Uri(Data.Text(part, "url"));
                if (url.Scheme != "https" || url.Host != "github.com" || url.Port != 443 || !string.IsNullOrEmpty(url.UserInfo) ||
                    !url.AbsolutePath.StartsWith("/TheWWWorm/CursedLands/releases/download/", StringComparison.Ordinal) || url.Query != "" || url.Fragment != "")
                    throw new InvalidDataException("Unexpected update download address.");
                if (!Regex.IsMatch(Data.Text(part, "sha256"), "^[a-f0-9]{64}$") || Convert.ToInt64(part["size"]) <= 0 || Convert.ToInt64(part["size"]) > 4L * 1024 * 1024 * 1024)
                    throw new InvalidDataException("Invalid update size or checksum.");
            }
            return new Release { Manifest = manifest };
        }
        public static string PublicKey()
        {
            using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("CursedLands.UpdateKey.xml"))
            using (var reader = new StreamReader(stream)) return reader.ReadToEnd();
        }
        public bool Newer(Installation installation, string component)
        {
            if (component == "game" && !installation.HasGame) return true;
            return Data.Version(Data.Text(Data.Object(Manifest[component]), "version")) > Data.Version(Data.Text(installation.Component(component), "version"));
        }
    }

    internal static class Updates
    {
        private static HttpClient Client()
        {
            ServicePointManager.SecurityProtocol = SecurityProtocolType.Tls12;
            var client = new HttpClient { Timeout = TimeSpan.FromMinutes(30) };
            client.DefaultRequestHeaders.UserAgent.ParseAdd("CursedLands-Launcher/1.0.0");
            return client;
        }
        public static async Task<Release> Check(CancellationToken token)
        {
            using (var timeout = CancellationTokenSource.CreateLinkedTokenSource(token))
            using (var client = Client())
            {
                timeout.CancelAfter(TimeSpan.FromSeconds(30));
                using (var response = await client.GetAsync(Release.Feed, HttpCompletionOption.ResponseHeadersRead, timeout.Token))
                {
                    if (response.StatusCode == HttpStatusCode.NotFound) throw new InvalidOperationException("The latest release has no launcher update package yet.");
                    response.EnsureSuccessStatusCode();
                    if (response.RequestMessage.RequestUri.Scheme != "https") throw new InvalidDataException("Update transport must use HTTPS.");
                    using (var input = await response.Content.ReadAsStreamAsync())
                    using (var buffer = new MemoryStream())
                    {
                        await CopyBounded(input, buffer, 128 * 1024, timeout.Token, null);
                        return Release.Verify(Encoding.UTF8.GetString(buffer.ToArray()), Release.PublicKey());
                    }
                }
            }
        }
        public static async Task CopyBounded(Stream input, Stream output, long limit, CancellationToken token, Action<long> progress)
        {
            byte[] bytes = new byte[65536];
            long total = 0;
            int count;
            while ((count = await input.ReadAsync(bytes, 0, bytes.Length, token)) > 0)
            {
                total += count;
                if (total > limit) throw new InvalidDataException("Download is larger than advertised.");
                await output.WriteAsync(bytes, 0, count, token);
                if (progress != null) progress(total);
            }
        }
        public static async Task<bool> Install(Installation installation, Release release, CancellationToken token, IProgress<string> progress, Func<HttpClient> transport = null, IProgress<int> percentage = null)
        {
            var next = new Dictionary<string, object>(installation.State);
            bool restart = false;
            long total = new[] { "game", "launcher" }.Where(name => release.Newer(installation, name)).Sum(name => Convert.ToInt64(Data.Object(release.Manifest[name])["size"]));
            long completed = 0;
            if (percentage != null) percentage.Report(0);
            // Nothing is activated until every requested package has verified and extracted.
            foreach (string component in new[] { "game", "launcher" })
            {
                if (!release.Newer(installation, component)) continue;
                var asset = Data.Object(release.Manifest[component]);
                string stage = Installation.Inside(installation.Root, "staging/" + Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(stage);
                try
                {
                    string archive = Path.Combine(stage, "download.zip");
                    long size = Convert.ToInt64(asset["size"]);
                    progress.Report("Downloading " + component + " " + Data.Text(asset, "version") + "…");
                    using (var client = transport == null ? Client() : transport())
                    using (var response = await client.GetAsync(Data.Text(asset, "url"), HttpCompletionOption.ResponseHeadersRead, token))
                    {
                        response.EnsureSuccessStatusCode();
                        if (response.RequestMessage.RequestUri.Scheme != "https") throw new InvalidDataException("Update transport must use HTTPS.");
                        using (var source = await response.Content.ReadAsStreamAsync())
                        using (var dest = File.Create(archive))
                        {
                            int last = -1;
                            await CopyBounded(source, dest, size, token, count => {
                                int percent = (int)(100 * count / size);
                                if (percent != last) { last = percent; progress.Report("Downloading " + component + "… " + percent + "%"); }
                                if (percentage != null) percentage.Report((int)Math.Min(99, (completed + count) * 100 / Math.Max(1, total)));
                            });
                        }
                    }
                    progress.Report("Verifying " + component + "…");
                    string folder = await Task.Run(() => Prepare(installation, component, asset, archive, stage, token), token);
                    completed += size;
                    next[component] = new Dictionary<string, object> { { "version", Data.Text(asset, "version") }, { "path", folder } };
                    if (component == "game") {
                        if (installation.HasGame) next["previous_game"] = installation.State["game"];
                        else next.Remove("previous_game");
                    }
                    else restart = true;
                }
                finally { RemoveStage(installation.Root, stage); }
            }
            token.ThrowIfCancellationRequested();
            installation.Save(next);
            if (percentage != null) percentage.Report(100);
            return restart;
        }
        public static string Prepare(Installation installation, string component, Dictionary<string, object> asset, string archive, string stage, CancellationToken token)
        {
            if (new FileInfo(archive).Length != Convert.ToInt64(asset["size"]) || Data.Hash(archive) != Data.Text(asset, "sha256"))
                throw new InvalidDataException("The downloaded package failed its checksum. The installed version was kept.");
            string content = Installation.Inside(stage, "content");
            Extract(archive, content, token);
            string version = Data.Text(asset, "version");
            if (component == "launcher") {
                // The public launcher ZIP is a complete fresh installation. Take
                // only its runtime when updating, preserving the player's state
                // and stable bootstrap in the existing installation root.
                var bundle = new Installation(content);
                if (bundle.State.ContainsKey("game") || Data.Text(bundle.Component("launcher"), "version") != version)
                    throw new InvalidDataException("Launcher bundle does not match the release metadata.");
                content = bundle.Folder("launcher");
            }
            Installation.ValidatePackage(content, component, version);
            string relative = component + "/" + version + "-" + Guid.NewGuid().ToString("N");
            string destination = Installation.Inside(installation.Root, relative);
            Directory.CreateDirectory(Path.GetDirectoryName(destination));
            Directory.Move(content, destination);
            return relative;
        }
        public static void Extract(string archive, string destination, CancellationToken token)
        {
            Directory.CreateDirectory(destination);
            long expanded = 0;
            using (var zip = ZipFile.OpenRead(archive))
            {
                if (zip.Entries.Count > 50000) throw new InvalidDataException("Too many package entries.");
                foreach (var entry in zip.Entries)
                {
                    token.ThrowIfCancellationRequested();
                    if (((entry.ExternalAttributes >> 16) & 0xF000) == 0xA000) throw new InvalidDataException("Package contains a symbolic link.");
                    string name = entry.FullName.TrimEnd('/');
                    string target = Installation.Inside(destination, name);
                    if (entry.FullName.EndsWith("/")) { Directory.CreateDirectory(target); continue; }
                    expanded += entry.Length;
                    if (expanded > 8L * 1024 * 1024 * 1024) throw new InvalidDataException("Expanded package is too large.");
                    Directory.CreateDirectory(Path.GetDirectoryName(target));
                    using (var source = entry.Open())
                    using (var dest = new FileStream(target, FileMode.CreateNew, FileAccess.Write))
                    {
                        byte[] bytes = new byte[65536];
                        long count = 0;
                        int read;
                        while ((read = source.Read(bytes, 0, bytes.Length)) > 0)
                        {
                            token.ThrowIfCancellationRequested();
                            count += read;
                            if (count > entry.Length) throw new InvalidDataException("Invalid archive length.");
                            dest.Write(bytes, 0, read);
                        }
                        if (count != entry.Length) throw new InvalidDataException("Incomplete archive entry.");
                    }
                }
            }
        }
        public static void RemoveStage(string root, string stage)
        {
            string boundary = Path.Combine(Path.GetFullPath(root), "staging") + Path.DirectorySeparatorChar;
            if (!Path.GetFullPath(stage).StartsWith(boundary, StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException("Invalid staging directory.");
            if (!Directory.Exists(stage)) return;
            Installation.RejectLinks(stage);
            foreach (string child in Directory.EnumerateFileSystemEntries(stage, "*", SearchOption.AllDirectories)) Installation.RejectLinks(child);
            Directory.Delete(stage, true);
        }
    }
}
