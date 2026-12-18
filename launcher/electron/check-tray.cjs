// CL-821: the packaged launcher and its native service around a stand-in game
// (launcher/windows/TrayCheck.cs). Records which of them has a taskbar button.
// No Unreal process or player profile is involved, and no update feed. Packaging
// downloads the Electron runtime when this machine has no cached copy.
const { _electron: electron } = require('playwright');
const fs = require('node:fs/promises');
const os = require('node:os');
const path = require('node:path');
const { execFileSync, spawn } = require('node:child_process');
const repo = path.resolve(__dirname, '../..'), sources = path.join(repo, 'launcher/windows');
const delay = ms => new Promise(resolve => setTimeout(resolve, ms));
let checks = 0; const failures = [];
function check(condition, message) { checks++; if (!condition) { failures.push(message); console.error('FAILED: ' + message); } }
async function until(condition, timeout = 10000) {
  for (const end = Date.now() + timeout; Date.now() < end; await delay(25)) if (await condition()) return true;
  return false;
}
async function compile(scratch) {
  const compiler = path.join(process.env.WINDIR, 'Microsoft.NET/Framework64/v4.0.30319/csc.exe');
  const references = ['System','System.Core','System.Drawing','System.Windows.Forms','System.Web.Extensions','System.Net.Http','System.IO.Compression','System.IO.Compression.FileSystem'].map(name => '/reference:' + name + '.dll');
  const csc = (...args) => execFileSync(compiler, ['/nologo','/optimize+','/platform:x64','/warnaserror+', ...references, ...args], { stdio: 'inherit', windowsHide: true });
  // Two seams in this copy of the service: another game on the machine must not
  // block the check, and the update feed is not contacted.
  const replace = async (file, from, to) => {
    const text = await fs.readFile(path.join(sources, file), 'utf8');
    if (text.split(from).length !== 2) throw Error('The test seam must match exactly once in ' + file);
    const target = path.join(scratch, file); await fs.writeFile(target, text.replace(from, to)); return target;
  };
  const client = await replace('GameClient.cs', 'process.ProcessName.StartsWith("CursedLandsUE", StringComparison.OrdinalIgnoreCase) && !process.HasExited', 'CheckSeams.Own(process)');
  const common = await replace('Common.cs', 'var client = new HttpClient { Timeout = TimeSpan.FromMinutes(30) };', 'var client = new HttpClient(new CheckSeams()) { Timeout = TimeSpan.FromMinutes(30) };');
  const seams = path.join(scratch, 'CheckSeams.cs');
  await fs.writeFile(seams, `
using System; using System.Diagnostics; using System.Net; using System.Net.Http; using System.Threading; using System.Threading.Tasks;
namespace CursedLands.Launcher {
  internal sealed class CheckSeams : HttpMessageHandler {
    public static bool Own(Process process) {
      try { return process.ProcessName.StartsWith("CursedLandsUE", StringComparison.OrdinalIgnoreCase) && !process.HasExited &&
        process.MainModule.FileName.StartsWith(Environment.GetEnvironmentVariable("CURSED_LANDS_CHECK_ROOT"), StringComparison.OrdinalIgnoreCase); }
      catch (System.ComponentModel.Win32Exception) { return false; }
    }
    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken token)
    { return Task.FromResult(new HttpResponseMessage(HttpStatusCode.NotFound) { RequestMessage = request }); }
  }
}`);
  const build = path.join(scratch, 'build'); await fs.mkdir(build);
  csc('/target:exe', '/out:' + path.join(build, 'LauncherHost.exe'), '/win32manifest:' + path.join(sources, 'app.manifest'),
    '/resource:' + path.join(sources, 'update-public-key.xml') + ',CursedLands.UpdateKey.xml', common, client, seams,
    ...['LauncherHost.cs','StartupSettings.cs','GraphicsAdapter.cs'].map(name => path.join(sources, name)));
  const standIn = path.join(scratch, 'TrayCheck.exe');
  csc('/target:winexe', '/out:' + standIn, '/win32manifest:' + path.join(sources, 'app.manifest'), '/win32icon:' + path.join(repo, 'launcher/assets/icon.ico'),
    path.join(sources, 'TrayCheck.cs'), common, seams, path.join(sources, 'GraphicsAdapter.cs'));
  // The same packaging as a release: its asar, icon lookup and resource paths.
  execFileSync(process.execPath, [path.join(__dirname, 'build.cjs'), '--output', build], { stdio: ['ignore', 'ignore', 'inherit'], windowsHide: true });
  return { runtime: path.join(build, 'electron/Launcher-win32-x64'), standIn };
}
async function main() {
  // A short path: the packaged runtime and its profile nest deeply.
  const scratch = await fs.mkdtemp(path.join(await fs.realpath(os.tmpdir()), 'cl-tray-'));
  let app, observer, launcher;
  const game = path.join(scratch, 'root/game/2.0.0/CursedLandsUE/Binaries/Win64/CursedLandsUE.exe'), folder = path.dirname(game);
  // Only processes of this run's own stand-in executable.
  const games = () => JSON.parse(execFileSync('powershell.exe', ['-NoProfile', '-Command', `ConvertTo-Json -Compress @(Get-Process CursedLandsUE -ErrorAction SilentlyContinue | Where-Object Path -eq '${game}' | ForEach-Object Id)`], { encoding: 'utf8', windowsHide: true }).trim() || '[]');
  try {
    const { runtime, standIn } = await compile(scratch);
    const root = path.join(scratch, 'root'), content = path.join(root, 'game/2.0.0/CursedLandsUE/Content/Paks');
    await fs.mkdir(folder, { recursive: true }); await fs.mkdir(content, { recursive: true });
    await fs.copyFile(standIn, game);
    await fs.writeFile(path.join(root, 'game/2.0.0/CursedLandsUE.exe'), 'fixture'); await fs.writeFile(path.join(content, 'fixture.pak'), 'fixture');
    await fs.mkdir(path.join(root, 'launcher')); await fs.rename(runtime, path.join(root, 'launcher/1.0.0'));
    await fs.writeFile(path.join(root, 'current.json'), JSON.stringify({ schema: 1, game: { version: '2.0.0', path: 'game/2.0.0' }, launcher: { version: '1.0.0', path: 'launcher/1.0.0' } }));
    const env = { ...process.env, CURSED_LANDS_USER_DIR: path.join(scratch, 'profile'), CURSED_LANDS_CHECK_ROOT: root }; delete env.ELECTRON_RUN_AS_NODE;
    const executablePath = path.join(root, 'launcher/1.0.0/Launcher.exe'), args = ['--root', root, '--user-data-dir', path.join(scratch, 'electron')];
    app = await electron.launch({ executablePath, args, env, timeout: 30000 });
    launcher = await app.evaluate(() => process.pid);
    const samples = [], now = () => samples[samples.length - 1];
    observer = spawn(standIn, ['--observe', String(launcher), game], { stdio: ['pipe', 'pipe', 'inherit'], windowsHide: true });
    let pending = ''; observer.stdout.on('data', data => {
      pending += data; const lines = pending.split(/\r?\n/); pending = lines.pop();
      for (const line of lines) if (line) { samples.push(JSON.parse(line)); if (process.argv.includes('--trace')) console.log(new Date(now().time).toISOString() + ' ' + line); }
    });
    const taskbar = sample => sample.game.some(window => window.endsWith(':taskbar'));
    const shows = name => now().game.some(window => window.includes(':' + name));
    // How long both had a taskbar button at once, since a moment.
    const together = since => samples.reduce((sum, sample, i) => sum + (sample.launcher && taskbar(sample) ? Math.max(0, (samples[i + 1]?.time ?? Date.now()) - Math.max(sample.time, since)) : 0), 0);
    const waiting = () => !now().launcher && now().tray, returned = () => now().launcher && !now().tray;

    const page = await app.firstWindow();
    const ready = () => page.waitForFunction(() => !document.getElementById('play').disabled && !document.getElementById('safe').disabled, null, { timeout: 30000 });
    await ready(); await page.locator('#language-en').click();
    await page.waitForFunction(() => document.getElementById('graphics-message').textContent.includes('Graphics ready'), null, { timeout: 60000 });
    check(samples.every(sample => !sample.tray && sample.game.length === 0) && now().launcher, 'A graphics check on its hidden desktop leaves the launcher in place');
    // Small, and back from the tray without taking the focus from the desktop.
    await app.evaluate(({ BrowserWindow }) => {
      const window = BrowserWindow.getAllWindows()[0]; window.setContentSize(700, 560);
      window.show = window.showInactive; window.focus = () => {};
    });
    await app.evaluate(({ Menu, nativeImage }) => {
      const load = nativeImage.createFromPath; nativeImage.createFromPath = file => global.trayImage = load.call(nativeImage, file); const build = Menu.buildFromTemplate; Menu.buildFromTemplate = template => global.trayMenu = build.call(Menu, template); });
    const start = async (action, plan) => { await ready(); await fs.writeFile(path.join(folder, 'plan.txt'), plan.join('\n')); const since = Date.now(); await page.locator('#' + action).click(); return since; };
    const close = () => fs.writeFile(path.join(folder, 'close'), '');
    const clickTray = () => { try { execFileSync(standIn, ['--tray-click', String(launcher)], { windowsHide: true }); } catch { check(false, 'There is no tray icon to click'); } };
    const status = () => page.locator('#status').textContent();
    // Twice the service's poll interval, with room for a busy machine.
    const limit = 500;

    for (const action of ['play', 'safe']) {
      const since = await start(action, ['splash:700 game exit:0']);
      check(await until(() => shows('SplashScreenClass')) && !taskbar(now()) && now().launcher, action + ': the splash has no taskbar button and the launcher stays beside it');
      check(await until(() => shows('UnrealWindow')), action + ': the game window opened');
      check(await until(waiting, 3000), action + ': the launcher waits in the notification area');
      check(together(since) <= limit, `${action}: launcher and game shared the taskbar for ${together(since)} ms`);
      check(await until(async () => (await status()) === 'Your adventure is running.'), action + ': the interface reports the running game');
      clickTray();
      check(await until(() => now().launcher), action + ': a click on the tray icon shows the launcher');
      await close();
      check(await until(returned), action + ': closing the game brings the launcher back and removes its tray icon');
      check((await status()).includes('Game closed.'), action + ': the exit is reported');
    }

    let since = await start('play', ['other:1500 game exit:0']);
    check(await until(() => shows('EarlyGameWindow')), 'early window: opened');
    check(await until(waiting, 1000) && shows('EarlyGameWindow'), 'early window: the launcher leaves at the first taskbar window, whatever its class');
    check(await until(() => shows('UnrealWindow')) && together(since) <= limit, `early window: launcher and game shared the taskbar for ${together(since)} ms`);
    await app.evaluate(() => global.trayMenu.items[0].click());
    check(await until(() => now().launcher), 'The tray menu shows the launcher');
    await app.evaluate(({ BrowserWindow }) => BrowserWindow.getAllWindows()[0].hide()); await until(() => !now().launcher);
    execFileSync(executablePath, args, { env, timeout: 20000, windowsHide: true, stdio: 'ignore' });
    check(await until(() => now().launcher), 'Starting the launcher again shows the waiting one');
    await close(); check(await until(returned), 'early window: the launcher returns');

    // Applying mods, a rules profile or imported game files starts the game
    // again: the same executable, as a child of the process that then ends.
    for (const action of ['play', 'safe']) {
      since = await start(action, ['splash:300 game restart', 'splash:900 game exit:0']);
      check(await until(() => shows('UnrealWindow')) && await until(waiting, 3000), action + ' restart: waiting beside the first game');
      const first = now().game.find(window => window.includes('UnrealWindow')), from = samples.length;
      await close();
      check(await until(() => now().game.some(window => window.includes('UnrealWindow') && window !== first)), action + ' restart: the second game opened');
      await delay(600);
      check(waiting() && samples.slice(from).every(sample => !sample.launcher), action + ' restart: the launcher keeps waiting in the notification area');
      check(together(since) <= limit, `${action} restart: launcher and game shared the taskbar for ${together(since)} ms`);
      check(!(await app.evaluate(() => global.trayImage.isEmpty())), action + ' restart: the tray icon has its picture');
      if (action === 'safe') check((await fs.readdir(path.join(scratch, 'profile/Saved/Launcher/Recovery'))).length === 1, 'safe restart: the recovery settings stay while the second game runs');
      await close(); check(await until(returned), action + ' restart: closing the second game brings the launcher back');
      await until(() => games().length === 0);
    }

    for (const plan of ['exit:3', 'splash:300 exit:3', 'other:300 exit:3']) {
      await start('play', [plan]);
      check(await until(async () => (await status()).includes('closed unexpectedly')) && await until(returned), `A failed start (${plan}) leaves the launcher open without a tray icon`);
    }

    await start('play', ['game exit:0']);
    await until(waiting); clickTray(); await until(() => now().launcher);
    const closed = new Promise(resolve => app.process().once('exit', () => resolve(true)));
    await page.evaluate(() => { window.launcher.window('close'); }).catch(() => {});
    check(await Promise.race([closed, delay(10000)]), 'Closing the reopened launcher ends it');
    check(games().length === 1 && !now().tray, 'The game keeps running after the launcher is closed');
    await close(); check(await until(() => games().length === 0), 'The stand-in game ends');
    if (failures.length) throw Error(`Launcher tray checks: ${failures.length} of ${checks} failed.`);
    console.log(`Launcher tray checks: ${checks} passed.`);
  } finally {
    observer?.stdin.end();
    if (app && app.process().exitCode === null) await app.close().catch(() => {});
    for (const pid of games()) { try { process.kill(pid); } catch {} }
    await fs.rm(scratch, { recursive: true, force: true, maxRetries: 20, retryDelay: 250 });
  }
}
main().catch(error => { console.error(error); process.exitCode = 1; });
