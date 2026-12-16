#!/usr/bin/env bash
# tools/nova/build.sh: build the firmware for the GameSir Nova (T4n) and cut out
# slot A, the part that gets flashed (at 0x3000).
#
# Output: firmware/build/nova_slotA.bin (what nova_flash.py / Flash-Nova write).
# Needs the JieLi toolchain and SDK as firmware/build.sh describes (README).
# Most people don't need this: the Releases page has a ready-made nova_slotA.bin.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
case "${1:-}" in -h|--help) sed -n '2,7p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;; esac
BOARD=nova "$ROOT/firmware/build.sh"
python3 "$ROOT/tools/nova/nova_stockboot.py" --slota "$ROOT/firmware/build/nova.flash.bin" "$ROOT/firmware/build/nova_slotA.bin"
echo
echo "Done: firmware/build/nova_slotA.bin. Flash it with tools/nova/nova_flash.py (README)."
