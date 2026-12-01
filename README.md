# SIM7600 Messenger

A local terminal SMS/call client for the Waveshare SIM7600A-H 4G HAT. It uses the modem's AT serial interface and stores message history/contacts in SQLite.

## Install (Raspberry Pi OS Bookworm/Bullseye)

```bash
unzip sim7600-messenger.zip
cd sim7600-messenger
chmod +x install.sh
./install.sh
```

Log out and back in if the installer added your account to `dialout`, then run:

```bash
.venv/bin/sim7600-messenger
```

Optional explicit serial port:

```bash
.venv/bin/sim7600-messenger --port /dev/ttyUSB2
```

## Hardware prerequisites

1. Insert an activated SIM with SMS and voice service; disable its SIM PIN or unlock it before using this app.
2. Attach the LTE MAIN antenna. Connect the HAT's USB data port to the Pi (recommended for its modem serial interfaces).
3. Power the HAT with an adequate stable 5 V supply. A marginal Pi/HAT supply can cause modem resets during transmission.
4. Set the HAT's UART selection jumper for the intended control interface. The app auto-detects a responsive AT port; if it cannot, inspect `python -m serial.tools.list_ports -v` and pass the AT port using `--port`.
5. For calls, plug a compatible headset with microphone into the HAT's 3.5 mm audio jack. The application controls call setup/answer/hangup; the HAT's codec/jack carries the voice audio. The app does not route call audio through the Pi's HDMI/USB sound card.

## Keys

- Up/down: choose conversation
- Enter: open conversation
- `n`: start conversation (enter phone number)
- `r` or `m`: compose SMS in selected conversation
- `c`: call selected conversation
- `a`: answer incoming call
- `h`: hang up
- `s`: synchronize modem-stored SMS
- `k`: set a contact name for the selected number
- `q`: quit

## Data and logs

- Messages/contacts/call-related state: `~/.local/share/sim7600-messenger/messages.sqlite3`
- Application log: `~/.local/share/sim7600-messenger/app.log`

## Important operational notes

- Only one program can own the modem's AT port at a time. Stop ModemManager, minicom, gammu, or other serial clients if they have claimed the same port.
- Do not run this app as root. Use the `dialout` group.
- Incoming SMS notifications are processed while the app is running. On startup and with `s`, the app imports messages still stored on the modem. It deletes a modem-stored SMS after importing it to avoid repeated imports.
- SMS text mode is selected. GSM character-set compatibility varies by carrier/modem firmware; Unicode multipart SMS is not guaranteed by this first release.
- The modem's supported bands/service compatibility depend on the exact HAT variant and carrier. Confirm coverage and voice-over-LTE support with your carrier. The SIM7600A-H product page lists LTE bands B2/B4/B12 and UMTS B2/B5; it does not list 2G.
- Emergency calling is not supported as a safety-critical function. Keep another reliable means of emergency communication.
- This is a hardware-dependent first release. Validate incoming/outgoing SMS, caller ID, headset microphone/speaker, and call behavior with your carrier before relying on it.

## Troubleshooting

```bash
python3 -m serial.tools.list_ports -v
groups
ls -l /dev/ttyUSB*
```

If permissions were changed, log out/in. If the port is busy, check `sudo fuser -v /dev/ttyUSB*`. Do not kill system services blindly; identify which process owns the AT port first.
