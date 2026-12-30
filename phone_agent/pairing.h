// Android's "Pair device with pairing code", done by the XIAO: TLS 1.3, then a SPAKE2 password exchange over the
// 6 digits (BoringSSL's Ed25519 variant), then our adb public key, encrypted. test/fake_pairing.py is the other side.
#pragma once
#include <mbedtls/bignum.h>
#include <mbedtls/sha512.h>
#include "tls13.h"

namespace pairing {
typedef std::string Str;

struct Num {                            // a big number that cleans up after itself
  mbedtls_mpi v;
  Num(int n = 0) { mbedtls_mpi_init(&v); mbedtls_mpi_lset(&v, n); }
  Num(const Num &o) { mbedtls_mpi_init(&v); mbedtls_mpi_copy(&v, &o.v); }
  Num &operator=(const Num &o) { mbedtls_mpi_copy(&v, &o.v); return *this; }
  ~Num() { mbedtls_mpi_free(&v); }
  static Num hex(const char *s) { Num r; mbedtls_mpi_read_string(&r.v, 16, s); return r; }
  static Num le(const uint8_t *b, size_t n) { Num r; mbedtls_mpi_read_binary_le(&r.v, b, n); return r; }
  bool operator==(const Num &o) const { return !mbedtls_mpi_cmp_mpi(&v, &o.v); }
};
static Num P, D, ROOT, ORDER;           // field prime, curve constant, sqrt(-1), group order
static Num mod(Num a, const Num &m) { mbedtls_mpi_mod_mpi(&a.v, &a.v, &m.v); return a; }
static Num plus(const Num &a, const Num &b) { Num r; mbedtls_mpi_add_mpi(&r.v, &a.v, &b.v); return r; }
// Reduces modulo 2^255 - 19 without a slow division: 2^255 is worth 19.
static Num fold(Num a) {
  while (mbedtls_mpi_bitlen(&a.v) > 255) {
    Num hi = a, top;
    mbedtls_mpi_shift_r(&hi.v, 255);
    top = hi;
    mbedtls_mpi_shift_l(&top.v, 255);
    mbedtls_mpi_sub_abs(&a.v, &a.v, &top.v);
    mbedtls_mpi_mul_int(&hi.v, &hi.v, 19);
    mbedtls_mpi_add_abs(&a.v, &a.v, &hi.v);
  }
  if (mbedtls_mpi_cmp_mpi(&a.v, &P.v) >= 0) mbedtls_mpi_sub_abs(&a.v, &a.v, &P.v);
  return a;
}
static Num operator+(const Num &a, const Num &b) { return fold(plus(a, b)); }
static Num operator-(const Num &a, const Num &b) {
  Num r; mbedtls_mpi_sub_mpi(&r.v, &a.v, &b.v);
  if (mbedtls_mpi_cmp_int(&r.v, 0) < 0) mbedtls_mpi_add_mpi(&r.v, &r.v, &P.v);
  return r;
}
static Num operator*(const Num &a, const Num &b) { Num r; mbedtls_mpi_mul_mpi(&r.v, &a.v, &b.v); return fold(r); }
static Num inverse(const Num &a) { Num r; mbedtls_mpi_inv_mod(&r.v, &a.v, &P.v); return r; }
static Num power(const Num &a, const Num &e) { Num r; mbedtls_mpi_exp_mod(&r.v, &a.v, &e.v, &P.v, nullptr); return r; }

struct Point { Num x = 0, y = 1, z = 1, t = 0; };
static Point operator+(const Point &p, const Point &q) {
  Num a = (p.y - p.x) * (q.y - q.x), b = (p.y + p.x) * (q.y + q.x), c = p.t * q.t * D, d = p.z * q.z;
  c = c + c; d = d + d;
  Num e = b - a, f = d - c, g = d + c, h = b + a;
  Point r; r.x = e * f; r.y = g * h; r.z = f * g; r.t = e * h;
  return r;
}
static Point negative(Point p) { p.x = Num(0) - p.x; p.t = Num(0) - p.t; return p; }
static Point times(const Num &k, const Point &p) {
  Point r;
  for (int i = mbedtls_mpi_bitlen(&k.v) - 1; i >= 0; i--) {
    r = r + r;
    if (mbedtls_mpi_get_bit(&k.v, i)) r = r + p;
    if (i % 16 == 0) vTaskDelay(1);     // let the rest of the board breathe
  }
  return r;
}
static bool decode(const uint8_t *in, Point &p) {
  uint8_t b[32]; memcpy(b, in, 32);
  bool odd = b[31] & 0x80; b[31] &= 0x7f;
  p.y = Num::le(b, 32); p.z = 1;
  Num yy = p.y * p.y, xx = (yy - 1) * inverse(yy * D + 1), e = plus(P, 3);
  mbedtls_mpi_shift_r(&e.v, 3);
  p.x = power(xx, e);
  if (!(p.x * p.x == xx)) p.x = p.x * ROOT;
  if (!(p.x * p.x == xx)) return false;
  if ((bool)mbedtls_mpi_get_bit(&p.x.v, 0) != odd) p.x = Num(0) - p.x;
  p.t = p.x * p.y;
  return true;
}
static Str encode(const Point &p) {
  Num zi = inverse(p.z), x = p.x * zi, y = p.y * zi;
  uint8_t b[32];
  mbedtls_mpi_write_binary_le(&y.v, b, 32);
  if (mbedtls_mpi_get_bit(&x.v, 0)) b[31] |= 0x80;
  return Str((char *)b, 32);
}
static Str sha512(const Str &s) { uint8_t h[64]; mbedtls_sha512((const uint8_t *)s.data(), s.size(), h, 0); return Str((char *)h, 64); }
static Point fromHex(const char *hex) {
  uint8_t b[32]; for (int i = 0; i < 32; i++) sscanf(hex + 2 * i, "%2hhx", b + i);
  Point p; decode(b, p); return p;
}

static bool gcm(const Str &key, bool enc, uint8_t *data, size_t n, uint8_t *tag) {
  uint8_t iv[12] = {0};                 // one message each way, so the counter is always 0
  mbedtls_gcm_context g; mbedtls_gcm_init(&g);
  int r = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, (const uint8_t *)key.data(), 128);
  if (!r) r = enc ? mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, n, iv, 12, nullptr, 0, data, data, 16, tag)
                  : mbedtls_gcm_auth_decrypt(&g, n, iv, 12, nullptr, 0, tag, 16, data, data);
  mbedtls_gcm_free(&g);
  return !r;
}

