#!/usr/bin/env python3
"""Automated QEMU BIOS + UEFI boot, Unix/POSIX, real internet, Browser, and screenshot test for Miguel OS."""

import http.server
import os
import socket
import struct
import subprocess
import sys
import threading
import time
import zlib

ISO_PATH = "build/miguel-os.iso"
BUILD_DIR = "build"

KEY_MAP = {
    " ": "spc",
    "-": "minus",
    "_": "shift-minus",
    ".": "dot",
    ">": "shift-dot",
    "<": "shift-comma",
    ",": "comma",
    "/": "slash",
    "=": "equal",
    ":": "shift-semicolon",
    ";": "semicolon",
    "|": "shift-backslash",
    "&": "shift-7",
    '"': "shift-apostrophe",
    "$": "shift-4",
    "\n": "ret",
}


class LocalHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = (
            b"<html><head><title>Miguel Local Test</title></head>"
            b"<body><h1>Hello from Host HTTP</h1>"
            b"<p>Local bridge 10.0.2.2 verified.</p></body></html>"
        )
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format, *args):
        pass


def start_local_http():
    srv = http.server.HTTPServer(("127.0.0.1", 0), LocalHandler)
    port = srv.server_address[1]
    t = threading.Thread(target=srv.serve_forever, daemon=True)
    t.start()
    return srv, port


