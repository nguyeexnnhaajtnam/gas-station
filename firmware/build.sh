#!/usr/bin/env bash
# Build firmware bằng arduino-cli cài cục bộ trong .tools/arduino-cli (không đụng cấu hình Arduino của máy).
#   ./firmware/build.sh dev        Mega 2560 16 MHz + W5500 (bàn dev)
#   ./firmware/build.sh seengate   board SEENGATE 14.7456 MHz -> .tmp/build-seengate/seengate.ino.hex
#   ./firmware/build.sh sim        pump_sim cho Arduino Uno
# Thêm cờ: EXTRA="-DPIN_RS485_DE=40 -DPUMP_DE_TX_LEVEL=LOW -DPUMP_BAUD=19200" ./firmware/build.sh seengate
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
T="$ROOT/.tools/arduino-cli"
export ARDUINO_DIRECTORIES_DATA="$T/data" ARDUINO_DIRECTORIES_DOWNLOADS="$T/staging" ARDUINO_DIRECTORIES_USER="$T/user"
CLI="$T/arduino-cli.exe"; [ -x "$CLI" ] || CLI="$T/arduino-cli"
MEGA=arduino:avr:mega:cpu=atmega2560
EXTRA="${EXTRA:-}"
case "${1:-}" in
  dev)      "$CLI" compile -b "$MEGA" --warnings all \
              --build-property "compiler.cpp.extra_flags=$EXTRA" --build-property "compiler.c.extra_flags=$EXTRA" \
              --output-dir "$ROOT/.tmp/build-dev" "$ROOT/firmware/seengate" ;;
  seengate) "$CLI" compile -b "$MEGA" --warnings all --build-property build.f_cpu=14745600L \
              --build-property "compiler.cpp.extra_flags=-DBOARD_SEENGATE=1 $EXTRA" \
              --build-property "compiler.c.extra_flags=-DBOARD_SEENGATE=1 $EXTRA" \
              --output-dir "$ROOT/.tmp/build-seengate" "$ROOT/firmware/seengate" ;;
  sim)      "$CLI" compile -b arduino:avr:uno --warnings all --output-dir "$ROOT/.tmp/build-sim" "$ROOT/firmware/pump_sim" ;;
  *) echo "dung: $0 dev|seengate|sim"; exit 1 ;;
esac
