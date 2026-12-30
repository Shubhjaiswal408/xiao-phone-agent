"""A pretend phone with Wireless debugging: real TLS 1.3 with a client certificate, then adb's protocol.

Usage: fake_adbd.py PORT [--stranger]   (--stranger: knows another key, so the XIAO must be refused)
"""
import socket, ssl, struct, subprocess, sys, tempfile, threading, time
from pathlib import Path

here = Path(__file__).resolve().parent
from fake_phone import FakePhone

CNXN, STLS, OPEN, OKAY, WRTE, CLSE = (int.from_bytes(n.encode(), "little") for n in ("CNXN", "STLS", "OPEN", "OKAY", "WRTE", "CLSE"))
phone = FakePhone()


def pack(cmd, a0, a1, data=b""):
    return struct.pack("<6I", cmd, a0, a1, len(data), sum(data) & 0xffffffff, cmd ^ 0xffffffff) + data


def recv(s):
    def full(n):
        b = b""
        while len(b) < n:
            c = s.recv(n - len(b))
            if not c: raise ConnectionError("closed")
            b += c
        return b
    cmd, a0, a1, n, total, magic = struct.unpack("<6I", full(24))
    assert magic == cmd ^ 0xffffffff
    data = full(n)
    assert total == sum(data) & 0xffffffff
    return cmd, a0, a1, data


def serve(raw, ctx):
    raw.settimeout(30)
    cmd, version, size, banner = recv(raw)
    assert cmd == CNXN and banner.startswith(b"host::")
    raw.sendall(pack(STLS, 0x01000000, 0))
    assert recv(raw)[0] == STLS
    s = ctx.wrap_socket(raw, server_side=True)
    print("TLS", s.version(), s.cipher()[0], flush=True)
    s.sendall(pack(CNXN, 0x01000001, 1 << 20, b"device::ro.product.model=Fake;features=cmd"))
    while True:
        cmd, theirs, mine, data = recv(s)
        if cmd != OPEN: continue
        what = data.rstrip(b"\0").decode()
        assert what.startswith("exec:")
        shell = what[5:].removesuffix(" 2>&1")
        t = time.time()
        if "ro.product.model" in shell: out = b"FakePhone\n"
        elif shell.startswith("input"): out = phone.run("shell", shell.rstrip("; "))
        elif shell == "screencap -p": out = phone.run(shell)
        else: out = b""
        if "http://" in shell: (here.parent / "build/page_url.txt").write_text(shell.split("'")[1])
        if shell not in ("true",): print(f"{time.strftime('%H:%M:%S')} {shell.split('#')[0][:110]}", flush=True)
        s.sendall(pack(OKAY, 7, theirs))
        for i in range(0, len(out), size):
            s.sendall(pack(WRTE, 7, theirs, out[i:i + size]))
            assert recv(s)[0] == OKAY
        s.sendall(pack(CLSE, 7, theirs))
        assert recv(s)[0] == CLSE


ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.minimum_version = ssl.TLSVersion.TLSv1_3
srv_key, srv_cert = here / "fake_key.pem", here / "fake_cert.pem"
if not srv_key.exists():
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", srv_key, "-out", srv_cert, "-days", "3650", "-subj", "/CN=Adb"], check=True, capture_output=True)
ctx.load_cert_chain(srv_cert, srv_key)
ctx.verify_mode = ssl.CERT_REQUIRED
ctx.load_verify_locations(srv_cert if "--stranger" in sys.argv else here / "xiao_cert.pem")
with socket.create_server(("0.0.0.0", int(sys.argv[1]))) as srv:
    print("ready", flush=True)
    while True:
        c, who = srv.accept()
        def one(c=c):
            try: serve(c, ctx)
            except Exception as e: print("ended:", repr(e)[:160], flush=True)
            finally: c.close()
        threading.Thread(target=one, daemon=True).start()
