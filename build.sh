#!/bin/bash
# build.sh                      : the normal firmware, into build/real
# build.sh test 192,168,1,5 7311: one that connects to test/fake_adbd.py on that PC, into build/test
# local.sh (optional, not in git) can set CLI (path of arduino-cli), LIBS and ARDUINO_DIRECTORIES_*
cd "$(dirname "$0")"; [ -f local.sh ] && . ./local.sh
t=phone_agent/test_target.h; rm -f $t; mkdir -p build
[ "$1" = test ] && printf '#define TEST_ADB_IP %s\n#define TEST_ADB_PORT %s\n' "$2" "$3" > $t
out=build/${1:-real}
"${CLI:-arduino-cli}" compile -b esp32:esp32:XIAO_ESP32S3:PSRAM=opi $LIBS --build-path "$(pwd -W 2>/dev/null || pwd)/build/tmp" --output-dir "$out" phone_agent > "$out.log" 2>&1
code=$?; rm -f $t; grep -E "error:|Sketch uses|Global var|Error" "$out.log" | cut -c1-240; exit $code
