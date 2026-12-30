// Phone Agent on a XIAO ESP32S3: plug it into an Android phone and an AI uses the phone for you.
// The board joins the phone's Wi-Fi, connects to its Wireless debugging (adb), opens its own page in Chrome,
// and runs the look-think-act loop itself. No PC, no app. Based on ESP32 iPhone Agent by Henry Yuan (MIT).
// Board: XIAO_ESP32S3, PSRAM: OPI PSRAM. BOOT button = emergency stop.
#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_rom_crc.h>
#include <mbedtls/base64.h>
#include <vector>
#include "adb.h"
#include "key.h"      // made by make_key.py: this board's own adb key (secret)
#include "page.h"
#include "pairing.h"
#include "prompts.h"
#include "roots.h"
#if __has_include("test_target.h")
#include "test_target.h"  // made by build.sh test: connect to test/fake_adbd.py instead of a phone
#endif
#include "secrets.h"  // WIFI_SSID, WIFI_PASS, LLM_KEY, LLM_MODEL (secret)

#define LLM_HOST "generativelanguage.googleapis.com"
#define LLM_PATH "/v1beta/openai/chat/completions"
static const size_t SHOT_MAX = 2 * 1024 * 1024;
static const int MAX_STEPS = 30;

Adb adb;
WebServer web(80);
String token, phoneName, problem = "starting";
SemaphoreHandle_t lock;                 // guards everything the web page reads or writes below
std::vector<String> lines;
String task, manual, pairCode, pairResult;
bool running = false;
volatile bool stopNow = false, taskWaiting = false;
volatile uint32_t watchedAt = 0;        // last time a page asked for the live picture
uint8_t *shot, *shown;                  // the worker's screenshot, and the copy the page gets
size_t shotLen = 0, shownLen = 0;
int W = 0, H = 0;

struct Guard { Guard() { xSemaphoreTake(lock, portMAX_DELAY); } ~Guard() { xSemaphoreGive(lock); } };

void note(const String &text) {
  Serial.println(text);
  Guard g;
  if (lines.size() >= 80) lines.erase(lines.begin());
  lines.push_back(text);
}
void setProblem(const String &p) { Guard g; problem = p; }
bool stopped() { if (digitalRead(0) == LOW) stopNow = true; return stopNow; }

// ---- phone -----------------------------------------------------------------------------

String quoted(String s) { s.replace("'", "'\\''"); return "'" + s + "'"; }

bool shell(const String &command, String *out = nullptr) {
  static uint8_t text[2048];
  int n = adb.exec(command + " 2>&1", text, sizeof text - 1);
  if (n < 0) return false;
  text[n] = 0;
  String s((char *)text);
  if (out) *out = s;
  if (s.indexOf("INJECT_EVENTS") >= 0) note("! The phone blocks taps: in Developer options turn on \"USB debugging (Security settings)\" or \"Disable permission monitoring\".");
  return true;
}

bool capture() {
  int n = adb.exec("screencap -p", shot, SHOT_MAX, 15000);
  if (n < 0) return false;
  int at = -1;                          // foldables print a warning before the picture
  for (int i = 0; i + 24 < n && i < 2000 && at < 0; i++) if (!memcmp(shot + i, "\x89PNG", 4)) at = i;
  if (at < 0 || n >= (int)SHOT_MAX) { shotLen = 0; return true; }
  memmove(shot, shot + at, n - at);
  shotLen = n - at;
  W = shot[18] << 8 | shot[19]; H = shot[22] << 8 | shot[23];
  if (millis() - watchedAt < 6000) { Guard g; memcpy(shown, shot, shotLen); shownLen = shotLen; }
  return true;
}
uint32_t shotSum() { return shotLen ? esp_rom_crc32_le(0, shot, shotLen) : 0; }

String px(int x, int y) { return String(constrain(x * W / 1000, 0, W - 1)) + " " + String(constrain(y * H / 1000, 0, H - 1)); }

