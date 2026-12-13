import { z } from 'zod';
import type { OfflineOverride, QuotaState, UsageReport } from '../types';

export const usageDateSchema = z.string().regex(/^\d{4}-\d{2}-\d{2}$/).refine((value) => {
  const date = new Date(`${value}T00:00:00Z`);
  return Number.isFinite(date.getTime()) && date.toISOString().slice(0, 10) === value;
}, 'invalid calendar date');

export const usageAllocationSchema = z.object({
  date: usageDateSchema,
  minutes: z.number().int().min(1).max(1440),
});

const reportSchema = z.object({
  consoleId: z.string().min(1),
  deviceId: z.string().min(1),
  reportId: z.string().uuid(),
  minutes: z.number().int().min(1).max(1440),
  receivedAt: z.number().int().safe().nonnegative(),
  allocations: z.array(usageAllocationSchema).min(1).max(1440).nullable(),
  resolvedAt: z.number().int().safe().nonnegative().nullable(),
  resolvedBy: z.string().min(1).nullable(),
  resolutionNote: z.string().trim().min(1).max(500).nullable(),
}).superRefine((report, ctx) => {
  if (report.allocations === null) {
    if (report.resolvedAt !== null || report.resolvedBy !== null || report.resolutionNote !== null) {
      ctx.addIssue({ code: z.ZodIssueCode.custom, message: 'unresolved report has resolution metadata' });
    }
    return;
  }
  const dates = new Set(report.allocations.map((item) => item.date));
  if (report.resolvedAt === null || report.resolvedBy === null || report.resolutionNote === null ||
      dates.size !== report.allocations.length ||
      report.allocations.reduce((sum, item) => sum + item.minutes, 0) !== report.minutes) {
    ctx.addIssue({ code: z.ZodIssueCode.custom, message: 'invalid usage resolution' });
  }
});

export function parseUsageReports(value: unknown): UsageReport[] {
  const reports = z.array(reportSchema).parse(value);
  const keys = new Set<string>();
  for (const report of reports) {
    const key = JSON.stringify([report.consoleId, report.reportId]);
    if (keys.has(key)) throw new Error('duplicate usage report in ledger');
    keys.add(key);
  }
  return reports;
}

export const overrideDurationSchema = z.union([
  z.literal(15), z.literal(30), z.literal(60), z.literal(120),
]);
export const overrideIdSchema = z.string().regex(
  /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/,
);

export function parseOfflineOverrides(value: unknown): OfflineOverride[] {
  const overrides = z.array(z.object({
    consoleId: z.string().min(1),
    deviceId: z.string().min(1),
    overrideId: overrideIdSchema,
    durationMinutes: overrideDurationSchema,
    receivedAt: z.number().int().safe().nonnegative(),
  }).strict()).parse(value);
  const keys = new Set<string>();
  for (const override of overrides) {
    const key = JSON.stringify([override.consoleId, override.overrideId]);
    if (keys.has(key)) throw new Error('duplicate offline override in ledger');
    keys.add(key);
  }
  return overrides;
}

export function parseUsageQuotaStates(value: unknown): QuotaState[] {
  const states = z.array(z.object({
    consoleId: z.string().min(1),
    date: usageDateSchema,
    quotaTotalMin: z.number().finite().nonnegative(),
    minutesUsed: z.number().finite().nonnegative().max(Number.MAX_SAFE_INTEGER),
    highWaterUtc: z.number().finite().nonnegative(),
    updatedAt: z.number().finite().nonnegative(),
  })).parse(value);
  const keys = new Set<string>();
  for (const state of states) {
    const key = JSON.stringify([state.consoleId, state.date]);
    if (keys.has(key)) throw new Error('duplicate quota state in snapshot');
    keys.add(key);
  }
  return states;
}
