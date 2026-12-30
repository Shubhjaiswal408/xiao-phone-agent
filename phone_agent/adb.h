// The part of adb's protocol this project needs: connect over wireless debugging and run one command at a time.
#pragma once
#include "tls13.h"

class Adb {
 public:
  Tls13 tls;
  String error;
  bool up = false;

  bool connect(IPAddress ip, uint16_t port, const uint8_t *cert, size_t certLen, const uint8_t *key, size_t keyLen) {
    close();
    if (!buf) buf = (uint8_t *)ps_malloc(MAXDATA);
    if (!buf) return bad("no memory");
    if (!tls.sock.connect(ip, port, 3000)) return bad("no answer");
    tls.sock.setNoDelay(true);
    secure = false;
    static const char banner[] = "host::features=cmd";
    Msg m;
    if (!send(CNXN, 0x01000001, MAXDATA, banner, sizeof banner) || !recv(m, 5000)) return bad(tls.error);
    if (m.cmd != STLS) return bad("not wireless debugging");
    if (!send(STLS, 0x01000000, 0, nullptr, 0)) return bad(tls.error);
    if (!tls.begin(cert, certLen, key, keyLen)) return bad(tls.error);
    secure = true;
    if (!recv(m, 8000) || m.cmd != CNXN) return bad("this XIAO is not allowed on the phone yet");
    return up = true;
  }

  void close() { up = false; tls.sock.stop(); }

  // Runs a shell command and returns the number of output bytes (kept up to cap), or -1 when the link broke.
  int exec(const String &command, uint8_t *out, size_t cap, uint32_t timeout = 20000) {
    if (!up) return -1;
    String open = "exec:" + command;
    uint32_t id = ++local, remote = 0;
    size_t got = 0;
    if (!send(OPEN, id, 0, open.c_str(), open.length() + 1)) return drop(tls.error);
    for (;;) {
      Msg m;
      if (!recv(m, timeout)) return drop(tls.error);
      if (m.arg1 != id) continue;               // a late message of an earlier command
      if (m.cmd == OKAY) remote = m.arg0;
      else if (m.cmd == WRTE) {
        size_t k = min((size_t)m.len, cap - got);
        memcpy(out + got, buf, k);
        got += k;
        if (!send(OKAY, id, m.arg0, nullptr, 0)) return drop(tls.error);
      } else if (m.cmd == CLSE) {
        if (remote && !send(CLSE, id, m.arg0, nullptr, 0)) return drop(tls.error);
        return remote ? (int)got : drop("the phone refused a command");
      }
    }
  }

 private:
  enum : uint32_t { CNXN = 0x4e584e43, STLS = 0x534c5453, OPEN = 0x4e45504f, OKAY = 0x59414b4f, WRTE = 0x45545257, CLSE = 0x45534c43 };
  struct Msg { uint32_t cmd, arg0, arg1, len, sum, magic; };
  static const size_t MAXDATA = 65536;
  uint8_t *buf = nullptr;
  bool secure = false;
  uint32_t local = 0;

  bool bad(const char *why) { error = why; close(); return false; }
  int drop(const char *why) { bad(why); return -1; }

  bool send(uint32_t cmd, uint32_t a0, uint32_t a1, const char *data, size_t n) {
    Msg m = {cmd, a0, a1, (uint32_t)n, 0, ~cmd};
    for (size_t i = 0; i < n; i++) m.sum += (uint8_t)data[i];
    return put((uint8_t *)&m, sizeof m) && (!n || put((const uint8_t *)data, n));
  }
  bool put(const uint8_t *p, size_t n) { return secure ? tls.write(p, n) : tls.sock.write(p, n) == n; }
  bool get(uint8_t *p, size_t n, uint32_t timeout) {
    if (secure) return tls.readAll(p, n, timeout);
    for (uint32_t t = millis(); n;) {
      int k = tls.sock.available() ? tls.sock.read(p, n) : 0;
      if (k > 0) { p += k; n -= k; }
      else if (millis() - t > timeout || !tls.sock.connected()) { tls.error = "no answer"; return false; }
      else delay(1);
    }
    return true;
  }
  bool recv(Msg &m, uint32_t timeout) {
    if (!get((uint8_t *)&m, sizeof m, timeout)) return false;
    if (m.magic != ~m.cmd || m.len > MAXDATA) { tls.error = "bad adb message"; return false; }
    return !m.len || get(buf, m.len, timeout);
  }
};