// Returns "" when the phone accepted our key, otherwise what went wrong.
static String pair(IPAddress ip, uint16_t port, const String &code, const uint8_t *cert, size_t certLen,
                   const uint8_t *key, size_t keyLen, const char *publicKey) {
  static Tls13 tls;
  struct Closer { ~Closer() { tls.sock.stop(); } } closer;
  if (!tls.sock.connect(ip, port, 3000)) return "the phone's pairing box does not answer";
  if (!tls.begin(cert, certLen, key, keyLen)) return String("secure link failed: ") + tls.error;

  P = Num::hex("7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffed");
  ORDER = Num::hex("1000000000000000000000000000000014def9dea2f79cd65812631a5cf5d3ed");
  D = Num::hex("52036cee2b6ffe738cc740797779e89800700a4d4141d8ab75eb4dca135978a3");
  ROOT = Num::hex("2b8324804fc1df0b2b4d00993dfbd7a72f431806ad2fe478c4ee1b274a0ea0b0");
  Str hash = sha512(Str(code.c_str()) + tls.exporter(Str("adb-label\0", 10)));
  Num w = mod(Num::le((const uint8_t *)hash.data(), 64), ORDER), add = ORDER;
  for (int bit = 0; bit < 3; bit++) {   // a multiple of 8, as BoringSSL does
    if (mbedtls_mpi_get_bit(&w.v, bit)) w = plus(w, add);
    add = plus(add, add);
  }
  uint8_t random[64]; esp_fill_random(random, 64);
  Num x = mod(Num::le(random, 64), ORDER);
  mbedtls_mpi_shift_l(&x.v, 3);
  Point base = fromHex("5866666666666666666666666666666666666666666666666666666666666666"),
        m = fromHex("5ada7e4bf6ddd9adb6626d32131c6b5c51a1e347a3478f53cfcf441b88eed12e"),
        n = fromHex("10e3df0ae37d8e7a99b5fe74b44672103dbddcbd06af680d71329a11693bc778");
  Str mine = encode(times(x, base) + times(w, m));
  uint8_t head[6] = {1, 0, 0, 0, 0, 32}, in[32];
  if (!tls.write(head, 6) || !tls.write((const uint8_t *)mine.data(), 32)) return "link lost";
  if (!tls.readAll(head, 6, 10000) || head[1] != 0 || head[5] != 32 || !tls.readAll(in, 32, 10000)) return "link lost";
  Point q;
  if (!decode(in, q)) return "bad answer from the phone";
  Str shared = encode(times(x, q + negative(times(w, n)))), all;
  for (const Str &s : {Str("adb pair client\0", 16), Str("adb pair server\0", 16), mine, Str((char *)in, 32), shared, hash})
    all += Str(1, (char)s.size()) + Str(7, '\0') + s;
  Str aes = Tls13::hmac(Tls13::hmac(Str(32, '\0'), sha512(all)), "adb pairing_auth aes-128-gcm key\x01").substr(0, 16);

  static const size_t INFO = 8192;
  uint8_t *info = (uint8_t *)ps_calloc(1, INFO + 16);
  if (!info) return "no memory";
  strlcpy((char *)info + 1, publicKey, INFO - 1);
  uint8_t head2[6] = {1, 1, 0, 0, (INFO + 16) >> 8, (INFO + 16) & 255};
  String problem;
  if (!gcm(aes, true, info, INFO, info + INFO) || !tls.write(head2, 6) || !tls.write(info, INFO + 16)) problem = "link lost";
  // a phone that got the wrong code cannot read our key and just hangs up
  else if (!tls.readAll(head2, 6, 10000) || !tls.readAll(info, INFO + 16, 10000) || !gcm(aes, false, info, INFO, info + INFO))
    problem = "wrong code; open the pairing box again for a new one";
  free(info);
  return problem;
}
}  // namespace pairing
