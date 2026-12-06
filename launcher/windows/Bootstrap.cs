using System;
using System.Diagnostics;
using System.IO;
using System.Globalization;
using System.Windows.Forms;

namespace CursedLands.Launcher
{
    internal static class Bootstrap
    {
        [STAThread]
        private static int Main()
        {
            try
            {
                var installation = new Installation(AppDomain.CurrentDomain.BaseDirectory);
                string executable = Path.Combine(installation.Folder("launcher"), "Launcher.exe");
                Process.Start(new ProcessStartInfo(executable, "--root " + Data.Quote(installation.Root)) {
                    WorkingDirectory = installation.Root, UseShellExecute = false
                });
                return 0;
            }
            catch (Exception error)
            {
                bool russian = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "ru";
                bool german = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "de";
                MessageBox.Show(error.Message + "\n\n" + (russian ? "Распакуйте весь архив лаунчера Cursed Lands в папку с правом записи." : german ? "Entpacke das gesamte Cursed Lands Launcher-Archiv in einen beschreibbaren Ordner." : "Extract the entire Cursed Lands launcher archive into a writable folder."), russian ? "Лаунчер Cursed Lands" : "Cursed Lands Launcher", MessageBoxButtons.OK, MessageBoxIcon.Error);
                return 1;
            }
        }
    }
}
