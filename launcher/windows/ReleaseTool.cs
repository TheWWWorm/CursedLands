using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Security.Cryptography;
using System.Text;

namespace CursedLands.Launcher
{
    internal static class ReleaseTool
    {
        private static int Main(string[] args)
        {
            try
            {
                if (args.Length == 3 && args[0] == "keygen")
                {
                    if (File.Exists(args[1]) || File.Exists(args[2])) throw new IOException("A signing key already exists. Key rotation must be deliberate.");
                    using (var rsa = new RSACryptoServiceProvider(3072))
                    {
                        rsa.PersistKeyInCsp = false;
                        Data.AtomicWrite(args[1], rsa.ToXmlString(true));
                        Data.AtomicWrite(args[2], rsa.ToXmlString(false));
                    }
                    Console.WriteLine("Created update signing key. Keep the private file outside the repository and back it up securely.");
                }
                else if (args.Length == 6 && args[0] == "pack") Pack(args[1], args[2], args[3], args[4], args[5]);
                else if (args.Length == 3 && args[0] == "verify") Verify(args[1], args[2]);
                else throw new ArgumentException("Usage: ReleaseTool keygen PRIVATE.xml PUBLIC.xml | pack GAME_DIR LAUNCHER_BUILD OUTPUT GAME_VERSION PRIVATE.xml | verify OUTPUT PUBLIC.xml");
                return 0;
            }
            catch (Exception error) { Console.Error.WriteLine(error.Message); return 1; }
        }
        private static void CopyTree(string source, string destination)
        {
            Installation.RejectLinks(source);
            Directory.CreateDirectory(destination);
            foreach (string file in Directory.GetFiles(source))
            {
                Installation.RejectLinks(file);
                string name = Path.GetFileName(file);
                if (name == "EIOptions.cfg" || name == "profiles.json" || name.EndsWith("-GameFolder.txt", StringComparison.OrdinalIgnoreCase) || name.IndexOf("private-key", StringComparison.OrdinalIgnoreCase) >= 0) throw new InvalidDataException("The game package contains user data.");
                File.Copy(file, Path.Combine(destination, name), true);
            }
            foreach (string folder in Directory.GetDirectories(source))
            {
                string name = Path.GetFileName(folder);
                if (new[] { "Saved", ".git", ".dev", "Originals", "SaveGames" }.Contains(name, StringComparer.OrdinalIgnoreCase)) throw new InvalidDataException("Use an exported game folder, without original game files or editor data.");
                CopyTree(folder, Path.Combine(destination, name));
            }
        }
        private static Dictionary<string, object> Asset(string path, string version, string gameVersion)
        {
            return new Dictionary<string, object> { { "version", version }, { "size", new FileInfo(path).Length }, { "sha256", Data.Hash(path) },
                { "url", "https://github.com/TheWWWorm/CursedLands/releases/download/v" + gameVersion + "/" + Path.GetFileName(path) } };
        }
        private static void Verify(string output, string publicKey)
        {
            var release = Release.Verify(File.ReadAllText(Path.Combine(output, "launcher-update.json")), File.ReadAllText(publicKey));
            foreach (string name in new[] { "game", "launcher" }) {
                var asset = Data.Object(release.Manifest[name]);
                string file = Installation.Inside(output, Path.GetFileName(new Uri(Data.Text(asset, "url")).AbsolutePath));
                if (new FileInfo(file).Length != Convert.ToInt64(asset["size"]) || Data.Hash(file) != Data.Text(asset, "sha256"))
                    throw new InvalidDataException("Release asset does not match signed metadata: " + name);
                Console.WriteLine("Verified " + name + " " + Data.Text(asset, "version") + ": " + Path.GetFileName(file));
            }
        }
        private static void Pack(string source, string launcherBuild, string output, string gameVersion, string privateKey)
        {
            const string launcherVersion = "1.0.0";
            Data.Version(gameVersion);
            source = Path.GetFullPath(source); output = Path.GetFullPath(output); launcherBuild = Path.GetFullPath(launcherBuild);
            privateKey = Path.GetFullPath(privateKey);
            Installation.RejectLinks(privateKey);
            foreach (string tree in new[] { source, launcherBuild, output })
                if (privateKey.StartsWith(tree.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("Keep the private signing key outside game, launcher build and release output folders.");
            if (Directory.Exists(output) && Directory.EnumerateFileSystemEntries(output).Any()) throw new IOException("Release output must be empty.");
            if (output.StartsWith(source + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) throw new IOException("Keep release output outside the game export.");
            using (var key = new RSACryptoServiceProvider())
            {
                key.PersistKeyInCsp = false;
                key.FromXmlString(File.ReadAllText(privateKey));
                if (key.PublicOnly || key.KeySize < 3072) throw new InvalidDataException("A 3072-bit private update signing key is required.");
                // Prevent creating releases that the built launcher cannot authenticate.
                using (var publicRsa = new RSACryptoServiceProvider())
                {
                    publicRsa.PersistKeyInCsp = false;
                    publicRsa.FromXmlString(File.ReadAllText(Path.Combine(launcherBuild, "update-public-key.xml")));
                    if (key.ToXmlString(false) != publicRsa.ToXmlString(false)) throw new InvalidDataException("Signing key does not match the launcher's trusted key.");
                }
                Directory.CreateDirectory(output);
                if (!Installation.CompleteGame(source)) throw new InvalidDataException("Use a complete packaged Cursed Lands Unreal game.");
                string distribution = Path.Combine(output, "CursedLands-" + gameVersion + "-windows-x86_64");
                string game = Path.Combine(distribution, "game", gameVersion);
                string launcher = Path.Combine(distribution, "launcher", launcherVersion);
                CopyTree(source, game);
                // Every managed distribution uses Unreal's installed profile
                // contract, including a clean markerless Development export.
                string installedMarker = Path.Combine(game, "Engine", "Build", "InstalledProjectBuild.txt");
                Directory.CreateDirectory(Path.GetDirectoryName(installedMarker));
                if (!File.Exists(installedMarker)) File.WriteAllText(installedMarker, "");
                string graphicsSignature = string.Join("|", new[] { Installation.GameExecutable(game) }.Concat(Directory.GetFiles(game, "*.dll", SearchOption.AllDirectories).OrderBy(file => file, StringComparer.OrdinalIgnoreCase)).Select(file => Path.GetFileName(file) + ":" + Data.Hash(file)));
                File.WriteAllText(Path.Combine(game, "launcher-settings.json"), Data.Json(new { protocol = 1,
                    version = gameVersion, graphics_signature = graphicsSignature }));
                string electron = Path.Combine(launcherBuild, "electron", "Launcher-win32-x64");
                if (!File.Exists(Path.Combine(electron, "Launcher.exe")) || !File.Exists(Path.Combine(electron, "resources", "LauncherHost.exe")))
                    throw new InvalidDataException("Build the complete Electron launcher before packaging.");
                if (!File.Exists(Path.Combine(launcherBuild, "LauncherHost.exe")) ||
                    Data.Hash(Path.Combine(launcherBuild, "LauncherHost.exe")) != Data.Hash(Path.Combine(electron, "resources", "LauncherHost.exe")))
                    throw new InvalidDataException("Repackage Electron after rebuilding the native launcher host.");
                CopyTree(electron, launcher);
                File.Copy(Path.Combine(launcherBuild, "Cursed Lands Launcher.exe"), Path.Combine(distribution, "Cursed Lands Launcher.exe"));
                // Without it, a missing .NET Framework 4.8 gives no download prompt.
                if (!File.Exists(Path.Combine(launcherBuild, "Cursed Lands Launcher.exe.config"))) throw new InvalidDataException("Build the launcher with its .NET Framework requirement first.");
                File.Copy(Path.Combine(launcherBuild, "Cursed Lands Launcher.exe.config"), Path.Combine(distribution, "Cursed Lands Launcher.exe.config"));
                File.WriteAllText(Path.Combine(game, "package.json"), Data.Json(new { protocol = 1, component = "game", version = gameVersion }));
                File.WriteAllText(Path.Combine(launcher, "package.json"), Data.Json(new { protocol = 1, component = "launcher", version = launcherVersion }));
                Data.AtomicWrite(Path.Combine(distribution, "current.json"), Data.Json(new Dictionary<string, object> {
                    { "schema", 1 }, { "game", new { version = gameVersion, path = "game/" + gameVersion } },
                    { "launcher", new { version = launcherVersion, path = "launcher/" + launcherVersion } }
                }));
                File.WriteAllText(Path.Combine(distribution, "START HERE.txt"), "Run Cursed Lands Launcher.exe.\r\nKeep this complete folder in a writable location.\r\nWindows 10/11 with .NET Framework 4.8 or newer is required.\r\nOriginal game files are selected in the game. Existing saves and settings are preserved.\r\n\r\nЗапустите Cursed Lands Launcher.exe. Сохраняйте всю папку в месте с правом записи.\r\nФайлы оригинальной игры выбираются в игре. Существующие сохранения и настройки сохраняются.\r\n\r\nStarte Cursed Lands Launcher.exe. Bewahre den gesamten Ordner an einem beschreibbaren Ort auf.\r\nDie Originaldateien werden im Spiel ausgewählt. Vorhandene Spielstände und Einstellungen bleiben erhalten.\r\n");
                string gameZip = Path.Combine(output, "CursedLands-" + gameVersion + "-game-windows-x86_64.zip");
                string launcherZip = Path.Combine(output, "CursedLands-Launcher-" + launcherVersion + "-windows-x86_64.zip");
                ZipFile.CreateFromDirectory(game, gameZip, CompressionLevel.Optimal, false);
                ZipFile.CreateFromDirectory(distribution, distribution + ".zip", CompressionLevel.Optimal, true);
                // This single archive serves fresh installations and updates.
                // The updater selects its nested launcher runtime after verifying
                // the entire archive; the player sees one clear entry point.
                string standalone = Path.Combine(output, Path.GetFileNameWithoutExtension(launcherZip));
                CopyTree(launcher, Path.Combine(standalone, "launcher", launcherVersion));
                File.Copy(Path.Combine(distribution, "Cursed Lands Launcher.exe"), Path.Combine(standalone, "Cursed Lands Launcher.exe"));
                File.Copy(Path.Combine(distribution, "Cursed Lands Launcher.exe.config"), Path.Combine(standalone, "Cursed Lands Launcher.exe.config"));
                Data.AtomicWrite(Path.Combine(standalone, "current.json"), Data.Json(new {
                    schema = 1, launcher = new { version = launcherVersion, path = "launcher/" + launcherVersion }
                }));
                File.WriteAllText(Path.Combine(standalone, "START HERE.txt"),
                    "Extract this entire folder to a writable location, then run Cursed Lands Launcher.exe.\r\n" +
                    "Choose Install Cursed Lands to download the latest game. An internet connection is required.\r\n" +
                    "Graphics are checked automatically after installation.\r\n" +
                    "Original Evil Islands / Lost in Astral game files are not included. Choose their folder when the game first opens.\r\n" +
                    "Windows 10/11 with .NET Framework 4.8 or newer is required.\r\n\r\n" +
                    "Распакуйте всю папку в место с правом записи и запустите Cursed Lands Launcher.exe.\r\n" +
                    "Нажмите «Установить Cursed Lands». Для загрузки игры нужен интернет.\r\n" +
                    "После установки лаунчер автоматически проверит графику.\r\n" +
                    "Файлы оригинальных «Проклятых земель» не входят в пакет. Выберите их папку при первом запуске игры.\r\n\r\n" +
                    "Entpacke den gesamten Ordner an einen beschreibbaren Ort und starte Cursed Lands Launcher.exe.\r\n" +
                    "Wähle „Cursed Lands installieren“. Für den Download ist eine Internetverbindung erforderlich.\r\n" +
                    "Die Grafik wird nach der Installation automatisch geprüft.\r\n" +
                    "Originaldateien von Evil Islands / Lost in Astral sind nicht enthalten. Wähle ihren Ordner beim ersten Spielstart.\r\n", new UTF8Encoding(true));
                ZipFile.CreateFromDirectory(standalone, launcherZip, CompressionLevel.Optimal, false);
                byte[] payload = Encoding.UTF8.GetBytes(Data.Json(new Dictionary<string, object> {
                    { "schema", 1 }, { "game", Asset(gameZip, gameVersion, gameVersion) }, { "launcher", Asset(launcherZip, launcherVersion, gameVersion) }
                }));
                File.WriteAllText(Path.Combine(output, "launcher-update.json"), Data.Json(new {
                    payload = Convert.ToBase64String(payload), signature = Convert.ToBase64String(key.SignData(payload, CryptoConfig.MapNameToOID("SHA256")))
                }));
                Console.WriteLine("Packaged full distribution, universal launcher ZIP, game update and signed launcher-update.json in " + output);
            }
        }
    }
}
