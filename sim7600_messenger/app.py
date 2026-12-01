#!/usr/bin/env python3
"""SIM7600A-H SMS/call terminal client. Python 3.10+."""
from __future__ import annotations

import argparse
import curses
import logging
import os
import queue
import re
import signal
import sqlite3
import sys
import threading
import time
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path
from typing import Optional

import serial
from serial.tools import list_ports

APP_DIR = Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share")) / "sim7600-messenger"
DB_PATH = APP_DIR / "messages.sqlite3"
LOG_PATH = APP_DIR / "app.log"
BAUD = 115200
PHONE_RE = re.compile(r"^\+?[0-9*#][0-9*#(). -]{3,24}$")


def stamp() -> str:
    return datetime.now().astimezone().isoformat(timespec="seconds")


class Store:
    def __init__(self):
        APP_DIR.mkdir(parents=True, exist_ok=True)
        self.db = sqlite3.connect(DB_PATH, check_same_thread=False)
        self.db.execute("PRAGMA journal_mode=WAL")
        self.db.execute("""CREATE TABLE IF NOT EXISTS messages(
            id INTEGER PRIMARY KEY, peer TEXT NOT NULL, direction TEXT NOT NULL,
            body TEXT NOT NULL, created TEXT NOT NULL, modem_index INTEGER)""")
        self.db.execute("""CREATE TABLE IF NOT EXISTS contacts(
            number TEXT PRIMARY KEY, name TEXT NOT NULL)""")
        self.db.execute("""CREATE TABLE IF NOT EXISTS calls(
            id INTEGER PRIMARY KEY, peer TEXT, direction TEXT, result TEXT,
            started TEXT, ended TEXT)""")
        self.db.commit()
        self.lock = threading.Lock()

    def add_message(self, peer, direction, body, modem_index=None):
        with self.lock, self.db:
            self.db.execute(
                "INSERT OR IGNORE INTO messages(peer,direction,body,created,modem_index) VALUES(?,?,?,?,?)",
                (peer, direction, body, stamp(), modem_index))

    def messages(self, peer=None, limit=500):
        with self.lock:
            if peer:
                return self.db.execute(
                    "SELECT peer,direction,body,created FROM messages WHERE peer=? ORDER BY id DESC LIMIT ?",
                    (peer, limit)).fetchall()[::-1]
            return self.db.execute(
                "SELECT peer,direction,body,created FROM messages ORDER BY id DESC LIMIT ?",
                (limit,)).fetchall()

    def peers(self):
        with self.lock:
            return self.db.execute("""SELECT peer, MAX(id) AS last_id FROM messages
                GROUP BY peer ORDER BY last_id DESC""").fetchall()

    def contact(self, number):
        with self.lock:
            row = self.db.execute("SELECT name FROM contacts WHERE number=?", (number,)).fetchone()
            return row[0] if row else number

    def save_contact(self, number, name):
        with self.lock, self.db:
            self.db.execute("INSERT OR REPLACE INTO contacts(number,name) VALUES(?,?)", (number, name))


