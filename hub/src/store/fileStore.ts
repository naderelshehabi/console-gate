import { mkdirSync, readFileSync, writeFileSync, renameSync, existsSync } from 'node:fs';
import { join } from 'node:path';
import { randomBytes } from 'node:crypto';
import type { Store } from './store';
import { uuid } from '../util/ids';
import { parseOfflineOverrides, parseUsageQuotaStates, parseUsageReports } from '../quota/usageSchema';
import { WEEKDAYS } from '../types';
import type {
  Console,
  Schedule,
  DaySchedule,
  Flags,
  Grant,
  QuotaState,
  UsageAllocation,
  UsageReport,
  OfflineOverride,
  Session,
  Device,
  Command,
  MoreTimeRequest,
  PinRecord,
  RequestStatus,
  Weekday,
} from '../types';

interface StateDoc {
  version: 1;
  hubId: string;
  pin: PinRecord | null;
  consoles: Console[];
  schedules: Schedule[];
  flags: Flags[];
  grants: Grant[];
  quotaStates: QuotaState[];
  usageReports: UsageReport[];
  offlineOverrides: OfflineOverride[];
  sessions: Session[];
  devices: Device[];
  commands: Command[];
  requests: MoreTimeRequest[];
}

function validateUsageSnapshot(current: StateDoc, incomingReports: UsageReport[], incomingQuota: QuotaState[]): void {
  incomingQuota = parseUsageQuotaStates(incomingQuota);
  const key = (consoleId: string, id: string) => JSON.stringify([consoleId, id]);
  const oldReports = new Map(current.usageReports.map((r) => [key(r.consoleId, r.reportId), r]));
  const newReports = new Map(incomingReports.map((r) => [key(r.consoleId, r.reportId), r]));
  const increments = new Map<string, number>();
  for (const previous of current.usageReports) {
    const next = newReports.get(key(previous.consoleId, previous.reportId));
    if (!next || next.deviceId !== previous.deviceId || next.minutes !== previous.minutes ||
        next.receivedAt !== previous.receivedAt ||
        (previous.allocations !== null &&
         (JSON.stringify(next.allocations) !== JSON.stringify(previous.allocations) ||
          next.resolvedAt !== previous.resolvedAt || next.resolvedBy !== previous.resolvedBy ||
          next.resolutionNote !== previous.resolutionNote))) {
      throw new Error('snapshot would roll back the usage report ledger');
    }
  }
  for (const next of incomingReports) {
    const previous = oldReports.get(key(next.consoleId, next.reportId));
    if (next.allocations !== null && (!previous || previous.allocations === null)) {
      for (const allocation of next.allocations) {
        const quotaKey = key(next.consoleId, allocation.date);
        increments.set(quotaKey, (increments.get(quotaKey) ?? 0) + allocation.minutes);
      }
    }
  }
  const currentQuota = new Map(current.quotaStates.map((q) => [key(q.consoleId, q.date), q]));
  const nextQuota = new Map(incomingQuota.map((q) => [key(q.consoleId, q.date), q]));
  for (const quotaKey of new Set([...currentQuota.keys(), ...increments.keys()])) {
    const previous = currentQuota.get(quotaKey);
    const next = nextQuota.get(quotaKey);
    if (!next || !Number.isFinite(next.minutesUsed) ||
        next.minutesUsed < (previous?.minutesUsed ?? 0) + (increments.get(quotaKey) ?? 0) ||
        !Number.isFinite(next.highWaterUtc) || next.highWaterUtc < (previous?.highWaterUtc ?? 0)) {
      throw new Error('snapshot would roll back quota accounting');
    }
  }
}

function defaultDays(): Record<Weekday, DaySchedule> {
  const day: DaySchedule = { windows: [{ start: '08:00', end: '21:00' }], quotaMin: 120 };
  const out = {} as Record<Weekday, DaySchedule>;
  for (const d of WEEKDAYS) out[d] = { windows: day.windows.map((w) => ({ ...w })), quotaMin: day.quotaMin };
  return out;
}

/**
 * File-backed Store. Holds all state (except the append-only event log) in a
 * single JSON document persisted atomically (temp file + rename). Writes are
 * serialized through a promise chain. A mutation becomes visible in memory only
 * after its snapshot has been written and renamed. Appropriate for a Hub
 * managing a handful of consoles; the {@link Store} interface lets a SQLite
 * backend replace it later.
 */
