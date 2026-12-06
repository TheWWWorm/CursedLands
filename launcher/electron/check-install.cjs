// End-to-end first installation without publishing a test release. Only the
// QA copy's HTTP transport is replaced by a local mirror. Production signature,
// hash, extraction, activation, IPC, graphics probing and launch code all run.
const fs = require('node:fs/promises');
const path = require('node:path');
const { execFileSync, spawn } = require('node:child_process');
const assert = require('node:assert/strict');
const repo = path.resolve(__dirname, '../..');
async function main() {
  if (!process.argv[2]) throw Error('Usage: node launcher/electron/check-install.cjs RELEASE_DIRECTORY [--update-launcher] [--output PATH]');
  const release = path.resolve(process.argv[2]);
  const version = require('../package.json').version;
  const source = path.join(release, `CursedLands-Launcher-${version}-windows-x86_64`);
  const scratch = path.join(repo, '.dev', 'launcher-first-install-' + Date.now());
  const target = path.join(scratch, 'standalone');
  await fs.cp(source, target, { recursive: true });
  const current = JSON.parse(await fs.readFile(path.join(target, 'current.json')));
  assert(!current.game, 'The starting package must contain only the launcher');
  if (process.argv.includes('--update-launcher')) {
    // Exercise both signed packages with the current updater implementation.
    // Only the isolated fixture's advertised version changes.
    current.launcher.version = '0.0.0';
    await fs.writeFile(path.join(target, 'current.json'), JSON.stringify(current));
  }
  const sourceDir = path.join(repo, 'launcher/windows');
  const common = await fs.readFile(path.join(sourceDir, 'Common.cs'), 'utf8');
  const factory = 'var client = new HttpClient { Timeout = TimeSpan.FromMinutes(30) };';
  assert.equal(common.split(factory).length, 2, 'The transport seam must match exactly once');
  const qaCommon = path.join(scratch, 'Common.LocalMirror.cs');
  await fs.writeFile(qaCommon, common.replace(factory, 'var client = new HttpClient(new LocalReleaseMirror()) { Timeout = TimeSpan.FromMinutes(30) };'));
  const mirror = path.join(scratch, 'LocalReleaseMirror.cs');
  await fs.writeFile(mirror, `
using System;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
namespace CursedLands.Launcher {
  internal sealed class LocalReleaseMirror : HttpMessageHandler {
    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken token) {
      token.ThrowIfCancellationRequested();
      string name = Path.GetFileName(request.RequestUri.AbsolutePath);
      string folder = Environment.GetEnvironmentVariable("CURSED_LANDS_TEST_RELEASE");
      var response = new HttpResponseMessage(HttpStatusCode.OK) { RequestMessage = request,
        Content = new StreamContent(File.OpenRead(Path.Combine(folder, name))) };
      return Task.FromResult(response);
    }
  }
}`);
  const nativeHost = path.join(target, current.launcher.path, 'resources/LauncherHost.exe');
  const compiler = path.join(process.env.WINDIR, 'Microsoft.NET/Framework64/v4.0.30319/csc.exe');
  const references = ['System','System.Core','System.Drawing','System.Windows.Forms','System.Web.Extensions','System.Net.Http','System.IO.Compression','System.IO.Compression.FileSystem'].map(name => '/reference:' + name + '.dll');
  execFileSync(compiler, ['/nologo','/optimize+','/platform:x64','/warnaserror+','/target:exe','/out:' + nativeHost,
    '/win32manifest:' + path.join(sourceDir, 'app.manifest'), '/resource:' + path.join(sourceDir, 'update-public-key.xml') + ',CursedLands.UpdateKey.xml',
    ...references, qaCommon, mirror, ...['LauncherHost.cs','GameClient.cs','StartupSettings.cs','GraphicsAdapter.cs'].map(name => path.join(sourceDir, name))], { stdio: 'inherit', windowsHide: true });
  const code = await new Promise((resolve, reject) => {
    const child = spawn(process.execPath, [path.join(__dirname, 'check-game.cjs'), '--root', target, '--first-install', ...process.argv.slice(3)],
      { stdio: 'inherit', windowsHide: true, env: { ...process.env, CURSED_LANDS_TEST_RELEASE: release } });
    child.on('error', reject); child.on('exit', resolve);
  });
  assert.equal(code, 0, 'First-install integration checks failed');
  if (process.argv.includes('--update-launcher')) {
    const installed = JSON.parse(await fs.readFile(path.join(target, 'current.json')));
    assert.equal(installed.launcher.version, version);
    assert.notEqual(installed.launcher.path, current.launcher.path);
    assert(!(await fs.readdir(path.join(target, installed.launcher.path))).includes('current.json'), 'Only the bundle runtime should be activated');
    assert.deepEqual(await fs.readFile(path.join(target, installed.launcher.path, 'resources/LauncherHost.exe')),
      await fs.readFile(path.join(source, current.launcher.path, 'resources/LauncherHost.exe')), 'Updated host must be the production host from the signed bundle');
    const restart = spawn(process.execPath, [path.join(__dirname, 'check-game.cjs'), '--root', target, ...process.argv.slice(3).filter(arg => arg !== '--update-launcher')],
      { stdio: 'inherit', windowsHide: true });
    const restarted = await new Promise((resolve, reject) => { restart.on('error', reject); restart.on('exit', resolve); });
    assert.equal(restarted, 0, 'Updated launcher must open and launch the game after restart');
  }
  console.log('First-install evidence: ' + scratch);
}
main().catch(error => { console.error(error); process.exitCode = 1; });