class Modem:
    """Single-reader serial driver. AT transactions are serialized; URCs are retained."""
    def __init__(self, port: str, baud: int = BAUD):
        self.port, self.baud = port, baud
        self.ser = serial.Serial(port, baud, timeout=0.2, write_timeout=5)
        self.rx: queue.Queue[str] = queue.Queue()
        self.events: queue.Queue[str] = queue.Queue()
        self.lock = threading.RLock()
        self.stop = threading.Event()
        self.reader = threading.Thread(target=self._read_loop, daemon=True)
        self.reader.start()
        time.sleep(0.4)
        self.command("AT", timeout=3)
        self.command("ATE0")
        self.command('AT+CMGF=1')
        self.command('AT+CSCS="GSM"')
        self.command("AT+CNMI=2,1,0,0,0")
        self.command("AT+CLIP=1")
        self.command("AT+CRC=1")
        self.command("AT+CSDVC=1")  # headset output; audio remains on HAT's 3.5mm jack
        self.command("AT+CLVL=4")

    def _read_loop(self):
        buf = b""
        while not self.stop.is_set():
            try:
                chunk = self.ser.read(256)
                if not chunk:
                    continue
                buf += chunk
                while b"\n" in buf:
                    raw, buf = buf.split(b"\n", 1)
                    line = raw.decode("utf-8", "replace").strip().strip("\r")
                    if line:
                        self.rx.put(line)
            except Exception as exc:
                if not self.stop.is_set():
                    self.events.put("!SERIAL " + str(exc))
                time.sleep(0.5)

    def command(self, command: str, timeout=8, prompt=False):
        with self.lock:
            # Drain stale command-response lines, preserving unsolicited events.
            while True:
                try: self.rx.get_nowait()
                except queue.Empty: break
            self.ser.write((command + "\r").encode("ascii", "replace"))
            self.ser.flush()
            lines, deadline = [], time.monotonic() + timeout
            while time.monotonic() < deadline:
                try: line = self.rx.get(timeout=max(0.05, deadline-time.monotonic()))
                except queue.Empty: break
                if line in ("OK", "ERROR") or line.startswith("+CME ERROR") or line.startswith("+CMS ERROR"):
                    lines.append(line)
                    return lines
                if prompt and ">" in line:
                    lines.append(line)
                    return lines
                if self._is_urc(line):
                    self.events.put(line)
                else:
                    lines.append(line)
            raise TimeoutError(f"Timed out waiting for response to {command!r}: {lines[-5:]}")

    @staticmethod
    def _is_urc(line):
        return (line in ("RING", "NO CARRIER", "BUSY", "NO ANSWER") or
                line.startswith(("+CMTI:", "+CMT:", "+CLIP:", "VOICE CALL:", "+CRING:", "!SERIAL")))

    def send_sms(self, number, body):
        with self.lock:
            while True:
                try: self.rx.get_nowait()
                except queue.Empty: break
            self.ser.write(f'AT+CMGS="{number}"\r'.encode())
            self.ser.flush()
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                try: line = self.rx.get(timeout=0.25)
                except queue.Empty: continue
                if ">" in line: break
                if self._is_urc(line): self.events.put(line)
            else: raise TimeoutError("Modem did not present SMS prompt")
            self.ser.write(body.encode("utf-8") + b"\x1a")
            self.ser.flush()
            lines, deadline = [], time.monotonic() + 60
            while time.monotonic() < deadline:
                try: line = self.rx.get(timeout=0.5)
                except queue.Empty: continue
                if self._is_urc(line): self.events.put(line)
                else: lines.append(line)
                if line == "OK": return lines
                if line == "ERROR" or line.startswith("+CMS ERROR"):
                    raise RuntimeError("SMS send failed: " + line)
            raise TimeoutError("Timed out sending SMS")

    def read_sms(self, index):
        return self.command(f"AT+CMGR={int(index)}", timeout=12)

    def delete_sms(self, index):
        return self.command(f"AT+CMGD={int(index)}")

    def close(self):
        self.stop.set()
        try: self.ser.close()
        except Exception: pass


def detect_port(explicit=None):
    if explicit:
        return explicit
    candidates = []
    for p in list_ports.comports():
        desc = (p.description or "").lower()
        hwid = (p.hwid or "").lower()
        if any(x in desc + " " + hwid for x in ("sim7600", "cp210", "silicon labs", "qualcomm", "wwan")):
            candidates.append(p.device)
    candidates += [p.device for p in list_ports.comports() if p.device not in candidates]
    for port in candidates:
        try:
            with serial.Serial(port, BAUD, timeout=0.5) as s:
                s.write(b"AT\r")
                time.sleep(0.4)
                if b"OK" in s.read(512):
                    return port
        except Exception:
            pass
    return None


def parse_cmgl(lines):
    found, i = [], 0
    while i < len(lines):
        m = re.match(r'\+CMGL:\s*(\d+),"([^"]*)","([^"]*)"', lines[i])
        if m:
            idx, status, sender = int(m.group(1)), m.group(2), m.group(3)
            body = lines[i+1] if i+1 < len(lines) else ""
            found.append((idx, sender, body, status))
            i += 2
        else: i += 1
    return found


class Messenger(curses.wrapper if False else object):
    pass