export class FileStore implements Store {
  private doc: StateDoc;
  private readonly statePath: string;
  private readonly secretPath: string;
  private readonly secret: Buffer;
  private writeChain: Promise<void> = Promise.resolve();

  private constructor(dataDir: string, doc: StateDoc, secret: Buffer) {
    this.statePath = join(dataDir, 'state.json');
    this.secretPath = join(dataDir, 'hub.secret');
    this.doc = doc;
    this.secret = secret;
  }

  static open(dataDir: string, tz = 'UTC'): FileStore {
    mkdirSync(dataDir, { recursive: true });
    const statePath = join(dataDir, 'state.json');
    const secretPath = join(dataDir, 'hub.secret');

    let secret: Buffer;
    if (existsSync(secretPath)) {
      secret = Buffer.from(readFileSync(secretPath, 'utf8').trim(), 'hex');
    } else {
      secret = randomBytes(32);
      writeFileSync(secretPath, secret.toString('hex'), { mode: 0o600 });
    }

    let doc: StateDoc;
    if (existsSync(statePath)) {
      doc = JSON.parse(readFileSync(statePath, 'utf8')) as StateDoc;
      doc.usageReports = parseUsageReports(doc.usageReports === undefined ? [] : doc.usageReports);
      doc.offlineOverrides = parseOfflineOverrides(doc.offlineOverrides === undefined ? [] : doc.offlineOverrides);
      if (doc.usageReports.length > 0) {
        validateUsageSnapshot({ ...doc, usageReports: [], quotaStates: [] }, doc.usageReports, doc.quotaStates);
      }
    } else {
      doc = {
        version: 1,
        hubId: uuid(),
        pin: null,
        consoles: [],
        schedules: [
          { consoleId: null, days: defaultDays(), tz, updatedAt: Date.now(), updatedBy: 'seed' },
        ],
        flags: [],
        grants: [],
        quotaStates: [],
        usageReports: [],
        offlineOverrides: [],
        sessions: [],
        devices: [],
        commands: [],
        requests: [],
      };
      writeFileSync(statePath, JSON.stringify(doc, null, 2));
    }
    return new FileStore(dataDir, doc, secret);
  }

  private mutate<T>(operation: (draft: StateDoc) => T): Promise<T> {
    const write = this.writeChain.then(() => {
      const draft = structuredClone(this.doc);
      const result = operation(draft);
      const committed = structuredClone(draft);
      const tmp = `${this.statePath}.tmp`;
      writeFileSync(tmp, JSON.stringify(committed, null, 2), { flush: true });
      renameSync(tmp, this.statePath);
      this.doc = committed;
      return result;
    });
    this.writeChain = write.then(() => undefined, () => undefined);
    return write;
  }

  // Meta -------------------------------------------------------------------
  getHubId(): string {
    return this.doc.hubId;
  }
  getPinRecord(): PinRecord | null {
    return this.doc.pin;
  }
  setPinRecord(rec: PinRecord): Promise<void> {
    return this.mutate((doc) => { doc.pin = rec; });
  }
  getSecret(): Buffer {
    return this.secret;
  }

  exportState(): unknown {
    // Deep copy; the secret/PIN are kept out of replication snapshots.
    const { pin: _pin, ...rest } = this.doc;
    return JSON.parse(JSON.stringify(rest));
  }

  async importState(doc: unknown): Promise<void> {
    const incoming = doc as Partial<StateDoc>;
    if (!incoming || incoming.version !== 1) throw new Error('incompatible snapshot');
    // Preserve this instance's identity, PIN, and secret; replace replicated data.
    await this.mutate((draft) => {
      draft.consoles = incoming.consoles ?? [];
      draft.schedules = incoming.schedules ?? draft.schedules;
      draft.flags = incoming.flags ?? [];
      draft.grants = incoming.grants ?? [];
      const reports = parseUsageReports(incoming.usageReports === undefined ? [] : incoming.usageReports);
      if (draft.usageReports.length > 0 || reports.length > 0) {
        if (!Array.isArray(incoming.quotaStates)) throw new Error('snapshot lacks quota accounting');
        validateUsageSnapshot(draft, reports, incoming.quotaStates);
      }
      draft.quotaStates = incoming.quotaStates ?? [];
      draft.usageReports = reports;
      const overrides = parseOfflineOverrides(incoming.offlineOverrides === undefined ? [] : incoming.offlineOverrides);
      for (const previous of draft.offlineOverrides) {
        const next = overrides.find((item) =>
          item.consoleId === previous.consoleId && item.overrideId === previous.overrideId);
        if (!next || next.deviceId !== previous.deviceId ||
            next.durationMinutes !== previous.durationMinutes || next.receivedAt !== previous.receivedAt) {
          throw new Error('snapshot would roll back the offline override ledger');
        }
      }
      draft.offlineOverrides = overrides;
      draft.sessions = incoming.sessions ?? [];
      draft.devices = incoming.devices ?? draft.devices;
      draft.commands = incoming.commands ?? [];
      draft.requests = incoming.requests ?? [];
    });
  }

