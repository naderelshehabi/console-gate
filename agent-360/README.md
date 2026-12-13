# ConsoleGate Xbox 360 Agent (`cg_agent`)

> **Not ready to install.** There is no `cg_dash` implementation or pairing
> interface, no working local lock screen, and no outage-safe accounting or
> fail-closed enforcement. The XDK paths and force-close behavior have not been
> built or tested on a console. Do not modify boot settings or flash NAND for
> this prototype. The installation and behavior descriptions below are design
> goals, not verified functionality.

The 360 is the strong case: a resident **Dashlaunch plugin** keeps running while a
game runs, so it can overlay graduated warnings during play and **force-close the
running title** at downtime via `XLaunchNewImage` (confirmed feasible:
[`../docs/implement/01-research-findings.md`](../docs/implement/01-research-findings.md) §A1/§A3).

## Code layout

- **[`../agent-core/`](../agent-core)** — portable, **host-tested** C shared with
  the Wii agent: protocol (`cg_proto`), decision logic (`cg_agent`), in-game
  enforcement (`cg_enforce`: graduated-warning scheduler, soft/hard action
  selector, monotonic minute accounting), HTTP helpers (`cg_http`), JSON
  (`cg_json`).
- **`plugin/`** — the thin XDK layer (this package): `main.c` (resident poll/warn/
  force-close loop), `net.c` (XNet/Winsock HTTP using `cg_http`), and
  `launch.ini.example`.

> **Build status.** The portable logic is implemented and **host-unit-tested**;
> the 360 orchestration in `plugin/main.c` + `plugin/net.c` **compiles cleanly on
> the host against agent-core** (non-XDK code paths — the platform code is under
> `#ifdef _XBOX`). There is no verified build for `cg_agent.xex`; the existing
> platform code targets the **Xbox 360 XDK**. On-hardware **GATE 4** requires a
> JTAG/RGH console (hardware-blocked; see
> [`../docs/implement/test-log.md`](../docs/implement/test-log.md)).

## Build (XDK)

Requires the Microsoft **Xbox 360 SDK (XeDK)** and its Visual Studio integration.
Build `plugin/main.c` + `plugin/net.c` + the `agent-core/src/*.c` into a plugin
XEX (`cg_agent.xex`) with `_XBOX` defined. The incomplete plugin deliberately
refuses an `_XBOX` build unless `CONSOLEGATE_EXPERIMENTAL_UNSAFE_BUILD` is
explicitly defined. That flag is for development only; it does not make the
result safe to install. This is a proposed build, not a verified build procedure;
neither a working XDK project nor an XEX is provided.

## Open-source SDK investigation

