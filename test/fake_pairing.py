"""A pretend phone's "Pair device with pairing code" box. Usage: fake_pairing.py PORT CODE
Checked against Google's own `adb pair`, so the XIAO can be checked against this."""
import hashlib, hmac, os, socket, struct, sys
from pathlib import Path
from OpenSSL import SSL
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

p, L = 2**255 - 19, 2**252 + 27742317777372353535851937790883648493
d, I = -121665 * pow(121666, -1, p) % p, pow(2, (p - 1) // 4, p)
def decode(b):
    n = int.from_bytes(b, "little"); y, sign = n & (2**255 - 1), n >> 255
    xx = (y * y - 1) * pow(d * y * y + 1, -1, p) % p
    x = pow(xx, (p + 3) // 8, p)
    if (x * x - xx) % p: x = x * I % p
    assert (x * x - xx) % p == 0
    if x & 1 != sign: x = p - x
    return x, y
def add(P, Q):
    (a, b), (c, e) = P, Q; t = d * a * b * c * e % p
    return (a * e + b * c) * pow(1 + t, -1, p) % p, (b * e + a * c) * pow(1 - t, -1, p) % p
def mul(k, P):
    R = (0, 1)
    while k:
        if k & 1: R = add(R, P)
        P = add(P, P); k >>= 1
    return R
encode = lambda P: (P[1] | (P[0] & 1) << 255).to_bytes(32, "little")
neg = lambda P: (-P[0] % p, P[1])
B = decode(bytes.fromhex("58" + "66" * 31))
M = decode(bytes.fromhex("5ada7e4bf6ddd9adb6626d32131c6b5c51a1e347a3478f53cfcf441b88eed12e"))
N = decode(bytes.fromhex("10e3df0ae37d8e7a99b5fe74b44672103dbddcbd06af680d71329a11693bc778"))
CLIENT, SERVER = b"adb pair client\0", b"adb pair server\0"

def spake_server(password):
    h = hashlib.sha512(password).digest()
    w = int.from_bytes(h, "little") % L
    for bit in (1, 2, 4):
        if w & bit: w += bit * L
    x = int.from_bytes(os.urandom(64), "little") % L * 8
    mine = encode(add(mul(x, B), mul(w, N)))
    def finish(theirs):
        shared = encode(mul(x, add(decode(theirs), neg(mul(w, M)))))
        t = b"".join(struct.pack("<Q", len(v)) + v for v in (CLIENT, SERVER, theirs, mine, shared, h))
        return hashlib.sha512(t).digest()
    return mine, finish

def main(port, code):
    here = Path(__file__).resolve().parent
    ctx = SSL.Context(SSL.TLS_METHOD); ctx.set_min_proto_version(SSL.TLS1_3_VERSION)
    ctx.use_privatekey_file(str(here / "fake_key.pem")); ctx.use_certificate_file(str(here / "fake_cert.pem"))
    ctx.set_verify(SSL.VERIFY_PEER | SSL.VERIFY_FAIL_IF_NO_PEER_CERT, lambda *a: True)
    srv = socket.create_server(("0.0.0.0", port)); print("ready", flush=True)
    while True:
        s = c = None
        try:
            c, who = srv.accept(); s = SSL.Connection(ctx, c); s.set_accept_state(); s.do_handshake()
            def read(n):
                b = b""
                while len(b) < n: b += s.recv(n - len(b))
                return b
            def packet(kind):
                v, t, n = struct.unpack(">BBI", read(6)); assert (v, t) == (1, kind); return read(n)
            mine, finish = spake_server(code.encode() + s.export_keying_material(b"adb-label\0", 64))
            s.sendall(struct.pack(">BBI", 1, 0, 32) + mine)
            material = finish(packet(0))
            prk = hmac.digest(b"\0" * 32, material, "sha256")
            gcm = AESGCM(hmac.digest(prk, b"adb pairing_auth aes-128-gcm key\x01", "sha256")[:16])
            sealed = packet(1)
            try: info = gcm.decrypt(bytes(12), sealed, None)
            except Exception: print("WRONG CODE", flush=True); continue
            assert len(info) == 8192 and info[0] == 0
            key = info[1:].split(b"\0")[0]
            print("PAIRED key", hashlib.sha256(key.split()[0]).hexdigest()[:16], len(key.split()[0]), flush=True)
            s.sendall(struct.pack(">BBI", 1, 1, 8208) + gcm.encrypt(bytes(12), (b"\1" + b"adb-FAKE123-abcdef").ljust(8192, b"\0"), None))
            s.shutdown()
        except Exception as e: print("ended:", repr(e)[:200], flush=True)
        finally:
            if c: c.close()
main(int(sys.argv[1]), sys.argv[2])