  // Consoles ---------------------------------------------------------------
  getConsole(id: string): Console | undefined {
    return this.doc.consoles.find((c) => c.id === id);
  }
  listConsoles(): Console[] {
    return [...this.doc.consoles];
  }
  upsertConsole(c: Console): Promise<void> {
    return this.mutate((doc) => {
      const i = doc.consoles.findIndex((x) => x.id === c.id);
      if (i >= 0) doc.consoles[i] = c;
      else doc.consoles.push(c);
    });
  }

  // Schedules --------------------------------------------------------------
  getSchedule(consoleId: string): Schedule | undefined {
    return this.doc.schedules.find((s) => s.consoleId === consoleId);
  }
  getDefaultSchedule(): Schedule {
    const def = this.doc.schedules.find((s) => s.consoleId === null);
    if (!def) throw new Error('default schedule missing');
    return def;
  }
  upsertSchedule(s: Schedule): Promise<void> {
    return this.mutate((doc) => {
      const i = doc.schedules.findIndex((x) => x.consoleId === s.consoleId);
      if (i >= 0) doc.schedules[i] = s;
      else doc.schedules.push(s);
    });
  }

  // Flags ------------------------------------------------------------------
  getFlags(consoleId: string): Flags | undefined {
    return this.doc.flags.find((f) => f.consoleId === consoleId);
  }
  upsertFlags(f: Flags): Promise<void> {
    return this.mutate((doc) => {
      const i = doc.flags.findIndex((x) => x.consoleId === f.consoleId);
      if (i >= 0) doc.flags[i] = f;
      else doc.flags.push(f);
    });
  }

  // Grants -----------------------------------------------------------------
  listGrants(consoleId: string, date: string): Grant[] {
    return this.doc.grants.filter((g) => g.consoleId === consoleId && g.date === date);
  }
  addGrant(g: Grant): Promise<void> {
    return this.mutate((doc) => { doc.grants.push(g); });
  }

  // Quota ------------------------------------------------------------------
  getQuota(consoleId: string, date: string): QuotaState | undefined {
    return this.doc.quotaStates.find((q) => q.consoleId === consoleId && q.date === date);
  }
  listQuota(consoleId: string): QuotaState[] {
    return this.doc.quotaStates.filter((q) => q.consoleId === consoleId);
  }
  upsertQuota(q: QuotaState): Promise<void> {
    return this.mutate((doc) => {
      const i = doc.quotaStates.findIndex((x) => x.consoleId === q.consoleId && x.date === q.date);
      if (i >= 0) doc.quotaStates[i] = q;
      else doc.quotaStates.push(q);
    });
  }

  listUsageReports(consoleId: string): UsageReport[] {
    return structuredClone(this.doc.usageReports.filter((r) => r.consoleId === consoleId));
  }

  recordUsageReport(report: UsageReport): Promise<'created' | 'duplicate' | 'conflict'> {
    return this.mutate((doc) => {
      const previous = doc.usageReports.find((r) =>
        r.consoleId === report.consoleId && r.reportId === report.reportId);
      if (previous) {
        return previous.deviceId === report.deviceId && previous.minutes === report.minutes
          ? 'duplicate' : 'conflict';
      }
      doc.usageReports.push(report);
      return 'created';
    });
  }

  listOfflineOverrides(consoleId: string): OfflineOverride[] {
    return structuredClone(this.doc.offlineOverrides.filter((item) => item.consoleId === consoleId));
  }

  recordOfflineOverride(override: OfflineOverride): Promise<'created' | 'duplicate' | 'conflict'> {
    const [validated] = parseOfflineOverrides([override]);
    if (!validated) throw new Error('invalid offline override');
    return this.mutate((doc) => {
      const previous = doc.offlineOverrides.find((item) =>
        item.consoleId === validated.consoleId && item.overrideId === validated.overrideId);
      if (previous) {
        return previous.deviceId === validated.deviceId && previous.durationMinutes === validated.durationMinutes
          ? 'duplicate' : 'conflict';
      }
      doc.offlineOverrides.push(validated);
      return 'created';
    });
  }