[xsdk](https://github.com/xenosworks/xsdk/tree/9e6de98f6b5d737bce0fecd2864edae94bdd2637)
is a potential XDK-free route, not a drop-in replacement. Its authors describe
an MIT-licensed SDK for JTAG/RGH consoles and report title testing on hardware.
At this revision, its [plugin documentation](https://github.com/xenosworks/xsdk/blob/9e6de98f6b5d737bce0fecd2864edae94bdd2637/docs/GUIDE.md#plugins)
explicitly marks resident plugin support as unverified on a console.

- The standard plugin build links a restricted runtime, not the title runtime or
  newlib. Selectively linking extra routines does not establish that they are
  safe in a resident plugin. The generic `cg_json` reader still uses heap
  allocation and floating point and is not suitable for this runtime.
  Networking, formatting, file access, and time also require adaptation.
  Title socket and UI support does not establish that those APIs work from a
  resident plugin.
- The poll codec, HTTP framing, and signing primitives use bounded storage and
  integer arithmetic without standard I/O formatting. A link-only xsdk plugin
  probe also covers portable enforcement and single-slot outbox helpers with
  selected newlib string routines and checks for
  floating-point and VMX instructions. This does not build the agent or prove
  plugin runtime safety.
- A broader link-only probe of the portable enforcement loop failed: newlib's
  `snprintf` pulled in unavailable thread, heap, and file runtime functions.
  The probe used host platform stubs, not Xbox networking or UI, and its failure
  does not establish a safe workaround.
- The plugin must use a non-conflicting load address, and compatibility with
  the target kernel, dashboard, and other plugins remains unverified. Its
  notification and title-launch capabilities also need independent validation.
- The toolchain and a sparse SDK checkout were built in user-local WSL storage,
  without installing system packages or checking out the disputed test corpus.
  The checkout, compiler, and prerequisite libraries are under
  `~/.cache/consolegate-xsdk-9e6de98f`; using the compiler requires
  `LD_LIBRARY_PATH=$HOME/.cache/consolegate-xsdk-9e6de98f/prereqs/usr/lib/x86_64-linux-gnu`.
  No console XEX was generated or run.
- Review [xsdk's notices](https://github.com/xenosworks/xsdk/blob/9e6de98f6b5d737bce0fecd2864edae94bdd2637/THIRD_PARTY_NOTICES.md)
  before using or distributing it. The upstream
  [scope document](https://github.com/xenosworks/xsdk/blob/9e6de98f6b5d737bce0fecd2864edae94bdd2637/SCOPE.md)
  describes a shader test corpus of disputed provenance; do not assume every
  repository asset is cleared for use or redistribution.

An eventual port needs a reproducible build and host tests first, followed by
separately approved, supervised console testing. Neither this investigation nor
an emulator test can establish that a plugin is safe to install or flash.
Xenia's `NtFlushBuffersFile` implementation is a no-op, so even an emulator
storage test cannot establish power-loss durability for an Xbox usage outbox.
The pinned Canary build implements `XeCryptRandom` with `mt19937_64`, which is
not a cryptographic random generator; emulator output cannot validate the real
console's randomness.

To repeat the poll-codec link check in WSL with the locally built toolchain:

```bash
export BASE="$HOME/.cache/consolegate-xsdk-9e6de98f"
export LD_LIBRARY_PATH="$BASE/prereqs/usr/lib/x86_64-linux-gnu"
make -C agent-360 xsdk-check XSDK_ROOT="$BASE/xsdk" XSDK_TOOLCHAIN="$BASE/compiler"
```

The resulting ELF is a link probe with an arbitrary address, not an XEX; never
load it on a console. Networking, notifications, title changes, storage, and
other required plugin behavior remain unimplemented or unverified.

## Emulator investigation

[Xenia Canary](https://github.com/xenia-canary/xenia-canary) is an Xbox 360
emulator, not a full JTAG/DashLaunch or NAND emulator. Its experimental
[per-title plugin loader](https://github.com/xenia-canary/game-patches/blob/main/.github/Plugin-Docs.md)
can help exercise guest code, but does not prove a plugin survives a title
change or behaves safely on a console.

The [official Windows release `47c5fe5`](https://github.com/xenia-canary/xenia-canary/releases/tag/47c5fe5)
(2026-12-06) was downloaded and its archive SHA-256 verified against GitHub's
release metadata:
`3e1051f92b63a2af69fbe7891d6aafb8b9c58c5fbc1f7e88d65b262fcb617fde`.
With that build and the xsdk version above, a standalone test title exercised
the poll codec and response-MAC verification in Xenia.
The experimental plugin loader also ran the poll parser on a plugin-created
thread. A reduced plugin also exercised memory-only outbox preparation and
enforcement selection on that thread. However, that Xenia build did
not implement `XexUnloadImageAndExitThread`: the plugin hit an undefined
external call after its parser test. Its load/unload lifecycle was **not**
validated. These tests are emulator evidence only, not hardware safety tests.
A larger plugin probe including authenticated receipt verification stalled
during loading; its cause is unknown. The reduced probe omits that verification,
which is instead exercised in the standalone title and live-Hub test.
The reduced meter plugin also stalled once after a codec change. Compiling the
codec with per-function sections reduced its linked ELF, and two subsequent
offline-suite runs passed; the stall's root cause and plugin lifecycle remain
unverified.

The emulator-only title additionally tests warning/action selection and the
experimental outbox with **in-memory** storage and a signed receipt. It is not
a persistent Xbox storage test or running parental-control agent. A separate
emulator-only guest has also paired with an isolated Hub over loopback, verified
signed time, authorized a PIN session in a simulated journal, reserved usage,
retried a usage report after a simulated restart and lost receipt, and retained
later reservations. It rejected a mismatched receipt and recovered from an
uncertain simulated journal write, and retried a signed override record before
observing `LOCKED / usage-unresolved`. The Hub retained exactly one usage report
and one override record. Its journal and anchor were in memory.
This tests neither the resident transport nor console networking. The outbox
remains unwired: the experimental meter has one report slot and an accumulator,
but no proven durable backend and requires authenticated, durably committed Hub
receipts before removal.

To build the two **emulator-only** test XEXs in WSL:

```bash
export BASE="$HOME/.cache/consolegate-xsdk-9e6de98f"
export LD_LIBRARY_PATH="$BASE/prereqs/usr/lib/x86_64-linux-gnu"
make -C agent-360 xsdk-xenia-smoke XSDK_ROOT="$BASE/xsdk" XSDK_TOOLCHAIN="$BASE/compiler"
```

The title and plugin are in `agent-360/build/xsdk-check/`, with
`do-not-install` in their names. **Never copy either XEX to a console.** Run
the title with Xenia Canary and check its log for `CG_XENIA_CODEC_SMOKE_PASS`.
Also check for `CG_XENIA_RESPONSE_MAC_PASS`, `CG_XENIA_HTTP_AUTH_PASS`,
`CG_XENIA_OUTBOX_MEMORY_PASS`, `CG_XENIA_METER_MEMORY_PASS`, and
`CG_XENIA_ENFORCEMENT_LOGIC_PASS`.
For the plugin probe, follow Xenia's per-title plugin instructions above, using
title ID `43474731` and the title's `Module Hash` from the Xenia log (which can
change after a rebuild). Check for `CG_XENIA_PLUGIN_PARSE_PASS` and also inspect
`CG_XENIA_PLUGIN_OUTBOX_PASS`, unresolved imports, and errors; pass markers do
not mean the plugin lifecycle succeeded. The reduced plugin also checks
`CG_XENIA_PLUGIN_METER_PASS` for in-memory prepaid usage reservations.

To rerun the live-Hub guest test on Windows with this xsdk installation, run
from `hub/`:

```powershell
node --import tsx ..\agent-360\test\xenia_live_hub.ts C:\path\to\xenia_canary.exe
```

It binds an ephemeral loopback port, uses a disposable Hub and test credentials,
builds an emulator-only XEX, and stops its own emulator process. It does not test
real Wi-Fi, durable storage, or hardware.

An additional standalone `xsdk-xenia-pin` test checks the Argon2id vector,
wrong PIN, and an in-memory override authorization and restart. Build it with
the same variables as above and run `xenia-pin-do-not-install.xex` in Xenia;
check for `CG_XENIA_PIN_PASS` and `CG_XENIA_OVERRIDE_MEMORY_PASS`. It allocates
19 MiB through an emulator-only allocator. This does not establish that the
allocation, PIN handling, or override is safe in a resident console plugin.
The verifier and authorization helper are not wired into the agent.
An emulator-only plugin probe also ran the verifier on a plugin-created thread;
its reduced restricted-runtime binary passed the no-floating-point/VMX check.
Its 19 MiB allocation, thread lifecycle, and operation during title changes
remain unverified on hardware.
The same title also checks `CG_XENIA_SESSION_MEMORY_PASS`: an in-memory
authorization must be accompanied by a prepaid reservation, and an uncertain
write disables permission. It does not exercise production storage or enforcement.
`CG_XENIA_SESSION_JOURNAL_PASS` additionally exercises the journal/session
adapter with a simulated anchor in memory.
An attempt to run the combined session and PIN code as one plugin stalled
during Xenia's plugin loading, including with size optimization. The components
were exercised separately on plugin threads; their combined plugin execution
and the loader stall remain unverified.

For the PIN and isolated storage restart/corruption probes, run from `hub/`:

```powershell
node --import tsx ..\agent-360\test\xenia_offline_smoke.ts C:\path\to\xenia_canary.exe
```

The storage probe uses a hard-coded test key, a single overwritten file and
Xenia's writable cache. It detects the injected corruption but cannot detect
rollback or establish atomicity, flush durability, or a console-safe backend.
Another emulator-only probe persists the journal and session across Xenia
process restarts and tests page corruption and restoring older pages while its
separate simulated anchor stays current. That anchor is just another writable
test file: restoring it together with the pages defeats rollback detection.
Xenia also does not implement a real durable flush. Neither probe supplies a
protected key or anchor, reliable power-loss storage, or console integration.

Host compile-check of the non-platform paths (catches integration/type errors):

```bash
gcc -std=c99 -Wall -Wextra -Iagent-core/include -Iagent-360/plugin \
    -c agent-360/plugin/main.c agent-360/plugin/net.c
```

`make -C agent-360 net-test` exercises the XDK networking branch with host
socket and clock mocks, including partial I/O, response framing, timeouts, and
refusing to send when a configured signing key cannot be used. Token-bearing
requests now require a signing key and a valid response MAC, with nonces
obtained from `XeCryptRandom`; obvious constant or repeated output is rejected.
These are mock-tested only. The actual XDK declaration, plugin availability,
and randomness of the kernel API are not yet verified on a console. An
authenticated Hub-time bootstrap supplies request timestamps without relying
on the console wall clock; this does not establish trusted offline time or
clear the Hub's separate console-clock tamper check.

XAM's nonblocking connect completion uses the `select` write and exception
sets rather than `SO_ERROR`, which the pinned xsdk's
[hardware notes](https://github.com/xenosworks/xsdk/blob/9e6de98f6b5d737bce0fecd2864edae94bdd2637/docs/HARDWARE.md)
report XAM rejects. The change is mock-tested, not verified in the resident
plugin or on this console.

Ethernet is not intrinsically required: a compatible Xbox Wi-Fi connection and
the laptop can use the same local network, including a laptop hotspot if it
allows communication between clients and the laptop. Allow the Hub's TCP port
8088 and, for broadcast discovery, UDP port 8099 through the laptop firewall.
Client isolation or routed networks may block discovery. This prototype's
transport uses an IPv4 address, and pairing/discovery are not yet a complete,
tested setup flow.

## Installation

Installation is not supported yet. The sample boot entries are commented out;
leave the console's existing boot configuration and NAND unchanged.

## Intended enforcement behaviour

| State | Hard mode | Soft mode |
|---|---|---|
| WARNING | overlay at 60/30/15/5 min (`cg_warn_check`) | same |
| GRACE | save-countdown overlay | same |
| LOCKED (in game) | **force-close** → dashboard + `PLAY_INTERRUPTED` | persistent nag + `PLAY_BEYOND_DOWNTIME` |
| LOCKED (at dashboard) | lock screen, no game reachable | same |

The prototype reports monotonic minute deltas, but can lose usage across failed
polls, power cycles, and game transitions. Do not rely on quota enforcement.

## `cg_dash` (parent-facing dashboard XEX)

The dashboard, pairing interface, and lock-screen menu are not implemented.

## GATE 4 (on hardware — pending)

The historical plan in
[`../docs/implement/14-implementation-checklist.md`](../docs/implement/14-implementation-checklist.md)
§Phase 4 is not an approved test procedure. Hardware tests, boot changes, and
NAND changes remain out of scope until there is a verified build and a separately
approved recovery and test plan.
