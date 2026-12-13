import type { Store } from '../store/store';
import { localParts } from '../util/localtime';
import type { QuotaState, Schedule, UsageAllocation, Weekday } from '../types';

export interface QuotaView {
  date: string;
  quotaTotalMin: number;
  minutesUsed: number;
  remainingMin: number;
  highWaterUtc: number;
}

/**
 * Quota accounting. The daily budget is enforced from accumulated **monotonic**
 * play minutes (clock-independent), never wall-clock subtraction — so advancing
 * the console clock cannot refund time. The day key is derived from authoritative
 * time in the schedule timezone, so quota resets only on a real day boundary.
 */
export class QuotaService {
  private readonly pending = new Map<string, Promise<void>>();

  constructor(private readonly store: Store) {}

  private async serialized<T>(consoleId: string, operation: () => Promise<T>): Promise<T> {
    const previous = this.pending.get(consoleId);
    let release!: () => void;
    const current = new Promise<void>((resolve) => { release = resolve; });
    this.pending.set(consoleId, current);
    if (previous) await previous;
    try {
      return await operation();
    } finally {
      if (this.pending.get(consoleId) === current) this.pending.delete(consoleId);
      release();
    }
  }

  baseQuotaForDay(schedule: Schedule, now: number): number {
    const { weekday } = localParts(now, schedule.tz);
    return schedule.days[weekday].quotaMin;
  }

  activeGrantMinutes(consoleId: string, date: string, now: number): number {
    return this.store
      .listGrants(consoleId, date)
      .filter((g) => g.expires > now)
      .reduce((sum, g) => sum + g.minutes, 0);
  }

  private dateKey(schedule: Schedule, now: number): string {
    return localParts(now, schedule.tz).dateKey;
  }

  /** Highest authoritative time ever acknowledged for this console (across days). */
  private carriedHighWater(consoleId: string, now: number): number {
    const states = this.store.listQuota(consoleId);
    let hw = now;
    for (const s of states) hw = Math.max(hw, s.highWaterUtc);
    return hw;
  }

  /** Ensure today's quota row exists with an up-to-date total (base + grants). */
  private async ensureUnlocked(consoleId: string, schedule: Schedule, now: number): Promise<QuotaState> {
    const date = this.dateKey(schedule, now);
    const total = this.baseQuotaForDay(schedule, now) + this.activeGrantMinutes(consoleId, date, now);
    let q = this.store.getQuota(consoleId, date);
    if (!q) {
      q = {
        consoleId,
        date,
        quotaTotalMin: total,
        minutesUsed: 0,
        highWaterUtc: this.carriedHighWater(consoleId, now),
        updatedAt: now,
      };
      await this.store.upsertQuota(q);
    } else if (q.quotaTotalMin !== total) {
      q = { ...q, quotaTotalMin: total, updatedAt: now };
      await this.store.upsertQuota(q);
    }
    return q;
  }

  ensure(consoleId: string, schedule: Schedule, now: number): Promise<QuotaState> {
    return this.serialized(consoleId, () => this.ensureUnlocked(consoleId, schedule, now));
  }

  view(q: QuotaState): QuotaView {
    return {
      date: q.date,
      quotaTotalMin: q.quotaTotalMin,
      minutesUsed: q.minutesUsed,
      remainingMin: Math.max(0, q.quotaTotalMin - q.minutesUsed),
      highWaterUtc: q.highWaterUtc,
    };
  }

  /** Apply a play delta (minutes). Clamped to a sane range; only ever increases usage. */
  async applyUsage(consoleId: string, schedule: Schedule, deltaMin: number, now: number): Promise<QuotaState> {
    return this.serialized(consoleId, async () => {
      const q = await this.ensureUnlocked(consoleId, schedule, now);
      const clamped = Math.max(0, Math.min(deltaMin, 24 * 60));
      const updated: QuotaState = {
        ...q,
        minutesUsed: q.minutesUsed + clamped,
        highWaterUtc: Math.max(q.highWaterUtc, now),
        updatedAt: now,
      };
      await this.store.upsertQuota(updated);
      return updated;
    });
  }

  /** Move the high-water mark forward to `now` without changing usage. */
  async bumpHighWater(consoleId: string, schedule: Schedule, now: number): Promise<QuotaState> {
    return this.serialized(consoleId, async () => {
      const q = await this.ensureUnlocked(consoleId, schedule, now);
      if (now <= q.highWaterUtc) return q;
      const updated: QuotaState = { ...q, highWaterUtc: now, updatedAt: now };
      await this.store.upsertQuota(updated);
      return updated;
    });
  }

  async resolveUsageReport(
    consoleId: string, schedule: Schedule, reportId: string, allocations: UsageAllocation[],
    actor: string, note: string, now: number,
  ): Promise<'resolved' | 'duplicate' | 'conflict' | 'missing'> {
    return this.serialized(consoleId, async () => {
      const weekdays: Weekday[] = ['sun', 'mon', 'tue', 'wed', 'thu', 'fri', 'sat'];
      const seeds: QuotaState[] = allocations.map(({ date }) => {
        const weekday = weekdays[new Date(`${date}T00:00:00Z`).getUTCDay()];
        if (!weekday) throw new Error('invalid usage allocation date');
        return {
          consoleId,
          date,
          quotaTotalMin: schedule.days[weekday].quotaMin + this.activeGrantMinutes(consoleId, date, now),
          minutesUsed: 0,
          highWaterUtc: this.carriedHighWater(consoleId, now),
          updatedAt: now,
        };
      });
      return this.store.resolveUsageReport(consoleId, reportId, allocations, seeds, actor, note, now);
    });
  }
}
