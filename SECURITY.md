# Security policy

## Reporting a vulnerability

Do not open a public issue for a security problem. Use the "Report a vulnerability" button under the Security tab of the GitHub repository. That creates a private advisory that only the maintainers can read.

Include what you found, how to reproduce it, and which version or commit you tested. You get a first reply within seven days.

## Supported versions

There is no release yet. After the first release, only the latest tagged release receives security fixes.

## What a station stores

| Data | What a station holds |
| --- | --- |
| Received frames | Frames heard passively are printed over USB serial and not stored. Frames of an LP0 offload are stored in flash, in the `frames` partition, until a host has taken them; each inner frame is still encrypted under the tracker's own keys |
| DevAddr of trackers in range | In clear text in every frame |
| Cluster master key | Not present in the default firmware. In the LP0 station variant: in the `cfg` partition, in the clear. It is set and can be read back in the clear, over the cable or over Bluetooth by a host that gave the code on the screen, or by any host nearby when the station is set to ask for no code (D68, D87, D118) |
| The station's own position | With a GNSS fix, every station line carries where the station was when it received the frame (D66). A track of its own is not stored |
| Device keys of trackers, LP1 session keys | Never; they do not leave the server. A device set up as an LP0 tracker (D92) holds a device address and session keys, made by the device itself or given by its user, in the `cfg` partition in the clear, readable back like the cluster key. Give it an address and keys of its own, never those of another tracker |

A station cannot decrypt the frames it carries. A person who holds a station can read which DevAddr was heard, when and how strong, and where the station was at that moment.

## Bluetooth

By default Bluetooth is off until someone switches it on at the station, and it switches itself off again after ten minutes without a host. A host must give the four-digit code that the station shows on its screen, new each time Bluetooth is switched on; only then does the station take commands, which include reading and setting the cluster key, erasing frames and installing firmware. Three wrong codes switch Bluetooth off.

Two settings change that, for a station in a remote place (D118). Both are off at first, and both are set over the cable or by a host that is already let in.

- **Always on.** Bluetooth is on from the start and does not switch itself off. A host still needs the code, and the code shows only after a long press on button A, so someone must still be at the station.
- **Without a code.** A host that connects may give every command at once. Anyone within Bluetooth range can then read and set the cluster key, erase frames and install firmware, without touching the station.

With both on, the station is open to anyone nearby at any time. Use that only where nobody else comes, and know that the cluster key is then as public as the place.

There is no pairing and the link is not encrypted (D87 in `docs/decisions.md`), as with the OpenCollar trackers. Someone who listens to the radio link nearby while a host is connected can read what passes, the code and the cluster key included. Set or show the key over the cable where that matters.

A person who holds the station can switch Bluetooth on and read the code: holding the station is holding its commands, as it is with the cable. The Bluetooth line of the device's menu switches Bluetooth off, and the always-on setting with it.

## A lost or stolen station

An LP0 station holds the cluster master key. When a station is lost, rotate the cluster key on the trackers and on the other stations of that cluster. Frames already on the lost station stay encrypted under the trackers' own keys.

Treat the flash of a station as readable by anyone who holds it.

## Hardening

Firmware update over the cable and over Bluetooth exists, with a size and SHA-256 check and rollback to the previous firmware. The image is not signed: whoever holds the station can install any firmware of this project.

Signed images, Secure Boot and flash encryption are not used and are not planned (D60 in `docs/decisions.md`). The cluster master key is set per deployment by the user; a lost station may expose it, and that risk is accepted. The frames a station carries stay encrypted under the trackers' own keys.

A PIN for connecting to a station may come later (D61).

## Secrets

Never commit keys, real device addresses, EUIs of deployed devices, captured field data or flash backups. Test data is synthetic. If you commit a secret by accident, rotate it first and then tell the maintainers; removing it from history is not enough.
