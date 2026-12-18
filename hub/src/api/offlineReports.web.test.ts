import { readFileSync } from 'node:fs';
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { createContext, runInContext } from 'node:vm';
import { makeHarness, pairAgent } from '../testutil';

class Element {
  value = '';
  hidden = false;
  children: Element[] = [];
  private text = '';

  set textContent(value: string) { this.text = value; this.children = []; }
  get textContent(): string { return this.text + this.children.map((c) => c.textContent).join(''); }
  set innerHTML(_value: string) { this.text = ''; this.children = []; }
  appendChild(child: Element) { this.children.push(child); return child; }
  addEventListener() {}
}

test('offline report view uses PIN authentication, distinguishes receipt time and surfaces errors', async () => {
  const h = await makeHarness();
  try {
    const { consoleId } = await pairAgent(h);
    const login = await h.request('POST', '/api/v1/web/login', { body: { pin: '4242' } });
    const device = h.hub.store.listDevices().find((d) => d.consoleId === consoleId);
    assert.ok(device);
    const reportId = 'c0d13499-7f10-47a5-9d0b-aee180e913c4';

    const elements = new Map<string, Element>();
    const element = (id: string) => {
      if (!elements.has(id)) elements.set(id, new Element());
      return elements.get(id)!;
    };
    let fail = false;
    let waitForUsage: Promise<void> | undefined;
    const context = createContext({
      document: {
        getElementById: element,
        createElement: () => new Element(),
        querySelectorAll: () => [],
      },
      localStorage: { getItem: () => null, setItem() {}, removeItem() {} },
      fetch: async (path: string, options: RequestInit) => {
        if (path.endsWith('/usage-reports') && waitForUsage) await waitForUsage;
        if (fail && path.endsWith('/offline-overrides')) {
          return new Response(JSON.stringify({ error: 'store unavailable' }), { status: 503 });
        }
        return fetch(h.baseUrl + path, options);
      },
      setTimeout: () => 0,
      clearTimeout() {},
    });
    const source = readFileSync(new URL('../../web/app.js', import.meta.url), 'utf8');
    type App = {
      state: { token: string | null; pinSession: string | null };
      loadOfflineReports: () => Promise<void>;
    };
    const app: App = runInContext(source + '\n({ state, loadOfflineReports })', context);
    app.state.token = login.json.deviceToken;
    app.state.pinSession = login.json.pinSession;
    element('offline-console').value = consoleId;
    await app.loadOfflineReports();
    const out = element('offline-reports');
    assert.match(out.textContent, /No usage reports received/);
    assert.match(out.textContent, /No offline authorizations received/);

    await h.hub.store.recordUsageReport({
      consoleId, deviceId: device.id, reportId, minutes: 5, receivedAt: h.clock.wallNow(),
      allocations: null, resolvedAt: null, resolvedBy: null, resolutionNote: null,
    });
    await h.hub.store.recordOfflineOverride({
      consoleId, deviceId: device.id, overrideId: reportId, durationMinutes: 30, receivedAt: h.clock.wallNow(),
    });
    await app.loadOfflineReports();
    assert.match(out.textContent, /5 min; date unverified; received by Hub/);
    assert.match(out.textContent, /30 min authorized; received by Hub/);
    assert.match(out.textContent, new RegExp(reportId));

    fail = true;
    await app.loadOfflineReports();
    assert.match(out.textContent, /Could not load offline reports: store unavailable/);
    assert.doesNotMatch(out.textContent, /No usage reports received/);
    fail = false;

    let release!: () => void;
    waitForUsage = new Promise<void>((resolve) => { release = resolve; });
    const pending = app.loadOfflineReports();
    element('offline-console').value = '';
    await app.loadOfflineReports();
    release();
    await pending;
    assert.equal(out.textContent, 'No console selected.');

    waitForUsage = undefined;
    element('offline-console').value = consoleId;
    app.state.pinSession = 'expired';
    await app.loadOfflineReports();
    assert.equal(app.state.token, null);
    assert.equal(element('auth').hidden, false);
  } finally {
    await h.close();
  }
});
