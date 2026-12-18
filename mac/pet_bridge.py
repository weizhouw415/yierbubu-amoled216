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
import inspect
import json
import logging
import os
import sys
import tempfile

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
from bleak.backends.device import BLEDevice

try:
    from CoreBluetooth import CBUUID, CBManagerStatePoweredOn
    from Foundation import NSArray, NSUUID
except ImportError:  # pragma: no cover - non-macOS test environments
    CBUUID = None
    CBManagerStatePoweredOn = 5
    NSArray = None
    NSUUID = None

NUS_SERVICE = "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
NUS_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"  # write: Mac -> board
NUS_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"  # notify: board -> Mac
# Include Generic Access (1800) / Generic Attribute (1801) alongside NUS so
# system-connected bonded boards are found even before NUS GATT cache refresh.
CONNECTED_QUERY_UUIDS = (NUS_SERVICE, "1800", "1801")
KEEPALIVE_INTERVAL_S = 25.0
GATT_OP_TIMEOUT_S = 6.0
_BLE_DEVICE_NEEDS_RSSI = "rssi" in inspect.signature(BLEDevice.__init__).parameters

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


def make_ble_device(address, name, details):
    if _BLE_DEVICE_NEEDS_RSSI:
        return BLEDevice(address, name, details, rssi=0)
    return BLEDevice(address, name, details)


def format_exc(exc):
    text = str(exc).strip()
    return f"{type(exc).__name__}: {text}" if text else type(exc).__name__


