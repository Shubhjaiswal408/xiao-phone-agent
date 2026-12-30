# How it works

| File in `phone_agent/` | Job |
|---|---|
| `phone_agent.ino` | Wi-Fi, web server, finding the phone, the AI loop |
| `pairing.h` | "Pair device with pairing code": SPAKE2 over the 6 digits, then hands over the board's public key |
| `tls13.h` | A small TLS 1.3 client (X25519, AES-128-GCM), because the ESP32 core's prebuilt mbedTLS has no TLS 1.3 |
| `adb.h` | The part of adb's protocol needed to run one shell command at a time |
| `prompts.h` | What the AI is told: first a planner, then one action per screenshot |
| `page.h` | The web page |
| `roots.h` | Google's root certificates, to check that it really talks to Gemini |

## From plug to page

1. The board joins Wi-Fi and looks for `_adb-tls-connect._tcp` with mDNS. The port changes, so it is never typed in.
2. It connects with its own key. A phone that has not been paired refuses it.
3. It opens `http://<board>/#<token>` in Chrome. The page keeps the token and sends it with every call.

## One task

1. Go to the home screen, take a screenshot (`screencap -p`), ask for a short plan.
2. Send the newest screenshot, the goal, the plan and the last 8 actions. The AI answers with one action, for example `tap 500 300`.
   Coordinates run from 0 to 1000, so any screen size works.
3. Run it with `input`, take a new screenshot, and tell the AI whether the screen changed.
4. Repeat until `done`, `fail`, Stop, or 30 steps. The result is also posted as a phone notification.

## Web API

All calls except `/` and `/api/pair` need the header `X-Token`.

| Call | Does |
|---|---|
| `GET /api/state` | Phone, problem, running, log |
| `POST /api/run` | Starts the task in the body |
| `POST /api/stop` | Stops it |
| `POST /api/do` | One action, such as `home` or `tap 500 300` |
| `GET /api/shot.png` | The live picture |
| `GET`, `POST /api/pair` | Pairing status, or pair with the 6 digits in the body |

## Security notes

- `/api/pair` has no token, because there is no phone to receive it on yet. The code itself is only on the phone's screen.
- The board does not check the phone's certificate, so another device on the same Wi-Fi could pretend to be the phone.
- The cryptography was written for this project and has not been reviewed by an expert.
