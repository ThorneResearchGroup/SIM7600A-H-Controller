# SIM7600 Messenger

A GTK 4 desktop messenger for the Waveshare SIM7600A-H HAT. It keeps SMS, contacts, and call history in SQLite, reads registration, signal, and bearer settings with libmm-glib, and still opens the AT port for voice. ModemManager keeps the modem.

This is not an emergency telephone. Keep another way to place an emergency call.

Version 2.0.0. The license is MIT.

## What it does

The main window is a contact list. It shows the SIM number, operator, registration, and signal. Double-click a contact to open a chat in its own window. Enter sends. Shift+Enter inserts a newline. The composer shows the alphabet, units, and SMS part count.

Search filters the contact list as you type. Enter in the search box searches message bodies.

Tools open in their own windows: calls, the SIM phonebook, mobile data, GNSS, USSD, modem TCP/UDP sockets, HTTP, FTP, and email. SMS uses PDU mode (GSM 7-bit, or UCS-2 when the text needs it), including multipart messages and delivery reports.

The HAT jack and this computer are the two audio routes. This computer uses the Settings playback and microphone devices, including a Bluetooth headset.

## Build

Debian, Ubuntu, or Raspberry Pi OS Bookworm. The code stays on the GTK 4.8 API.

Packages:

- `build-essential`, `cmake`, `pkg-config`, `gcc`
- `libgtk-4-dev`, `libsqlite3-dev`, `libasound2-dev`, `libpulse-dev`, `libcmocka-dev`, `libosmocore-dev`, `libgps-dev`, `gpsd`, `libcurl4-openssl-dev`, `libmm-glib-dev`, `modemmanager`
- `libgstreamer1.0-dev`, `libgstreamer-plugins-base1.0-dev`, `gstreamer1.0-plugins-base`, `gstreamer1.0-plugins-good`
- `network-manager` (used when a data session should become the Pi's default route)
- `mmsd-tng` (session-bus service for sending a picture message)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
sudo cmake --install build
```

`install.sh` installs those packages, adds your user to `dialout` when needed, builds Release, and installs to `/usr/local`. It does not start the modem. Log out and back in if your account was just added to `dialout`.

The installed names are `sim7600-messenger`, `sim7600-messengerd`, and `sim7600-messenger.desktop`. `sim7600-messengerd` is the systemd system service. The window and the CLI are clients of that service. Quitting the window leaves the modem registered. Only the daemon opens the AT port.

`sim7600-messenger-client` is the window built from source on Windows and macOS. It links GTK, GLib, and GStreamer only, with no installer and no signing. Windows uses MSYS2 or vcpkg. macOS uses Homebrew.

## Run

```bash
sim7600-messenger
sim7600-messenger --port /dev/ttyUSB2 --baud 115200
sim7600-messenger --help
sim7600-messenger --version
```

Do not run it as root. A second launch raises the existing window.

If the service is not running, the window shows `Service is not running` and Retry. The daemon does not run `mmcli --inhibit-device`. ModemManager keeps the modem. Voice calls and the AT command path run in the daemon.

A window on another computer uses the same password. Set that password from This computer, then choose Remote, enter the HAT's IP, and connect. The daemon serves the messenger API on port 53760.

`--port` and `--baud` override the saved configuration for one launch. The port string must fit in the saved port field.

## Files

- Daemon state: `/var/lib/sim7600-messenger` (mode `0700`, owner `sim7600`)
- Daemon configuration: `/etc/sim7600-messenger` (mode `0700`, owner `sim7600`)
- Database: `/var/lib/sim7600-messenger/messenger.sqlite3` (starts empty; the daemon does not open `~/.local/share/sim7600-messenger/`)
- Log: `/var/lib/sim7600-messenger/app.log` (rotated at 1 MiB, one backup)
- Bus name: `org.thorne.sim7600.Messenger`

The window may still keep its own geometry under `~/.config/sim7600-messenger`. The log records an SMS peer and length only. It does not record message bodies, PIN, PUK, or passwords. Incomplete multipart SMS parts stay in `sms_parts` until every part has arrived.

Settings can store the APN, FTP login, and mail login. A SIM PIN is asked in a dialog and is not saved.

## Data, sockets, and files

Pi internet and the modem's own IP stack are mutually exclusive. Switching asks for confirmation. Without NetworkManager the app tries `dhcpcd`, then `udhcpc`, for IPv4 only.

A TCP listener and active FTP use the modem's address. Carrier NAT often blocks inbound connections. Transparent socket mode seizes the AT port until you send `+++`.

HTTP, FTP, and mail use libcurl on this computer. MMS retrieval still uses the modem AT HTTP commands. A picture message is sent with mmsd-tng (`org.ofono.mms`) on the session bus. HTTP responses larger than 1 MiB are not shown in the window. Mail attachments are capped at 5 MiB.

## Tests

```bash
CC=gcc-14 cmake -S . -B /tmp/sim7600-build -DSIM7600_SANITIZERS=ON
cmake --build /tmp/sim7600-build
ctest --test-dir /tmp/sim7600-build --output-on-failure
```

Use `gcc-14` on machines whose default `cc` cannot link the address sanitizer. Coverage is a separate build without sanitizers. `cmake/coverage.sh` prints a report and exits non-zero below 100 percent line or branch coverage. CI runs that script once the tree is already at 100 percent. CI runs the sanitizer tests with gcc and clang, plus a gcc coverage build. GTK code under `src/ui/` is outside the coverage gate.

## Hardware checklist

Confirm these on a real HAT before relying on the app:

- GSM and UCS-2 SMS, a multipart message, and a delivery report
- Answer, decline, the HAT jack, and this computer's playback and microphone devices
- Unplug and reconnect
- LTE data with Wi-Fi left preferred, then an internal-stack HTTPS GET
- FTP directory listing and one mail message
- A GNSS fix, a USSD session, and a phonebook write
- PIN cancel
- A second launch raises the existing window

The modem's bands depend on the HAT variant and the carrier. The SIM7600A-H product page lists LTE B2/B4/B12 and UMTS B2/B5.

## Notes

Only one program can use the AT port. Quit other serial clients before Retry if the port is busy.

An incomplete multipart SMS is stored in `sms_parts` and loaded when the daemon starts. A restart does not drop those parts. Sync imports the modem inbox and the SIM inbox, then deletes the modem copy.

Deleting a conversation removes its messages. The contact and the call history stay.