class Bridge:
    def __init__(self, name_prefix, tap, uuid=None):
        self.name_prefix = name_prefix
        self.tap = tap
        self.pinned_uuid = uuid
        self.known_uuid = uuid or self._load_known_uuid()
        self.queue = None  # created inside run(): py3.9 binds Queue to the loop at creation
        self.loop = None
        self.client = None
        self.disconnect_event = None
        self.write_failures = 0
        self.scanner = None
        self.connected_once = False
        self.mouse_lock = __import__("threading").Lock()
        self.mouse_dx = 0
        self.mouse_dy = 0

    # --------------------------------------------------- peripheral cache --
    @staticmethod
    def _cache_paths():
        return (
            os.path.expanduser("~/.cache/yierbubu_ble.json"),
            os.path.join(tempfile.gettempdir(), "yierbubu_ble.json"),
        )

    def _load_known_uuid(self):
        for path in self._cache_paths():
            try:
                with open(path, "r", encoding="utf-8") as f:
                    data = json.load(f)
            except Exception:
                continue
            if not isinstance(data, dict):
                continue
            exact = data.get(self.name_prefix)
            if isinstance(exact, str) and exact:
                return exact
            matches = [
                v for k, v in data.items()
                if isinstance(k, str) and k.startswith(self.name_prefix) and isinstance(v, str) and v
            ]
            if len(set(matches)) == 1:
                return matches[0]
        return None

    def _remember_device(self, device):
        if not device or not device.address:
            return
        self.known_uuid = device.address
        if self.pinned_uuid:
            return
        for path in self._cache_paths():
            try:
                data = {}
                if os.path.exists(path):
                    with open(path, "r", encoding="utf-8") as f:
                        loaded = json.load(f)
                        if isinstance(loaded, dict):
                            data = loaded
                data[self.name_prefix] = device.address
                if device.name:
                    data[device.name] = device.address
                parent = os.path.dirname(path)
                if parent:
                    os.makedirs(parent, exist_ok=True)
                tmp = f"{path}.{os.getpid()}.tmp"
                with open(tmp, "w", encoding="utf-8") as f:
                    json.dump(data, f)
                os.replace(tmp, path)
                return
            except Exception as e:
                log.debug("unable to write BLE cache %s: %s", path, format_exc(e))

    # ------------------------------------------------------------- sending --
    def enqueue_nowait(self, msg):
        if self.client is None or self.queue is None:
            return
        if self.queue.full():
            try:
                self.queue.get_nowait()
            except asyncio.QueueEmpty:
                pass
        try:
            self.queue.put_nowait(msg)
        except asyncio.QueueFull:
            pass

    def _drain_queue(self):
        if self.queue is None:
            return
        while not self.queue.empty():
            try:
                self.queue.get_nowait()
            except asyncio.QueueEmpty:
                break

    async def writer(self):
        while True:
            msg = await self.queue.get()
            client = self.client
            if client is None or not client.is_connected:
                continue
            try:
                await asyncio.wait_for(
                    client.write_gatt_char(NUS_RX, msg.encode(), response=False),
                    timeout=GATT_OP_TIMEOUT_S,
                )
                self.write_failures = 0
                # Event contents may reveal typed keys; never print them to logs.
                log.debug("sent activity event")
            except Exception as e:
                if self.client is client and client.is_connected:
                    self.write_failures += 1
                    log.warning("write failed (%d/3): %s", self.write_failures, format_exc(e))
                    if self.write_failures >= 3 and self.disconnect_event is not None:
                        log.warning("consecutive write failures; forcing reconnect")
                        self.disconnect_event.set()
                else:
                    log.debug("write skipped during disconnect: %s", format_exc(e))

    async def poll_keys(self):
        prev = CGEventSourceCounterForEventType(kCGEventSourceStateHIDSystemState, kCGEventKeyDown)
        while True:
            await asyncio.sleep(0.25)
            cur = CGEventSourceCounterForEventType(kCGEventSourceStateHIDSystemState, kCGEventKeyDown)
            delta = cur - prev
            prev = cur
            if delta > 0:
                self.enqueue_nowait(f"K{delta}\n")

    async def poll_mouse(self):
        while True:
            await asyncio.sleep(0.06)
            with self.mouse_lock:
                dx, dy = self.mouse_dx, self.mouse_dy
                self.mouse_dx = self.mouse_dy = 0
            if dx or dy:
                self.enqueue_nowait(f"M{dx},{dy}\n")

    @staticmethod
    def clock_message():
        now = datetime.datetime.now().astimezone()
        offset = now.utcoffset()
        return f"T{int(now.timestamp())},{int(offset.total_seconds()) if offset else 0}\n"

    async def poll_idle(self):
        while True:
            idle = CGEventSourceSecondsSinceLastEventType(
                kCGEventSourceStateHIDSystemState, kCGEventKeyDown)
            self.enqueue_nowait(f"I{int(idle)}\n")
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
            if self.loop and self.client is not None:
                self.loop.call_soon_threadsafe(self.enqueue_nowait, msg)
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

    # --------------------------------------------------- discovery / manager --
    def _dispose_scanner(self):
        scanner, self.scanner = self.scanner, None
        if scanner is None:
            return
        backend = getattr(scanner, "_backend", None)
        mgr = getattr(backend, "_manager", None)
        cm = getattr(mgr, "central_manager", None)
        if cm is not None and mgr is not None:
            try:
                cm.removeObserver_forKeyPath_(mgr, "isScanning")
            except Exception:
                pass

    def _ensure_scanner(self):
        if self.scanner is not None:
            backend = getattr(self.scanner, "_backend", None)
            mgr = getattr(backend, "_manager", None)
            cm = getattr(mgr, "central_manager", None)
            if cm is not None and cm.state() != CBManagerStatePoweredOn:
                self._dispose_scanner()
        if self.scanner is None:
            self.scanner = BleakScanner()
        return self.scanner

    def _matches_peripheral(self, name, uuid_str, local_name=None):
        if self.pinned_uuid:
            return uuid_str.lower() == self.pinned_uuid.lower()
        for candidate in (name, local_name):
            if candidate and candidate.startswith(self.name_prefix):
                return True
        if self.known_uuid and uuid_str.lower() == self.known_uuid.lower():
            return True
        return False

    def _find_system_connected(self):
        """Return a BLEDevice if macOS bluetoothd already holds a link to the board."""
        if CBUUID is None or NSArray is None:
            return None
        scanner = self._ensure_scanner()
        mgr = getattr(getattr(scanner, "_backend", None), "_manager", None)
        cm = getattr(mgr, "central_manager", None)
        if mgr is None or cm is None:
            return None
        cbuuids = NSArray.arrayWithArray_([CBUUID.UUIDWithString_(u) for u in CONNECTED_QUERY_UUIDS])
        for peripheral in cm.retrieveConnectedPeripheralsWithServices_(cbuuids) or ():
            pname = peripheral.name() or ""
            puuid = peripheral.identifier().UUIDString()
            if self._matches_peripheral(pname, puuid):
                log.info("found system-connected %s (%s)", pname or self.name_prefix, puuid)
                return make_ble_device(puuid, pname or self.name_prefix, (peripheral, mgr))
        return None

    def _find_known_peripheral(self):
        """Look up a previously paired peripheral by CoreBluetooth UUID without needing ads."""
        if not self.known_uuid or NSUUID is None or NSArray is None:
            return None
        scanner = self._ensure_scanner()
        mgr = getattr(getattr(scanner, "_backend", None), "_manager", None)
        cm = getattr(mgr, "central_manager", None)
        if mgr is None or cm is None:
            return None
        nsuuid = NSUUID.alloc().initWithUUIDString_(self.known_uuid)
        if nsuuid is None:
            return None
        peripherals = cm.retrievePeripheralsWithIdentifiers_(NSArray.arrayWithArray_([nsuuid]))
        for peripheral in peripherals or ():
            pname = peripheral.name() or self.name_prefix
            puuid = peripheral.identifier().UUIDString()
            return make_ble_device(puuid, pname, (peripheral, mgr))
        return None

    async def _scan_advertising(self, timeout=8.0):
        scanner = self._ensure_scanner()
        try:
            await asyncio.wait_for(scanner.start(), timeout=5.0)
        except Exception:
            self._dispose_scanner()
            raise
        try:
            async def _wait_match():
                async for bd, ad in scanner.advertisement_data():
                    if self._matches_peripheral(bd.name, bd.address, ad.local_name):
                        return bd
                return None

            return await asyncio.wait_for(_wait_match(), timeout=timeout)
        except asyncio.TimeoutError:
            return None
        finally:
            try:
                await asyncio.wait_for(scanner.stop(), timeout=5.0)
            except Exception:
                self._dispose_scanner()

    # ------------------------------------------------------------- session --
    def on_notify(self, sender, data):
        line = bytes(data).decode(errors="replace").strip()
        if line.startswith("S"):
            log.info("board: %s", line)
        else:
            log.debug("board: %s", line)

    async def session(self, device, connect_timeout=10.0):
        log.info("connecting to %s (%s)", device.name, device.address)
        disconnected = asyncio.Event()

        def on_disconnect(_client):
            self.client = None
            if self.loop:
                self.loop.call_soon_threadsafe(disconnected.set)

        client = BleakClient(
            device, disconnected_callback=on_disconnect, timeout=connect_timeout
        )
        connected = False
        try:
            # Outer wait_for guards against Bleak's macOS cancelPeripheralConnection_
            # future hanging indefinitely when cancelling a pending connect.
            try:
                await asyncio.wait_for(client.connect(), timeout=connect_timeout + 4.0)
            except asyncio.TimeoutError:
                self._dispose_scanner()
                raise
            connected = True

            await asyncio.wait_for(
                client.start_notify(NUS_TX, self.on_notify), timeout=GATT_OP_TIMEOUT_S
            )
            # A write with response makes macOS initiate pairing if necessary.
            # Do not forward input until the device's encrypted-write check passes.
            await asyncio.wait_for(
                client.write_gatt_char(NUS_RX, b"P\n", response=True),
                timeout=GATT_OP_TIMEOUT_S,
            )
            self._remember_device(device)
            self._drain_queue()
            self.write_failures = 0
            self.disconnect_event = disconnected
            self.client = client
            self.connected_once = True
            await asyncio.wait_for(
                client.write_gatt_char(NUS_RX, self.clock_message().encode(), response=True),
                timeout=GATT_OP_TIMEOUT_S,
            )
            log.info("connected over encrypted BLE -- pet should wake up")
            while client.is_connected and not disconnected.is_set():
                try:
                    await asyncio.wait_for(disconnected.wait(), timeout=KEEPALIVE_INTERVAL_S)
                    break
                except asyncio.TimeoutError:
                    # Sync clock with response=True to verify the encrypted GATT link
                    # is still alive and force reconnection on half-dead connections.
                    await asyncio.wait_for(
                        client.write_gatt_char(
                            NUS_RX, self.clock_message().encode(), response=True
                        ),
                        timeout=GATT_OP_TIMEOUT_S,
                    )
        finally:
            self.client = None
            self.disconnect_event = None
            self.write_failures = 0
            self._drain_queue()
            if connected:
                try:
                    await asyncio.wait_for(client.disconnect(), timeout=4.0)
                except asyncio.TimeoutError:
                    log.warning("disconnect timed out; resetting CoreBluetooth manager")
                    self._dispose_scanner()
                except Exception as e:
                    log.debug("disconnect cleanup error: %s", format_exc(e))
                log.info("disconnected")

    async def run(self):
        self.loop = asyncio.get_running_loop()
        self.queue = asyncio.Queue(maxsize=64)
        asyncio.create_task(self.writer())
        if not self.tap:
            asyncio.create_task(self.poll_keys())
        asyncio.create_task(self.poll_idle())
        asyncio.create_task(self.poll_mouse())
        if self.tap:
            self.start_tap()

        attempt = 0
        last_scan_log = 0.0
        last_bt_err = None
        last_bt_err_at = 0.0

        while True:
            now_mono = self.loop.time()
            try:
                # 1. Check peripherals already connected at the macOS bluetoothd level
                #    (bonded boards stop advertising once bluetoothd auto-connects).
                device = self._find_system_connected()
                if device is not None:
                    last_bt_err = None
                    self.connected_once = False
                    try:
                        await self.session(device, connect_timeout=8.0)
                    except Exception as e:
                        log.warning("session error: %s", format_exc(e))
                    if self.connected_once:
                        attempt = 0
                        last_scan_log = 0.0
                        await asyncio.sleep(1.0)
                        continue
                    attempt += 1

                # 2. Try direct CoreBluetooth reconnection by remembered UUID right after
                #    startup/disconnect and on alternating cycles (catches system links
                #    whose GATT cache isn't populated yet, or fast range return).
                if self.known_uuid and (attempt == 0 or attempt % 2 == 1):
                    known = self._find_known_peripheral()
                    if known is not None:
                        self.connected_once = False
                        try:
                            await self.session(known, connect_timeout=4.0)
                        except Exception as e:
                            log.debug("direct reconnect (%s) did not complete: %s",
                                      known.address, format_exc(e))
                        if self.connected_once:
                            last_bt_err = None
                            attempt = 0
                            last_scan_log = 0.0
                            await asyncio.sleep(1.0)
                            continue

                # 3. Fall back to reusing a single BleakScanner for over-the-air ads.
                if attempt == 0 or (now_mono - last_scan_log) >= 60.0:
                    log.info("scanning for %s* ...", self.name_prefix)
                    last_scan_log = now_mono
                else:
                    log.debug("scanning for %s* (attempt %d) ...", self.name_prefix, attempt + 1)

                device = await self._scan_advertising(timeout=8.0)
                last_bt_err = None
                if device is None:
                    # Re-check system-connected right after scan in case bluetoothd
                    # auto-connected to the board while we were scanning.
                    device = self._find_system_connected()
                if device is None:
                    attempt += 1
                    await asyncio.sleep(1.0 if attempt <= 6 else 3.0)
                    continue

                self.connected_once = False
                try:
                    await self.session(device, connect_timeout=10.0)
                except Exception as e:
                    log.warning("session error: %s", format_exc(e))
                if self.connected_once:
                    attempt = 0
                    last_scan_log = 0.0
                    await asyncio.sleep(1.0)
                else:
                    attempt += 1
                    await asyncio.sleep(2.0)

            except Exception as e:
                # Bluetooth may temporarily power off or reset during Mac sleep/wake.
                self._dispose_scanner()
                err_text = format_exc(e)
                if err_text != last_bt_err or (now_mono - last_bt_err_at) >= 60.0:
                    log.warning("bluetooth unavailable (%s); waiting to retry", err_text)
                    last_bt_err = err_text
                    last_bt_err_at = now_mono
                await asyncio.sleep(3.0)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--name", default="YierBubu", help="BLE name prefix")
    ap.add_argument("--uuid", default=None, help="pin a specific macOS CoreBluetooth peripheral UUID")
    ap.add_argument("--tap", action="store_true", help="per-key event tap (needs Input Monitoring)")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()
    logging.basicConfig(level=logging.DEBUG if args.verbose else logging.INFO,
                        format="%(asctime)s %(levelname)s %(message)s")
    try:
        asyncio.run(Bridge(args.name, args.tap, uuid=args.uuid).run())
    except KeyboardInterrupt:
        print("\nbye")


if __name__ == "__main__":
    main()