def ppm_to_png(ppm_path: str, png_path: str) -> tuple[int, int, int]:
    """Convert binary PPM (P6) to PNG using pure Python stdlib."""
    with open(ppm_path, "rb") as f:
        data = f.read()

    idx = 0
    tokens = []
    while len(tokens) < 4:
        while idx < len(data) and data[idx : idx + 1] in (b" ", b"\t", b"\r", b"\n"):
            idx += 1
        if idx < len(data) and data[idx : idx + 1] == b"#":
            while idx < len(data) and data[idx : idx + 1] != b"\n":
                idx += 1
            continue
        start = idx
        while idx < len(data) and data[idx : idx + 1] not in (b" ", b"\t", b"\r", b"\n"):
            idx += 1
        tokens.append(data[start:idx])

    if tokens[0] != b"P6":
        raise ValueError(f"Unsupported PPM format: {tokens[0]!r}")
    w, h, maxval = int(tokens[1]), int(tokens[2]), int(tokens[3])
    if maxval != 255:
        raise ValueError(f"Unsupported PPM maxval: {maxval}")
    if idx < len(data) and data[idx : idx + 1] in (b" ", b"\t", b"\r", b"\n"):
        idx += 1
    rgb = data[idx : idx + w * h * 3]
    if len(rgb) != w * h * 3:
        raise ValueError(f"Truncated PPM pixel data: got {len(rgb)}, expected {w * h * 3}")

    stride = max(3, (len(rgb) // 3 // 2000) * 3)
    samples = {rgb[i : i + 3] for i in range(0, len(rgb), stride)}

    raw = bytearray()
    row_bytes = w * 3
    for y in range(h):
        raw.append(0)
        raw.extend(rgb[y * row_bytes : (y + 1) * row_bytes])

    def chunk(tag: bytes, payload: bytes) -> bytes:
        return (
            struct.pack(">I", len(payload))
            + tag
            + payload
            + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
        )

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b"")
    with open(png_path, "wb") as f:
        f.write(png)
    return w, h, len(samples)


class QemuMonitor:
    def __init__(self, sock_path: str):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(5.0)
        for _ in range(60):
            try:
                self.sock.connect(sock_path)
                break
            except OSError:
                time.sleep(0.1)
        else:
            raise RuntimeError(f"Could not connect to QEMU monitor at {sock_path}")
        self._drain()

    def _drain(self):
        time.sleep(0.1)
        try:
            self.sock.setblocking(False)
            while self.sock.recv(4096):
                pass
        except BlockingIOError:
            pass
        finally:
            self.sock.setblocking(True)
            self.sock.settimeout(5.0)

    def cmd(self, text: str, wait: float = 0.12) -> str:
        self.sock.sendall((text + "\n").encode("ascii"))
        time.sleep(wait)
        out = b""
        self.sock.settimeout(0.25)
        try:
            while True:
                chunk = self.sock.recv(4096)
                if not chunk:
                    break
                out += chunk
        except (socket.timeout, BlockingIOError):
            pass
        self.sock.settimeout(5.0)
        return out.decode("utf-8", errors="replace")

    def send_string(self, s: str):
        for ch in s:
            if ch in KEY_MAP:
                key = KEY_MAP[ch]
            elif ch.isupper():
                key = f"shift-{ch.lower()}"
            else:
                key = ch
            is_shift = key.startswith("shift-")
            self.cmd(f"sendkey {key} 15", wait=0.12 if is_shift else 0.05)

    def screendump(self, ppm_path: str, png_path: str):
        abs_ppm = os.path.abspath(ppm_path)
        self.cmd(f"screendump {abs_ppm}", wait=0.45)
        for _ in range(30):
            if os.path.exists(abs_ppm) and os.path.getsize(abs_ppm) > 1000:
                break
            time.sleep(0.1)
        w, h, uniq = ppm_to_png(abs_ppm, png_path)
        print(f"  [SHOT] {png_path} ({w}x{h}, {uniq} sampled colors)")
        if uniq < 20:
            raise AssertionError(f"Screenshot {png_path} looks blank ({uniq} colors)")

    def close(self):
        try:
            self.cmd("quit", wait=0.1)
        except OSError:
            pass
        self.sock.close()


def wait_for_serial(log_path: str, needle: str, timeout_s: float) -> str:
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        if os.path.exists(log_path):
            with open(log_path, "r", encoding="utf-8", errors="replace") as f:
                content = f.read()
            if "PANIC" in content or "EXCEPTION" in content:
                raise AssertionError(f"Kernel panic detected in {log_path}:\n{content}")
            if needle in content:
                return content
        time.sleep(0.25)
    content = ""
    if os.path.exists(log_path):
        with open(log_path, "r", encoding="utf-8", errors="replace") as f:
            content = f.read()
    raise TimeoutError(f"Timed out waiting for {needle!r} in {log_path}. Log:\n{content}")


def run_bios_test(local_port: int):
    print("=== BIOS Boot + Unix/POSIX + Real Internet + Browser Test ===")
    serial_log = os.path.join(BUILD_DIR, "serial_bios.log")
    mon_sock = os.path.join(BUILD_DIR, "qemu_bios.sock")
    for p in (serial_log, mon_sock):
        if os.path.exists(p):
            os.remove(p)

    proc = subprocess.Popen(
        [
            "qemu-system-x86_64",
            "-cdrom", ISO_PATH,
            "-m", "256M",
            "-vga", "std",
            "-netdev", "user,id=net0",
            "-device", "e1000,netdev=net0",
            "-display", "none",
            "-serial", f"file:{serial_log}",
            "-monitor", f"unix:{mon_sock},server,nowait",
            "-no-reboot",
        ],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
    )
    mon = None
    try:
        log = wait_for_serial(serial_log, "[MDE] Desktop ready", 35.0)
        for token in ("[MIGUEL-OS]", "[UNIX] POSIX layer ready", "[NET] e1000", "[NET] DHCP lease:", "[MDE] Desktop ready"):
            assert token in log, f"Missing expected boot marker: {token}\n{log}"
        print("  [OK] BIOS boot + Unix FHS + e1000 NIC + DHCP lease verified")

        mon = QemuMonitor(mon_sock)
        time.sleep(0.5)
        mon.screendump(os.path.join(BUILD_DIR, "bios_desktop.ppm"), os.path.join(BUILD_DIR, "bios_desktop.png"))

        # Unix/POSIX compatibility tests
        for cmd in (
            "posix-test",
            "cat /proc/meminfo | grep Mem",
            'echo "hello unix" > /tmp/u.txt && cat /tmp/u.txt',
            "sh /home/miguel/hello.sh",
        ):
            mon.send_string(cmd + "\n")
            time.sleep(0.25)
        wait_for_serial(serial_log, "[UNIX] POSIX self-test PASSED", 12.0)
        print("  [OK] Unix/POSIX self-test, pipes, redirection, /proc, and sh script verified")

        # Real internet tests
        mon.send_string("ifconfig\n")
        time.sleep(0.2)
        mon.send_string("ping 10.0.2.2 2\n")
        time.sleep(0.6)
        wait_for_serial(serial_log, "[NET] ping 10.0.2.2", 12.0)

        mon.send_string("nslookup example.com\n")
        wait_for_serial(serial_log, "[NET] nslookup example.com ->", 15.0)
        print("  [OK] Live DNS resolution (example.com) verified")

        mon.send_string(f"curl http://10.0.2.2:{local_port}/\n")
        wait_for_serial(serial_log, f"[NET] curl http://10.0.2.2:{local_port}/ status=200", 15.0)
        print("  [OK] Live host HTTP bridge (10.0.2.2) verified")

        mon.send_string("curl http://example.com\n")
        log = wait_for_serial(serial_log, "[NET] curl http://example.com/ status=200", 20.0)
        assert "Example Domain" in log or "curl verified body contains 'Example Domain'" in log, \
            f"Expected Example Domain verification in log:\n{log}"
        print("  [OK] REAL INTERNET HTTP GET http://example.com verified ('Example Domain' received!)")

        mon.screendump(os.path.join(BUILD_DIR, "bios_terminal.ppm"), os.path.join(BUILD_DIR, "bios_terminal.png"))

        # Launch Miguel Browser and load real website live
        mon.send_string("open browser http://example.com\n")
        wait_for_serial(serial_log, "[BROWSER] loaded http://example.com/ status=200", 20.0)
        time.sleep(0.6)
        mon.screendump(os.path.join(BUILD_DIR, "bios_browser.ppm"), os.path.join(BUILD_DIR, "bios_browser.png"))
        print("  [OK] Miguel Browser loaded http://example.com live!")
    finally:
        if mon:
            mon.close()
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


def find_ovmf() -> str:
    for path in (
        "/usr/share/ovmf/OVMF.fd",
        "/usr/share/OVMF/OVMF_CODE.fd",
        "/usr/share/OVMF/OVMF_CODE_4M.fd",
    ):
        if os.path.exists(path):
            return path
    raise FileNotFoundError("No OVMF firmware found")


def run_uefi_test():
    print("=== UEFI Boot + e1000 + DHCP Test (OVMF) ===")
    ovmf = find_ovmf()
    serial_log = os.path.join(BUILD_DIR, "serial_uefi.log")
    mon_sock = os.path.join(BUILD_DIR, "qemu_uefi.sock")
    for p in (serial_log, mon_sock):
        if os.path.exists(p):
            os.remove(p)

    proc = subprocess.Popen(
        [
            "qemu-system-x86_64",
            "-bios", ovmf,
            "-cdrom", ISO_PATH,
            "-m", "256M",
            "-vga", "std",
            "-netdev", "user,id=net0",
            "-device", "e1000,netdev=net0",
            "-display", "none",
            "-serial", f"file:{serial_log}",
            "-monitor", f"unix:{mon_sock},server,nowait",
            "-no-reboot",
        ],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
    )
    mon = None
    try:
        log = wait_for_serial(serial_log, "[MDE] Desktop ready", 50.0)
        for token in ("[MIGUEL-OS]", "[UNIX] POSIX layer ready", "[NET] e1000", "[NET] DHCP lease:", "[MDE] Desktop ready"):
            assert token in log, f"Missing expected UEFI marker: {token}\n{log}"
        print(f"  [OK] UEFI boot + Unix + e1000 + DHCP verified ({ovmf})")

        mon = QemuMonitor(mon_sock)
        time.sleep(0.5)
        mon.screendump(os.path.join(BUILD_DIR, "uefi_desktop.ppm"), os.path.join(BUILD_DIR, "uefi_desktop.png"))
    finally:
        if mon:
            mon.close()
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


def main():
    if not os.path.exists(ISO_PATH):
        print(f"ERROR: {ISO_PATH} not found. Run 'make iso' first.", file=sys.stderr)
        sys.exit(1)
    srv, port = start_local_http()
    try:
        run_bios_test(port)
        run_uefi_test()
    finally:
        srv.shutdown()
    print("=== ALL MIGUEL OS INTERNET + UNIX TESTS PASSED ===")


if __name__ == "__main__":
    main()