bool typeText(const String &text) {
  for (char c : text) if (c < 32 || c > 126) { note("! Only English letters, digits and symbols can be typed."); return true; }
  String cmd;                           // `input text` turns %s into a space, so a real "%s" goes in two pieces
  for (int from = 0; from < (int)text.length();) {
    int cut = text.indexOf("%s", from);
    int to = cut < 0 ? text.length() : cut + 1;
    String piece = text.substring(from, to);
    piece.replace(" ", "%s");
    cmd += "input text " + quoted(piece) + "; ";
    from = to;
  }
  return shell(cmd);
}

// One action such as "tap 500 300". False only when the link broke; `why` is set when the action was not valid.
bool act(const String &line, String &why) {
  int sp = line.indexOf(' ');
  String name = sp < 0 ? line : line.substring(0, sp), rest = sp < 0 ? "" : line.substring(sp + 1);
  name.toLowerCase(); rest.trim();
  int a[4] = {0, 0, 0, 0}, n = sscanf(rest.c_str(), "%d%*[ ,]%d%*[ ,]%d%*[ ,]%d", a, a + 1, a + 2, a + 3);
  for (int i = 0; i < 4; i++) a[i] = constrain(a[i], 0, 1000);
  if (name == "tap" && n >= 2) return shell("input tap " + px(a[0], a[1]));
  if (name == "hold" && n >= 2) return shell("input swipe " + px(a[0], a[1]) + " " + px(a[0], a[1]) + " 900");
  if (name == "swipe" && n == 4)
    return shell("input swipe " + px(a[0], a[1]) + " " + px(a[2], a[3]) + " " + String(300 + max(abs(a[2] - a[0]), abs(a[3] - a[1])) * 9 / 10));
  if (name == "type" && rest.length()) {
    if (rest.length() > 1 && rest[0] == '"' && rest.endsWith("\"")) rest = rest.substring(1, rest.length() - 1);
    return typeText(rest);
  }
  if (name == "key") {
    static const struct { const char *name; int code; } KEYS[] = {{"enter", 66}, {"backspace", 67}, {"tab", 61}, {"recents", 187}, {"search", 84}};
    rest.toLowerCase();
    for (auto &k : KEYS) if (rest == k.name) return shell("input keyevent " + String(k.code));
  }
  if (name == "home") return shell("input keyevent 3");
  if (name == "back") return shell("input keyevent 4");
  if (name == "wait") { delay(1500); return true; }
  why = "not a valid action: " + line.substring(0, 60);
  return true;
}

void openPage() {
  String url = "http://" + WiFi.localIP().toString() + "/#" + token, out;
  String cmd = "am start -a android.intent.action.VIEW -d " + quoted(url);
  shell("input keyevent 224");
  if (shell(cmd + " -p com.android.chrome", &out) && out.indexOf("Error") >= 0) shell(cmd);  // no Chrome: any browser
}

bool findPhone() {
  if (WiFi.status() != WL_CONNECTED) { setProblem("The XIAO is not on Wi-Fi"); return false; }
#ifdef TEST_ADB_IP
  int n = 1;
#else
  int n = MDNS.queryService("adb-tls-connect", "tcp");
#endif
  if (n <= 0) { setProblem("Turn on Wireless debugging in the phone's Developer options (same Wi-Fi as the XIAO)"); return false; }
  for (int i = 0; i < n; i++) {
#ifdef TEST_ADB_IP
    IPAddress ip(TEST_ADB_IP); uint16_t port = TEST_ADB_PORT;
#else
    IPAddress ip = MDNS.address(i); uint16_t port = MDNS.port(i);
#endif
    uint32_t t = millis();
    if (adb.connect(ip, port, ADB_CERT, sizeof ADB_CERT, ADB_KEY, sizeof ADB_KEY)) {
      String name;
      if (!shell("getprop ro.product.model", &name)) continue;
      name.trim();
      { Guard g; phoneName = name; problem = ""; }
      note("Connected to " + name + " in " + String(millis() - t) + " ms");
      return true;
    }
    setProblem("Phone found, but: " + adb.error);
  }
  return false;
}

// ---- model -----------------------------------------------------------------------------

String json(const String &s) {
  String o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if (c == '\n') o += "\\n";
    else if ((uint8_t)c < 32) o += ' ';
    else o += c;
  }
  return o + "\"";
}

