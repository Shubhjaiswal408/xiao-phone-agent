# XIAO Phone Agent

**Plug a XIAO ESP32S3 into an Android phone, type what you want, and an AI uses the phone for you.**
No app on the phone and no laptop while it runs.

```mermaid
flowchart LR
  You -- "type a task" --> Page["Web page on the XIAO"]
  Page --> XIAO["XIAO ESP32S3"]
  Phone["Android phone"] -- "screenshot (Wi-Fi)" --> XIAO
  XIAO -- "screenshot + goal" --> AI["Google Gemini"]
  AI -- "next action" --> XIAO
  XIAO -- "tap, swipe, type (Wi-Fi)" --> Phone
```

USB only gives the board power. The control goes over Wi-Fi, through Android's own Wireless debugging.

> **Status: prototype.** Pairing, connecting, the web page and AI tasks were tested on a real XIAO against the *pretend*
> phone in [`test/`](test). It has **not been confirmed on a real phone yet**. If you try it, please open an issue with your phone model.

## What you need

- Seeed Studio **XIAO ESP32S3** (8 MB PSRAM) with its antenna connected
- Android **11 or newer**, on the same 2.4 GHz Wi-Fi as the XIAO
- A [Gemini API key](https://aistudio.google.com/apikey)
- A computer **once**, to flash the board

## 1. Flash the board

1. In Arduino IDE install the **esp32** boards by Espressif (built with 3.3.12) and the **ArduinoJson** library (7.x).
2. Copy `phone_agent/secrets.example.h` to `phone_agent/secrets.h` and fill in your Wi-Fi and Gemini key.
3. Make the board's own key: `pip install cryptography`, then `python make_key.py`.
4. Open `phone_agent/phone_agent.ino`, choose board **XIAO_ESP32S3** and **PSRAM: OPI PSRAM**, and upload.
5. The Serial Monitor (115200) shows the board's address, for example `Wi-Fi 192.168.1.50`.

## 2. Pair the phone (once)

<img src="docs/page.jpg" width="230" align="right" alt="The page's pairing box">

1. Settings → About phone → tap **Build number** 7 times.
2. Developer options → **Wireless debugging**: on.
3. Tap **Pair device with pairing code** and keep that box open.
4. On another device, or in split screen, open `http://phoneagent.local` (or the board's address).
5. Type the 6 digits and tap **Pair**. It takes about 10 seconds.

The board then opens its page in the phone's Chrome.

## 3. Use it

Plug it in, wait for the page, type a task in English, tap **Start**. **Stop** on the page or the **BOOT** button ends it.

Android turns Wireless debugging off after a restart or a Wi-Fi change. Turn it on again; the code is not needed again.

## Limits

- Slow: three-step tasks took 44 to 49 seconds in tests.
- It types only English letters, digits and symbols.
- Bank and other protected screens cannot be captured.
- The AI makes mistakes. It is told not to pay, buy, delete or enter passwords unless your task says so, but that is an
  instruction to an AI, not a lock. Watch it work.

## Please read: privacy and safety

- **Screenshots go to Google Gemini** during a task. Close bank, OTP and private screens first.
- `secrets.h`, `key.h`, `test/*.pem` and **any firmware file you build** contain your Wi-Fi password, API key and the
  key to your phone. Never share them.
- Someone who gets the board can control a phone that allowed it. To undo: Wireless debugging → paired devices →
  `phone-agent@xiao` → Forget.
- The page is plain HTTP. Use it only on a Wi-Fi you trust.

More: [how it works](docs/how-it-works.md) · [problems and fixes](docs/troubleshooting.md) · [testing without a phone](docs/testing.md)

## Credits

Based on [ESP32 iPhone Agent](https://github.com/onehumanbeing/esp32-iphone-agent) by **Henry Yuan** (MIT). That project
also has an official Android version, which uses an app and Bluetooth and has been tested on real phones.
MIT licensed, see [LICENSE](LICENSE) and [NOTICE](NOTICE).
