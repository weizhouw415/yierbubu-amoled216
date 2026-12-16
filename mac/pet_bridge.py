#!/usr/bin/env python3
"""Mac-side bridge for the YierBubu BLE pet station.

Watches your keyboard and forwards activity to the ESP32-S3 pet over BLE
(Nordic UART Service). Two modes:

  poll (default)  uses CGEventSource counters -- no special permissions.
                  Sends keystroke counts + idle seconds.
  --tap           adds a listen-only CGEventTap for per-key down/up events
                  (live keycaps on the board). macOS will ask for Input
                  Monitoring permission for your terminal.

Usage:  python3 pet_bridge.py [--tap] [--name YierBubu] [-v]
"""
import argparse
import asyncio
import datetime
import logging
import sys

from Quartz import (
    CGEventSourceCounterForEventType,
    CGEventSourceSecondsSinceLastEventType,
    kCGEventKeyDown,
    kCGEventKeyUp,
    kCGEventMouseMoved,
    kCGEventLeftMouseDown, kCGEventLeftMouseUp,
    kCGEventRightMouseDown, kCGEventRightMouseUp,
    kCGEventOtherMouseDown, kCGEventOtherMouseUp,
    kCGMouseEventDeltaX, kCGMouseEventDeltaY,
    kCGEventSourceStateHIDSystemState,
)

from bleak import BleakClient, BleakScanner

NUS_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"  # write: Mac -> board
NUS_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"  # notify: board -> Mac

# US-ANSI keycode -> keycap label (subset; enough for a pet toy)
KEYCODES = {
    0: "A", 1: "S", 2: "D", 3: "F", 4: "H", 5: "G", 6: "Z", 7: "X", 8: "C",
    9: "V", 11: "B", 12: "Q", 13: "W", 14: "E", 15: "R", 16: "Y", 17: "T",
    18: "1", 19: "2", 20: "3", 21: "4", 22: "6", 23: "5", 24: "=", 25: "9",
    26: "7", 27: "-", 28: "8", 29: "0", 30: "]", 31: "O", 32: "U", 33: "[",
    34: "I", 35: "P", 36: "Ret", 37: "L", 38: "J", 39: "'", 40: "K", 41: ";",
    42: "\\", 43: ",", 44: "/", 45: "N", 46: "M", 47: ".", 48: "Tab",
    49: "Spc", 50: "`", 51: "Del", 53: "Esc", 55: "Cmd", 56: "Shf", 57: "Cap",
    58: "Alt", 59: "Ctl", 60: "RSh", 61: "RAl", 62: "RCt", 63: "Fn",
    54: "RCmd",
    96: "F5", 97: "F6", 98: "F7", 99: "F3", 100: "F8", 101: "F9", 103: "F11",
    105: "F13", 107: "F14", 109: "F10", 111: "F12", 113: "F15", 114: "Ins",
    115: "Hom", 116: "PgU", 117: "Fwd", 118: "F4", 119: "End", 120: "F2",
    121: "PgD", 122: "F1", 123: "Lft", 124: "Rgt", 125: "Dwn", 126: "Up",
}

log = logging.getLogger("pet-bridge")


def dom_code(label):
    """Convert macOS key labels to the browser key codes used by the renderer."""
    if len(label) == 1 and label.isalpha():
        return "Key" + label.upper()
    if len(label) == 1 and label.isdigit():
        return "Digit" + label
    aliases = {
        "Ret": "Enter", "Spc": "Space", "Del": "Backspace", "Esc": "Escape",
        "Cmd": "MetaLeft", "Shf": "ShiftLeft", "RSh": "ShiftRight",
        "RCmd": "MetaRight",
        "Alt": "AltLeft", "RAl": "AltRight", "Ctl": "ControlLeft", "RCt": "ControlRight",
        "Cap": "CapsLock", "Lft": "ArrowLeft", "Rgt": "ArrowRight",
        "Dwn": "ArrowDown", "Up": "ArrowUp", "Hom": "Home", "End": "End",
        "PgU": "PageUp", "PgD": "PageDown", "Ins": "Insert", "Fwd": "Delete",
        "-": "Minus", "=": "Equal", "[": "BracketLeft", "]": "BracketRight",
        "\\": "Backslash", ";": "Semicolon", "'": "Quote", ",": "Comma",
        ".": "Period", "/": "Slash", "`": "Backquote",
    }
    return aliases.get(label, label)


