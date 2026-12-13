import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeHarness, pairAgent } from '../testutil';

/**
 * Contract test: the fields the native agent's parser (agent-core/src/cg_proto.c)
 * reads out of a /agent/poll response MUST keep their names and types. If the Hub
 * drifts, this fails and warns us before the C agent breaks in the field.
 */
test('agent poll response matches the cg_proto contract', async () => {
  const h = await makeHarness();
  try {
    const { token } = await pairAgent(h);
    const res = await h.request('POST', '/api/v1/agent/poll', { token, body: { minutesUsedDelta: 115 } });
    assert.equal(res.status, 200);
    const j = res.json;

    // effective.*
    assert.equal(typeof j.effective.state, 'string');
    assert.ok(['ALLOWED', 'WARNING', 'GRACE', 'LOCKED'].includes(j.effective.state));
    assert.equal(typeof j.effective.reason, 'string');
    assert.equal(typeof j.effective.secondsToNextBoundary, 'number');
    assert.equal(typeof j.effective.quotaRemainingMin, 'number');
    assert.ok(['soft', 'hard'].includes(j.effective.enforcement));
    assert.equal(typeof j.effective.graceSeconds, 'number');
    assert.ok(Array.isArray(j.effective.warnThresholdsMin));
    j.effective.warnThresholdsMin.forEach((n: unknown) => assert.equal(typeof n, 'number'));

    // authoritative.*
    assert.equal(typeof j.authoritative.utcMs, 'number');
    assert.equal(typeof j.authoritative.source, 'string');

    // commands[] = { id, type }
    assert.ok(Array.isArray(j.commands));
  } finally {
    await h.close();
  }
});

test('queued command exposes id + type for the native ack path', async () => {
  const h = await makeHarness();
  try {
    const { token, consoleId } = await pairAgent(h, '4242');
    await h.request('POST', `/api/v1/consoles/${consoleId}/lock`, { token, pin: '4242', body: {} });
    const res = await h.request('POST', '/api/v1/agent/poll', { token, body: {} });
    const cmd = res.json.commands[0];
    assert.ok(cmd);
    assert.equal(typeof cmd.id, 'string');
    assert.equal(typeof cmd.type, 'string');
    assert.equal(cmd.type, 'LOCK_NOW');
  } finally {
    await h.close();
  }
});

test('agent poll uses an unchunked response and drains bounded command batches', async () => {
  const h = await makeHarness();
  try {
    const { token, consoleId } = await pairAgent(h);
    const flags = await h.request('PUT', `/api/v1/flags/${consoleId}`, {
      token, pin: '4242', body: { warnThresholdsMin: Array(8).fill(1440) },
    });
    assert.equal(flags.status, 200);
    for (let i = 0; i < 12; i++) await h.hub.control.grantBonus(consoleId, 1440, 'test');

    const response = await fetch(`${h.baseUrl}/api/v1/agent/poll`, {
      method: 'POST',
      headers: { authorization: `Bearer ${token}`, 'content-type': 'application/json' },
      body: '{}',
    });

    const text = await response.text();
    assert.equal(response.status, 200);
    assert.equal(response.headers.get('transfer-encoding'), null);
    assert.equal(Number(response.headers.get('content-length')), Buffer.byteLength(text));
    assert.ok(Buffer.byteLength(text) < 2048);
    const first = JSON.parse(text);
    assert.equal(first.commands.length, 8);

    for (const command of first.commands) {
      const ack = await h.request('POST', '/api/v1/agent/command/ack', {
        token, body: { commandId: command.id },
      });
      assert.equal(ack.status, 200);
    }
    const second = await h.request('POST', '/api/v1/agent/poll', { token, body: {} });
    assert.equal(second.json.commands.length, 4);
    assert.ok(second.json.commands.every((command: { id: string }) =>
      !first.commands.some((previous: { id: string }) => previous.id === command.id)));
  } finally {
    await h.close();
  }
});

test('warning thresholds must fit the native agent capacity', async () => {
  const h = await makeHarness();
  try {
    const { token, consoleId } = await pairAgent(h);
    const response = await h.request('PUT', `/api/v1/flags/${consoleId}`, {
      token, pin: '4242', body: { warnThresholdsMin: Array(9).fill(5) },
    });
    assert.equal(response.status, 400);
  } finally {
    await h.close();
  }
});
