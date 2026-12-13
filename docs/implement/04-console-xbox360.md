# 04 — Xbox 360 Agent (JTAG/RGH)

> **Safety/status correction:** the dashboard, pairing flow, lock screen,
> offline enforcement, and durable usage accounting are not implemented. The
> Xbox-specific build and behavior are unverified. Do not install this agent,
> change the boot configuration, or flash NAND based on this design document.

> **Implementation status:** portable logic has host tests and the plugin's
> non-XDK paths host-compile. The XDK-specific code has not been built or
> hardware-tested, and `cg_dash` and its PIN-gated lock screen are not
> implemented. A viable build and on-hardware **GATE 4** remain blocked
> ([test-log.md](test-log.md)).

The 360 is the strong case: a resident Dashlaunch plugin runs during gameplay and can force-close the running game. The agent has two parts that share state on disk:

1. **`cg_agent` — a Dashlaunch plugin** (resident system module): timing, enforcement, lock overlay, Hub comms, force-close.
2. **`cg_dash` — an on-console dashboard app** (XEX): parent-facing UI — analytics dashboard, grant bonus, lock now, settings — all PIN-gated.

## 4.1 Why a Dashlaunch plugin (proposed)

The proposed approach uses a resident Dashlaunch plugin during gameplay and
`XLaunchNewImage` to leave a title. Compatibility, enforcement, and safety for
this implementation remain unverified.

## 4.2 Boot & residency

- The historical design proposed loading the agent at boot, but no safe,
  verified deployment path exists yet.
- Do not remove recovery or button-launch options, change `launch.ini`, write
  NAND, or install the prototype. Any future hardware test requires a
  separately approved recovery plan.

## 4.3 Plugin internals (`cg_agent`)

```
cg_agent (resident plugin, C/C++ XDK)
  ├─ net/         lwIP/Winsock client to Hub (HTTPS or HMAC-plaintext)
  ├─ clock/       monotonic tick source + high-water-mark persistence
  ├─ policy/      cached effective-policy; local evaluator for Hub-outage
  ├─ enforce/     state machine ALLOWED/WARNING/GRACE/LOCKED
  ├─ overlay/     on-screen warnings + lock screen (rendered over title)
  ├─ killer/      XLaunchNewImage → dashboard at downtime/lock
  ├─ pin/         parent-PIN verification via Hub (challenge), local cache
  └─ store/       NV state file (NAND-backed path), session log buffer
```

### Timing & trust
- Maintain a monotonic tick (CPU timebase) for **elapsed-play** measurement — immune to clock changes ([09](09-time-and-tamper.md)).
- Persist `{high_water_utc, minutes_used_today, session_id, mono_at_persist}` to NV storage every ~60s of play and on clean transitions.
- Each poll: send `{console_id, local_utc_guess, mono_ticks, minutes_used_delta, current_title_id, state}`; receive `{authoritative_utc, effective_state, quota_remaining, commands[]}`.
- If `local clock < high_water_utc` or the 360's clock reads its post-unplug default → report it; Hub flags `CLOCK_TAMPER_SUSPECTED`; agent leans on monotonic counters only.

### Enforcement state machine
- **WARNING:** render unobtrusive overlay toasts at the configured thresholds (default 60/30/15/5 min) before downtime or quota exhaustion — the validated Family-Timer UX ([01](01-research-findings.md) §C). Each fires a `WARNING_SHOWN` event.
- **GRACE:** at the boundary, show a full-screen countdown (default 60s, configurable) — "Saving time! Console locks in 0:60" — so the player can save. Fires `GRACE_STARTED`.
- **LOCKED:** call `XLaunchNewImage` to return to the dashboard, then show the **lock screen** (see §4.5). The running game is force-closed. Fires `DOWNTIME_ENFORCED` / `QUOTA_EXHAUSTED` and, if the player was mid-game, `PLAY_INTERRUPTED`.
- **Soft mode:** if the parent set enforcement = soft, skip the force-close; keep nagging with a persistent overlay and fire `PLAY_BEYOND_DOWNTIME` (logged + pushed) instead of killing the title — respects manual-save games at the parent's discretion.

