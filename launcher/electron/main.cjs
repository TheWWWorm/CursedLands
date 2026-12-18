const { app, BrowserWindow, ipcMain, shell, screen, Tray, Menu, nativeImage } = require('electron');
const { spawn } = require('node:child_process');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const fs = require('node:fs/promises');
const { chooseLanguage } = require('./language.cjs');
const { updatePoller } = require('./update-poller.cjs');

// Recovery must work even when the game's graphics driver cannot initialize.
app.disableHardwareAcceleration();
app.setName('Cursed Lands Launcher');
// Explicit profile isolation for parallel QA runs; Windows' known-folder API
// does not reliably follow an overridden APPDATA environment variable.
const userDataIndex = process.argv.indexOf('--user-data-dir');
if (userDataIndex >= 0 && process.argv[userDataIndex + 1]) app.setPath('userData', path.resolve(process.argv[userDataIndex + 1]));
const rootIndex = process.argv.indexOf('--root');
const root = rootIndex >= 0 ? path.resolve(process.argv[rootIndex + 1]) : path.resolve(path.dirname(process.execPath), '..', '..');
const host = app.isPackaged ? path.join(process.resourcesPath, 'LauncherHost.exe') : path.resolve(__dirname, '../../.dev/launcher/LauncherHost.exe');
const entry = path.join(__dirname, 'ui/index.html');
const entryURL = pathToFileURL(entry).href;
let window, active = null, capabilityJob = null, prepared = null, quitting = false, updates, tray = null, language;
const services = new Set();
const validActions = new Set(['initialize', 'state', 'read', 'probe', 'save', 'play', 'safe', 'check', 'install', 'rollback', 'capabilities', 'gpu']);
const keys = ['renderer', 'upscaler', 'upscale_quality', 'frame_generation', 'path_tracing', 'ray_reconstruction'];
function settings(value) {
  if (!value || typeof value !== 'object' || keys.some(k => !(k in value)) || Object.keys(value).some(k => !keys.includes(k))) throw Error('Invalid graphics settings.');
  const result = {};
  for (const key of keys) {
    if (['renderer', 'upscaler', 'upscale_quality', 'frame_generation'].includes(key)) {
      const max = { renderer: 1, upscaler: 4, upscale_quality: 4, frame_generation: 3 }[key];
      if (!Number.isInteger(value[key]) || value[key] < 0 || value[key] > max) throw Error('Invalid graphics choice.');
    } else if (typeof value[key] !== 'boolean') throw Error('Invalid graphics switch.');
    result[key] = value[key];
  }
  return result;
}
// While the game runs, the launcher waits in the notification area instead of
// beside the game on the taskbar, where both carry the same icon. The service
// reports game-taskbar for each game process, also when the game restarts itself.
const trayText = {
  en: { tip: 'Cursed Lands Launcher: the game is running', show: 'Show launcher' },
  ru: { tip: 'Лаунчер Cursed Lands: игра запущена', show: 'Показать лаунчер' },
  de: { tip: 'Cursed Lands Launcher: Das Spiel läuft', show: 'Launcher anzeigen' }
};
function trayIcon() {
  for (const file of [path.join(__dirname, '../assets/icon.ico'), path.resolve(__dirname, '../assets/icon.ico')]) {
    const image = nativeImage.createFromPath(file);
    if (!image.isEmpty()) return image;
  }
  return nativeImage.createEmpty();
}
function showWindow() {
  if (!window || window.isDestroyed()) return;
  window.show(); window.restore(); window.focus();
}
function toTray() {
  if (!window || window.isDestroyed()) return;
  if (!tray) {
    const text = trayText[language] || trayText.en;
    tray = new Tray(trayIcon());
    tray.setToolTip(text.tip);
    tray.setContextMenu(Menu.buildFromTemplate([{ label: text.show, click: showWindow }]));
    tray.on('click', showWindow);
  }
  window.hide();
}
function leaveTray() {
  tray?.destroy(); tray = null;
  showWindow();
}
function emit(event) { if (window && !window.isDestroyed()) window.webContents.send('launcher:event', event); }
function trusted(event) { if (event.senderFrame !== window?.webContents.mainFrame || event.senderFrame.url !== entryURL) throw Error('Untrusted launcher frame.'); }
function service(request, background = false) {
  let job;
  const promise = new Promise((resolve, reject) => {
    const child = spawn(host, ['--root', root], { windowsHide: true, stdio: ['pipe', 'pipe', 'pipe'] });
    job = { child, playing: false, action: request.action };
    services.add(job);
    if (!background) active = job;
    let buffer = '', result, error = '', stderr = '';
    child.stdin.on('error', () => {});
    child.stderr.on('data', data => { stderr = (stderr + data.toString()).slice(-4000); });
    child.stdout.on('data', data => {
      buffer += data.toString('utf8');
      let end;
      while ((end = buffer.indexOf('\n')) >= 0) {
        const line = buffer.slice(0, end).trim(); buffer = buffer.slice(end + 1);
        if (!line.startsWith('{')) continue;
        let message; try { message = JSON.parse(line); } catch { continue; }
        if (message.type === 'result') result = message.data;
        else if (message.type === 'error') error = message.data;
        else {
          if (message.type === 'game-started') job.playing = true;
          if (message.type === 'game-taskbar' && !process.argv.includes('--no-minimize')) toTray();
          if (message.type === 'prepared') prepared = message.data;
          else if (!background || message.type === 'graphics-check') emit(message);
        }
      }
    });
    child.on('error', err => { if (active === job) active = null; services.delete(job); reject(Error('Could not start the launcher service: ' + err.message)); });
    child.on('close', code => {
      const wasPlaying = job.playing;
      if (active === job) active = null;
      services.delete(job);
      if (wasPlaying) leaveTray();
      if (code !== 0 || error || result === undefined) reject(Error(error || stderr || 'The launcher service ended unexpectedly.'));
      else {
        if (['read', 'save'].includes(request.action)) prepared = result;
        if (request.action === 'initialize') prepared = result.preferences;
        if (['install', 'rollback'].includes(request.action)) prepared = null;
        resolve(result);
      }
      if (quitting && !active) app.quit();
    });
    child.stdin.write(JSON.stringify(request) + '\n');
  });
  job.promise = promise;
  return job;
}
async function stopCapabilities() {
  if (!capabilityJob) return;
  capabilityJob.child.stdin.write('cancel\n');
  try { await capabilityJob.promise; } catch {}
}
async function run(action, choices) {
  if (!validActions.has(action)) throw Error('Unknown launcher action.');
  if (action === 'check') return updates.refresh();
  if (action === 'capabilities') {
    if (capabilityJob) return capabilityJob.promise;
    if (!prepared || active) return null;
    capabilityJob = service({ action, compiled: prepared.compiled }, true);
    try { return await capabilityJob.promise; } finally { capabilityJob = null; }
  }
  if (active) throw Error('Please wait for the current operation to finish.');
  if (['play','safe','save','probe','install','rollback','gpu'].includes(action)) await stopCapabilities();
  const request = { action };
  if (action === 'gpu') {
    if (typeof choices !== 'string' || choices.length === 0 || choices.length > 512) throw Error('Invalid graphics adapter.');
    request.gpu = choices;
  }
  if (['probe', 'save', 'play'].includes(action)) request.settings = settings(choices);
  if (action === 'play' && prepared) request.prepared = prepared;
  return service(request).promise;
}
if (!app.requestSingleInstanceLock()) app.quit();
else {
  app.on('second-instance', showWindow);
  app.whenReady().then(() => {
    const preferenceFile = path.join(app.getPath('userData'), 'launcher-preferences.json');
    const readLanguage = async () => {
      if (language) return language;
      let saved;
      try { saved = JSON.parse(await fs.readFile(preferenceFile, 'utf8')).language; } catch {}
      language = chooseLanguage(saved, app.getPreferredSystemLanguages());
      return language;
    };
    const work = screen.getPrimaryDisplay().workAreaSize;
    window = new BrowserWindow({ width: Math.min(1120, work.width - 32), height: Math.min(800, work.height - 32),
      minWidth: Math.min(700, work.width), minHeight: Math.min(560, work.height), frame: false, backgroundColor: '#111015', show: false,
      webPreferences: { preload: path.join(__dirname, 'preload.cjs'), nodeIntegration: false, contextIsolation: true, sandbox: true, webSecurity: true }
    });
    window.setMenu(null);
    window.webContents.setWindowOpenHandler(() => ({ action: 'deny' }));
    window.webContents.on('will-navigate', event => event.preventDefault());
    window.webContents.session.setPermissionRequestHandler((_contents, _permission, callback) => callback(false));
    window.webContents.session.webRequest.onBeforeRequest((details, callback) => callback({ cancel: !details.url.startsWith('file:') && !details.url.startsWith('data:') }));
    window.once('ready-to-show', () => window.show());
    window.webContents.once('did-finish-load', () => {
      updates = updatePoller(() => service({ action: 'check' }, true).promise, data => emit({ type: 'update-check', data }));
    });
    window.on('close', event => {
      if (active && !active.playing) { event.preventDefault(); quitting = true; active.child.stdin.write('cancel\n'); emit({ type: 'progress', data: 'Cancelling before closing…' }); }
    });
    ipcMain.handle('launcher:run', async (event, action, choices) => { trusted(event); return run(action, choices); });
    ipcMain.handle('launcher:language', async (event, value) => {
      trusted(event);
      if (value === undefined) return readLanguage();
      if (!['en', 'ru', 'de'].includes(value)) throw Error('Unsupported language.');
      await fs.mkdir(path.dirname(preferenceFile), { recursive: true });
      await fs.writeFile(preferenceFile + '.tmp', JSON.stringify({ language: value }));
      await fs.rename(preferenceFile + '.tmp', preferenceFile);
      language = value;
      return language;
    });
    ipcMain.handle('launcher:cancel', event => { trusted(event); if (active && !active.playing) active.child.stdin.write('cancel\n'); });
    ipcMain.handle('launcher:logs', async event => {
      trusted(event);
      const { logs } = await service({ action: 'paths' }, true).promise;
      await fs.mkdir(logs, { recursive: true }); await shell.openPath(logs);
    });
    ipcMain.handle('launcher:window', (event, command) => {
      trusted(event);
      if (command === 'close') window.close();
      else if (command === 'minimize') window.minimize();
      else if (command === 'maximize') window.isMaximized() ? window.unmaximize() : window.maximize();
    });
    ipcMain.handle('launcher:restart', event => {
      trusted(event); if (active) return;
      app.relaunch({ execPath: path.join(root, 'Cursed Lands Launcher.exe'), args: [] }); app.quit();
    });
    window.loadFile(entry);
  });
  app.on('window-all-closed', () => app.quit());
  app.on('before-quit', () => {
    tray?.destroy(); tray = null;
    updates?.stop();
    for (const job of services) if (!job.playing) job.child.stdin.write('cancel\n');
  });
}
