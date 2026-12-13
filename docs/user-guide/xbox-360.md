# Xbox 360: prototype status and prerequisites

> **Do not install ConsoleGate on an Xbox 360.** Pairing, the on-console
> dashboard and lock screen, reliable accounting, and enforcement are not
> complete. The resident plugin has not been validated on hardware. Do not
> change boot settings, disable recovery paths, write NAND, or modify eFuses.

The Xbox work is an experimental prototype, not a released parental-control
product. Its emulator tests do not establish that it is safe on a console,
resists tampering, or prevents lost usage. See the
[Xbox agent status](../../agent-360/README.md) for what has actually been tested.

## What remains

- Implement and integrate pairing, the dashboard, lock screen, and a resident
  enforcement loop. Confirm that notifications, title changes, and recovery
  behave correctly on the specific console.
- Establish secure provisioning for the parent PIN verifier and credentials.
  The signed plaintext transport authenticates messages but does not encrypt
  them; do not send a PIN or its offline verifier over that transport.
- Establish power-loss-safe storage and a separately protected monotonic anchor,
  or agree on a different threat model. The current two-slot journal cannot
  detect a rollback of both its pages and its anchor. No suitable Xbox anchor
  has been established; the console's irreversible, finite eFuses are **not**
  an approved application counter. See
  [agent-core](../../agent-core/README.md) and
  [Free60's fuseset description](https://github.com/Free60Project/wiki/blob/master/docs/Hardware/Fusesets.md).
- Establish trustworthy date evidence for offline usage. Until then, reported
  usage remains unresolved and the Hub stays locked rather than guessing a day.
- Validate durable Hub receipts before removing local records. The prototype
  retains override records even after a signed receipt.

## Information needed for a future hardware plan

Before any hardware test, identify the console model or motherboard revision,
dashboard and kernel versions, JTAG/RGH method if known, and existing dashboard
and plugin names. Also establish whether a verified, console-specific backup and
an independently usable recovery method are available, and who can perform
recovery. Do not post or transmit CPU keys, NAND images, passwords, tokens, or
other console secrets.

The laptop and Xbox can communicate over compatible Wi-Fi on the same private
IPv4 network; Ethernet is not inherently required. Client isolation or firewall
rules may block communication. A direct USB-A-to-USB-A cable is not a suitable
network connection.

Hardware tests require a separately reviewed plan and explicit approval. Initial
inventory and network checks do not authorize copying or launching a prototype,
changing `launch.ini`, or performing any flashing. Even after testing, a
zero-brick-risk guarantee is not possible.

For the Wii, see [the Wii guide](wii.md).
