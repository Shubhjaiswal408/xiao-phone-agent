// A small TLS 1.3 client for Android's wireless debugging, which accepts nothing older. The Arduino core's
// mbedTLS is built without TLS 1.3, but has every primitive needed: X25519, AES-128-GCM, SHA-256, RSA-PSS.
// The phone recognises us by our certificate's key. Like adb itself, we do not check the phone's certificate.
#pragma once
#include <WiFi.h>
#include <esp_random.h>
#include <mbedtls/ecdh.h>
#include <mbedtls/gcm.h>
#include <mbedtls/md.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>
#include <string>

static int tlsRng(void *, unsigned char *out, size_t n) { esp_fill_random(out, n); return 0; }

class Tls13 {
 public:
  WiFiClient sock;
  const char *error = "";

  bool begin(const uint8_t *cert, size_t certLen, const uint8_t *key, size_t keyLen) {
    if (!rec) rec = (uint8_t *)ps_malloc(MAXREC);
    if (!rec) return fail("no memory");
    plainPos = plainLen = 0; hs.clear(); encrypted = false;
    mbedtls_sha256_init(&trans); mbedtls_sha256_starts(&trans, 0);
    bool ok = handshake(cert, certLen, key, keyLen);
    mbedtls_sha256_free(&trans);
    return ok;
  }

  bool readAll(uint8_t *out, size_t n, uint32_t timeout) {
    while (n) {
      if (plainPos == plainLen) {
        int type = readRecord(timeout);
        if (type < 0) return false;
        if (type == 22) {                       // session tickets are of no use; a key update would be
          if (plainLen && rec[5] == 24) return fail("key update");
          plainPos = plainLen; continue;
        }
        if (type != 23) return fail(type == 21 ? "closed by the phone" : "unexpected record");
      }
      size_t k = min(n, plainLen - plainPos);
      memcpy(out, rec + 5 + plainPos, k);
      out += k; n -= k; plainPos += k;
    }
    return true;
  }

  bool write(const uint8_t *data, size_t n) {
    while (n) {
      size_t k = min(n, (size_t)4096);
      if (!sendRecord(23, data, k)) return false;
      data += k; n -= k;
    }
    return true;
  }

