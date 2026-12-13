import { test } from 'node:test';
import assert from 'node:assert/strict';
import { mkdirSync, mkdtempSync, readFileSync, rmdirSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { FileStore } from './fileStore';
import type { Console, UsageReport } from '../types';

function tmp(): string {
  return mkdtempSync(join(tmpdir(), 'cg-store-'));
}

test('seeds a default schedule and a hub id', () => {
  const dir = tmp();
  try {
    const s = FileStore.open(dir, 'UTC');
    assert.ok(s.getHubId());
    const def = s.getDefaultSchedule();
    assert.equal(def.consoleId, null);
    assert.equal(def.days.mon.quotaMin, 120);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});

test('upsert/get console persists across reopen', async () => {
  const dir = tmp();
  try {
    const s = FileStore.open(dir, 'UTC');
    const c: Console = {
      id: 'c1',
      kind: 'wii',
      name: 'Living Room',
      pairedAt: 1,
      lastSeen: null,
      agentVersion: null,
      fwNotes: null,
    };
    await s.upsertConsole(c);
    const reopened = FileStore.open(dir, 'UTC');
    assert.deepEqual(reopened.getConsole('c1'), c);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});

test('secret is stable across reopen', () => {
  const dir = tmp();
  try {
    const a = FileStore.open(dir).getSecret().toString('hex');
    const b = FileStore.open(dir).getSecret().toString('hex');
    assert.equal(a, b);
    assert.equal(Buffer.from(a, 'hex').length, 32);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});

test('device lookup by token hash', async () => {
  const dir = tmp();
  try {
    const s = FileStore.open(dir);
    await s.upsertDevice({
      id: 'd1',
      kind: 'android',
      name: 'phone',
      consoleId: null,
      tokenHash: 'abc',
      signingKey: null,
      pushToken: null,
      pairedAt: 1,
      lastSeen: null,
    });
    assert.equal(s.getDeviceByTokenHash('abc')?.id, 'd1');
    assert.equal(s.getDeviceByTokenHash('nope'), undefined);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});

test('serialized writes do not corrupt the file under concurrency', async () => {
  const dir = tmp();
  try {
    const s = FileStore.open(dir);
    const writes: Promise<void>[] = [];
    for (let i = 0; i < 50; i++) {
      writes.push(
        s.addGrant({
          id: `g${i}`,
          consoleId: 'c1',
          minutes: i,
          date: '2024-01-03',
          grantedBy: 'test',
          createdAt: i,
          expires: 9_999_999_999_999,
        }),
      );
    }
    await Promise.all(writes);
    const reopened = FileStore.open(dir);
    assert.equal(reopened.listGrants('c1', '2024-01-03').length, 50);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});

test('a failed snapshot stays invisible and subsequent writes can recover', async () => {
  const dir = tmp();
  try {
    const s = FileStore.open(dir);
    const consoleRecord: Console = {
      id: 'c1', kind: 'xbox360', name: 'Xbox', pairedAt: 1,
      lastSeen: null, agentVersion: null, fwNotes: null,
    };
    const tempPath = join(dir, 'state.json.tmp');
    mkdirSync(tempPath);
    await assert.rejects(s.upsertConsole(consoleRecord));
    assert.equal(s.getConsole('c1'), undefined);
    assert.equal(FileStore.open(dir).getConsole('c1'), undefined);
    rmdirSync(tempPath);
    await s.upsertConsole({ ...consoleRecord, name: 'Recovered' });
    assert.equal(s.getConsole('c1')?.name, 'Recovered');
    assert.equal(FileStore.open(dir).getConsole('c1')?.name, 'Recovered');
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});

test('usage receipts survive reopen and failed writes are not acknowledged', async () => {
  const dir = tmp();
  try {
    const store = FileStore.open(dir);
    const report: UsageReport = {
      consoleId: 'c1', deviceId: 'd1', reportId: 'c0d13499-7f10-47a5-9d0b-aee180e913c4',
      minutes: 5, receivedAt: 1, allocations: null, resolvedAt: null, resolvedBy: null, resolutionNote: null,
    };
    const tempPath = join(dir, 'state.json.tmp');
    mkdirSync(tempPath);
    await assert.rejects(store.recordUsageReport(report));
    assert.equal(store.listUsageReports('c1').length, 0);
    rmdirSync(tempPath);
    assert.equal(await store.recordUsageReport(report), 'created');
    const reopened = FileStore.open(dir);
    assert.equal(await reopened.recordUsageReport({ ...report, receivedAt: 2 }), 'duplicate');
    assert.equal(await reopened.recordUsageReport({ ...report, minutes: 6 }), 'conflict');
    assert.equal(reopened.listUsageReports('c1').length, 1);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});

test('offline override writes fail closed and reject ledger rollback', async () => {
  const dir = tmp();
  try {
    const store = FileStore.open(dir);
    const before = store.exportState();
    const record = {
      consoleId: 'c1', deviceId: 'd1', overrideId: 'c0d13499-7f10-47a5-9d0b-aee180e913c4',
      durationMinutes: 15 as const, receivedAt: 1,
    };
    const tempPath = join(dir, 'state.json.tmp');
    mkdirSync(tempPath);
    await assert.rejects(store.recordOfflineOverride(record));
    assert.deepEqual(store.listOfflineOverrides('c1'), []);
    assert.deepEqual(FileStore.open(dir).listOfflineOverrides('c1'), []);
    rmdirSync(tempPath);
    assert.equal(await store.recordOfflineOverride(record), 'created');
    assert.equal(await store.recordOfflineOverride({ ...record, receivedAt: 2 }), 'duplicate');
    assert.equal(await store.recordOfflineOverride({ ...record, deviceId: 'd2' }), 'conflict');
    await assert.rejects(store.importState(before), /roll back the offline override ledger/);
    assert.deepEqual(FileStore.open(dir).listOfflineOverrides('c1'), [record]);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});

test('snapshot import requires newly resolved usage to be included in quota', async () => {
  const primaryDir = tmp();
  const standbyDir = tmp();
  try {
    const primary = FileStore.open(primaryDir);
    const standby = FileStore.open(standbyDir);
    const report: UsageReport = {
      consoleId: 'c1', deviceId: 'd1', reportId: 'c0d13499-7f10-47a5-9d0b-aee180e913c4',
      minutes: 5, receivedAt: 1, allocations: null, resolvedAt: null, resolvedBy: null, resolutionNote: null,
    };
    await primary.recordUsageReport(report);
    await standby.importState(primary.exportState());
    const allocation = [{ date: '2024-01-03', minutes: 5 }];
    const seed = [{
      consoleId: 'c1', date: '2024-01-03', quotaTotalMin: 120, minutesUsed: 0, highWaterUtc: 2, updatedAt: 2,
    }];
    assert.equal(await primary.resolveUsageReport('c1', report.reportId, allocation, seed, 'parent', 'verified', 2),
      'resolved');
    const invalid = primary.exportState() as { quotaStates: Array<{ minutesUsed: number }> };
    invalid.quotaStates[0]!.minutesUsed = 0;
    await assert.rejects(standby.importState(invalid), /roll back quota accounting/);
    const duplicated = primary.exportState() as { quotaStates: Array<{ minutesUsed: number }> };
    duplicated.quotaStates.unshift({ ...duplicated.quotaStates[0]!, minutesUsed: 0 });
    await assert.rejects(standby.importState(duplicated), /duplicate quota state/);
    assert.equal(standby.listUsageReports('c1')[0]?.allocations, null);
    await standby.importState(primary.exportState());
    assert.equal(standby.getQuota('c1', '2024-01-03')?.minutesUsed, 5);
  } finally {
    rmSync(primaryDir, { recursive: true, force: true });
    rmSync(standbyDir, { recursive: true, force: true });
  }
});

test('reopening rejects quota rows that contradict retained usage receipts', async () => {
  const dir = tmp();
  try {
    const store = FileStore.open(dir);
    const report: UsageReport = {
      consoleId: 'c1', deviceId: 'd1', reportId: 'c0d13499-7f10-47a5-9d0b-aee180e913c4',
      minutes: 5, receivedAt: 1, allocations: null, resolvedAt: null, resolvedBy: null, resolutionNote: null,
    };
    await store.recordUsageReport(report);
    await store.resolveUsageReport('c1', report.reportId, [{ date: '2024-01-03', minutes: 5 }], [{
      consoleId: 'c1', date: '2024-01-03', quotaTotalMin: 120, minutesUsed: 0, highWaterUtc: 2, updatedAt: 2,
    }], 'parent', 'attested', 2);
    const path = join(dir, 'state.json');
    const saved = readFileSync(path, 'utf8');
    const corrupt = JSON.parse(saved) as { quotaStates: Array<{ minutesUsed: number }> };
    corrupt.quotaStates[0]!.minutesUsed = 0;
    writeFileSync(path, JSON.stringify(corrupt));
    assert.throws(() => FileStore.open(dir), /roll back quota accounting/);
    corrupt.quotaStates.push({ ...corrupt.quotaStates[0]!, minutesUsed: 5 });
    writeFileSync(path, JSON.stringify(corrupt));
    assert.throws(() => FileStore.open(dir), /duplicate quota state/);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});
