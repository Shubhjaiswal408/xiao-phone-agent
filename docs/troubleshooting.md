# Problems and fixes

Items marked * come from how Android phones generally behave, not from a test with this project.

| Problem | Try |
|---|---|
| The page does not open | Same Wi-Fi? Use `http://`, not `https://`. Try the address from the Serial Monitor: routers may give a new one each time, so reserve it in the router. Some phones cannot open `.local` names.* Turn off VPN and mobile data.* |
| Slow page or lost connection | Press the antenna on firmly, move closer to the router |
| "No PSRAM" in the Serial Monitor | Choose PSRAM: OPI PSRAM and upload again |
| The board gets no power from the phone | Oppo, Realme, OnePlus, Vivo: turn on Settings → OTG connection* |
| "Turn on Wireless debugging" | Android turned it off after a restart or Wi-Fi change |
| "no pairing box found" | Keep the box with the 6 digits open while you tap Pair |
| "wrong code" | Every box has a new code. Open it again |
| Connected, but taps do nothing | Xiaomi: turn on USB debugging (Security settings).* Oppo, Realme, OnePlus: turn on Disable permission monitoring* |
| "The phone hides this screen" | Bank and other protected screens cannot be captured |
| "model error 429" | The Gemini limit is reached. Wait, or use another model in `secrets.h` |
| "model error 400" or "404" | Check `LLM_KEY` and `LLM_MODEL` |
