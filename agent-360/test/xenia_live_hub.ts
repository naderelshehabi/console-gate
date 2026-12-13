/* Windows/WSL-only emulator integration test; never runs a console build. */
import { spawn, spawnSync, type ChildProcess } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, rmdirSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { setTimeout as sleep } from 'node:timers/promises';
import { makeHarness } from '../../hub/src/testutil';

async function main(): Promise<void> {
  const xenia = process.argv[2];
  if (!xenia) throw new Error('Pass the absolute path to xenia_canary.exe');
  const repo = resolve(__dirname, '..', '..');
  const dir = mkdtempSync(join(tmpdir(), 'cg-xenia-live-'));
  const log = join(dir, 'xenia.log');
  const harness = await makeHarness();
  let emulator: ChildProcess | undefined;

  try {
    let helloRequests = 0;
    let usageRequests = 0;
    let overrideRequests = 0;
    harness.server.on('request', (req) => {
      if (req.method === 'GET' && req.url === '/api/v1/hello') helloRequests++;
      if (req.method === 'POST' && req.url === '/api/v1/agent/usage') usageRequests++;
      if (req.method === 'POST' && req.url === '/api/v1/agent/offline-override') overrideRequests++;
    });
    const port = new URL(harness.baseUrl).port;
    const buildCommand = [
      'BASE="$HOME/.cache/consolegate-xsdk-9e6de98f"',
      'export LD_LIBRARY_PATH="$BASE/prereqs/usr/lib/x86_64-linux-gnu"',
      'make -C agent-360 xsdk-xenia-network XSDK_ROOT="$BASE/xsdk" XSDK_TOOLCHAIN="$BASE/compiler" XENIA_HUB_PORT="$1"',
    ].join('; ');
    const build = spawnSync('wsl.exe', ['--cd', repo, '--exec', 'bash', '-c', buildCommand, '--', port],
      { encoding: 'utf8' });
    if (build.error || build.status !== 0)
      throw new Error(`xsdk build failed: ${build.error ?? build.stderr ?? build.stdout}`);

    const title = join(repo, 'agent-360', 'build', 'xsdk-check', 'xenia-network-do-not-install.xex');
    emulator = spawn(xenia, ['--headless=true', '--gpu=null', `--log_file=${log}`, title],
      { stdio: 'ignore' });
    let spawnError: Error | undefined;
    emulator.once('error', (error) => { spawnError = error; });
    let output = '';
    for (let i = 0; i < 150; i++) {
      await sleep(200);
      try { output = readFileSync(log, 'utf8'); } catch (error) {
        if ((error as NodeJS.ErrnoException).code !== 'ENOENT') throw error;
      }
      if (output.includes('CG_XENIA_LIVE_HUB_PASS') || output.includes('CG_XENIA_LIVE_HUB_FAIL')) break;
      if (spawnError || emulator.exitCode !== null || emulator.signalCode !== null) break;
    }
    if (spawnError) throw spawnError;
    const consoles = harness.hub.store.listConsoles();
    const reports = consoles.length === 1 ? harness.hub.store.listUsageReports(consoles[0].id) : [];
    const overrides = consoles.length === 1 ? harness.hub.store.listOfflineOverrides(consoles[0].id) : [];
    if (!output.includes('CG_XENIA_LIVE_HUB_PASS') || helloRequests !== 1 || usageRequests !== 2 ||
        overrideRequests !== 2 || overrides.length !== 1 || overrides[0].durationMinutes !== 15 ||
        reports.length !== 1 || reports[0].minutes !== 5 || reports[0].allocations !== null ||
        reports[0].reportId !== 'c0d13499-7f10-47a5-9d0b-aee180e913c4') {
      throw new Error(`Xenia Hub probe failed; hello=${helloRequests}, usage=${usageRequests}, ` +
        `override=${overrideRequests}, reports=${reports.length}, retainedOverrides=${overrides.length}\n` +
        output.split('\n').slice(-35).join('\n'));
    }
    console.log('Xenia guest retried journaled usage and offline override reports; Hub retained one of each and stayed locked');
  } finally {
    if (emulator?.pid && emulator.exitCode === null && emulator.signalCode === null) {
      emulator.kill();
      await Promise.race([new Promise<void>((done) => emulator!.once('exit', () => done())), sleep(5000)]);
    }
    await harness.close();
    rmSync(log, { force: true });
    rmdirSync(dir);
  }
}

main().catch((error: unknown) => { console.error(error); process.exitCode = 1; });
