#!/usr/bin/env bash
# tools/nova/build.sh BACKUP.bin: build the firmware for the GameSir Nova (T4n) and
# make the slot A image to flash, using YOUR pad's own full-flash backup
# (tools/nova/nova_flash.sh backup). The backup supplies the chip key and the
# boot area (header, uboot.boot, isd_config), so neither is in this repository.
#
# Output: firmware/build/nova_image_slotA.bin (what nova_flash.sh write takes).
# Needs the JieLi toolchain and SDK as firmware/build.sh describes (README).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
[ -f "${1:-}" ] || { sed -n '2,8p' "$0" | sed 's/^# \{0,1\}//'; exit 1; }
BK=$(realpath "$1")
python3 "$ROOT/tools/nova/nova_stockboot.py" --probe "$BK"
CHIPKEY_BACKUP=$BK BOARD=nova "$ROOT/firmware/build.sh"
python3 "$ROOT/tools/nova/nova_stockboot.py" "$ROOT/firmware/build/nova.flash.bin" "$BK" "$ROOT/firmware/build/nova_image.bin"
echo
echo "Done. To flash (pad in its USB loader: off, hold L3, plug in):"
echo "  sudo NOVA_BACKUP=$BK tools/nova/nova_flash.sh write firmware/build/nova_image_slotA.bin"
