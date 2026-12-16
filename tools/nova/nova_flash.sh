#!/bin/bash
# nova_flash.sh: back up, check, flash and restore a GameSir Nova (T4n) through the
# JieLi USB loader. Linux (or WSL2 with usbipd), run with sudo / as root.
#
#   nova_flash.sh backup OUT.bin      [SAFE] read the whole 1 MB flash twice, compare, save OUT.bin
#   nova_flash.sh check               [SAFE] the pad in the loader is the one your backup came from
#                                     (flash 0..0x3000 = header, uboot, isd_config equal the backup's)
#   nova_flash.sh write SLOTA.bin     [RISK] check, write SLOTA.bin at 0x3000, read it back; reset only on a match
#   nova_flash.sh restore             [RISK] check, write the backup's own 0x3000..0x7E000 back (your stock firmware)
#   nova_flash.sh reset               leave the loader (boot the firmware)
#
# check / write / restore need your backup: NOVA_BACKUP=/path/to/backup.bin (default: ./nova_backup.bin).
# Loader: pad off and unplugged, hold L3 (press the left stick in), plug USB in: 4C4A:2342 "BR23UBOOT1.00".
# Nothing outside 0x3000..0x7E000 is ever written (header, uboot, isd_config, slot B, VM, BTIF, key_mac
# stay as they are).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
FWRE=$(cd "$HERE/../../fw-re" && pwd)
BACKUP=${NOVA_BACKUP:-$PWD/nova_backup.bin}
SLOT_ADDR=0x3000 SLOT_LEN=0x7b000 FULL=0x100000
jlt(){
  [ -f "$FWRE/jl-uboot-tool/jluboottool.py" ] || { echo "no fw-re/jl-uboot-tool: run fw-re/get-uboot-tool.sh first (README)" >&2; exit 1; }
  [ -x "$FWRE/.jlpy/bin/python3" ] || { echo "no fw-re/.jlpy venv (README: python3 -m venv fw-re/.jlpy; pip install pyyaml crcmod pycryptodomex tqdm)" >&2; exit 1; }
  ( cd "$FWRE/jl-uboot-tool" && "$FWRE/.jlpy/bin/python3" jluboottool.py --chip br23 "$@" ); }
find_sg(){
  modprobe sg 2>/dev/null || true
  for s in /sys/class/scsi_generic/sg*; do
    [ -e "$s" ] || continue
    p=$(readlink -f "$s/device")
    while [ -n "$p" ] && [ "$p" != "/" ]; do
      if [ -f "$p/idVendor" ] && [ "$(cat "$p/idVendor")" = "4c4a" ]; then echo "/dev/$(basename "$s")"; return 0; fi
      p=$(dirname "$p")
    done
  done
  return 1; }
get_sg(){  # the loader's /dev/sg, binding usb-storage first if needed (fw-re/jlflash.sh bind)
  find_sg && return 0
  "$FWRE/jlflash.sh" bind >/dev/null 2>&1 || true
  find_sg && return 0
  echo "no JieLi loader (4c4a) found: pad off, hold L3, plug USB in (WSL: usbipd attach --wsl --busid <id>)" >&2
  exit 1; }
need_backup(){
  [ -f "$BACKUP" ] || { echo "no backup at $BACKUP: run 'nova_flash.sh backup nova_backup.bin' first, or set NOVA_BACKUP" >&2; exit 1; }
  [ "$(stat -c%s "$BACKUP")" -eq $((FULL)) ] || { echo "$BACKUP is not 1 MB" >&2; exit 1; }; }
check(){
  local sg=$1 tmp; need_backup; tmp=$(mktemp)
  jlt --device "$sg" "read 0 0x3000 $tmp" >/dev/null
  if cmp -s "$tmp" <(head -c $((0x3000)) "$BACKUP"); then
    echo "check: flash 0..0x3000 matches your backup"; rm -f "$tmp"; return 0; fi
  echo "!!! flash 0..0x3000 differs from $BACKUP: not the pad this backup came from. Not writing."
  cmp "$tmp" <(head -c $((0x3000)) "$BACKUP") | head -3; rm -f "$tmp"; exit 1; }
backup(){
  local sg=$1 out=$2 a b
  [ ! -e "$out" ] || { echo "$out exists: not overwriting a backup" >&2; exit 1; }
  a=$(mktemp) b=$(mktemp)
  echo "reading 1 MB (1/2) ..."; jlt --device "$sg" "read 0 $FULL $a" >/dev/null
  echo "reading 1 MB (2/2) ..."; jlt --device "$sg" "read 0 $FULL $b" >/dev/null
  cmp -s "$a" "$b" || { echo "!!! the two reads differ: USB trouble, try again"; rm -f "$a" "$b"; exit 1; }
  [ "$(stat -c%s "$a")" -eq $((FULL)) ] || { echo "!!! read is not 1 MB: is this a Nova (1 MB flash)?"; rm -f "$a" "$b"; exit 1; }
  mv "$a" "$out"; rm -f "$b"
  echo "backup OK: $out ($(sha256sum "$out" | cut -c1-16)...). Keep it safe: it is the only way back to stock."
  python3 "$HERE/nova_stockboot.py" --probe "$out" || echo "!!! WARNING: this does not look like a GameSir Nova (T4n). Do NOT flash it."; }
write_verify(){  # SG FILE
  local sg=$1 img=$2 tmp sz
  sz=$(stat -c%s "$img")
  [ "$sz" -eq $((SLOT_LEN)) ] || { echo "$img is $sz bytes, slot A is $((SLOT_LEN))"; exit 1; }
  echo "writing $img ($sz bytes) at $SLOT_ADDR ..."
  jlt --device "$sg" "write $SLOT_ADDR $img"
  tmp=$(mktemp); jlt --device "$sg" "read $SLOT_ADDR $SLOT_LEN $tmp" >/dev/null
  if cmp -s "$tmp" "$img"; then
    rm -f "$tmp"; echo "WRITE VERIFIED -> resetting"; jlt --device "$sg" "reset" >/dev/null 2>&1 || true
  else
    echo "!!! VERIFY FAILED: still in the loader, NOT resetting. Run the same command again."
    cmp "$tmp" "$img" | head -3; rm -f "$tmp"; exit 1
  fi; }
[ "$(id -u)" = 0 ] || { echo "run as root (sudo): the loader is a SCSI device (/dev/sg)" >&2; exit 1; }
case "${1:-}" in
  backup) [ -n "${2:-}" ] || { echo "usage: backup OUT.bin"; exit 1; }; backup "$(get_sg)" "$2" ;;
  check) check "$(get_sg)" ;;
  write) [ -f "${2:-}" ] || { echo "usage: write SLOTA.bin"; exit 1; }
    SG=$(get_sg); check "$SG"; write_verify "$SG" "$(realpath "$2")" ;;
  restore) SG=$(get_sg); check "$SG"; tmp=$(mktemp)
    tail -c +$((SLOT_ADDR + 1)) "$BACKUP" | head -c $((SLOT_LEN)) > "$tmp"
    write_verify "$SG" "$tmp"; rm -f "$tmp" ;;
  reset) jlt --device "$(get_sg)" "reset" >/dev/null 2>&1 || true; echo "reset sent" ;;
  *) sed -n '2,16p' "$0" | sed 's/^# \{0,1\}//'; exit 1 ;;
esac
