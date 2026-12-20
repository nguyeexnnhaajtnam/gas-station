#!/usr/bin/env bash
# Test firmware trên máy tính (C++17), không cần Arduino hay phần cứng:
#   1. test_logic        — logic thuần (fw_logic, pump_protocol, clock_time)
#   2. test_integration  — state machine THẬT (poller, uploader, rs485_pump, txqueue, config, rtc_clock, log)
#                          trên phần cứng giả ở test/host/ (-DHOST_TEST); chạy thêm 1 cấu hình
#                          (PUMP_DE_TX_LEVEL=LOW — DE đảo qua opto). PUMP_HAS_COUNTER không còn build riêng:
#                          lệnh 7 giả thuyết cũ (số đếm) THỰC RA là đồng hồ tổng (CLAUDE.md §14), không còn
#                          ứng viên lệnh nào để bật cờ này lên test.
#   bash firmware/test/run_tests.sh
# Trình biên dịch: $CXX nếu đặt; không thì g++, clang++, .tools/w64devkit/bin/g++; trên Windows không có g++
# thì dùng MSVC (cl.exe của Visual Studio Build Tools, có ASan, không có UBSan).
# SYNTAX_ONLY_AVR=1: chỉ kiểm cú pháp logic thuần bằng avr-g++ của arduino-cli (không chạy test).
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
SRC="$ROOT/firmware/seengate"
HOST="$HERE/host"
LOGIC=("$HERE/test_logic.cpp" "$SRC/pump_protocol.cpp" "$SRC/fw_logic.cpp" "$SRC/clock_time.cpp")
INTEG=("$HERE/test_integration.cpp" "$HOST/fake_hw.cpp" "$SRC/poller.cpp" "$SRC/uploader.cpp" "$SRC/rs485_pump.cpp"
       "$SRC/txqueue.cpp" "$SRC/config.cpp" "$SRC/rtc_clock.cpp" "$SRC/log.cpp"
       "$SRC/fw_logic.cpp" "$SRC/pump_protocol.cpp" "$SRC/clock_time.cpp")

if [ -n "${SYNTAX_ONLY_AVR:-}" ]; then
  AVR=$(ls "$ROOT"/.tools/arduino-cli/data/packages/arduino/tools/avr-gcc/*/bin/avr-g++* 2>/dev/null | head -1)
  [ -n "$AVR" ] || { echo "khong thay avr-g++ (cai arduino core truoc)"; exit 2; }
  for f in "${LOGIC[@]}"; do "$AVR" -std=gnu++11 -mmcu=atmega2560 -Wall -Wextra -fsyntax-only -I"$SRC" "$f" || exit 1; done
  echo "avr-g++: cu phap OK (test CHUA chay)"
  exit 0
fi

OUT="$ROOT/.tmp/firmware-test"
mkdir -p "$OUT"

CXX="${CXX:-}"
if [ -z "$CXX" ]; then
  for c in g++ clang++ "$ROOT/.tools/w64devkit/bin/g++"; do
    if command -v "$c" >/dev/null 2>&1; then CXX="$c"; break; fi
  done
fi

MSVC_ROOT=""
if [ -z "$CXX" ]; then
  case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*)
    VSWHERE="/c/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe"
    [ -x "$VSWHERE" ] && MSVC_ROOT=$("$VSWHERE" -latest -products '*' -property installationPath 2>/dev/null | tr -d '\r' | head -1)
    if [ -z "$MSVC_ROOT" ]; then
      for d in "/c/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools" "/c/Program Files/Microsoft Visual Studio/2022/"*; do
        [ -f "$d/VC/Auxiliary/Build/vcvars64.bat" ] && { MSVC_ROOT="$d"; break; }
      done
    fi
    [ -n "$MSVC_ROOT" ] && MSVC_ROOT=$(cygpath -u "$MSVC_ROOT")
  esac
fi
[ -n "$CXX" ] || [ -n "$MSVC_ROOT" ] || { echo "Khong co trinh bien dich C++ (g++/clang++/MSVC). Dat CXX=... hoac cai g++."; exit 2; }

# build <tên exe> <cờ thêm (chuỗi)> <file...>
build() {
  local name="$1" extra="$2"; shift 2
  if [ -n "$CXX" ]; then
    # shellcheck disable=SC2086
    "$CXX" -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined $extra "$@" -o "$OUT/$name" 2>"$OUT/$name.san.log" \
      || { echo "(khong build duoc voi sanitizer -> build khong sanitizer, xem $OUT/$name.san.log)";
           "$CXX" -std=c++17 -O1 -g -Wall -Wextra $extra "$@" -o "$OUT/$name"; }
  else
    local obj="$OUT/obj_$name" args="" f
    mkdir -p "$obj"
    for f in "$@"; do args="$args \"$(cygpath -w "$f")\""; done
    extra="${extra//-I/\/I}"; extra="${extra//-D/\/D}"
    local winExtra="" e
    for e in $extra; do case "$e" in /I*) winExtra="$winExtra /I\"$(cygpath -w "${e#/I}")\"";; *) winExtra="$winExtra $e";; esac; done
    cat > "$OUT/build_$name.bat" <<EOF
@echo off
call "$(cygpath -w "$MSVC_ROOT/VC/Auxiliary/Build/vcvars64.bat")" >nul 2>nul || exit /b 3
cl /nologo /std:c++17 /EHsc /W3 /Zi /Zc:preprocessor /fsanitize=address /D_CRT_SECURE_NO_WARNINGS $winExtra $args /Fo"$(cygpath -w "$obj")\\\\" /Fd"$(cygpath -w "$obj")\\\\" /Fe"$(cygpath -w "$OUT/$name.exe")"
EOF
    cmd //c "$(cygpath -w "$OUT/build_$name.bat")" | grep -vE '^[A-Za-z_0-9]+\.cpp\s*$|^Generating Code'
    [ "${PIPESTATUS[0]}" -eq 0 ]
  fi
}

run() {
  local name="$1"
  if [ -n "$MSVC_ROOT" ]; then
    local asan
    asan=$(dirname "$(ls "$MSVC_ROOT"/VC/Tools/MSVC/*/bin/Hostx64/x64/clang_rt.asan_dynamic-x86_64.dll 2>/dev/null | tail -1)")
    PATH="$asan:$PATH" "$OUT/$name.exe"
  else
    "$OUT/$name"
  fi
}

echo "== trinh bien dich: ${CXX:-MSVC $MSVC_ROOT}"
status=0
build test_logic "-I$SRC" "${LOGIC[@]}" || { echo "BUILD FAIL test_logic"; exit 1; }
build test_integration "-DHOST_TEST -I$HOST -I$SRC" "${INTEG[@]}" || { echo "BUILD FAIL test_integration"; exit 1; }
build test_integration_de_low "-DHOST_TEST -DPUMP_DE_TX_LEVEL=LOW -I$HOST -I$SRC" "${INTEG[@]}" || { echo "BUILD FAIL test_integration_de_low"; exit 1; }

echo; echo "== test_logic"; run test_logic || status=1
echo; echo "== test_integration (mac dinh)"; run test_integration || status=1
echo; echo "== test_integration (DE dao muc LOW)"; run test_integration_de_low || status=1
echo
[ $status -eq 0 ] && echo "TAT CA XANH" || echo "CO TEST DO"
exit $status