// Asks the model about the current screenshot. Returns the HTTP status (0 = no answer).
int askOnce(const String &head, const String &tail, String &reply) {
  WiFiClientSecure c;
  c.setCACert(ROOTS);
  c.setTimeout(45000);
  if (!c.connect(LLM_HOST, 443)) { reply = "no connection to the model"; return 0; }
  size_t total = head.length() + (shotLen + 2) / 3 * 4 + tail.length();
  c.print(String("POST ") + LLM_PATH + " HTTP/1.0\r\nHost: " LLM_HOST "\r\nAuthorization: Bearer " LLM_KEY
          "\r\nContent-Type: application/json\r\nContent-Length: " + total + "\r\n\r\n" + head);
  static uint8_t b64[4100];
  for (size_t i = 0; i < shotLen; i += 3072) {
    size_t n;
    mbedtls_base64_encode(b64, sizeof b64, &n, shot + i, min((size_t)3072, shotLen - i));
    if (stopped() || c.write(b64, n) != n) { reply = "sending the screenshot failed"; return 0; }
  }
  c.print(tail);
  String all;
  for (uint32_t t = millis(); (c.connected() || c.available()) && millis() - t < 45000 && !stopped();) {
    if (!c.available()) { delay(5); continue; }
    char part[513];
    int n = c.read((uint8_t *)part, 512);
    if (n > 0) { part[n] = 0; all += part; }
    if (all.length() > 60000) break;
  }
  int status = all.startsWith("HTTP/") ? all.substring(9, 12).toInt() : 0, body = all.indexOf("\r\n\r\n");
  JsonDocument doc;
  if (status == 200 && body > 0 && !deserializeJson(doc, all.c_str() + body + 4)) {
    const char *text = doc["choices"][0]["message"]["content"];
    reply = text ? text : "";
  } else reply = "model error " + String(status);
  return status;
}

bool ask(const char *system, const String &prompt, String &reply) {
  String head = String("{\"model\":\"" LLM_MODEL "\",\"max_tokens\":600,\"temperature\":0,\"reasoning_effort\":\"none\",\"messages\":[{\"role\":\"system\",\"content\":")
                + json(system) + "},{\"role\":\"user\",\"content\":[{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/png;base64,";
  String tail = "\"}},{\"type\":\"text\",\"text\":" + json(prompt) + "}]}]}";
  for (int wait : {3, 8, 20, 0}) {
    int status = askOnce(head, tail, reply);
    if (status == 200 && reply.length()) return true;
    if (stopped()) return false;
    if (!wait || (status && status != 429 && status < 500)) break;
    note("… " + reply + ", trying again");
    for (int i = 0; i < wait * 10 && !stopped(); i++) delay(100);
  }
  return false;
}

// ---- agent -----------------------------------------------------------------------------

String lineOf(const String &reply, const char *tag, int from, int *next = nullptr) {
  int at = from;
  while (at < (int)reply.length()) {
    int end = reply.indexOf('\n', at);
    if (end < 0) end = reply.length();
    String l = reply.substring(at, end);
    l.trim();
    at = end + 1;
    if (l.startsWith(tag)) { if (next) *next = at; l = l.substring(strlen(tag)); l.trim(); return l; }
  }
  if (next) *next = -1;
  return "";
}

