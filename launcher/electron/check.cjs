const { _electron: electron } = require('playwright');
const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const path = require('node:path');

const repo = path.resolve(__dirname, '../..');
const evidence = path.join(repo, '.dev/launcher-electron-check');
// Deterministic UI checks; check-game.cjs exercises the real packaged game.
const uiOnly = true;
let checks = 0;
function check(value, message) { assert.ok(value, message); checks++; }
async function main() {
  const { updatePoller, UPDATE_INTERVAL } = require('./update-poller.cjs');
  let timedCheck, interval, requests = 0, delivered = 0;
  const poller = updatePoller(async () => { requests++; return { available: true }; }, () => delivered++, {
    setInterval(callback, ms) { timedCheck = callback; interval = ms; return 1; }, clearInterval() {}
  });
  await new Promise(resolve => setImmediate(resolve));
  check(requests === 1 && delivered === 1, 'Updates checked automatically on startup');
  check(interval === 3600000 && interval === UPDATE_INTERVAL, 'Automatic update interval is exactly one hour');
  timedCheck(); await new Promise(resolve => setImmediate(resolve));
  check(requests === 2, 'Hour timer rechecks updates'); poller.stop();
  const { chooseLanguage } = require('./language.cjs');
  check(chooseLanguage(null, ['ru-RU','en-US']) === 'ru', 'Russian Windows defaults to Russian');
  check(chooseLanguage(null, ['en-US','ru-RU']) === 'en' && chooseLanguage(null, ['pl-PL']) === 'en', 'Other display languages default to English');
  check(chooseLanguage('en', ['ru-RU']) === 'en' && chooseLanguage('ru', ['en-US']) === 'ru', 'Saved language overrides the system');
  check(chooseLanguage(null, ['de-DE']) === 'de' && chooseLanguage('de', ['en-US']) === 'de', 'German system locale and saved choice are supported');
  await fs.mkdir(evidence, { recursive: true });
  let executablePath = require('electron'), args;
  if (uiOnly) {
    // Exercise the shipped HTML, CSS and preload in a real sandboxed Electron
    // window. Only the native service is replaced for deterministic UI states.
    const fixture = path.join(evidence, 'fixture.cjs');
    await fs.writeFile(fixture, `
      const {app,BrowserWindow,ipcMain}=require('electron');
      app.disableHardwareAcceleration();
      let config={renderer:1,upscaler:0,upscale_quality:1,path_tracing:false,frame_generation:0,ray_reconstruction:false};
      let pending, language='en', updater, installAttempts=0, gpuChoice='auto';
      global.fixtureCalls=[];
      const fresh=!!process.env.LAUNCHER_TEST_FRESH;
      const state={game:fresh?null:'2.0.0',launcher:'1.0.0',installed:!fresh,canRollback:!fresh,running:false};
      const release=()=>({available:true,game:'2.0.1',launcher:'1.1.0',gameAvailable:true,launcherAvailable:true});
      app.whenReady().then(()=>{
        const w=new BrowserWindow({width:1120,height:800,frame:false,webPreferences:{preload:${JSON.stringify(path.join(__dirname, 'preload.cjs'))},sandbox:true,contextIsolation:true,nodeIntegration:false}});
        ipcMain.handle('launcher:run',async(e,action,settings)=>{
          global.fixtureCalls.push(action);
          if(action==='state')return state;
          if(action==='initialize')return {state,preferences:state.installed?{settings:config,compiled:{nvidia:true,amd:true},recovery:false}:null,capabilities:null,gpus:{selected:gpuChoice,automatic:'NVIDIA GeForce RTX 4090 Laptop GPU',adapters:[{id:'1002:15bf:AMD Radeon 780M Graphics',name:'AMD Radeon 780M Graphics',discrete:false,integrated:true},{id:'10de:2717:NVIDIA GeForce RTX 4090 Laptop GPU',name:'NVIDIA GeForce RTX 4090 Laptop GPU',discrete:true,integrated:false}]}};
          if(action==='gpu'){gpuChoice=settings;return {gpus:{selected:gpuChoice,automatic:'NVIDIA GeForce RTX 4090 Laptop GPU',adapters:[{id:'1002:15bf:AMD Radeon 780M Graphics',name:'AMD Radeon 780M Graphics',discrete:false,integrated:true},{id:'10de:2717:NVIDIA GeForce RTX 4090 Laptop GPU',name:'NVIDIA GeForce RTX 4090 Laptop GPU',discrete:true,integrated:false}]},capabilities:null};}
          if(action==='read')return {settings:config,compiled:{nvidia:true,amd:true},recovery:false};
          if(action==='save'){config=settings;return {settings:config};}
          if(action==='probe')return new Promise((resolve,reject)=>{pending=()=>reject(Error('Operation cancelled.'));setTimeout(()=>{pending=null;resolve({supported:true,drawn:true,adapter:'NVIDIA GeForce RTX 3090 Ti',driver:'fixture',api:'D3D12',problems:[]});},500);});
          if(action==='check')return updater.refresh();
          if(action==='capabilities')return {adapter:'Fixture '+(process.env.LAUNCHER_TEST_GPU||'nvidia'),forward:true,path_tracing:true,vendors:{nvidia:{upscaling:!process.env.LAUNCHER_TEST_GPU,frame_generation:0,ray_reconstruction:!process.env.LAUNCHER_TEST_GPU,frame_generation_reason:'DLSS Frame Generation is not available: it needs a GeForce RTX 40 series or newer GPU, a current driver and Windows hardware-accelerated GPU scheduling.'},amd:{upscaling:true,frame_generation:process.env.LAUNCHER_TEST_GPU!=='intel',ray_reconstruction:false}}};
          if(action==='install')return new Promise((resolve,reject)=>{installAttempts++;setTimeout(()=>w.webContents.send('launcher:event',{type:'update-progress',data:45}),350);setTimeout(()=>{if(fresh&&installAttempts===1){reject(Error('The downloaded package failed its checksum. The installed version was kept.'));return;}state.game='2.0.1';state.installed=true;resolve({state,restart:false});},2000);});
          throw Error('Fixture action not implemented: '+action);
        });
        ipcMain.handle('launcher:cancel',()=>pending?.());
        ipcMain.handle('launcher:language',(_,value)=>{if(value)language=value;return language;});
        ipcMain.handle('launcher:window',(_,command)=>{if(command==='close')w.close();});
        w.webContents.once('did-finish-load',()=>{updater=require(${JSON.stringify(path.join(__dirname, 'update-poller.cjs'))}).updatePoller(async()=>release(),data=>w.webContents.send('launcher:event',{type:'update-check',data}));});
        app.on('before-quit',()=>updater?.stop());
        w.loadFile(${JSON.stringify(path.join(__dirname, 'ui/index.html'))});
      });app.on('window-all-closed',()=>app.quit());
    `);
    args = [fixture];
  }
  const env = { ...process.env }; delete env.ELECTRON_RUN_AS_NODE;
  const app = await electron.launch({ executablePath, args, env, timeout: 30000 });
  const errors = [];
  try {
    const page = await app.firstWindow(); page.on('pageerror', error => errors.push(error.message));
    await page.locator('#play').waitFor({ state: 'visible' });
    await page.waitForFunction(() => !document.getElementById('play').disabled, null, { timeout: 60000 });
    await page.waitForFunction(() => [...document.images].every(img => img.complete && img.naturalWidth > 0));
    await page.locator('#language-en').click();
    check(await page.locator('#graphics-state').isVisible(), 'Automatic graphics status is visible below Play');
    await page.screenshot({ scale: 'css', path: path.join(evidence, uiOnly ? 'ui-startup.png' : 'app-startup.png') });
    check(await page.locator('.wordmark').evaluate(el => getComputedStyle(el).objectFit === 'contain' && el.naturalWidth > 2000), 'The complete approved high-resolution wordmark is displayed');
    check(await page.evaluate(() => Object.keys(window.i18n.catalogs.en).every(key => window.i18n.catalogs.ru[key] && window.i18n.catalogs.de[key])), 'All catalog strings exist in English, Russian and German');
    check(await page.evaluate(() => typeof require === 'undefined' && typeof process === 'undefined'), 'Renderer has no Node access');
    const display = await page.context().newCDPSession(page);
    for (const [width, height] of [[1120,800],[900,650],[700,560],[1600,900],[2560,1440],[3840,2160]]) {
      await app.evaluate(({ BrowserWindow }, size) => BrowserWindow.getAllWindows()[0].setContentSize(...size), [Math.min(width,2560),Math.min(height,1440)]);
      await display.send('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: 1, mobile: false });
      await page.waitForFunction(size => Math.abs(innerWidth - size[0]) <= 2 && Math.abs(innerHeight - size[1]) <= 2, [width,height]);
      const layout = await page.evaluate(() => {
        const visible = id => { const r = document.getElementById(id).getBoundingClientRect(); return r.left >= 0 && r.right <= innerWidth && r.top >= 0 && r.bottom <= innerHeight; };
        return { width: document.documentElement.scrollWidth <= innerWidth, height: document.documentElement.scrollHeight <= innerHeight,
          actions: ['play','tab-graphics','tab-updates','probe','save','safe','logs','language-en','language-ru','language-de'].every(visible), fieldText: document.querySelector('#renderer').selectedOptions[0].textContent,
          footerClear: document.querySelector('.panels').getBoundingClientRect().bottom <= document.querySelector('footer').getBoundingClientRect().top };
      });
      check(layout.width && layout.height && layout.actions && layout.footerClear, `No clipped navigation/actions at ${width}×${height}`);
      check(layout.fieldText === 'DirectX 12', 'Selected renderer has a visible label');
      await page.screenshot({ scale: 'css', path: path.join(evidence, `${uiOnly ? 'ui' : 'app'}-${width}x${height}.png`) });
      await page.locator('#language-ru').click();
      await page.waitForFunction(() => document.documentElement.lang === 'ru');
      check((await page.locator('#play-label').textContent()) === 'Играть' && (await page.locator('#tab-graphics').textContent()) === 'Графика', 'Russian controls update without restart');
      const fits = await page.locator('#safe').evaluate(el => el.scrollWidth <= el.clientWidth && el.getBoundingClientRect().right <= innerWidth);
      check(fits, `Russian recovery control fits at ${width}×${height}`);
      await page.screenshot({ scale: 'css', path: path.join(evidence, `${uiOnly ? 'ui' : 'app'}-ru-${width}x${height}.png`) });
      await page.locator('#language-de').click();
      check((await page.locator('#play-label').textContent()) === 'Spielen', 'German controls update without restart');
      check(await page.locator('#safe').evaluate(el => el.scrollWidth <= el.clientWidth && el.getBoundingClientRect().right <= innerWidth), `German recovery control fits at ${width}×${height}`);
      await page.screenshot({ scale: 'css', path: path.join(evidence, `${uiOnly ? 'ui' : 'app'}-de-${width}x${height}.png`) });
      await page.locator('#language-en').click();
    }
    await display.send('Emulation.setDeviceMetricsOverride', { width: 1920, height: 1080, deviceScaleFactor: 2, mobile: false });
    await page.screenshot({ scale: 'device', path: path.join(evidence, 'ui-4k-200percent.png') });
    await display.send('Emulation.clearDeviceMetricsOverride');
    await app.evaluate(({ BrowserWindow }) => BrowserWindow.getAllWindows()[0].setSize(1120,800));
    if (uiOnly) {
      check(await page.locator('#gpu-field').isVisible() && await page.locator('#gpu option').count() === 3, 'Hybrid systems offer automatic choice and both GPUs');
      check((await page.locator('#gpu').inputValue()) === 'auto' && (await page.locator('#gpu option').first().textContent()).includes('RTX 4090'), 'Automatic choice names the preferred discrete GPU');
      await page.waitForFunction(() => !document.getElementById('gpu').disabled);
      const before = await app.evaluate(() => global.fixtureCalls.filter(action => action === 'capabilities').length);
      await page.locator('#gpu').selectOption('1002:15bf:AMD Radeon 780M Graphics');
      await page.waitForFunction(() => !document.getElementById('gpu').disabled && document.getElementById('gpu').value.startsWith('1002:'));
      await page.waitForFunction(() => !document.getElementById('upscaler').disabled);
      check(await app.evaluate(() => global.fixtureCalls.includes('gpu')), 'Choosing a GPU is saved by the native host');
      check(await app.evaluate(() => global.fixtureCalls.filter(action => action === 'capabilities').length) > before, 'Choosing a GPU rechecks graphics for that GPU');
      await page.locator('#language-ru').click();
      check((await page.locator('#gpu option').first().textContent()).startsWith('Автоматически') && (await page.locator('label[for=gpu]').textContent()) === 'Видеокарта', 'GPU choice is translated');
      await page.screenshot({ scale: 'css', path: path.join(evidence, 'ui-gpu-ru.png') });
      await page.locator('#language-en').click();
      await page.locator('#gpu').selectOption('auto');
      await page.waitForFunction(() => !document.getElementById('gpu').disabled && document.getElementById('gpu').value === 'auto');
    }
    check(await page.locator('#renderer').isDisabled() && await page.locator('#renderer').inputValue() === '1', 'Only the packaged DirectX 12 renderer is offered');
    // A cold GPU/driver cache queries SDK support in an isolated Unreal viewport.
    // Play stays available during this first detection, but feature editing waits.
    await page.waitForFunction(() => !document.getElementById('upscaler').disabled, null, { timeout: 180000 });
    check((await page.locator('#graphics-message').textContent()).includes('Graphics ready'), 'New systems are checked automatically before any manual Recheck click');
    await page.locator('#upscaler').selectOption('2');
    // The fixture GPU lacks DLSS Frame Generation; real GPUs follow their probe.
    let dlssFrames = false;
    check((await page.locator('#frame_generation option[value="1"]').evaluate(el => el.disabled)) === !dlssFrames, 'NVIDIA frame generation follows the probed hardware support');
    await page.locator('#upscale_quality').selectOption('2');
    await page.locator('#path_tracing').check();
    check(await page.locator('#ray_reconstruction').isEnabled(), 'DLSS plus path tracing permits ray reconstruction');
    await page.locator('#ray_reconstruction').check();
    await page.locator('#upscaler').selectOption('0');
    check(await page.locator('#ray_reconstruction').isDisabled(), 'Ray reconstruction cannot be edited without DLSS; its stored preference is preserved');
    if (uiOnly) check(await page.locator('#frame_generation').isEnabled(), 'AMD frame generation remains available without upscaling');
    await page.locator('#path_tracing').uncheck();
    await page.locator('#probe').click();
    await page.waitForFunction(() => document.getElementById('status').textContent.includes('Graphics test passed'), null, { timeout: 60000 });
    check(await page.locator('#capabilities').isVisible(), 'Real graphics results are readable');
    await page.locator('#save').click();
    await page.waitForFunction(() => document.getElementById('status').textContent.includes('settings saved'), null, { timeout: 60000 });
    check(await page.locator('#save').isDisabled(), 'Saved state clears unsaved changes');
    if (uiOnly) {
      await page.locator('#probe').click(); await page.locator('#cancel').click();
      await page.waitForFunction(() => document.getElementById('status').textContent.includes('cancelled'));
      check(await page.locator('#play').isEnabled(), 'Cancelled test restores controls');
      await page.locator('#tab-updates').click(); await page.locator('#check').click();
      await page.locator('#install').waitFor({ state: 'visible' });
      check(await page.locator('#update-dot').isVisible(), 'Available update is actionable');
      await page.locator('#language-ru').click();
      check((await page.locator('#update-title').textContent()) === 'Доступна новая версия', 'Dynamic update state switches language');
      await page.locator('#language-en').click();
      await page.screenshot({ scale: 'css', path: path.join(evidence, 'ui-updates.png') });
      await page.locator('#tab-updates').press('ArrowLeft');
      check(await page.locator('#graphics').isVisible(), 'Tabs support keyboard navigation');
      check(await page.locator('#quick-update').isVisible() && (await page.locator('#download-version').textContent()) === '2.0.1', 'Automatic update appears beside Play');
      check(await page.locator('#update-dot').evaluate(el => getComputedStyle(el).animationName === 'update-pulse'), 'Update dot pulses');
      await page.screenshot({ scale:'css', path:path.join(evidence,'ui-update-ready.png') });
      await page.locator('#quick-update').click();
      await page.waitForFunction(()=>document.getElementById('download-version').textContent==='45%');
      check(await page.locator('#quick-update').evaluate(el=>el.classList.contains('loading')), 'Download button becomes a spinner with percentage');
      check(await page.evaluate(()=>[...document.querySelectorAll('button,select,input')].filter(el=>el.getClientRects().length).every(el=>el.disabled)), 'All other interface controls lock during installation');
      await page.screenshot({ scale:'css', path:path.join(evidence,'ui-update-progress.png') });
      await page.waitForFunction(()=>!document.getElementById('play').disabled);
      check(!await page.locator('#quick-update').isVisible(), 'Successful update removes the download button');
    }
    check(errors.length === 0, 'No renderer JavaScript errors: ' + errors.join('; '));
  } finally {
    await app.close();
  }
  if (uiOnly) for(const gpu of ['amd','intel']) {
    const simulated = await electron.launch({executablePath,args,env:{...env,LAUNCHER_TEST_GPU:gpu},timeout:30000});
    try {
      const page=await simulated.firstWindow();
      await page.waitForFunction(()=>!document.getElementById('path_tracing').disabled);
      check(await page.locator('#upscaler option[value="2"]').evaluate(el=>el.hidden), gpu+': NVIDIA DLSS is hidden');
      check(await page.locator('#ray_reconstruction').evaluate(el=>el.closest('label').hidden), gpu+': NVIDIA-only Ray Reconstruction is hidden');
      await page.locator('#upscaler').selectOption('1');
      check(await page.locator('#upscale_quality').isEnabled(), gpu+': supported FSR controls are available');
      check((await page.locator('#frame_generation option[value="2"]').evaluate(el => !el.disabled))===(gpu==='amd'), gpu+': frame generation follows reported hardware support');
      await page.screenshot({scale:'css',path:path.join(evidence,'ui-'+gpu+'.png')});
    } finally {await simulated.close();}
  }
  if (uiOnly) {
    const fresh = await electron.launch({ executablePath, args, env: { ...env, LAUNCHER_TEST_FRESH: '1' }, timeout: 30000 });
    try {
      const page = await fresh.firstWindow();
      await page.waitForFunction(() => !document.getElementById('play').disabled);
      await page.locator('#update-dot').waitFor({ state: 'visible' });
      check(await page.locator('#play-label').textContent() === 'Install Cursed Lands', 'Standalone launcher offers first installation immediately');
      check(await page.locator('#first-install').isVisible() && !await page.locator('#graphics-settings').isVisible() && !await page.locator('#safe').isVisible(), 'Missing game gets a welcome screen without unusable graphics controls');
      check(!await page.locator('#quick-update').isVisible(), 'First installation uses one full-width primary action');
      check(await fresh.evaluate(() => !global.fixtureCalls.some(action => ['read','probe','capabilities'].includes(action))), 'No game helpers or GPU checks run before installation');
      for (const language of ['en','ru','de']) {
        await page.locator('#language-' + language).click();
        check(await page.locator('#play-label').textContent() === ({en:'Install Cursed Lands',ru:'Установить Cursed Lands',de:'Cursed Lands installieren'}[language]), 'First-install button translates to ' + language);
        for (const size of [[1120,800],[700,560]]) {
          await fresh.evaluate(({ BrowserWindow }, size) => BrowserWindow.getAllWindows()[0].setContentSize(...size), size);
          await page.waitForFunction(size => Math.abs(innerWidth - size[0]) <= 2 && Math.abs(innerHeight - size[1]) <= 2, size);
          check(await page.locator('#play').evaluate(el => el.scrollWidth <= el.clientWidth && el.getBoundingClientRect().bottom < innerHeight) && await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), 'First-install layout fits ' + language + ' ' + size.join('×'));
          await page.screenshot({ scale: 'css', path: path.join(evidence, 'first-install-' + language + '-' + size.join('x') + '.png') });
        }
      }
      await page.locator('#language-en').click();
      await page.locator('#play').click();
      await page.waitForFunction(() => document.getElementById('play-label').textContent.includes('45%'));
      check(await page.locator('#play').evaluate(el => el.classList.contains('loading')) && await page.evaluate(() => [...document.querySelectorAll('button,select,input')].filter(el=>el.getClientRects().length).every(el=>el.disabled)), 'First installation shows progress and locks the interface');
      await page.screenshot({ scale: 'css', path: path.join(evidence, 'first-install-progress.png') });
      await page.waitForFunction(() => !document.getElementById('play').disabled);
      check(await page.locator('#play-label').textContent() === 'Install Cursed Lands' && (await page.locator('#status').textContent()).includes('checksum'), 'Failed first download keeps Install available for retry');
      check(await fresh.evaluate(() => !global.fixtureCalls.includes('capabilities')), 'Failed installation never starts graphics detection');
      await page.locator('#play').click();
      await page.waitForFunction(() => document.getElementById('graphics-message').textContent.includes('Graphics ready'));
      check(await page.locator('#play-label').textContent() === 'Play' && await page.locator('#play').isEnabled(), 'Successful first installation switches to Play');
      check(await fresh.evaluate(() => global.fixtureCalls.filter(action=>action==='capabilities').length === 1), 'Successful first installation checks graphics automatically once');
      check(await page.locator('#graphics-settings').isVisible() && !await page.locator('#first-install').isVisible(), 'Installed game reveals graphics settings');
    } finally { await fresh.close(); }
  }
  console.log(`Electron checks: ${checks} passed. Screenshots: ${evidence}`);
}
main().catch(error => { console.error(error); process.exitCode = 1; });
