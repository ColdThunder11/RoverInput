#!/usr/bin/env python3
"""Standalone Python protocol library and CLI test tool for RoverInput (ESP32-S3).

Supports both transport modes without external dependencies for TCP, and uses
pyserial (or raw Windows COM device fallback) for USB CDC virtual serial:

    # Offline protocol + CRC self-test (no hardware required)
    python scripts/test_rover_input.py --self-test

    # Ping & smoke test over single-cable USB CDC virtual COM port
    python scripts/test_rover_input.py --serial COM8 --demo

    # Ping & smoke test over Wi-Fi TCP
    python scripts/test_rover_input.py --host 192.168.1.200 --port 9000 --demo
"""

from __future__ import annotations

import argparse
import socket
import struct
import sys
import time
from typing import Iterable

MAGIC_REQ = b"RV"
MAGIC_ACK = b"RA"
FRAME_SIZE = 18
ACK_SIZE = 6

CMD_PING = 0x01
CMD_KEY_STATE = 0x02
CMD_MOUSE_REL = 0x03
CMD_SYNC_STATE = 0x04
CMD_RELEASE_ALL = 0x05
CMD_GAMEPAD = 0x06

# Standard Xbox 360 (XInput) button bitmasks (matches XINPUT_GAMEPAD_*)
XBOX_BUTTON_BITS: dict[str, int] = {
    "up": 0x0001, "dpad_up": 0x0001,
    "down": 0x0002, "dpad_down": 0x0002,
    "left": 0x0004, "dpad_left": 0x0004,
    "right": 0x0008, "dpad_right": 0x0008,
    "start": 0x0010, "menu": 0x0010,
    "back": 0x0020, "view": 0x0020,
    "ls": 0x0040, "l3": 0x0040, "left_thumb": 0x0040,
    "rs": 0x0080, "r3": 0x0080, "right_thumb": 0x0080,
    "lb": 0x0100, "left_shoulder": 0x0100,
    "rb": 0x0200, "right_shoulder": 0x0200,
    "guide": 0x0400, "xbox": 0x0400,
    "a": 0x1000,
    "b": 0x2000,
    "x": 0x4000,
    "y": 0x8000,
}

# USB HID modifier bitmasks (Keyboard Boot / 6KRO standard)
HID_MODIFIERS: dict[str, int] = {
    "ctrl": 0x01,
    "ctrlleft": 0x01,
    "shift": 0x02,
    "shiftleft": 0x02,
    "alt": 0x04,
    "altleft": 0x04,
    "win": 0x08,
    "winleft": 0x08,
    "ctrlright": 0x10,
    "shiftright": 0x20,
    "altright": 0x40,
    "winright": 0x80,
}

# Standard USB HID Keyboard/Keypad Usage IDs (Page 0x07)
HID_KEYCODES: dict[str, int] = {
    **{chr(ord("a") + i): 0x04 + i for i in range(26)},
    "1": 0x1E, "2": 0x1F, "3": 0x20, "4": 0x21, "5": 0x22,
    "6": 0x23, "7": 0x24, "8": 0x25, "9": 0x26, "0": 0x27,
    "enter": 0x28, "return": 0x28,
    "esc": 0x29, "escape": 0x29,
    "backspace": 0x2A,
    "tab": 0x2B,
    "space": 0x2C, " ": 0x2C,
    "-": 0x2D, "=": 0x2E, "[": 0x2F, "]": 0x30, "\\": 0x31,
    ";": 0x33, "'": 0x34, "`": 0x35, ",": 0x36, ".": 0x37, "/": 0x38,
    "capslock": 0x39,
    **{f"f{i}": 0x3A + (i - 1) for i in range(1, 13)},
    "printscreen": 0x46, "scrolllock": 0x47, "pause": 0x48,
    "insert": 0x49, "home": 0x4A, "pageup": 0x4B,
    "delete": 0x4C, "del": 0x4C, "end": 0x4D, "pagedown": 0x4E,
    "right": 0x4F, "left": 0x50, "down": 0x51, "up": 0x52,
}

MOUSE_BUTTON_BITS: dict[str, int] = {
    "left": 0x01, "lmb": 0x01,
    "right": 0x02, "rmb": 0x02,
    "middle": 0x04, "mmb": 0x04,
    "back": 0x08, "x1": 0x08,
    "forward": 0x10, "x2": 0x10,
}


def crc8(data: bytes) -> int:
    crc = 0x00
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if (crc & 0x80) else (crc << 1) & 0xFF
    return crc


def encode_keys(key_names: Iterable[str]) -> tuple[int, tuple[int, int, int, int, int, int]]:
    """Convert canonical key names into (modifier_mask, 6-byte HID usage tuple)."""
    mod = 0
    usages: list[int] = []
    for raw in key_names:
        name = raw.strip().lower()
        if not name:
            continue
        if name in HID_MODIFIERS:
            mod |= HID_MODIFIERS[name]
        elif name in HID_KEYCODES:
            code = HID_KEYCODES[name]
            if code not in usages and len(usages) < 6:
                usages.append(code)
    while len(usages) < 6:
        usages.append(0)
    return mod, tuple(usages)  # type: ignore[return-value]