// Returns the sentence that tells the user how it ended.
String runTask(const String &goal) {
  String plan, reply, history[8], last, why;
  int count = 0, errors = 0, same = 0;
  if (!shell("input keyevent 224; input keyevent 3")) return "Lost the phone";  // away from our own page
  delay(1200);
  if (!capture()) return "Lost the phone";
  if (!ask(PLANNER, "Goal: " + goal, plan)) return stopNow ? "Stopped" : "The AI did not answer: " + plan;
  note("Plan: " + plan);
  for (int step = 1; step <= MAX_STEPS; step++) {
    if (stopped()) return "Stopped";
    if (!shotLen) return "The phone hides this screen from screenshots (bank or private screen)";
    String prompt = "Goal: " + goal + "\n\nPlan:\n" + plan + "\n\nRecent actions:\n";
    for (int i = max(0, count - 8); i < count; i++) prompt += history[i % 8] + "\n";
    if (same >= 2) prompt += "Your last actions repeat without effect: choose a different way.\n";
    uint32_t t = millis(), before = shotSum();
    if (!ask(ACTOR, prompt + "\nNext action?", reply)) return stopNow ? "Stopped" : "The AI did not answer: " + reply;
    float think = (millis() - t) / 1000.0;
    int at = 0;
    String thought = lineOf(reply, "THINK:", 0), todo = lineOf(reply, "DO:", 0, &at), done;
    if (!todo.length()) { if (++errors > 3) return "The AI gave no usable answer"; continue; }
    note(String(step) + ". " + thought + " (" + String(think, 1) + " s)");
    for (int k = 0; k < 6 && todo.length(); k++, todo = at < 0 ? "" : lineOf(reply, "DO:", at, &at)) {
      if (stopped()) return "Stopped";
      if (todo.startsWith("done")) return "Done: " + todo.substring(4);
      if (todo.startsWith("fail")) return "Gave up: " + todo.substring(4);
      note("→ " + todo);
      why = "";
      if (!act(todo, why)) return "Lost the phone";
      done += (done.length() ? "; " : "") + todo + (why.length() ? " (" + why + ")" : "");
      delay(300);
    }
    delay(700);
    if (!capture()) return "Lost the phone";
    bool changed = shotSum() != before;
    same = !changed && done == last ? same + 1 : 0;
    last = done;
    history[count++ % 8] = done + (changed ? " -> screen changed" : " -> screen did NOT change");
  }
  return "Stopped after " + String(MAX_STEPS) + " steps";
}

void tryPairing(const String &code) {
#ifdef TEST_ADB_IP
  IPAddress ip(TEST_ADB_IP); uint16_t port = TEST_ADB_PORT + 1;
#else
  int n = MDNS.queryService("adb-tls-pairing", "tcp");
  IPAddress ip; uint16_t port = 0;
  if (n > 0) { ip = MDNS.address(0); port = MDNS.port(0); }
#endif
  uint32_t t = millis();
  String bad = port ? pairing::pair(ip, port, code, ADB_CERT, sizeof ADB_CERT, ADB_KEY, sizeof ADB_KEY, ADB_PUBLIC)
                    : "no pairing box found: keep the code open on the phone, on the same Wi-Fi";
  note(bad.length() ? "! Pairing: " + bad : "Paired in " + String(millis() - t) + " ms");
  Guard g; pairResult = bad.length() ? "Not paired: " + bad : "Paired. Connecting…";
}

void worker(void *) {
  bool greeted = false;
  for (;;) {
    String code;
    { Guard g; code = pairCode; pairCode = ""; }
    if (code.length()) tryPairing(code);
    if (!adb.up && !findPhone()) {
      if (taskWaiting) { taskWaiting = false; note("! No phone connected"); Guard g; running = false; }
      delay(1500);
      continue;
    }
    if (!greeted) { greeted = true; capture(); openPage(); note("Opened this page in Chrome"); }
    String todo, goal;
    { Guard g; todo = manual; manual = ""; goal = task; }
    if (taskWaiting) {
      taskWaiting = false; stopNow = false;
      note("Task: " + goal);
      String end = runTask(goal);
      note("■ " + end);
      if (adb.up) shell("cmd notification post -t 'Phone Agent' agent " + quoted(end.substring(0, 180)) + " >/dev/null");
      Guard g; running = false;
    } else if (todo.length()) {
      String why;
      if (!W) capture();
      act(todo, why);
      if (why.length()) note("! " + why);
    } else if (millis() - watchedAt < 3000) capture();
    else {
      static uint32_t pinged = 0;       // notices a phone that left, and keeps the link alive
      if (millis() - pinged > 5000) { pinged = millis(); shell("true"); }
      delay(100);
    }
    if (!adb.up) { note("! Lost the phone: " + adb.error); setProblem("Lost the phone, looking for it"); }
    delay(10);
  }
}

// ---- web page --------------------------------------------------------------------------

bool allowed() {                        // every call needs the token from the link the XIAO opens
  if (web.header("X-Token") == token) return true;
  web.send(403, "text/plain", "open the page from the link the XIAO gives");
  return false;
}

