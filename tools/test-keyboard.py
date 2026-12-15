#!/usr/bin/env python3
"""Exercise the PS/2 keyboard through QEMU's monitor and verify shell input."""
import os
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

QEMU = os.environ.get("QEMU", "qemu-system-i386")
KERNEL = os.environ.get("KERNEL", "build/kernel.elf")
DISK = os.environ.get("DISK", "build/disk.img")
TIMEOUT = 15.0


def fail(message, process=None, log_path=None):
    print(f"keyboard test failed: {message}", file=sys.stderr)
    if log_path and Path(log_path).exists():
        print(Path(log_path).read_text(errors="replace"), file=sys.stderr)
    if process and process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            process.kill()
    raise SystemExit(1)


def main():
    with tempfile.TemporaryDirectory(prefix="gingeros-kbd-") as temp:
        monitor_path = str(Path(temp) / "monitor.sock")
        log_path = str(Path(temp) / "serial.log")
        command = [
            QEMU, "-m", "128M", "-kernel", KERNEL,
            "-drive", f"file={DISK},format=raw,if=ide,index=0,media=disk",
            "-display", "none", "-serial", f"file:{log_path}",
            "-monitor", f"unix:{monitor_path},server,nowait",
            "-no-reboot",
        ]
        process = subprocess.Popen(command, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        monitor = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        deadline = time.monotonic() + TIMEOUT
        while time.monotonic() < deadline:
            if process.poll() is not None:
                fail("QEMU exited during startup", process, log_path)
            try:
                monitor.connect(monitor_path)
                break
            except (FileNotFoundError, ConnectionRefusedError):
                time.sleep(0.05)
        else:
            fail("QEMU monitor did not become available", process, log_path)

        monitor.settimeout(2)
        try:
            monitor.recv(4096)  # QEMU monitor greeting.
            deadline = time.monotonic() + TIMEOUT
            while time.monotonic() < deadline:
                if Path(log_path).exists() and "myos shell ready" in Path(log_path).read_text(errors="replace"):
                    break
                time.sleep(0.1)
            else:
                fail("kernel shell did not become ready", process, log_path)

            def key(name):
                monitor.sendall(f"sendkey {name} 20\n".encode())
                time.sleep(0.045)

            # Type a lowercase command, exercise Backspace, then submit it.
            for name in ["e", "c", "h", "o", "spc", "p", "s", "2",
                         "k", "e", "y", "b", "o", "a", "r", "d",
                         "o", "x", "backspace", "o", "k", "ret"]:
                key(name)

            deadline = time.monotonic() + TIMEOUT
            while time.monotonic() < deadline:
                output = Path(log_path).read_text(errors="replace") if Path(log_path).exists() else ""
                if "ps2keyboardok" in output:
                    print("[KEYBOARD] PS/2 input, shell delivery and Backspace verified")
                    return
                time.sleep(0.1)
            fail("expected shell output was not observed", process, log_path)
        finally:
            monitor.close()
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    process.kill()


if __name__ == "__main__":
    main()
