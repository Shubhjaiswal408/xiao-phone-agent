# Testing without a phone

The scripts in `test/` pretend to be a phone, so the real board can be tested. They need Python and arduino-cli.

```
pip install cryptography pillow pyopenssl
python make_key.py
bash build.sh test 192,168,1,5 7311      # your computer's address, with commas
bash flash.sh build/test COM3            # your board's port
python test/fake_adbd.py 7311            # the phone; creates its own certificate (needs openssl) on first use
python test/fake_pairing.py 7312 123456  # its pairing box (always the phone's port + 1)
python test/drive.py "Open Settings and open the Wi-Fi page"
```

`fake_adbd.py 7311 --stranger` is a phone that does not know the board and must refuse it.
The pairing box was checked against Google's own `adb pair`.
Afterwards build and flash the normal firmware again: `bash build.sh`, `bash flash.sh build/real COM3`.
Your firewall must let Python accept connections from your network.