### Fail-closed on Hub outage
- The agent enforces from its **cached policy + monotonic counters** during a brief outage. After `grace_window` (default 15 min) with no Hub contact, it transitions to LOCKED with reason `HUB_UNREACHABLE` and a parent-PIN unlock path ([09](09-time-and-tamper.md) §9.5). It keeps buffering events and flushes them when the Hub returns.

## 4.4 On-console dashboard app (`cg_dash`)

A normal XEX the parent launches from the agent's home screen (PIN-gated). Functions (mirrors Web/Android):
- **Dashboard:** today/this-week play time, remaining quota, next allowed window, recent events — read from the Hub.
- **Grant bonus time** / **Lock now** / **Pause** / **Extend today** — PIN-gated, sent to the Hub.
- **Request more time** (child-initiated, no PIN): fires `MORE_TIME_REQUESTED`; parent approves from Android/Web; approval flows back as a command. The validated Xbox in-flow pattern ([01](01-research-findings.md) §C).
- **Settings:** schedule editor (PIN-gated) as a convenience; the canonical editor is the Web UI.

The agent's home screen is what `launch.ini default` boots into; from there the child can launch the real dashboard/loader **only if state is ALLOWED**. If LOCKED, only the lock screen + "request more time" + parent-PIN unlock are reachable.

## 4.5 Lock screen
Full-screen, non-dismissible overlay rendered by the plugin: shows reason ("Bedtime until 7:00 AM", "Daily limit reached", "Locked by parent", "Can't verify time — ask a parent"), a **request-more-time** button, and a hidden parent-PIN entry (button combo to reveal, like the validated SMC reset combo pattern but verified against the Hub). No path to a game from here.

## 4.6 Force-close mechanics (unverified)
The design proposes `XLaunchNewImage(default_dashboard_xex, NULL)` from the
plugin, followed by a lock screen. Its behavior and recovery from launch loops
have not been validated; the required dashboard and lock screen do not exist.

## 4.7 Networking
- Primary: HTTPS client to the Hub (cert pinned at pairing). If TLS proves too heavy on the plugin, use the HMAC-signed plaintext LAN protocol ([10](10-security-threat-model.md) §10.6).
- Discover the Hub via mDNS query → cached IP → UDP broadcast → static config ([02](02-architecture.md) §2.8).
- Optional: the agent exposes a tiny read-only status endpoint (`:9970/status`) so the Android app can confirm the console directly if needed; all control still goes through the Hub.

## 4.8 Build & toolchain
- **Existing prototype:** XDK/XeDK C/C++; licensing, acquisition, and a working build remain open.
- **Potential open-source route:** xsdk describes a resident plugin runtime, but
  marks it unverified on hardware and cannot run the current agent unchanged.
  See the [investigation](../../agent-360/README.md#open-source-sdk-investigation).
  Its title APIs do not prove that networking, notifications, or launch work
  safely from a system plugin. Do not select a plugin load address or install
  it until compatibility and recovery have been independently established.
- **Other fallback:** libxenon may support a boot-time gate but is not a
  verified solution for this resident agent.

## 4.9 Acceptance criteria
- Agent is resident from boot and survives game launches (timer keeps counting during gameplay).
- Warnings render over a running game at the configured thresholds.
- At downtime/quota-zero in hard mode, the running game is force-closed and the lock screen appears.
- Soft mode nags + fires `PLAY_BEYOND_DOWNTIME` without killing the title.
- Clock rollback/power-unplug never grants extra time (monotonic + high-water enforced).
- Hub outage → cached enforcement, then fail-closed LOCKED after the grace window, unlockable by parent PIN.
- Any persistence and recovery strategy must be independently reviewed before
  hardware deployment; no HDD wipe or NAND modification is authorized here.
</content>
