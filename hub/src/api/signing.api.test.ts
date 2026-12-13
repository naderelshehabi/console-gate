import { test } from 'node:test';
import assert from 'node:assert/strict';
import { makeHarness, pairAgent } from '../testutil';
import { sign, signResponse } from '../auth/signing';

/** Build the signing headers for a request body. */
function signHeaders(signingKey: string, method: string, path: string, body: unknown, ts: number, nonce: string) {
  const raw = body === undefined ? '' : JSON.stringify(body);
  return {
    'x-cg-nonce': nonce,
    'x-cg-ts': String(ts),
    'x-cg-sig': sign(signingKey, method, path, raw, nonce, ts),
  };
}

test('PHASE6: a correctly signed agent request is accepted', async () => {
  const h = await makeHarness();
  try {
    const { token, signingKey } = await pairAgent(h);
    assert.ok(signingKey, 'agent received a signing key');
    const body = { minutesUsedDelta: 0 };
    const ts = h.hub.time.now();
    const headers = signHeaders(signingKey, 'POST', '/api/v1/agent/poll', body, ts, 'sig-nonce-1');
    const res = await h.request('POST', '/api/v1/agent/poll', { token, body, headers });
    assert.equal(res.status, 200);
  } finally {
    await h.close();
  }
});

test('signed agent responses bind the request, HTTP status and exact response body', async () => {
  const h = await makeHarness();
  try {
    const { token, signingKey } = await pairAgent(h);
    const path = '/api/v1/agent/poll';
    const body = { minutesUsedDelta: 0 };
    const raw = JSON.stringify(body);
    const ts = String(h.hub.time.now());
    const nonce = 'response-test-1';
    const headers = {
      ...signHeaders(signingKey, 'POST', path, body, Number(ts), nonce),
      authorization: `Bearer ${token}`,
      'content-type': 'application/json',
    };
    const response = await fetch(h.baseUrl + path, { method: 'POST', headers, body: raw });
    const responseBody = await response.text();
    const mac = response.headers.get('x-cg-response-sig');
    assert.equal(response.status, 200);
    assert.equal(mac, signResponse(signingKey, 'POST', path, raw, nonce, ts, 200, responseBody));
    assert.notEqual(mac, signResponse(signingKey, 'POST', path, raw, `${nonce}-other`, ts, 200, responseBody));
    assert.notEqual(mac, signResponse(signingKey, 'POST', path, raw, nonce, ts, 201, responseBody));
    assert.notEqual(mac, signResponse(signingKey, 'POST', path, raw, nonce, ts, 200, `${responseBody} `));

    const invalidBody = { minutesUsedDelta: -1 };
    const errorNonce = 'response-test-2';
    const errorResponse = await fetch(h.baseUrl + path, {
      method: 'POST',
      headers: {
        ...signHeaders(signingKey, 'POST', path, invalidBody, Number(ts), errorNonce),
        authorization: `Bearer ${token}`, 'content-type': 'application/json',
      },
      body: JSON.stringify(invalidBody),
    });
    const errorBody = await errorResponse.text();
    assert.equal(errorResponse.status, 400);
    assert.equal(errorResponse.headers.get('x-cg-response-sig'),
      signResponse(signingKey, 'POST', path, JSON.stringify(invalidBody), errorNonce, ts, 400, errorBody));

    const rejected = await fetch(h.baseUrl + path, { method: 'POST', headers, body: raw });
    assert.equal(rejected.status, 401);
    assert.equal(rejected.headers.get('x-cg-response-sig'), null);
    const unsigned = await fetch(h.baseUrl + path, {
      method: 'POST', headers: { authorization: `Bearer ${token}`, 'content-type': 'application/json' }, body: raw,
    });
    assert.equal(unsigned.status, 200);
    assert.equal(unsigned.headers.get('x-cg-response-sig'), null);
  } finally {
    await h.close();
  }
});

