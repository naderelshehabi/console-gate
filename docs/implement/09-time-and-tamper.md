# 09 — Time-Trust & Tamper Resistance

> **Prototype status:** the offline PIN bypass, reliable offline usage
> reconciliation, and Xbox lock screen are not implemented or validated.
> The guarantees and deployment layers below are design goals, not verified
> behavior. Do not modify console boot configuration or NAND for this prototype.

This is the core of the system's integrity. The design goal, stated plainly: **clock manipulation and reboots can only ever cost the child time, never grant bonus time**, and **no bypass happens silently**. Full tamper-proofing against an attacker with the same mod tools is impossible ([10](10-security-threat-model.md)); we aim for *raise-the-bar + tamper-evident*.

## 9.1 The four time signals (validated — [01](01-research-findings.md) §E)

| Signal | Property | Defeats | Weakness alone |
|---|---|---|---|
| (a) **Hub authoritative time** | trusted, off-console | all local clock games | needs Hub reachable |
| (b) **Monotonic counter** | can't go backward | clock-back during a session | resets on reboot/power-off |
| (c) **High-water-mark** persisted time | detects backward jumps | rollback across boots | snapshot/restore of the store |
| (d) **Accumulated-play counter** | wall-clock-independent | faking a new day to refill quota | needs trusted day-boundary to reset |

They interlock so each one's weakness is covered by another.

## 9.2 How they combine

- **Daily budget** is enforced by (d): minutes_used increments from (b) monotonic deltas while a game runs — it does **not** subtract wall-clock timestamps. Faking the clock forward doesn't refund minutes already spent.
- **Day rollover** (quota reset) happens only on a **Hub-confirmed** authoritative day boundary (a). The console never resets its own quota from its local clock.
- **Backward jump** (rolling the clock back to re-enter an allowed window or undo expiry) is caught by (c): if `local_clock < high_water_utc`, it's tampering → untrusted-time.
- **Reboot to reset the session counter** is covered because (d) is **persisted** to NV storage every ~60s and reloaded on boot; only a Hub-confirmed new day (or a parent action) resets it.

## 9.3 Per-console clock facts (drive the rules)

- **Xbox 360:** no battery RTC; after a power-unplug the clock resets to a **default** value ([01](01-research-findings.md) §A5). Rule: a default/implausibly-old clock reading = untrusted-time signal, not a loophole.
- **Wii:** battery RTC keeps time unplugged, but the clock is still user-settable via SYSCONF bias ([01](01-research-findings.md) §B5). Same untrusted-by-default treatment; resync from Hub.

## 9.4 The "untrusted-time" state

The agent (and the Hub's evaluator, §8.9) declares **untrusted-time** when any of:
- reported `local_utc_guess` < persisted `high_water_utc` (backward jump), or
- the console clock reads its default/post-reset value (360), or
- the Hub has been unreachable longer than `grace_window` (default 15 min) so authoritative time can't be confirmed.

**Untrusted-time → LOCKED (fail-closed)** with reason `cant-verify-time` and a **parent-PIN unlock**. The child cannot turn "I broke the clock / I pulled the network" into free play — at worst it locks. The transition itself is logged (`CLOCK_TAMPER_SUSPECTED`) and pushed to Android.

## 9.5 Fail-closed with a humane escape hatch

Fail-closed is correct for a parental tool (the safe state of a screen-time gate is *locked*). But it must mean **restricted with a parent-PIN unlock**, never "bricked":
- Brief Hub outage (< grace_window): keep enforcing the **cached policy** using (b)/(d). Play continues normally; events buffer.
- Outage past grace_window: LOCKED `HUB_UNREACHABLE`; parent PIN unlocks for a configurable window even fully offline (PIN can be verified against an agent-side Argon2id hash provisioned at pairing, so unlock works without the Hub).
- Real-world outages/power cuts therefore inconvenience but don't trap the family, while removing the "kill the Hub for free time" incentive.
- **Required reconciliation policy:** assign delayed play time to its correct
  local day only when that day can be verified. Otherwise retain the unresolved
  usage and fail closed rather than guessing. A parent must be able to enter a
  pre-provisioned PIN offline and choose a temporary bypass of 15, 30, 60, or
  120 minutes; record the override and retain unresolved usage for later
  reconciliation. An experimental Hub receipt ledger retains reported usage,
  but has no verified date evidence; it stays locked even if an older snapshot
  contains a parent-attested allocation. The Xbox client, verification
  protocol, and offline bypass are not yet implemented.
  A separate experimental signed Hub endpoint retains override IDs and
  durations. Its receipt time does not establish when the override occurred,
  and neither the receipt nor the override resolves an unverified usage date.

## 9.6 Anti-disable considerations

The historical boot-gating, NAND-residency, and escape-hatch removal ideas are
not approved deployment instructions. Do not write NAND, change boot settings,
or disable recovery paths for this prototype. The watchdog and PIN-gating
goals also require an implementation and independent validation before they
can be relied upon.

## 9.7 Tamper-evidence (the layer that actually holds)

Because on-device measures are ultimately defeatable, evidence is decisive:
- **Signed, hash-chained event log** on the Hub ([03](03-hub.md) §3.6): deletions/edits break the chain → `LOG_INTEGRITY_FAIL`.
- **Heartbeat-gap alerts** distinguish "cleanly powered off" (benign) from "active/on-network but agent silent" (suspicious) → `AGENT_OFFLINE` / `CONSOLE_POWERED_DURING_LOCK` pushes.
- **Clock-anomaly events** → `CLOCK_TAMPER_SUSPECTED` pushes ("clock set back", "booted with default clock").
- **Wii menu-access events** → `PRIILOADER_ACCESS` / `SETTINGS_ACCESS` where detectable.
- Net effect: a determined child can still win the technical fight, but **not quietly** — every defeat surfaces on the parent's phone, moving enforcement into the parent-child relationship where a parental tool's authority actually lives.

## 9.8 What this guarantees vs. doesn't

**Design goal, not a current guarantee:** clock changes, power-cycles, and
Hub/network attacks should not grant bonus time; tampering or agent-disable
should be detectable and surfaced to the parent. The prototype does not yet
provide those guarantees.

**Not guaranteed:** prevention of a full NAND reflash / clean-dump restore by a child with the mod tools and the will to use them. That is out of reach of any on-device software and is handled by evidence + the social layer, not prevention ([10](10-security-threat-model.md)).
</content>