class Bridge:
    def __init__(self, name_prefix, tap):
        self.name_prefix = name_prefix
        self.tap = tap
        self.queue = None  # created inside run(): py3.9 binds Queue to the loop at creation
        self.loop = None
        self.client = None
        self.mouse_lock = __import__("threading").Lock()
        self.mouse_dx = 0
        self.mouse_dy = 0

    # ------------------------------------------------------------- sending --
    async def writer(self):
        while True:
            msg = await self.queue.get()
            if self.client is None:
                continue
            try:
                await self.client.write_gatt_char(NUS_RX, msg.encode(), response=False)
                # Event contents may reveal typed keys; never print them to logs.
                log.debug("sent activity event")
            except Exception as e:
                log.warning("write failed: %s", e)

    async def poll_keys(self):
        prev = CGEventSourceCounterForEventType(kCGEventSourceStateHIDSystemState, kCGEventKeyDown)
        while True:
            await asyncio.sleep(0.25)
            cur = CGEventSourceCounterForEventType(kCGEventSourceStateHIDSystemState, kCGEventKeyDown)
            delta = cur - prev
            prev = cur
            if delta > 0:
                await self.queue.put(f"K{delta}\n")

    async def poll_mouse(self):
        while True:
            await asyncio.sleep(0.06)
            with self.mouse_lock:
                dx, dy = self.mouse_dx, self.mouse_dy
                self.mouse_dx = self.mouse_dy = 0
            if dx or dy:
                await self.queue.put(f"M{dx},{dy}\n")

    @staticmethod
    def clock_message():
        now = datetime.datetime.now().astimezone()
        offset = now.utcoffset()
        return f"T{int(now.timestamp())},{int(offset.total_seconds()) if offset else 0}\n"

    async def poll_clock(self):
        while True:
            await self.queue.put(self.clock_message())
            await asyncio.sleep(30)

    async def poll_idle(self):
        while True:
            idle = CGEventSourceSecondsSinceLastEventType(
                kCGEventSourceStateHIDSystemState, kCGEventKeyDown)
            await self.queue.put(f"I{int(idle)}\n")
            await asyncio.sleep(2)

    # ------------------------------------------------------- tap (optional) --
    def start_tap(self):
        from Quartz import (
            CGEventTapCreate, kCGSessionEventTap, kCGHeadInsertEventTap,
            kCGEventTapOptionListenOnly, CGEventMaskBit, CGEventGetIntegerValueField,
            CGEventGetFlags, kCGEventFlagsChanged,
            kCGEventTapDisabledByTimeout, kCGEventTapDisabledByUserInput, CGEventTapIsEnabled,
            kCGEventLeftMouseDragged, kCGEventRightMouseDragged, kCGEventOtherMouseDragged,
            kCGEventFlagMaskShift, kCGEventFlagMaskControl, kCGEventFlagMaskAlternate,
            kCGEventFlagMaskCommand, kCGEventFlagMaskAlphaShift,
            kCGKeyboardEventKeycode, CGEventTapEnable, CFMachPortCreateRunLoopSource,
            CFRunLoopGetCurrent, CFRunLoopAddSource, kCFRunLoopCommonModes,
            CFRunLoopRunInMode, kCFRunLoopDefaultMode,
        )
        import threading

        mouse_buttons = {
            kCGEventLeftMouseDown: (0, 1), kCGEventLeftMouseUp: (0, 0),
            kCGEventRightMouseDown: (1, 1), kCGEventRightMouseUp: (1, 0),
            kCGEventOtherMouseDown: (2, 1), kCGEventOtherMouseUp: (2, 0),
        }
        modifier_masks = {
            54: kCGEventFlagMaskCommand, 55: kCGEventFlagMaskCommand,
            56: kCGEventFlagMaskShift, 60: kCGEventFlagMaskShift,
            57: kCGEventFlagMaskAlphaShift,
            58: kCGEventFlagMaskAlternate, 61: kCGEventFlagMaskAlternate,
            59: kCGEventFlagMaskControl, 62: kCGEventFlagMaskControl,
        }
        modifiers_down = set()

        def cb(proxy, etype, event, refcon):
            if etype in (kCGEventTapDisabledByTimeout, kCGEventTapDisabledByUserInput):
                CGEventTapEnable(tap, True)
                log.warning("input event tap was disabled; re-enabled")
                return event
            if etype in (kCGEventKeyDown, kCGEventKeyUp):
                code = CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode)
                if code not in KEYCODES:
                    return event
                label = dom_code(KEYCODES[code])
                kind = "D" if etype == kCGEventKeyDown else "U"
                msg = f"{kind}{label}\n"
            elif etype == kCGEventFlagsChanged:
                code = CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode)
                flag = modifier_masks.get(code)
                if flag is None:
                    return event
                down = bool(CGEventGetFlags(event) & flag)
                if down == (code in modifiers_down):
                    return event
                if down:
                    modifiers_down.add(code)
                else:
                    modifiers_down.discard(code)
                msg = f"{'D' if down else 'U'}{dom_code(KEYCODES[code])}\n"
            elif etype in (kCGEventMouseMoved, kCGEventLeftMouseDragged,
                            kCGEventRightMouseDragged, kCGEventOtherMouseDragged):
                dx = CGEventGetIntegerValueField(event, kCGMouseEventDeltaX)
                dy = CGEventGetIntegerValueField(event, kCGMouseEventDeltaY)
                with self.mouse_lock:
                    self.mouse_dx += dx
                    self.mouse_dy += dy
                return event
            elif etype in mouse_buttons:
                b, d = mouse_buttons[etype]
                msg = f"B{b},{d}\n"
            else:
                return event
            if self.loop:
                self.loop.call_soon_threadsafe(self.queue.put_nowait, msg)
            return event

        mask = (CGEventMaskBit(kCGEventKeyDown) | CGEventMaskBit(kCGEventKeyUp)
                | CGEventMaskBit(kCGEventFlagsChanged) | CGEventMaskBit(kCGEventMouseMoved)
                | CGEventMaskBit(kCGEventLeftMouseDragged) | CGEventMaskBit(kCGEventRightMouseDragged)
                | CGEventMaskBit(kCGEventOtherMouseDragged)
                | CGEventMaskBit(kCGEventLeftMouseDown) | CGEventMaskBit(kCGEventLeftMouseUp)
                | CGEventMaskBit(kCGEventRightMouseDown) | CGEventMaskBit(kCGEventRightMouseUp)
                | CGEventMaskBit(kCGEventOtherMouseDown) | CGEventMaskBit(kCGEventOtherMouseUp))
        tap = CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap,
                               kCGEventTapOptionListenOnly, mask, cb, None)
        if not tap:
            log.error("event tap failed -- grant Input Monitoring to your terminal")
            return
        CGEventTapEnable(tap, True)
        src = CFMachPortCreateRunLoopSource(None, tap, 0)

        def run():
            CFRunLoopAddSource(CFRunLoopGetCurrent(), src, kCFRunLoopCommonModes)
            while True:
                CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.5, False)
                if not CGEventTapIsEnabled(tap):
                    CGEventTapEnable(tap, True)

        threading.Thread(target=run, daemon=True).start()
        log.info("event tap active (per-key keycaps)")

    # ------------------------------------------------------------- session --
    def on_notify(self, sender, data):
        line = bytes(data).decode(errors="replace").strip()
        if line.startswith("S"):
            log.info("board: %s", line)
        else:
            log.debug("board: %s", line)

    async def session(self, device):
        log.info("connecting to %s (%s)", device.name, device.address)
        async with BleakClient(device) as client:
            await client.start_notify(NUS_TX, self.on_notify)
            # A write with response makes macOS initiate pairing if necessary.
            # Do not forward input until the device's encrypted-write check passes.
            await client.write_gatt_char(NUS_RX, b"P\n", response=True)
            self.client = client
            await self.queue.put(self.clock_message())
            log.info("connected over encrypted BLE -- pet should wake up")
            while client.is_connected:
                await asyncio.sleep(0.5)
            self.client = None
            log.info("disconnected")

    async def run(self):
        self.loop = asyncio.get_running_loop()
        self.queue = asyncio.Queue()
        asyncio.create_task(self.writer())
        if not self.tap:
            asyncio.create_task(self.poll_keys())
        asyncio.create_task(self.poll_idle())
        asyncio.create_task(self.poll_clock())
        asyncio.create_task(self.poll_mouse())
        if self.tap:
            self.start_tap()
        while True:
            log.info("scanning for %s* ...", self.name_prefix)
            device = await BleakScanner.find_device_by_filter(
                lambda d, ad: (d.name or "").startswith(self.name_prefix), timeout=15)
            if device is None:
                log.info("not found, retrying")
                continue
            try:
                await self.session(device)
            except Exception as e:
                log.warning("session error: %s", e)
                self.client = None
            await asyncio.sleep(2)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--name", default="YierBubu", help="BLE name prefix")
    ap.add_argument("--tap", action="store_true", help="per-key event tap (needs Input Monitoring)")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()
    logging.basicConfig(level=logging.DEBUG if args.verbose else logging.INFO,
                        format="%(asctime)s %(levelname)s %(message)s")
    try:
        asyncio.run(Bridge(args.name, args.tap).run())
    except KeyboardInterrupt:
        print("\nbye")


if __name__ == "__main__":
    main()