def run_ui(stdscr, modem, store):
    curses.curs_set(0)
    stdscr.nodelay(True)
    stdscr.keypad(True)
    selected = 0
    peers = []
    current = None
    status = "Connected to " + modem.port
    input_mode = None
    draft = ""
    call_state = "Idle"
    call_peer = ""
    call_started = None
    last_refresh = 0
    last_signal_update = 0
    signal_text = "Signal checking..."
    unread = set()

    def refresh_peers():
        nonlocal peers, selected, current
        peers = [r[0] for r in store.peers()]
        if current not in peers: current = peers[0] if peers else None
        selected = min(selected, max(0, len(peers)-1))

    def draw():
        stdscr.erase()
        h, w = stdscr.getmaxyx()
        title = " SIM7600 MESSENGER  |  SMS + VOICE "
        stdscr.addnstr(0, 0, title, w-1, curses.A_REVERSE | curses.A_BOLD)
        stdscr.addnstr(1, 1, f"{status}   {signal_text}   Call: {call_state}", w-2)
        left = max(22, min(31, w//3))
        stdscr.addnstr(3, 1, "CONVERSATIONS", left-2, curses.A_BOLD)
        stdscr.addnstr(3, left, "MESSAGES", w-left-1, curses.A_BOLD)
        for i, peer in enumerate(peers[:max(0,h-8)]):
            label = store.contact(peer)
            attr = curses.A_REVERSE if i == selected else curses.A_NORMAL
            if peer in unread: attr |= curses.A_BOLD
            stdscr.addnstr(4+i, 1, f"{label[:left-5]} {peer[-5:]}", left-2, attr)
        stdscr.vline(3, left-1, curses.ACS_VLINE, max(1,h-5))
        if current:
            stdscr.addnstr(4, left+1, f"Conversation: {store.contact(current)} ({current})", w-left-3, curses.A_BOLD)
            msgs = store.messages(current, max(10,h-10))
            for j, (peer, direction, body, created) in enumerate(msgs[-max(0,h-10):]):
                y = 5+j
                if y >= h-4: break
                who = "YOU" if direction == "out" else store.contact(peer)
                line = f"{created[11:16]} {who}: {body}"
                stdscr.addnstr(y, left+1, line.replace("\n"," ")[:max(1,w-left-3)], w-left-3)
        stdscr.hline(h-4, 0, curses.ACS_HLINE, w)
        if input_mode:
            prompt = {"sms":"Send SMS to " + str(current or "number") + ": ",
                      "number":"Phone number: ", "contact":"Contact name for " + str(current) + ": "}.get(input_mode,"Input: ")
            stdscr.addnstr(h-3, 1, prompt + draft, w-2, curses.A_BOLD)
        else:
            stdscr.addnstr(h-3, 1, "↑/↓ select  Enter open  n new SMS  r reply  c call  a answer  h hang up  s sync  q quit", w-2)
            stdscr.addnstr(h-2, 1, "i incoming calls auto-notify | Audio: connect headset/mic to HAT 3.5mm jack", w-2)
        stdscr.refresh()

    def sync_sms():
        nonlocal status
        lines = modem.command('AT+CMGL="ALL"', timeout=25)
        for idx, sender, body, state in parse_cmgl(lines):
            store.add_message(sender, "in", body, idx)
            try: modem.delete_sms(idx)
            except Exception: pass
        refresh_peers()
        status = "SMS synchronized"

    def process_event(line):
        nonlocal status, call_state, call_peer, call_started
        if line.startswith("+CMTI:"):
            m = re.search(r',\s*(\d+)', line)
            if m:
                try:
                    lines = modem.read_sms(int(m.group(1)))
                    hdr = next((x for x in lines if x.startswith("+CMGR:")), "")
                    sender = re.search(r'"([^"]+)"', hdr)
                    body = next((x for x in reversed(lines) if x not in ("OK",) and not x.startswith("+CMGR:")), "")
                    number = sender.group(1) if sender else "Unknown"
                    store.add_message(number, "in", body, int(m.group(1)))
                    modem.delete_sms(int(m.group(1)))
                    status = f"New SMS from {number}"
                    refresh_peers()
                except Exception as e: status = "SMS receive error: " + str(e)[:60]
        elif line == "RING" or line.startswith("+CRING:"):
            call_state, status = "Incoming call", "Incoming call"
        elif line.startswith("+CLIP:"):
            m = re.search(r'"([^"]+)"', line)
            if m: call_peer = m.group(1)
            status = "Incoming call: " + (call_peer or "unknown")
        elif "VOICE CALL: BEGIN" in line:
            call_state, call_started = "Connected", time.monotonic()
            status = "Call connected"
        elif line in ("NO CARRIER", "BUSY", "NO ANSWER") or "VOICE CALL: END" in line:
            call_state, status = "Idle", "Call ended: " + line
        elif line.startswith("!SERIAL"):
            status = "Modem serial error: " + line[8:70]

    refresh_peers()
    try: sync_sms()
    except Exception as e: status = "Initial SMS sync failed: " + str(e)[:60]

    while True:
        try:
            while True: process_event(modem.events.get_nowait())
        except queue.Empty: pass
        now = time.monotonic()
        if now-last_refresh > 20:
            try: refresh_peers()
            except Exception: pass
            last_refresh = now
        if now-last_signal_update > 15:
            try:
                sig = modem.command("AT+CSQ", timeout=2)
                sm = next((x for x in sig if x.startswith("+CSQ:")), "")
                signal_text = sm.replace("+CSQ:", "Signal").strip() or "Signal unavailable"
            except Exception:
                signal_text = "Signal unavailable"
            last_signal_update = now
        draw()
        key = stdscr.getch()
        if key == ord("q"): break
        if input_mode:
            if key in (10,13):
                value = draft.strip()
                mode, input_mode, draft = input_mode, None, ""
                try:
                    if mode == "sms":
                        target = current or value
                        if not PHONE_RE.match(target): raise ValueError("Invalid phone number")
                        if not value: raise ValueError("Message is empty")
                        modem.send_sms(target, value)
                        store.add_message(target, "out", value)
                        refresh_peers()
                        status = "SMS sent to " + target
                    elif mode == "number":
                        if not PHONE_RE.match(value): raise ValueError("Invalid phone number")
                        current = value
                        refresh_peers()
                    elif mode == "contact":
                        if not value: raise ValueError("Contact name cannot be empty")
                        store.save_contact(current, value)
                        status = "Contact saved"
                except Exception as e: status = str(e)[:100]
            elif key == 27: input_mode, draft = None, ""
            elif key in (curses.KEY_BACKSPACE, 127, 8): draft = draft[:-1]
            elif 32 <= key <= 126 and len(draft) < 500: draft += chr(key)
            continue
        if key == curses.KEY_UP: selected = max(0, selected-1)
        elif key == curses.KEY_DOWN: selected = min(max(0,len(peers)-1), selected+1)
        elif key in (10,13):
            if peers: current = peers[selected]; unread.discard(current)
        elif key == ord("n"):
            input_mode, draft = "number", ""
        elif key == ord("r"):
            if current: input_mode, draft = "sms", ""
            else: status = "Select or create a conversation first"
        elif key == ord("c"):
            target = current
            if not target:
                input_mode, draft = "number", ""
            else:
                try:
                    modem.command(f"ATD{target};", timeout=8)
                    call_peer, call_state, call_started = target, "Dialing", time.monotonic()
                    status = "Calling " + target
                except Exception as e: status = "Dial failed: " + str(e)[:70]
        elif key == ord("a"):
            try: modem.command("ATA", timeout=8); call_state = "Answering"
            except Exception as e: status = "Answer failed: " + str(e)[:70]
        elif key == ord("h"):
            try: modem.command("AT+CHUP"); call_state = "Idle"; status = "Call ended"
            except Exception as e: status = "Hangup failed: " + str(e)[:70]
        elif key == ord("s"):
            try: sync_sms()
            except Exception as e: status = "Sync failed: " + str(e)[:70]
        elif key == ord("k") and current:
            input_mode, draft = "contact", ""
        elif key == ord("m"):
            if current: input_mode, draft = "sms", ""
            else: status = "Create/select a conversation first"
        time.sleep(0.03)


def main():
    parser = argparse.ArgumentParser(description="Terminal SMS and voice client for SIM7600A-H")
    parser.add_argument("--port", help="AT serial port, e.g. /dev/ttyUSB2 (auto-detected by default)")
    parser.add_argument("--baud", type=int, default=BAUD)
    args = parser.parse_args()
    logging.basicConfig(filename=LOG_PATH, level=logging.INFO,
                        format="%(asctime)s %(levelname)s %(message)s")
    port = detect_port(args.port)
    if not port:
        print("Could not find an AT serial port. Check USB/UART jumper, power, and permissions.")
        print("List ports with: python -m serial.tools.list_ports -v")
        print("Then retry: sim7600-messenger --port /dev/ttyUSBx")
        return 2
    modem = None
    try:
        modem = Modem(port, args.baud)
        store = Store()
        curses.wrapper(run_ui, modem, store)
    except KeyboardInterrupt:
        pass
    except Exception as exc:
        logging.exception("Application failure")
        print(f"Startup/application error: {exc}", file=sys.stderr)
        return 1
    finally:
        if modem: modem.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