  resolveUsageReport(
    consoleId: string, reportId: string, allocations: UsageAllocation[], seeds: QuotaState[],
    actor: string, note: string, now: number,
  ): Promise<'resolved' | 'duplicate' | 'conflict' | 'missing'> {
    return this.mutate((doc) => {
      const report = doc.usageReports.find((r) => r.consoleId === consoleId && r.reportId === reportId);
      if (!report) return 'missing';
      if (report.allocations !== null) {
        return JSON.stringify(report.allocations) === JSON.stringify(allocations) &&
          report.resolutionNote === note ? 'duplicate' : 'conflict';
      }
      if (allocations.reduce((sum, item) => sum + item.minutes, 0) !== report.minutes) return 'conflict';
      for (const allocation of allocations) {
        let q = doc.quotaStates.find((item) => item.consoleId === consoleId && item.date === allocation.date);
        if (!q) {
          const seed = seeds.find((item) => item.consoleId === consoleId && item.date === allocation.date);
          if (!seed) throw new Error('missing quota seed for usage reconciliation');
          q = { ...seed };
          doc.quotaStates.push(q);
        }
        const updated = q.minutesUsed + allocation.minutes;
        if (!Number.isFinite(updated) || updated > Number.MAX_SAFE_INTEGER) {
          throw new Error('usage total exceeds the safe numeric range');
        }
        q.minutesUsed = updated;
        q.highWaterUtc = Math.max(q.highWaterUtc, now);
        q.updatedAt = now;
      }
      report.allocations = allocations;
      report.resolvedAt = now;
      report.resolvedBy = actor;
      report.resolutionNote = note;
      return 'resolved';
    });
  }

  // Sessions ---------------------------------------------------------------
  getSession(id: string): Session | undefined {
    return this.doc.sessions.find((s) => s.id === id);
  }
  listOpenSessions(consoleId: string): Session[] {
    return this.doc.sessions.filter((s) => s.consoleId === consoleId && s.endedUtc === null);
  }
  listSessions(consoleId: string): Session[] {
    return this.doc.sessions.filter((s) => s.consoleId === consoleId);
  }
  addSession(s: Session): Promise<void> {
    return this.mutate((doc) => { doc.sessions.push(s); });
  }
  updateSession(s: Session): Promise<void> {
    return this.mutate((doc) => {
      const i = doc.sessions.findIndex((x) => x.id === s.id);
      if (i >= 0) doc.sessions[i] = s;
      else doc.sessions.push(s);
    });
  }

  // Devices ----------------------------------------------------------------
  getDevice(id: string): Device | undefined {
    return this.doc.devices.find((d) => d.id === id);
  }
  getDeviceByTokenHash(hash: string): Device | undefined {
    return this.doc.devices.find((d) => d.tokenHash === hash);
  }
  listDevices(): Device[] {
    return [...this.doc.devices];
  }
  upsertDevice(d: Device): Promise<void> {
    return this.mutate((doc) => {
      const i = doc.devices.findIndex((x) => x.id === d.id);
      if (i >= 0) doc.devices[i] = d;
      else doc.devices.push(d);
    });
  }
  deleteDevice(id: string): Promise<void> {
    return this.mutate((doc) => { doc.devices = doc.devices.filter((d) => d.id !== id); });
  }

  // Commands ---------------------------------------------------------------
  listCommands(consoleId: string): Command[] {
    return this.doc.commands.filter((c) => c.consoleId === consoleId);
  }
  addCommand(c: Command): Promise<void> {
    return this.mutate((doc) => { doc.commands.push(c); });
  }
  removeCommand(id: string): Promise<void> {
    return this.mutate((doc) => { doc.commands = doc.commands.filter((c) => c.id !== id); });
  }

  // Requests ---------------------------------------------------------------
  listRequests(status?: RequestStatus): MoreTimeRequest[] {
    return this.doc.requests.filter((r) => (status ? r.status === status : true));
  }
  getRequest(id: string): MoreTimeRequest | undefined {
    return this.doc.requests.find((r) => r.id === id);
  }
  addRequest(r: MoreTimeRequest): Promise<void> {
    return this.mutate((doc) => { doc.requests.push(r); });
  }
  updateRequest(r: MoreTimeRequest): Promise<void> {
    return this.mutate((doc) => {
      const i = doc.requests.findIndex((x) => x.id === r.id);
      if (i >= 0) doc.requests[i] = r;
    });
  }
}
