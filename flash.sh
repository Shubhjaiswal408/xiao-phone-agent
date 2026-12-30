#!/bin/bash
# flash.sh DIR [PORT] : write the firmware in DIR (build/real) to the XIAO.
# Without PORT (Windows only) it uses the board whose USB serial number is BOARD_SERIAL, so no other board is touched.
cd "$(dirname "$0")"; [ -f local.sh ] && . ./local.sh
port() { [ -n "$1" ] && echo "$1" || powershell -NoProfile -ExecutionPolicy Bypass -File find_port.ps1; }
for try in 1 2; do
  P=$(port "$2" | tr -d '\r'); echo "XIAO on ${P:-nothing}"; [ -z "$P" ] && { sleep 3; continue; }
  "${CLI:-arduino-cli}" upload -b esp32:esp32:XIAO_ESP32S3:PSRAM=opi -p "$P" --input-dir "$1" 2>&1 | tail -4 | cut -c1-200; [ "${PIPESTATUS[0]}" = 0 ] && { echo FLASHED; exit 0; }
  sleep 3
done; exit 1