def encode_buttons(buttons: Iterable[str]) -> int:
    mask = 0
    for raw in buttons:
        mask |= MOUSE_BUTTON_BITS.get(raw.strip().lower(), 0)
    return mask & 0x1F


def pack_frame(
    cmd: int,
    *,
    seq: int = 0,
    modifiers: int = 0,
    keys: Iterable[int] = (0, 0, 0, 0, 0, 0),
    buttons: int = 0,
    dx: int = 0,
    dy: int = 0,
    wheel: int = 0,
) -> bytes:
    key_list = list(keys)[:6]
    key_list.extend([0] * (6 - len(key_list)))
    cdx = max(-32767, min(32767, int(dx)))
    cdy = max(-32767, min(32767, int(dy)))
    cwheel = max(-127, min(127, int(wheel)))
    body = struct.pack(
        "<2sBBB6BBhhb",
        MAGIC_REQ,
        cmd & 0xFF,
        seq & 0xFF,
        modifiers & 0xFF,
        *key_list,
        buttons & 0x1F,
        cdx,
        cdy,
        cwheel,
    )
    return body + bytes([crc8(body)])


def encode_xbox_buttons(buttons: Iterable[str]) -> int:
    mask = 0
    for raw in buttons:
        mask |= XBOX_BUTTON_BITS.get(raw.strip().lower(), 0)
    return mask & 0xFFFF


def pack_gamepad_frame(
    *,
    seq: int = 0,
    buttons: int = 0,
    lt: int = 0,
    rt: int = 0,
    lx: int = 0,
    ly: int = 0,
    rx: int = 0,
    ry: int = 0,
) -> bytes:
    """Pack one 18-byte CMD_GAMEPAD (0x06) Xbox 360 XInput frame with trailing CRC-8."""
    clt = max(0, min(255, int(lt)))
    crt = max(0, min(255, int(rt)))
    clx = max(-32768, min(32767, int(lx)))
    cly = max(-32768, min(32767, int(ly)))
    crx = max(-32768, min(32767, int(rx)))
    cry = max(-32768, min(32767, int(ry)))
    body = struct.pack(
        "<2sBBHBBhhhhB",
        MAGIC_REQ,
        CMD_GAMEPAD,
        seq & 0xFF,
        buttons & 0xFFFF,
        clt,
        crt,
        clx,
        cly,
        crx,
        cry,
        0,
    )
    return body + bytes([crc8(body)])


def unpack_ack(raw: bytes) -> tuple[int, int, int]:
    """Validate and decode a 6-byte RoverInput ACK -> (cmd, seq, status)."""
    if len(raw) != ACK_SIZE or raw[:2] != MAGIC_ACK:
        raise ValueError(f"Invalid ACK header/length: {raw!r}")
    if crc8(raw[:-1]) != raw[-1]:
        raise ValueError(f"ACK CRC mismatch: {raw!r}")
    return raw[2], raw[3], raw[4]


class RoverClient:
    """Thin dual-transport client (USB CDC serial or Wi-Fi TCP) for RoverInput."""

    def __init__(self, *, serial_port: str | None = None, host: str | None = None, port: int = 9000, timeout: float = 2.0):
        if bool(serial_port) == bool(host):
            raise ValueError("Specify exactly one of serial_port or host")
        self._seq = 0
        self._sock: socket.socket | None = None
        self._ser = None
        if serial_port:
            try:
                import serial  # type: ignore[import-not-found]
            except ImportError as exc:
                raise RuntimeError("USB serial testing requires pyserial: pip install pyserial") from exc
            self._ser = serial.Serial(serial_port, baudrate=115200, timeout=timeout, write_timeout=timeout)
        else:
            sock = socket.create_connection((host, int(port)), timeout=timeout)
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            sock.settimeout(timeout)
            self._sock = sock

    def _next_seq(self) -> int:
        val = self._seq
        self._seq = (self._seq + 1) & 0xFF
        return val

    def _write(self, data: bytes) -> None:
        if self._ser is not None:
            self._ser.write(data)
            self._ser.flush()
        elif self._sock is not None:
            self._sock.sendall(data)

    def _read_exact(self, n: int) -> bytes:
        buf = bytearray()
        while len(buf) < n:
            chunk = self._ser.read(n - len(buf)) if self._ser is not None else self._sock.recv(n - len(buf))
            if not chunk:
                raise TimeoutError(f"Timed out waiting for {n} bytes (received {len(buf)})")
            buf.extend(chunk)
        return bytes(buf)

    def ping(self) -> tuple[float, int]:
        seq = self._next_seq()
        t0 = time.perf_counter()
        self._write(pack_frame(CMD_PING, seq=seq))
        cmd, ack_seq, status = unpack_ack(self._read_exact(ACK_SIZE))
        rtt_ms = (time.perf_counter() - t0) * 1000.0
        if cmd != CMD_PING or ack_seq != seq:
            raise RuntimeError(f"Unexpected ACK (cmd={cmd}, seq={ack_seq}, expected seq={seq})")
        return rtt_ms, status

    def sync_state(
        self,
        *,
        keys: Iterable[str] = (),
        buttons: Iterable[str] = (),
        dx: int = 0,
        dy: int = 0,
        wheel: int = 0,
    ) -> None:
        mod, hid_keys = encode_keys(keys)
        btn_mask = encode_buttons(buttons)
        self._write(
            pack_frame(
                CMD_SYNC_STATE,
                seq=self._next_seq(),
                modifiers=mod,
                keys=hid_keys,
                buttons=btn_mask,
                dx=dx,
                dy=dy,
                wheel=wheel,
            )
        )

    def set_gamepad(
        self,
        *,
        buttons: Iterable[str] | int = (),
        lt: int = 0,
        rt: int = 0,
        lx: int = 0,
        ly: int = 0,
        rx: int = 0,
        ry: int = 0,
    ) -> None:
        btn_mask = int(buttons) if isinstance(buttons, int) else encode_xbox_buttons(buttons)
        self._write(
            pack_gamepad_frame(
                seq=self._next_seq(),
                buttons=btn_mask,
                lt=lt,
                rt=rt,
                lx=lx,
                ly=ly,
                rx=rx,
                ry=ry,
            )
        )

    def release_all(self) -> None:
        self._write(pack_frame(CMD_RELEASE_ALL, seq=self._next_seq()))

    def close(self) -> None:
        try:
            self.release_all()
        except Exception:
            pass
        if self._ser is not None:
            self._ser.close()
            self._ser = None
        if self._sock is not None:
            self._sock.close()
            self._sock = None

    def __enter__(self) -> "RoverClient":
        return self

    def __exit__(self, *_: object) -> None:
        self.close()


