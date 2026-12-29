# PS5 Presence Server

A small PS5 payload that tells [ps5-presence](https://github.com/ZoniBoy00/ps5-presence)
which title is running, so it works without etaHEN or nexHEN.

It only reads which app is open. It changes nothing on the console.

Tested on a PS5 with firmware 14.40. Other firmware versions have not been tried.

## Use

1. Download `ps5-presence-server.elf` from the
   [latest release](https://github.com/ZoniBoy00/ps5-presence-server/releases/latest).
2. Start it after the jailbreak: add it to Payload Manager's
   autoload list, after kstuff, or send it to port 9021.
3. Enter the console's IP address in ps5-presence and keep port 8000.

Don't run it together with the RPC server of etaHEN or nexHEN: they use the same port.
Sending the payload again replaces the running one.

## Protocol

TCP port 8000, up to eight clients. Each gets one line when it connects, when the title
changes and every ten seconds:

| Line | Meaning |
| --- | --- |
| `PPSA01284` | Title ID of the running app |
| `No game running.` | Home screen |
| `Failed to get title ID.` | An app is running, but its ID could not be read |

There is no password, so anyone on the same network can see the title ID.

## Building

You need LLVM 20 or newer and [ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk).

**The SDK's v0.50 release does not support firmware 14.40:** payloads built with it stop
before they start. Until there is a newer release, build `crt1.o` from the SDK's current
source (`crt` folder) and replace `target/lib/crt1.o` with it.

- Windows: set `PS5_PAYLOAD_SDK` to the SDK's folder and run `build.cmd`.
- Linux and macOS: `make PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk` (not tried yet).

## License

GPL-3.0-or-later, like the SDK code it is linked with.
