# 08 — Protocol, API & Data Models

Language-neutral contract shared by the Hub, both console agents, the Web UI, and the Android app. Base path `/(api/v1)`. JSON over HTTPS (or HMAC-signed plaintext on constrained consoles — §8.4). Times are UTC epoch milliseconds unless noted.

## 8.1 Roles

- **Agent** (console): polls for time/policy/commands, posts heartbeats/events, decrements quota.
- **Controller** (Web/Android): reads dashboards, issues PIN-gated commands.
- **Hub:** authority for all of the above.

## 8.2 Discovery records

- mDNS service: `_consolegate._tcp.local`, instance `ConsoleGate Hub`. TXT: `v=1`, `hubId=<uuid>`, `api=/api/v1`, `port=<n>`, `tls=1|0`.
- UDP probe: client → subnet broadcast `:<discovery_port>` payload `CG_DISCOVER?v1`; Hub → unicast `{hubId, host, port, tls}`.

## 8.3 Pairing & auth

- `POST /pair/start` (from Web UI, PIN-authenticated) → `{pair_code, expires}`. Hub shows code/QR.
- Device calls `POST /pair/claim {pair_code, device_kind, device_name, push_token?}` → `{device_id, device_token}`. Token is long-lived; stored securely on the device.
- All subsequent calls send `Authorization: Bearer <device_token>`.
- **Parent PIN:** privileged controller actions include `X-Parent-PIN` (or a short-lived `pin_session` obtained via `POST /pin/verify`). The Hub currently stores a scrypt verifier. The planned offline escape requires a separately provisioned agent-side verifier; the experimental Argon2id primitive is not yet provisioned or connected to an unlock flow.

## 8.4 Transport security

- Default: HTTPS, Hub self-signed CA; clients pin the cert fingerprint captured at pairing.
- Constrained-console fallback (§10.6): plaintext JSON with `X-CG-Sig: HMAC-SHA256(device_key, method|path|body|nonce|ts)` and replay protection (`nonce`, `ts` within skew of authoritative time). Used only on the trusted LAN.
- Experimental response authentication: after a signed agent request is verified,
  the Hub returns `X-CG-Response-Sig`, the lowercase hex HMAC-SHA256 of the UTF-8
  lines `CG-RESPONSE-V1`, uppercase method, path, SHA256 hex of the exact request
  body, request nonce, request timestamp, decimal response status, and SHA256 hex
  of the exact response body. There is no final newline. The experimental Xbox
  transport requires this MAC for signed requests and uses kernel-generated
  nonces, but the kernel API and nonce quality remain unverified on hardware;
  pairing and trusted offline time are not implemented.

## 8.5 Data models (SQLite + JSONL)

```jsonc
Console      { id, kind:"xbox360"|"wii", name, paired_at, last_seen, agent_version, fw_notes }
Schedule     { console_id|null /*null=default*/,
               days:{ mon:{ windows:[{start:"HH:MM",end:"HH:MM"}], quota_min:120 }, ... },
               tz, updated_at, updated_by }
Flags        { console_id, lock_now:bool, paused:bool, enforcement:"soft"|"hard",
               warn_thresholds_min:[60,30,15,5], grace_seconds:60,
               wii_min_session_min:10, wii_block_unfinishable:bool }
Grant        { id, console_id, minutes, date, granted_by, created_at, expires }
QuotaState   { console_id, date, quota_total_min, minutes_used, high_water_utc, updated_at }
Session      { id, console_id, started_utc, ended_utc|null, title_id|null,
               expected_return_by|null, source:"360-live"|"wii-gate" }
Event        { id, ts, console_id|null, type, severity, push:bool, data{}, prev_hash, hmac }
Device       { id, kind:"agent"|"web"|"android", name, push_token|null, last_seen }
TimeStatus   { utc_ms, source:"ntp"|"host"|"degraded", last_sync, offset_ms, mono_token }
```

## 8.6 Agent endpoints