void setup() {
  Serial.begin(115200);
  pinMode(0, INPUT_PULLUP);
  lock = xSemaphoreCreateMutex();
  shot = (uint8_t *)ps_malloc(SHOT_MAX); shown = (uint8_t *)ps_malloc(SHOT_MAX);
  if (!shot || !shown) for (;;) { Serial.println("No PSRAM: choose OPI PSRAM in the board menu"); delay(2000); }
  Preferences prefs;
  prefs.begin("agent");
  token = prefs.getString("token");
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  if (token.length() != 16) {           // after WiFi starts, so the random numbers are real ones
    char t[17]; snprintf(t, sizeof t, "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
    token = t; prefs.putString("token", token);
  }
  for (uint32_t t = millis(); WiFi.status() != WL_CONNECTED && millis() - t < 20000;) delay(100);
  MDNS.begin("phoneagent");
  Serial.println("Wi-Fi " + WiFi.localIP().toString() + " after " + String(millis()) + " ms");

  static const char *headers[] = {"X-Token"};
  web.collectHeaders(headers, 1);
  web.on("/", [] { web.send_P(200, "text/html; charset=utf-8", PAGE); });
  web.on("/api/state", [] {
    if (!allowed()) return;
    String o;
    { Guard g;
      o = "{\"phone\":" + json(phoneName) + ",\"problem\":" + json(problem) + ",\"running\":" + (running ? "true" : "false") + ",\"log\":[";
      for (size_t i = 0; i < lines.size(); i++) o += (i ? "," : "") + json(lines[i]); }
    web.send(200, "application/json", o + "]}");
  });
  web.on("/api/run", HTTP_POST, [] {
    if (!allowed()) return;
    String goal = web.arg("plain"); goal.trim();
    if (!goal.length() || goal.length() > 1000) return web.send(422, "text/plain", "Write what the phone should do.");
    { Guard g;
      if (!running && !problem.length()) { task = goal; lines.clear(); running = taskWaiting = true; goal = ""; } }
    goal.length() ? web.send(409, "text/plain", "Busy, or no phone connected.") : web.send(200, "text/plain", "ok");
  });
  // Open without the token: before pairing there is no phone to get it on, and the code only exists on the phone's screen
  web.on("/api/pair", HTTP_GET, [] { Guard g; web.send(200, "text/plain; charset=utf-8", adb.up ? "Connected." : pairResult); });
  web.on("/api/pair", HTTP_POST, [] {
    String code = web.arg("plain"); code.trim();
    bool ok = code.length() == 6 && !adb.up;
    for (char c : code) ok &= isdigit(c);
    if (ok) { Guard g; pairCode = code; pairResult = "Pairing…"; }
    web.send(ok ? 200 : 422, "text/plain", ok ? "ok" : adb.up ? "A phone is already connected." : "The code has 6 digits.");
  });
  web.on("/api/stop", HTTP_POST, [] { if (allowed()) { stopNow = true; web.send(200, "text/plain", "ok"); } });
  web.on("/api/do", HTTP_POST, [] {
    if (!allowed()) return;
    bool ok;
    { Guard g; ok = !running && !problem.length(); if (ok) manual = web.arg("plain"); }
    web.send(ok ? 200 : 409, "text/plain", ok ? "ok" : "Busy, or no phone connected.");
  });
  web.on("/api/shot.png", [] {
    if (!allowed()) return;
    watchedAt = millis();
    static uint8_t *copy = (uint8_t *)ps_malloc(SHOT_MAX);  // sent without the lock, so a slow browser cannot stall the AI
    size_t n;
    { Guard g; n = copy ? shownLen : 0; if (n) memcpy(copy, shown, n); }
    if (!n) return web.send(404, "text/plain", "no picture yet");
    web.sendHeader("Cache-Control", "no-store");
    web.send_P(200, "image/png", (const char *)copy, n);
  });
  web.begin();
  xTaskCreatePinnedToCore(worker, "worker", 24576, nullptr, 1, nullptr, 0);
}

void loop() {
  web.handleClient();
  stopped();
  delay(2);
}