test('PHASE6: tampered body / bad signature / replay / stale ts are rejected', async () => {
  const h = await makeHarness();
  try {
    const { token, signingKey } = await pairAgent(h);
    const path = '/api/v1/agent/poll';
    const ts = h.hub.time.now();

    // Sign for one body but send a different body -> bad signature.
    const headersForA = signHeaders(signingKey, 'POST', path, { minutesUsedDelta: 0 }, ts, 'n-tamper');
    const tampered = await h.request('POST', path, { token, body: { minutesUsedDelta: 99 }, headers: headersForA });
    assert.equal(tampered.status, 401);

    // Valid signed request, then replay the exact same nonce -> rejected.
    const body = { minutesUsedDelta: 0 };
    const h2 = signHeaders(signingKey, 'POST', path, body, ts, 'n-replay');
    assert.equal((await h.request('POST', path, { token, body, headers: h2 })).status, 200);
    assert.equal((await h.request('POST', path, { token, body, headers: h2 })).status, 401); // replay

    // Stale timestamp -> rejected.
    const staleTs = ts - 10 * 60 * 1000;
    const h3 = signHeaders(signingKey, 'POST', path, body, staleTs, 'n-stale');
    assert.equal((await h.request('POST', path, { token, body, headers: h3 })).status, 401);
  } finally {
    await h.close();
  }
});

test('PHASE6: enforceAgentSigning rejects unsigned agent requests', async () => {
  const h = await makeHarness({});
  try {
    // Flip enforcement on for this Hub instance.
    (h.hub.config as { enforceAgentSigning: boolean }).enforceAgentSigning = true;
    const { token, signingKey } = await pairAgent(h);

    // Unsigned -> rejected.
    const unsigned = await h.request('POST', '/api/v1/agent/poll', { token, body: { minutesUsedDelta: 0 } });
    assert.equal(unsigned.status, 401);

    // Signed -> accepted.
    const ts = h.hub.time.now();
    const headers = signHeaders(signingKey, 'POST', '/api/v1/agent/poll', { minutesUsedDelta: 0 }, ts, 'enf-1');
    const signed = await h.request('POST', '/api/v1/agent/poll', { token, body: { minutesUsedDelta: 0 }, headers });
    assert.equal(signed.status, 200);
  } finally {
    await h.close();
  }
});

test('clock bootstrap requires a signed fresh challenge and trustworthy Hub time', async () => {
  const h = await makeHarness();
  try {
    const { token, consoleId, signingKey } = await pairAgent(h);
    const path = '/api/v1/agent/time';
    const body = {};
    const nonce = '0123456789abcdef0123456789abcdef';
    const headers = signHeaders(signingKey, 'POST', path, body, 0, nonce);
    const response = await fetch(h.baseUrl + path, {
      method: 'POST',
      headers: { ...headers, authorization: `Bearer ${token}`, 'content-type': 'application/json' },
      body: JSON.stringify(body),
    });
    const raw = await response.text();
    assert.equal(response.status, 200);
    assert.equal(JSON.parse(raw).utcMs, h.hub.time.now());
    assert.equal(response.headers.get('x-cg-response-sig'),
      signResponse(signingKey, 'POST', path, '{}', nonce, '0', 200, raw));
    assert.equal((await h.request('POST', path, { token, body, headers })).status, 401);
    assert.equal((await h.request('POST', path, { token, body })).status, 401);
    const badNonce = signHeaders(signingKey, 'POST', path, body, 0, 'not-a-random-challenge');
    assert.equal((await h.request('POST', path, { token, body, headers: badNonce })).status, 401);
    const badTime = signHeaders(signingKey, 'POST', path, body, h.hub.time.now(), 'abcdef0123456789abcdef0123456789');
    assert.equal((await h.request('POST', path, { token, body, headers: badTime })).status, 401);
    await h.hub.store.upsertQuota({
      consoleId, date: '2024-01-03', quotaTotalMin: 120, minutesUsed: 0,
      highWaterUtc: h.hub.time.now() + 60_000, updatedAt: h.hub.time.now(),
    });
    const rollback = signHeaders(signingKey, 'POST', path, body, 0, 'abcdef0123456789abcdef0123456789');
    assert.equal((await h.request('POST', path, { token, body, headers: rollback })).status, 503);
  } finally {
    await h.close();
  }
});