 public:
  typedef std::string Str;
  // 64 bytes both ends share but nobody else knows, bound to this connection (RFC 8446, 7.5)
  Str exporter(const Str &label) {
    uint8_t eh[32]; mbedtls_sha256((const uint8_t *)"", 0, eh, 0);
    Str empty((char *)eh, 32), secret = expand(exportSecret, label, empty, 32), l = "tls13 exporter", info, a;
    info += '\0'; info += (char)64; info += (char)l.size(); info += l; info += (char)32; info += empty;
    a = hmac(secret, info + "\1");
    return a + hmac(secret, a + info + "\2");
  }
  static Str hmac(const Str &key, const Str &msg) {
    uint8_t out[32];
    mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), (const uint8_t *)key.data(), key.size(),
                    (const uint8_t *)msg.data(), msg.size(), out);
    return Str((char *)out, 32);
  }

 private:
  Str exportSecret;
  struct Keys { uint8_t key[16], iv[12]; uint64_t seq; };
  static const size_t MAXREC = 5 + 16384 + 256;
  uint8_t *rec = nullptr;
  size_t plainPos = 0, plainLen = 0;
  bool encrypted = false;
  Keys rx, tx;
  mbedtls_sha256_context trans;
  Str hs;

  bool fail(const char *why) { error = why; return false; }

  static Str expand(const Str &secret, const Str &label, const Str &ctx, uint8_t len) {
    Str l = Str("tls13 ") + label, info;
    info += '\0'; info += (char)len; info += (char)l.size(); info += l; info += (char)ctx.size(); info += ctx; info += '\1';
    return hmac(secret, info).substr(0, len);
  }
  static void setKeys(Keys &k, const Str &secret) {
    memcpy(k.key, expand(secret, "key", "", 16).data(), 16);
    memcpy(k.iv, expand(secret, "iv", "", 12).data(), 12);
    k.seq = 0;
  }
  Str hash() {
    mbedtls_sha256_context c; uint8_t out[32];
    mbedtls_sha256_init(&c); mbedtls_sha256_clone(&c, &trans); mbedtls_sha256_finish(&c, out); mbedtls_sha256_free(&c);
    return Str((char *)out, 32);
  }
  static Str u16(size_t n) { return Str() + (char)(n >> 8) + (char)n; }
  static Str u24(size_t n) { return Str() + (char)(n >> 16) + u16(n & 0xffff); }
  static Str message(uint8_t type, const Str &body) { return Str(1, (char)type) + u24(body.size()) + body; }

  bool crypt(Keys &k, bool enc, uint8_t *data, size_t n, const uint8_t *aad, uint8_t *tag) {
    uint8_t iv[12];
    memcpy(iv, k.iv, 12);
    for (int i = 0; i < 8; i++) iv[11 - i] ^= (uint8_t)(k.seq >> (8 * i));
    k.seq++;
    mbedtls_gcm_context g;
    mbedtls_gcm_init(&g);
    int r = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, k.key, 128);
    if (!r) r = enc ? mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, n, iv, 12, aad, 5, data, data, 16, tag)
                    : mbedtls_gcm_auth_decrypt(&g, n, iv, 12, aad, 5, tag, 16, data, data);
    mbedtls_gcm_free(&g);
    return r == 0;
  }

  bool sendRecord(uint8_t type, const uint8_t *data, size_t n) {
    static uint8_t buf[5 + 4096 + 1 + 16];
    size_t len = encrypted ? n + 17 : n;
    buf[0] = encrypted ? 23 : type; buf[1] = 3; buf[2] = 3; buf[3] = len >> 8; buf[4] = len;
    memcpy(buf + 5, data, n);
    if (encrypted) {
      buf[5 + n] = type;
      if (!crypt(tx, true, buf + 5, n + 1, buf, buf + 5 + n + 1)) return fail("encrypt");
    }
    return sock.write(buf, 5 + len) == 5 + len || fail("send failed");
  }

  bool raw(uint8_t *out, size_t n, uint32_t timeout) {
    uint32_t last = millis();
    while (n) {
      int k = sock.available() ? sock.read(out, n) : 0;
      if (k > 0) { out += k; n -= k; last = millis(); continue; }
      if (!sock.connected() && !sock.available()) return fail("connection closed");
      if (millis() - last > timeout) return fail("timeout");
      delay(1);
    }
    return true;
  }

  // Reads one record into rec + 5 and returns its (inner) type, or -1.
  int readRecord(uint32_t timeout) {
    for (;;) {
      if (!raw(rec, 5, timeout)) return -1;
      size_t n = rec[3] << 8 | rec[4];
      if (n > MAXREC - 5) { fail("record too long"); return -1; }
      if (!raw(rec + 5, n, timeout)) return -1;
      plainPos = 0; plainLen = n;
      if (rec[0] == 20) continue;               // compatibility "change cipher spec"
      if (rec[0] != 23 || !encrypted) return rec[0];
      if (n < 17 || !crypt(rx, false, rec + 5, n - 16, rec, rec + 5 + n - 16)) { fail("decrypt"); return -1; }
      n -= 16;
      while (n && !rec[5 + n - 1]) n--;         // padding
      if (!n) { fail("empty record"); return -1; }
      plainLen = n - 1;
      return rec[5 + n - 1];
    }
  }

  bool nextHandshake(uint8_t want, Str &body) {
    while (hs.size() < 4 || hs.size() < 4 + ((uint8_t)hs[1] << 16 | (uint8_t)hs[2] << 8 | (uint8_t)hs[3])) {
      int type = readRecord(8000);
      if (type < 0) return false;
      if (type != 22) return fail(type == 21 ? "refused by the phone" : "unexpected record");
      hs.append((char *)rec + 5, plainLen);
      plainPos = plainLen;
      if (hs.size() > 40000) return fail("handshake too long");
    }
    size_t n = 4 + ((uint8_t)hs[1] << 16 | (uint8_t)hs[2] << 8 | (uint8_t)hs[3]);
    if ((uint8_t)hs[0] != want) return fail("unexpected handshake message");
    before = hash();
    mbedtls_sha256_update(&trans, (const uint8_t *)hs.data(), n);
    body = hs.substr(4, n - 4);
    hs.erase(0, n);
    return true;
  }
  Str before;  // transcript hash just before the last message read

  bool sendHandshake(uint8_t type, const Str &body) {
    Str m = message(type, body);
    mbedtls_sha256_update(&trans, (const uint8_t *)m.data(), m.size());
    for (size_t i = 0; i < m.size(); i += 4096)
      if (!sendRecord(22, (const uint8_t *)m.data() + i, min((size_t)4096, m.size() - i))) return false;
    return true;
  }

  static bool shareFrom(const Str &sh, Str &share) {
    if (sh.size() < 40) return false;
    size_t p = 34 + 1 + (uint8_t)sh[34];
    if (p + 5 > sh.size() || (uint8_t)sh[p] != 0x13 || sh[p + 1] != 0x01) return false;
    p += 5;
    while (p + 4 <= sh.size()) {
      size_t type = (uint8_t)sh[p] << 8 | (uint8_t)sh[p + 1], n = (uint8_t)sh[p + 2] << 8 | (uint8_t)sh[p + 3];
      if (p + 4 + n > sh.size()) return false;
      if (type == 0x33 && n == 36 && sh[p + 4] == 0 && sh[p + 5] == 0x1d) { share = sh.substr(p + 8, 32); return true; }
      p += 4 + n;
    }
    return false;
  }

  bool handshake(const uint8_t *cert, size_t certLen, const uint8_t *key, size_t keyLen) {
    mbedtls_ecp_group g; mbedtls_mpi d, z; mbedtls_ecp_point q, peer;
    mbedtls_ecp_group_init(&g); mbedtls_mpi_init(&d); mbedtls_mpi_init(&z); mbedtls_ecp_point_init(&q); mbedtls_ecp_point_init(&peer);
    uint8_t pub[32], shared[32]; size_t olen;
    Str sh, share;
    bool ok = !mbedtls_ecp_group_load(&g, MBEDTLS_ECP_DP_CURVE25519) &&
              !mbedtls_ecdh_gen_public(&g, &d, &q, tlsRng, nullptr) &&
              !mbedtls_ecp_point_write_binary(&g, &q, MBEDTLS_ECP_PF_UNCOMPRESSED, &olen, pub, 32) && olen == 32;
    if (!ok) fail("key share");
    if (ok) {
      uint8_t random[32]; esp_fill_random(random, 32);
      Str ext = Str("\x00\x2b\x00\x03\x02\x03\x04", 7) + Str("\x00\x0a\x00\x04\x00\x02\x00\x1d", 8) +
                Str("\x00\x0d\x00\x08\x00\x06\x08\x04\x04\x03\x04\x01", 12) + Str("\x00\x33\x00\x26\x00\x24\x00\x1d\x00\x20", 10) +
                Str((char *)pub, 32);
      ok = sendHandshake(1, Str("\x03\x03", 2) + Str((char *)random, 32) + Str("\x00\x00\x02\x13\x01\x01\x00", 7) +
                                u16(ext.size()) + ext) && nextHandshake(2, sh);
      if (ok && !shareFrom(sh, share)) ok = fail("server hello");
    }
    if (ok) {
      ok = !mbedtls_ecp_point_read_binary(&g, &peer, (const uint8_t *)share.data(), 32) &&
           !mbedtls_ecdh_compute_shared(&g, &z, &peer, &d, tlsRng, nullptr) && !mbedtls_mpi_write_binary_le(&z, shared, 32);
      if (!ok) fail("key exchange");
    }
    mbedtls_ecp_group_free(&g); mbedtls_mpi_free(&d); mbedtls_mpi_free(&z); mbedtls_ecp_point_free(&q); mbedtls_ecp_point_free(&peer);
    if (!ok) return false;

    uint8_t eh[32]; mbedtls_sha256((const uint8_t *)"", 0, eh, 0);
    const Str zero(32, '\0'), empty((char *)eh, 32);
    Str secret = hmac(expand(hmac(zero, zero), "derived", empty, 32), Str((char *)shared, 32));
    Str th = hash(), cHs = expand(secret, "c hs traffic", th, 32), sHs = expand(secret, "s hs traffic", th, 32);
    Str master = hmac(expand(secret, "derived", empty, 32), zero);
    setKeys(rx, sHs); setKeys(tx, cHs); encrypted = true;

    Str body, ctx;
    if (!nextHandshake(8, body) || !nextHandshake(13, body)) return false;
    if (body.size() < 1 || body.size() < 1u + (uint8_t)body[0]) return fail("certificate request");
    ctx = body.substr(0, 1 + (uint8_t)body[0]);
    if (!nextHandshake(11, body) || !nextHandshake(15, body) || !nextHandshake(20, body)) return false;
    if (body != hmac(expand(sHs, "finished", "", 32), before)) return fail("bad server finish");
    th = hash();
    exportSecret = expand(master, "exp master", th, 32);
    Str cAp = expand(master, "c ap traffic", th, 32), sAp = expand(master, "s ap traffic", th, 32);

    Str list = u24(certLen) + Str((const char *)cert, certLen) + u16(0);
    if (!sendHandshake(11, ctx + u24(list.size()) + list)) return false;
    Str toSign = Str(64, ' ') + "TLS 1.3, client CertificateVerify" + Str(1, '\0') + hash();
    uint8_t digest[32], sig[512];
    mbedtls_sha256((const uint8_t *)toSign.data(), toSign.size(), digest, 0);
    mbedtls_pk_context pk; mbedtls_pk_init(&pk);
    size_t sigLen = 0;
    ok = !mbedtls_pk_parse_key(&pk, key, keyLen, nullptr, 0, tlsRng, nullptr);
    if (ok) {
      mbedtls_rsa_context *rsa = mbedtls_pk_rsa(pk);
      sigLen = mbedtls_rsa_get_len(rsa);
      ok = !mbedtls_rsa_set_padding(rsa, MBEDTLS_RSA_PKCS_V21, MBEDTLS_MD_SHA256) &&
           !mbedtls_rsa_rsassa_pss_sign(rsa, tlsRng, nullptr, MBEDTLS_MD_SHA256, 32, digest, sig);
    }
    mbedtls_pk_free(&pk);
    if (!ok) return fail("signing");
    if (!sendHandshake(15, Str("\x08\x04", 2) + u16(sigLen) + Str((char *)sig, sigLen))) return false;
    if (!sendHandshake(20, hmac(expand(cHs, "finished", "", 32), hash()))) return false;
    setKeys(rx, sAp); setKeys(tx, cAp);
    return true;
  }
};
