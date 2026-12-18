// Real packaged launcher -> native service -> packaged Unreal process.
// Run under ue_turn, with --root and --output in disposable QA locations.
const { _electron: electron } = require('playwright');
const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const path = require('node:path');
const { execFileSync } = require('node:child_process');
const { createHash } = require('node:crypto');
function option(name) { const i = process.argv.indexOf(name); return i < 0 ? null : process.argv[i + 1]; }
const digest = data => createHash('sha256').update(data).digest('hex');
async function main() {
  assert(option('--root') && option('--output'), 'Pass --root INSTALLATION --output QA_EVIDENCE');
  const root = path.resolve(option('--root')), output = path.resolve(option('--output'));
  await fs.mkdir(output, { recursive: true });
  const state = JSON.parse(await fs.readFile(path.join(root, 'current.json')));
  const profile = path.join(output, 'game-profile'), saved = path.join(profile, 'Saved');
  await fs.mkdir(path.join(saved, 'SaveGames'), { recursive: true });
  const options = path.join(saved, 'EIOptions.cfg');
  await fs.writeFile(options, 'confine_mouse=0\nshow_fps=1\nvolume_sfx=0\nvolume_stream=0\nvolume_voice=0\nauto_graphics=0\nmovies=0\npt_mode=0\nrtx_upscaling=0\nfsr_upscaling=0\nrtx_frame_generation=0\nfsr_frame_generation=0\npt_ray_reconstruction=0\nq_aa=4\nresolution=12800720\ndisplay_mode=0\n');
  if (process.env.EI_UE_DATA) await fs.writeFile(path.join(saved, 'EIOptions-GameFolder.txt'), process.env.EI_UE_DATA);
  const sentinel = path.join(saved, 'SaveGames', 'launcher-preservation.fixture');
  await fs.writeFile(sentinel, 'Unrelated save bytes must survive play and recovery.');
  const originalSave = digest(await fs.readFile(sentinel));
  const env = { ...process.env, CURSED_LANDS_USER_DIR: profile };
  if (process.env.EI_LAUNCHER_GPU_ID) await fs.writeFile(path.join(saved, 'launcher-gpu.json'), JSON.stringify({ selected: process.env.EI_LAUNCHER_GPU_ID }));
  delete env.ELECTRON_RUN_AS_NODE;
  const executablePath = path.join(root, state.launcher.path, 'Launcher.exe');
  const args = ['--root', root, '--user-data-dir', path.join(output, 'electron-profile')];
  let app = await electron.launch({ executablePath, args, env, timeout: 30000 });
  const records = [], errors = [];
  // The launcher waits in the tray while the game runs, and a hidden page draws
  // no frames for Playwright's default polling.
  const hidden = { polling: 250 };
  const shown = () => app.evaluate(({ BrowserWindow }) => BrowserWindow.getAllWindows()[0].isVisible());
  let ownedGame = null, checks = 0;
  function check(condition, message) { assert.ok(condition, message); checks++; }
  try {
    let page = await app.firstWindow(); page.on('pageerror', e => errors.push(e.message));
    await page.waitForFunction(() => !document.getElementById('play').disabled, null, { timeout: 30000 });
    await page.locator('#language-en').click();
    if (process.argv.includes('--first-install')) {
      check(await page.locator('#play-label').textContent() === 'Install Cursed Lands', 'Fresh installation offers Install');
      await page.locator('#play').click();
      await page.waitForFunction(() => !document.getElementById('restart').hidden || (document.getElementById('play-label').textContent === 'Play' && !document.getElementById('play').disabled), null, { timeout: 240000 });
      const active = JSON.parse(await fs.readFile(path.join(root, 'current.json')));
      check(!!active.game && !active.previous_game, 'First installation activates the verified game');
      check((await fs.readdir(path.join(root, active.game.path, 'CursedLandsUE/Content/Paks'))).some(n => /\.(pak|utoc)$/.test(n)), 'Installed Unreal payload exists');
      if (await page.locator('#restart').isVisible()) {
        await app.close();
        app = await electron.launch({ executablePath: path.join(root, active.launcher.path, 'Launcher.exe'), args, env, timeout: 30000 });
        page = await app.firstWindow(); page.on('pageerror', e => errors.push(e.message));
        await page.waitForFunction(() => !document.getElementById('play').disabled, null, { timeout: 30000 });
      }
    }
    // Choose the explicitly reserved test adapter before awaiting capabilities.
    // The test runner seeds launcher-gpu.json before opening to avoid probing a
    // different GPU on first initialization; verify the displayed choice here.
    const gpuId = process.env.EI_LAUNCHER_GPU_ID;
    if (gpuId) check(await page.locator('#gpu').inputValue() === gpuId, 'Test uses the reserved graphics adapter');
    await page.waitForFunction(() => document.getElementById('graphics-message').textContent.includes('Graphics ready'), null, { timeout: 240000 });
    const cache = JSON.parse(await fs.readFile(path.join(saved, 'launcher-capabilities.json')));
    const capabilities = cache.entries.find(e => e.complete)?.capabilities;
    check(capabilities?.api === 'D3D12', 'Capability check rendered a DirectX 12 viewport');
    if (process.env.EI_UE_GPU) check(capabilities.gpu_index === Number(process.env.EI_UE_GPU), 'Probe used the reserved DXGI index');
    const reports = await fs.readdir(path.join(saved, 'Logs/Launcher'));
    const report = JSON.parse(await fs.readFile(path.join(saved, 'Logs/Launcher', reports.find(n => n.endsWith('.json')))));
    check(report.drawn && report.rendered_frames >= 8 && report.protocol === 1, 'Real game acknowledged rendered frames');
    await page.screenshot({ path: path.join(output, 'launcher.png') });
    await page.evaluate(() => window.launcher.onEvent(event => {
      if (event.type === 'game-started') window.launchedPid = event.data.pid;
      if (event.type === 'game-window') { window.visiblePid = event.data.pid; window.gameHandle = event.data.handle; }
    }));
    for (const action of ['play', 'safe']) {
      const before = digest(await fs.readFile(options));
      const gameLog = path.join(saved, 'Logs/CursedLandsUE.log');
      // Only this test's isolated log; prevent a previous run's readiness line
      // from satisfying the next launch. Completed logs are retained below.
      await fs.rm(gameLog, { force: true });
      await page.evaluate(() => { window.launchedPid = null; window.visiblePid = null; window.gameHandle = null; });
      await page.locator('#' + action).click();
      await page.waitForFunction(() => window.launchedPid, null, { ...hidden, timeout: 30000 });
      ownedGame = await page.evaluate(() => window.launchedPid);
      const info = JSON.parse(execFileSync('powershell.exe', ['-NoProfile', '-Command', `$p=Get-CimInstance Win32_Process -Filter 'ProcessId = ${ownedGame}'; $p | Select-Object ProcessId,ExecutablePath,CommandLine | ConvertTo-Json -Compress`], { encoding: 'utf8', windowsHide: true }));
      check(path.resolve(info.ExecutablePath).toLowerCase().startsWith(root.toLowerCase() + path.sep), 'Monitored process is inside this QA installation');
      check(/CursedLandsUE\\Binaries\\Win64\\/.test(info.ExecutablePath), 'Launcher tracks the actual game, not Unreal bootstrap');
      check(info.CommandLine.includes('-D3D12') && info.CommandLine.includes('-UserDir=' + profile), 'Launch uses DirectX 12 and the isolated profile');
      if (process.env.EI_UE_GPU) check(info.CommandLine.includes('-graphicsadapter=' + process.env.EI_UE_GPU), 'Play retains the probed GPU');
      if (action === 'safe') check(info.CommandLine.includes('-EINoRT') && info.CommandLine.includes('Recovery'), 'Recovery uses separate raster options');
      records.push({ action, pid: ownedGame, executable: info.ExecutablePath, command: info.CommandLine });
      await fs.writeFile(path.join(output, 'launches.json'), JSON.stringify(records, null, 2));
      await page.waitForFunction(() => window.visiblePid === window.launchedPid, null, { ...hidden, timeout: 90000 });
      const handle = await page.evaluate(() => window.gameHandle);
      check(Number.isSafeInteger(handle) && handle > 0, 'Window milestone identifies the real Unreal window, not its splash');
      const deadline = Date.now() + 90000;
      let ready = false;
      while (Date.now() < deadline) {
        const log = await fs.readFile(gameLog, 'utf8').catch(() => '');
        if (log.includes('EILoading cover down')) { ready = true; break; }
        await new Promise(resolve => setTimeout(resolve, 250));
      }
      check(ready, 'The game finished loading its initial screen');
      check(!await shown(), 'CL-821: the launcher waits in the tray beside the running game');
      // Observe a live window for two seconds, then close only this owned child.
      execFileSync('powershell.exe', ['-NoProfile', '-Command', `Add-Type -TypeDefinition 'using System; using System.Text; using System.Runtime.InteropServices; public static class LauncherWindowCheck { [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n); [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p); [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l); }'; Start-Sleep -Seconds 2; $h=[IntPtr]${handle}; $n=New-Object Text.StringBuilder 128; [uint32]$ownerPid=0; $null=[LauncherWindowCheck]::GetWindowThreadProcessId($h,[ref]$ownerPid); $null=[LauncherWindowCheck]::GetClassName($h,$n,128); if($ownerPid -ne ${ownedGame} -or $n.ToString() -ne 'UnrealWindow'){throw 'Wrong game window'}; if(-not [LauncherWindowCheck]::PostMessage($h,0x10,[IntPtr]::Zero,[IntPtr]::Zero)){throw 'Closing game window failed'}`], { timeout: 10000, windowsHide: true });
      await page.waitForFunction(() => !document.getElementById('play').disabled, null, { ...hidden, timeout: 90000 });
      ownedGame = null;
      check(await shown(), 'CL-821: the launcher is back once the game closed');
      check((await page.locator('#status').textContent()).includes('Game closed.'), 'The native service observed a clean game exit');
      await fs.copyFile(gameLog, path.join(output, action + '-game.log'));
      if (action === 'safe') check(digest(await fs.readFile(options)) === before, 'Recovery left normal preferences byte-identical');
      check(digest(await fs.readFile(sentinel)) === originalSave, 'Unrelated saves stayed byte-identical');
    }
    check(errors.length === 0, 'No renderer errors: ' + errors.join('; '));
    await page.locator('#language-de').click();
    await page.screenshot({ path: path.join(output, 'launcher-de.png') });
    await fs.writeFile(path.join(output, 'result.json'), JSON.stringify({ passed: true, checks, capabilities, report, records }, null, 2));
    console.log(`Packaged launcher checks: ${checks} passed. Evidence: ${output}`);
  } finally {
    if (ownedGame) { try { process.kill(ownedGame); } catch {} }
    await app.close();
  }
}
main().catch(error => { console.error(error); process.exitCode = 1; });