- `GET /hello` → `{hubId, server_time:TimeStatus, your_console}` (liveness + clock check).
- `POST /agent/time {}` returns `{utcMs}` for clock bootstrap. It requires the
  agent bearer token, a signed request with `X-CG-Ts: 0`, and a fresh random
  16-byte nonce encoded as 32 hexadecimal characters. The signed response
  binds that challenge; replayed challenges are rejected within the Hub's
  in-memory replay window. The Hub rejects implausible time or a time below
  that console's stored high-water mark. The Xbox anchors signed request
  timestamps to the verified response and its monotonic counter, rejecting
  backwards samples; this path is mock-tested, not hardware-verified.
- `POST /agent/poll`
  ```jsonc
  // request
  { console_id, local_utc_guess, mono_ticks, minutes_used_delta,
    state, current_title_id?, agent_version, isPlaying? }
  // response
  { authoritative:TimeStatus,
    effective:{ state:"ALLOWED|WARNING|GRACE|LOCKED", reason,
                seconds_to_next_boundary, quota_remaining_min,
                warn_thresholds_min, grace_seconds, enforcement },
    commands:[ {id, type:"LOCK_NOW|UNLOCK|GRANT_BONUS|PAUSE|RESUME|RESYNC", args, nonce} ] }
  ```
  Poll interval: default 20–30s (ALLOWED), tighter (5–10s) in WARNING/GRACE.
  At most eight commands are returned per poll; the rest remain queued for
  subsequent polls. Warning configurations support at most eight thresholds,
  each between 0 and 1440 minutes. Native agents reject unknown states or
  enforcement modes, oversized strings, and negative, fractional, or
  out-of-range numeric fields instead of applying a partial response.
  The Xbox transport requires a complete response with one `Content-Length`
  and rejects chunked, truncated, or oversized responses.
- `POST /agent/usage {reportId, minutes}` — experimental, signed usage receipt.
  A UUID identifies a retry of the same 1–1440 integer minutes; a conflicting
  retry is rejected. Receipts are retained and put the console in
  `LOCKED` / `usage-unresolved`. The PIN-gated
  `GET /consoles/{id}/usage-reports` lists them; the resolve endpoint currently
  returns 503 because no date-verification protocol exists. Parent-attested
  allocations in older snapshots are not proof and do not clear the lock.
  No Xbox client uses this endpoint yet, and crash/power-loss durability has
  not been established. Do not rely on it for console accounting.
  The experimental native outbox generates a canonical UUIDv4 from
  caller-supplied cryptographically secure random bytes, persists the report
  before sending, and requires a matching authenticated `unresolved` receipt
  before removing it. A prototype meter retains additional reservations while
  its one report slot is occupied. No proven persistent backend or agent
  integration exists; full storage must not permit unrecorded play. An uncertain
  storage write requires reloading validated durable state before proceeding.
  Receipt removal must not be used until Hub receipt durability is established.
- `POST /agent/offline-override {overrideId, durationMinutes}` — experimental
  signed, idempotent audit receipt. A canonical UUIDv4 identifies an override
  of 15, 30, 60, or 120 minutes; conflicting retries are rejected. The response
  is `{overrideId, status:"retained"}`. A PIN-gated
  `GET /consoles/{id}/offline-overrides` lists retained records. `receivedAt` is
  Hub receipt time, not evidence of when the authorization or play occurred.
  The receipt does not allocate usage or clear the unresolved-usage lock.
  The Xbox agent does not send records yet and must not remove them based on
  this receipt: Hub power-loss durability remains unproven. The experimental
  session helper can build a retained record's request and verify its exact
  signed receipt without changing the local ledger.
- `POST /agent/heartbeat { console_id, mono_ticks, state, powered:true }` — lightweight liveness between polls; absence drives `AGENT_OFFLINE`.
- `POST /agent/session/start { console_id, title_id?, expected_return_by? }` → `{session_id}` (Wii gate sets `expected_return_by`).
- `POST /agent/session/end { session_id, elapsed_min, overage_min? }` — decrements quota; if overage, Hub emits `PLAY_BEYOND_DOWNTIME`.
- `POST /agent/events [Event...]` — buffered events flushed from the agent (warnings shown, interruptions, tamper signals).
- `POST /agent/command/ack { command_id }`.

## 8.7 Event taxonomy

