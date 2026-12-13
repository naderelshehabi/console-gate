/* Windows/WSL-only Xenia test. The generated titles must never be installed. */
import { spawn, spawnSync, type ChildProcess } from 'node:child_process';
import { copyFileSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { setTimeout as sleep } from 'node:timers/promises';

async function runGuest(xenia: string, dir: string, title: string, expected: string[],
                        extraArgs: string[] = []): Promise<string> {
  const log = join(dir, 'xenia.log');
  rmSync(log, { force: true });
  let guest: ChildProcess | undefined;
  let output = '';
  try {
    guest = spawn(xenia, ['--headless=true', '--gpu=null', ...extraArgs, `--storage_root=${dir}`,
      `--log_file=${log}`, title], { stdio: 'ignore' });
    let spawnError: Error | undefined;
    guest.once('error', (error) => { spawnError = error; });
    for (let i = 0; i < 600; i++) {
      await sleep(200);
      try {
        output = readFileSync(log, 'utf8');
      } catch (error) {
        if ((error as NodeJS.ErrnoException).code !== 'ENOENT') throw error;
      }
      if (expected.every((marker) => output.includes(marker)) ||
          /CG_XENIA_(?:PIN|OVERRIDE_MEMORY|SESSION_MEMORY|SESSION_JOURNAL|STORAGE|JOURNAL_STORAGE|METER_MEMORY|PLUGIN_PIN|PLUGIN_METER)_[A-Z_]*FAIL/.test(output) ||
          spawnError || guest.exitCode !== null || guest.signalCode !== null) break;
    }
    if (spawnError) throw spawnError;
    if (!expected.every((marker) => output.includes(marker))) {
      throw new Error(`Xenia offline probe failed: expected ${expected.join(', ')}\n` +
        output.split('\n').slice(-25).join('\n'));
    }
  } finally {
    if (guest?.pid && guest.exitCode === null && guest.signalCode === null) {
      guest.kill();
      await Promise.race([new Promise<void>((done) => guest!.once('exit', () => done())), sleep(5000)]);
    }
  }
  return output;
}

async function main(): Promise<void> {
  const xenia = process.argv[2];
  if (!xenia) throw new Error('Pass the absolute path to xenia_canary.exe');
  const repo = resolve(__dirname, '..', '..');
  const dir = mkdtempSync(join(tmpdir(), 'cg-xenia-offline-'));
  try {
    const buildCommand = [
      'BASE="$HOME/.cache/consolegate-xsdk-9e6de98f"',
      'export LD_LIBRARY_PATH="$BASE/prereqs/usr/lib/x86_64-linux-gnu"',
      'make -C agent-360 xsdk-xenia-storage xsdk-xenia-journal-storage xsdk-xenia-pin-plugin XSDK_ROOT="$BASE/xsdk" XSDK_TOOLCHAIN="$BASE/compiler"',
    ].join('; ');
    const build = spawnSync('wsl.exe', ['--cd', repo, '--exec', 'bash', '-c', buildCommand],
      { encoding: 'utf8' });
    if (build.error || build.status !== 0)
      throw new Error(`xsdk build failed: ${build.error ?? build.stderr ?? build.stdout}`);

    const buildDir = join(repo, 'agent-360', 'build', 'xsdk-check');
    const pin = join(dir, 'pin-do-not-install.xex');
    const storage = join(dir, 'storage-do-not-install.xex');
    copyFileSync(join(buildDir, 'xenia-pin-do-not-install.xex'), pin);
    copyFileSync(join(buildDir, 'xenia-storage-do-not-install.xex'), storage);
    await runGuest(xenia, dir, pin,
      ['CG_XENIA_PIN_PASS', 'CG_XENIA_OVERRIDE_MEMORY_PASS', 'CG_XENIA_SESSION_MEMORY_PASS',
        'CG_XENIA_SESSION_JOURNAL_PASS']);
    await runGuest(xenia, dir, storage, ['CG_XENIA_STORAGE_WRITE_PASS']);
    await runGuest(xenia, dir, storage, ['CG_XENIA_STORAGE_RESTART_PASS']);
    const record = join(dir, 'cache', 'cg-xenia-storage-test.bin');
    const bytes = readFileSync(record);
    if (!bytes.length) throw new Error('Storage test record is empty');
    bytes[0] ^= 1;
    writeFileSync(record, bytes);
    await runGuest(xenia, dir, storage, ['CG_XENIA_STORAGE_TAMPER_REJECTED']);

    const journal = join(dir, 'journal-do-not-install.xex');
    copyFileSync(join(buildDir, 'xenia-journal-storage-do-not-install.xex'), journal);
    await runGuest(xenia, dir, journal, ['CG_XENIA_JOURNAL_STORAGE_WRITE_PASS']);
    const slotPaths = [0, 1].map((slot) => join(dir, 'cache', `cg-journal-slot${slot}.bin`));
    const previousSlots = slotPaths.map((path) => readFileSync(path));
    await runGuest(xenia, dir, journal, ['CG_XENIA_JOURNAL_STORAGE_RESTART_PASS']);
    const currentSlots = slotPaths.map((path) => readFileSync(path));
    slotPaths.forEach((path, i) => writeFileSync(path, previousSlots[i]));
    await runGuest(xenia, dir, journal, ['CG_XENIA_JOURNAL_STORAGE_ROLLBACK_REJECTED']);
    slotPaths.forEach((path, i) => writeFileSync(path, currentSlots[i]));
    currentSlots[0][50] ^= 1;
    writeFileSync(slotPaths[0], currentSlots[0]);
    await runGuest(xenia, dir, journal, ['CG_XENIA_JOURNAL_STORAGE_TAMPER_REJECTED']);

    const isolatedXenia = join(dir, 'xenia_canary.exe');
    const pluginHost = join(dir, 'host-do-not-install.xex');
    copyFileSync(xenia, isolatedXenia);
    copyFileSync(join(buildDir, 'xenia-only-do-not-install.xex'), pluginHost);
    const hostLog = await runGuest(isolatedXenia, dir, pluginHost,
      ['CG_XENIA_CODEC_SMOKE_PASS', 'CG_XENIA_METER_MEMORY_PASS']);
    const hash = /Module Hash: ([0-9A-F]{16})/.exec(hostLog)?.[1];
    if (!hash) throw new Error('Xenia did not report the plugin host module hash');
    const pluginDir = join(dir, 'plugins', '43474731');
    mkdirSync(pluginDir, { recursive: true });
    copyFileSync(join(buildDir, 'pin-plugin-do-not-install.xex'), join(pluginDir, 'pin-plugin.xex'));
    writeFileSync(join(pluginDir, 'plugins.toml'), [
      'title_name = "ConsoleGate Xenia smoke"', 'title_id = "43474731"', '[[plugin]]',
      'name = "Offline PIN test"', 'file = "pin-plugin.xex"', `hash = "${hash}"`,
      'desc = "Emulator-only test"', 'is_enabled = true', '',
    ].join('\n'));
    await runGuest(isolatedXenia, dir, pluginHost, ['CG_XENIA_PLUGIN_PIN_PASS'], ['--allow_plugins=true']);
    copyFileSync(join(buildDir, 'xenia-plugin-do-not-install.xex'), join(pluginDir, 'pin-plugin.xex'));
    await runGuest(isolatedXenia, dir, pluginHost, ['CG_XENIA_PLUGIN_METER_PASS'], ['--allow_plugins=true']);
    console.log('Xenia PIN, journaled sessions, prepaid usage, plugin threads, restart, and corruption checks passed');
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
}

main().catch((error: unknown) => { console.error(error); process.exitCode = 1; });
