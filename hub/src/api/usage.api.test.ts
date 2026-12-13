import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeHarness, pairAgent } from '../testutil';
import { sign } from '../auth/signing';
import { FileStore } from '../store/fileStore';

const REPORT = 'c0d13499-7f10-47a5-9d0b-aee180e913c4';

test('usage reports remain locked without verifiable date evidence', async () => {
  const h = await makeHarness();
  try {
    const { token, consoleId, signingKey } = await pairAgent(h);
    const snapshotBeforeReport = h.hub.store.exportState();
    const path = '/api/v1/agent/usage';
    const report = { reportId: REPORT, minutes: 5 };
    let nonce = 0;
    const send = (payload: typeof report) => {
      const ts = String(h.hub.time.now());
      const id = `usage-test-${++nonce}`;
      return h.request('POST', path, {
        token, body: payload, headers: {
          'x-cg-nonce': id, 'x-cg-ts': ts,
          'x-cg-sig': sign(signingKey, 'POST', path, JSON.stringify(payload), id, ts),
        },
      });
    };

    assert.equal((await h.request('POST', path, { token, body: report })).status, 401);
    const results = await Promise.all(Array.from({ length: 10 }, () => send(report)));
    assert.ok(results.every((res) => res.status === 200 && res.json.status === 'unresolved'));
    assert.equal((await send({ ...report, minutes: 6 })).status, 409);
    assert.equal(FileStore.open(h.dataDir).listUsageReports(consoleId).length, 1);
    await assert.rejects(h.hub.store.importState(snapshotBeforeReport), /roll back the usage report ledger/);

    const poll = await h.request('POST', '/api/v1/agent/poll', { token, body: {} });
    assert.equal(poll.json.effective.state, 'LOCKED');
    assert.equal(poll.json.effective.reason, 'usage-unresolved');
    const reportPath = `/api/v1/consoles/${consoleId}/usage-reports`;
    assert.equal((await h.request('GET', reportPath, { token })).status, 403);
    const listed = await h.request('GET', reportPath, { token, pin: '4242' });
    assert.equal(listed.json.reports[0].minutes, 5);

    const resolvePath = `${reportPath}/${REPORT}/resolve`;
    const allocation = {
      allocations: [{ date: '2024-01-03', minutes: 3 }, { date: '2024-01-02', minutes: 2 }],
      note: 'Parent verified the session dates',
    };
    assert.equal((await h.request('POST', resolvePath, { token, body: allocation })).status, 403);
    const attempt = await h.request('POST', resolvePath, { token, pin: '4242', body: allocation });
    assert.equal(attempt.status, 503);
    assert.equal(FileStore.open(h.dataDir).listUsageReports(consoleId)[0]?.allocations, null);

    // Older snapshots can contain parent-attested allocations; they are not proof.
    const schedule = h.hub.enforcement.effectiveSchedule(consoleId);
    assert.equal(await h.hub.quota.resolveUsageReport(
      consoleId, schedule, REPORT, allocation.allocations, 'parent', allocation.note, h.hub.time.now(),
    ), 'resolved');
    assert.equal((await send(report)).json.status, 'unresolved');
    const locked = await h.request('POST', '/api/v1/agent/poll', { token, body: {} });
    assert.equal(locked.json.effective.reason, 'usage-unresolved');
  } finally {
    await h.close();
  }
});

test('offline override records are signed, idempotent and retained across reopen and import', async () => {
  const h = await makeHarness();
  try {
    const { token, consoleId, signingKey } = await pairAgent(h);
    const before = h.hub.store.exportState();
    const path = '/api/v1/agent/offline-override';
    const record = { overrideId: REPORT, durationMinutes: 15 };
    let nonce = 0;
    const send = (payload: object) => {
      const ts = String(h.hub.time.now());
      const id = `override-test-${++nonce}`;
      return h.request('POST', path, {
        token, body: payload, headers: {
          'x-cg-nonce': id, 'x-cg-ts': ts,
          'x-cg-sig': sign(signingKey, 'POST', path, JSON.stringify(payload), id, ts),
        },
      });
    };
    assert.equal((await h.request('POST', path, { token, body: record })).status, 401);
    assert.equal((await send({ ...record, durationMinutes: 20 })).status, 400);
    assert.equal((await send({ ...record, occurredAt: 123 })).status, 400);
    assert.equal((await send({ ...record, overrideId: REPORT.toUpperCase() })).status, 400);
    const results = await Promise.all(Array.from({ length: 10 }, () => send(record)));
    assert.ok(results.every((res) => res.status === 200 && res.json.status === 'retained'));
    assert.equal((await send({ ...record, durationMinutes: 30 })).status, 409);
    const retained = FileStore.open(h.dataDir).listOfflineOverrides(consoleId);
    assert.equal(retained.length, 1);
    assert.equal(retained[0]?.durationMinutes, 15);
    await assert.rejects(h.hub.store.importState(before), /roll back the offline override ledger/);
    const listPath = `/api/v1/consoles/${consoleId}/offline-overrides`;
    assert.equal((await h.request('GET', listPath, { token })).status, 403);
    const listed = await h.request('GET', listPath, { token, pin: '4242' });
    assert.equal(listed.json.overrides.length, 1);
    assert.equal(listed.json.overrides[0].overrideId, REPORT);
  } finally {
    await h.close();
  }
});
