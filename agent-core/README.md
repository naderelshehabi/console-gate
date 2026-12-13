# agent-core

Portable **C99** shared by the ConsoleGate **Wii** and **Xbox
360** agents. It holds all the platform-independent agent logic so the hardware
layers (libogc / XDK) stay thin, and so the logic can be **unit-tested on the
host** even though the consoles themselves can't be built/run here.

## Modules

| File | Responsibility |
|---|---|
| `cg_json.[ch]` | Small JSON reader (objects/arrays/strings/numbers/bools/null/nesting) for parsing Hub responses |
| `cg_http.[ch]` | Build HTTP/1.1 requests and validate response framing; optionally authenticate a signed response against its request |
| `cg_proto.[ch]`, `cg_poll_parse.c` | Build poll and experimental usage bodies and parse responses with bounded stack space, no heap, and integer-only numeric fields ([protocol §8.6](../docs/implement/08-protocol-api.md)) |
| `cg_outbox.[ch]` | Experimental one-report state machine: persist before send, authenticate and match the receipt before removal, and stop on uncertain storage writes |
| `cg_usage_meter.[ch]` | Experimental prepaid-minute reservations and a separate immutable pending report |
| `cg_offline_pin.[ch]` | Experimental Argon2id PIN verifier, built separately with the vendored Argon2 reference implementation |
| `cg_offline_override.[ch]` | Experimental bounded authorization ledger with persisted attempts and fail-closed restart |
| `cg_offline_session.[ch]` | Experimental coordinator requiring both a recorded authorization and a prepaid usage reservation |
| `cg_journal.[ch]` | Experimental two-slot authenticated journal with an independently protected monotonic anchor |
| `cg_session_journal.[ch]` | Versioned, validated serialization joining the offline session to the journal |
| `cg_agent.[ch]` | Decision logic: time-trust (high-water/rollback/default-clock), fail-closed grace window, Wii won't-finish launch guard, session accounting, command handling ([time & tamper](../docs/implement/09-time-and-tamper.md)) |
| `cg_enforce.[ch]` | In-game (360) enforcement: graduated-warning fire-once scheduler, soft/hard action selector (warn/grace/force-close/nag/lock), monotonic minute accounting ([360 agent](../docs/implement/04-console-xbox360.md)) |
| `cg_hmac.[ch]` | SHA-256 + HMAC-SHA256 (no crypto library), for request signing |
| `cg_sign.[ch]` | Build request signatures and verify response MACs (R-04 / [protocol](../docs/implement/08-protocol-api.md)) |

No I/O, no platform calls — pure functions the platform layer drives.
The outbox and usage meter have no production storage backend or console integration.
Its commit callback requires atomic durable writes and rollback/corruption
detection from the backend. Removal also requires a Hub with durable receipts,
which has not been established. A full slot must stop further unrecorded play;
this helper alone does not enforce that. Do not rely on it for accounting.
The meter commits a full minute before permitting up to 60 seconds, and retains
additional reservations separately while a report is in flight. A restart
cancels the in-memory permit; an interrupted minute may be overcharged. It
needs a platform scheduler that stops play at the deadline, a real durable
backend, and a Hub with durable receipts. It does not infer a day for usage.
The PIN primitive uses Argon2id v19 (19 MiB, two passes, one lane) with a
16-byte CSPRNG salt and accepts 4–12 numeric digits. It is not connected to
pairing, production storage, or enforcement and cannot provide an offline
unlock. Four-digit PINs remain vulnerable to offline guessing if a verifier is
copied. The vendored Argon2 reference
20190702 source is licensed under CC0-1.0 or Apache-2.0; see its `LICENSE`.
The separate override helper requires an atomic durable backend with corruption
and rollback detection. It retains up to eight authorizations until reconciliation,
records each attempt before checking the PIN, waits five minutes after five
attempts (restarting the wait after reboot), and cancels its in-memory timer on
restart. It does not record play or deliver a usable bypass; no production
storage backend or agent-side network synchronization exists. The session can
build retained override requests and verify matching signed Hub receipts, but
receipt verification never deletes the local ledger.
The session coordinator commits the override and usage together through a
single backend callback and grants a short-lived permit only when both exist.
It is not connected to the Xbox agent or any actual enforcement scheduler.
The experimental journal checks both authenticated pages, refuses missing or
corrupt pages, rejects stale writers, and fails closed on uncertain writes.
It only detects rollback when its key and monotonic anchor are separately
protected, and the anchor and page writes meet the durability contracts in
`cg_journal.h`. It requires serialized operations across all processes. Partial
provisioning can require recovery. No such Xbox backend or protected anchor has
been established. HMAC does not encrypt the PIN verifier. The session-journal
adapter stores a versioned, endian-independent snapshot; neither it nor its
emulator tests turns the prototype into an installable agent.

## Test

```bash
cd agent-core
make test        # builds with the host C compiler and runs the suite
make pin-test    # experimental Argon2id primitive and failure tests
```

The suite covers `test_json.c`, `test_http.c`, `test_proto.c`, `test_agent.c`,
`test_enforce.c`, and `test_hmac.c`. Compiles clean under `-Wall -Wextra`.
`test_hmac.c` includes published SHA-256/HMAC vectors and a **cross-language pin** —
`cg_sign` must produce the exact signature the Hub's `hub/src/auth/signing.ts` does.

## Cross-language contract check

The `tool` target builds `cg_parse_tool`, which parses a Hub `/agent/poll`
response from stdin and prints what the agent extracts — used to verify the C
parser against a **real** Hub response:

```bash
make tool
curl -s -XPOST .../api/v1/agent/poll -H "Authorization: Bearer <token>" -d '{}' \
  | build/cg_parse_tool
# ok=1 state=LOCKED reason=locked-by-parent ... commands=1
# command[0] type=LOCK_NOW id=...
# launch_guard=BLOCK
```

The Hub side locks this contract with `hub/src/api/agent-contract.test.ts`, so a
drift in the response shape fails CI before it can break the native agents.

## Consumers

- [`../agent-wii`](../agent-wii) — Wii gatekeeper (libogc/devkitPPC). **Glue written; hardware build pending.**
- [`../agent-360`](../agent-360) — Xbox 360 plugin (XDK). **Glue written + host-compiles against this core; XDK build pending.**