def _run_self_test() -> None:
    mod, keys = encode_keys(["shift", "w", "d"])
    assert mod == 0x02
    assert keys == (0x1A, 0x07, 0, 0, 0, 0)
    frame = pack_frame(CMD_SYNC_STATE, seq=7, modifiers=mod, keys=keys, buttons=0x01, dx=1200, dy=-350, wheel=2)
    assert len(frame) == FRAME_SIZE
    assert frame[:2] == MAGIC_REQ
    assert crc8(frame[:-1]) == frame[-1]
    dx, dy, wheel = struct.unpack_from("<hhb", frame, 12)
    assert (dx, dy, wheel) == (1200, -350, 2)

    gp_mask = encode_xbox_buttons(["a", "rb", "dpad_up"])
    assert gp_mask == (0x1000 | 0x0200 | 0x0001)
    gp_frame = pack_gamepad_frame(seq=9, buttons=gp_mask, lt=128, rt=255, lx=-16000, ly=32000, rx=1234, ry=-5678)
    assert len(gp_frame) == FRAME_SIZE
    assert gp_frame[:2] == MAGIC_REQ and gp_frame[2] == CMD_GAMEPAD
    assert crc8(gp_frame[:-1]) == gp_frame[-1]
    assert struct.unpack_from("<HBBhhhh", gp_frame, 4) == (gp_mask, 128, 255, -16000, 32000, 1234, -5678)

    ack_body = bytes([ord("R"), ord("A"), CMD_PING, 7, 0])
    ack = ack_body + bytes([crc8(ack_body)])
    assert unpack_ack(ack) == (CMD_PING, 7, 0)
    print(f"[OK] RoverInput protocol self-test passed (frame={FRAME_SIZE}B, kbd/mse={frame.hex()}, xbox={gp_frame.hex()})")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="RoverInput ESP32-S3 HID + Xbox XInput test client")
    parser.add_argument("--self-test", action="store_true", help="Run offline protocol encoding/CRC verification")
    parser.add_argument("--serial", help="USB CDC COM port, e.g. COM8")
    parser.add_argument("--host", help="Wi-Fi TCP IP address, e.g. 192.168.1.200")
    parser.add_argument("--port", type=int, default=9000, help="Wi-Fi TCP port (default: 9000)")
    parser.add_argument("--demo", action="store_true", help="Send a safe small mouse square + ping test")
    parser.add_argument("--xbox-demo", action="store_true", help="Send a short Xbox 360 stick + button test")
    args = parser.parse_args(argv)

    if args.self_test:
        _run_self_test()
        return 0

    with RoverClient(serial_port=args.serial, host=args.host, port=args.port) as client:
        rtt_ms, status = client.ping()
        print(f"PING OK | RTT={rtt_ms:.2f} ms | HID status={status} (0=ready, 1=not mounted)")
        if args.demo:
            print("Running small mouse square demo (4 x 40px)...")
            for dx, dy in ((40, 0), (0, 40), (-40, 0), (0, -40)):
                client.sync_state(dx=dx, dy=dy)
                time.sleep(0.12)
            client.release_all()
            print("Demo complete.")
        if args.xbox_demo:
            print("Running Xbox 360 XInput demo (left stick sweep + A button pulse)...")
            client.set_gamepad(buttons=["a"], rt=200, lx=24000, ly=12000)
            time.sleep(0.25)
            client.set_gamepad(buttons=[], lt=180, rx=-24000, ry=-12000)
            time.sleep(0.25)
            client.release_all()
            print("Xbox demo complete.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