| type | severity | push | emitted by | meaning |
|---|---|---|---|---|
| `SESSION_START` / `SESSION_END` | info | no | agent | play session boundaries |
| `WARNING_SHOWN` | info | no | agent (360) | a pre-cutoff warning was displayed |
| `GRACE_STARTED` | info | no | agent (360) | save-countdown began |
| `DOWNTIME_ENFORCED` | info | no | agent/hub | console locked at boundary |
| `QUOTA_EXHAUSTED` | info | no | hub | daily budget hit zero |
| `PLAY_INTERRUPTED` | warn | no | agent (360) | a running game was force-closed |
| **`PLAY_BEYOND_DOWNTIME`** | **warn** | **yes** | agent/hub | played past downtime/quota (360 soft-mode; Wii overrun) |
| `MORE_TIME_REQUESTED` | info | yes | agent | child requested an extension |
| `BONUS_GRANTED` / `EXTENDED_TODAY` | info | no | hub | parent granted time |
| `LOCKED_BY_PARENT` / `UNLOCKED` / `PAUSED` / `RESUMED` | info | no | hub | manual control |
| **`AGENT_OFFLINE`** | **warn** | **yes** | hub | heartbeat gap while not cleanly powered off |
| `CONSOLE_POWERED_DURING_LOCK` | warn | yes | hub/agent | console active while it should be locked |
| **`CLOCK_TAMPER_SUSPECTED`** | **warn** | **yes** | agent/hub | local clock < high-water or default-reset |
| `PRIILOADER_ACCESS` / `SETTINGS_ACCESS` | warn | yes | agent (wii) | tamper-evidence: protected menu entered |
| `HUB_UNREACHABLE` | info | no | agent | agent entered fail-closed cache mode |
| `TIME_RESYNCED` | info | no | hub | NTP/local refresh occurred |
| `LOG_INTEGRITY_FAIL` | crit | yes | hub | event hash-chain broke (log tampered) |

Per the user's requirement, events are written to the signed log, fanned out over WebSocket to all connected clients, and (where `push:true`) delivered to Android — i.e. logged to **all components** and notified.

## 8.8 Controller endpoints

- `GET /consoles` , `GET /consoles/{id}` (state via the same evaluator as the agent poll).
- `GET /schedule/{console_id}` , `PUT /schedule/{console_id}` (PIN).
- `GET /flags/{console_id}` , `PUT /flags/{console_id}` (PIN).
- `POST /consoles/{id}/grant {minutes}` , `/extend-today` , `/lock` , `/unlock` , `/pause` , `/resume` (PIN).
- `GET /requests` , `POST /requests/{id}/approve|deny` (PIN).
- `GET /events?since=&type=&console_id=` , `GET /analytics/summary?range=`.
- `GET /time` , `POST /time/refresh` (PIN) — the local time-refresh API.
- `GET /system/verify-log` (PIN) — re-verify the hash chain.
- `WS /stream` — server pushes `{event}` and `{console_state_changed}` to controllers.

## 8.9 Effective-state evaluation (authoritative, Hub-side)

Single function used by `/agent/poll` and all controller reads:

```
evaluate(console, now, quota_state, flags, schedule) ->
  if flags.lock_now or flags.paused            -> LOCKED(reason)
  if untrusted_time(console, now)              -> LOCKED("cant-verify-time")   // fail-closed
  win = current_window(schedule, now)
  if not win                                   -> LOCKED("outside-window")
  rem = quota_state.quota_total - quota_state.minutes_used
  if rem <= 0                                   -> LOCKED("quota-exhausted")
  secs = seconds_to_min(window_end(win), quota_end(rem))
  if secs <= max(warn_thresholds)*60            -> WARNING(secs)
  else                                          -> ALLOWED(secs, rem)
```

For an Xbox 360 reporting active gameplay, the Hub may enter a save grace after
the schedule or quota boundary when a recent playing poll preceded that
boundary. Grace uses a monotonic countdown, ends on a parent lock or when play
stops, and is not restarted on a first poll after a Hub restart. This is
host-tested but not yet validated on Xbox hardware.

`untrusted_time` is true when the agent's reported `local_utc_guess` < `high_water_utc`, the console reports a default/post-unplug clock, or (agent-local) the Hub has been unreachable past the grace window. Detail in [09](09-time-and-tamper.md).

## 8.10 Versioning

`v=1` in mDNS TXT and `/hello`. Agents and apps check Hub `api` version and warn on mismatch; the Hub supports the previous minor for rolling upgrades.
</content>
