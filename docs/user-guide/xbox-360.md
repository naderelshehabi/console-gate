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

The Hub web interface has an **Offline reports** tab for records it has received.
Hub receipt times are not proof of when play or authorization occurred, and an
empty list does not prove there was no offline activity. The tab cannot resolve
unverified usage or install an Xbox agent.

## Information needed for a future hardware plan

Before any hardware test, identify the console model or motherboard revision,
dashboard and kernel versions, JTAG/RGH method if known, and existing dashboard
and plugin names. Also establish whether a verified, console-specific backup and
an independently usable recovery method are available, and who can perform
recovery. Do not post or transmit CPU keys, NAND images, passwords, tokens, or
other console secrets.

## Prepare a network connection

These steps only prepare for future, separately approved tests; they do not
install the prototype or make the Xbox manageable by this app. Hub HTTP
traffic is not encrypted, so use only synthetic test credentials and data
until a confidential provisioning and transport method is established.

1. Connect the Windows laptop and Xbox to the same trusted private network.
   A separate network without internet access is preferable for a modified
   console; avoid signing in to Xbox Live. Do not expose console services to
   the internet.
2. On the Xbox's original dashboard, open **Settings > System > Network
   Settings**, choose the Wi-Fi network and enter its password locally.
   Some original Xbox 360 models need a compatible wireless adapter. If a
   custom dashboard is in use, its menus can differ. Leave existing IP settings
   unchanged and note the console's IPv4 address under **Configure Network**. See
   [Xbox Support's wireless settings guide](https://support.xbox.com/en-IE/help/xbox-360/networking/configure-wireless-settings).
3. On the laptop, run `ipconfig` in PowerShell and note the IPv4 address for
   the connected Wi-Fi adapter. Don't share the full output or Wi-Fi password.
4. On the laptop, run `ping <Xbox IPv4 address>`, substituting the address from
   step 2. A reply indicates basic network reachability; no reply is
   inconclusive because the console or network may not answer ping. Guest
   network client isolation, separate subnets, or firewall rules may prevent
   communication. Do not disable firewall protection or open ports broadly.
5. Report the two local IPv4 addresses, whether ping replied, the dashboard and
   plugin names, and whether a remote management service is already running.
   Do not send usernames, passwords, CPU keys, NAND images, or tokens. Having an
   IP address alone does not establish a usable management connection.

If Wi-Fi is incompatible, connect the Xbox by Ethernet to the same router or
switch and select **Wired Network**; the laptop can remain on Wi-Fi if both
devices can reach each other. Ethernet is not inherently required. A direct
USB-A-to-USB-A cable is not a suitable network connection.

Hardware tests require a separately reviewed plan and explicit approval. Initial
inventory and network checks do not authorize copying or launching a prototype,
changing `launch.ini`, or performing any flashing. Even after testing, a
zero-brick-risk guarantee is not possible.

For the Wii, see [the Wii guide](wii.md).
