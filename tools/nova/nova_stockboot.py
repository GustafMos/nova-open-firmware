#!/usr/bin/env python3
"""nova_stockboot.py: make the Nova image keep the pad's own boot chain.

  python3 tools/nova/nova_stockboot.py BUILT.flash.bin BACKUP_1M.bin OUT.bin
  python3 tools/nova/nova_stockboot.py --probe BACKUP_1M.bin   (is it a Nova?)
  python3 tools/nova/nova_stockboot.py --slota BUILT.flash.bin OUT_slotA.bin
                                       (just slot A: no backup needed)

Also writes OUT with "_slotA" before the extension: bytes 0x3000..0x7E000,
the only part tools/nova/nova_flash.py writes.

BUILT is firmware/build/nova.flash.bin (mkimage, layout boards/nova/image.json,
app linked at 0x1E000C0). Its first 0x3000 bytes (JLFS header, the SDK's
uboot.boot, our isd_config) are replaced by the backup's own (the pad's stock
header, uboot.boot and isd_config.ini, byte for byte), so a flash changes only
slot A (0x3000..0x7E000): the slot directory header and the app area. Checks
before writing OUT: both headers valid, the backup's directory the one the
layout assumes, slot A of OUT decodes with the backup's own chip key, its app.bin sits at
area + 0xC0 (the stock loader's place), and both CRCs of the slot match.
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'fw-re'))   # the repository
sys.path.insert(0, HERE)                                     # the release bundle: jl.py next to this file
from jl import enc, crc16, sfc, chipkey_decode  # noqa: E402

NOVA_KEY = 0x5F0F        # the Nova's chip key (the model's, the same on every Nova)
CHIP_KEY = NOVA_KEY      # the key slot() decodes with
ISD_AT = 0x20A8          # isd_config, which starts with the chip-key block
BOOT_END = 0x3000
SLOT_A = 0x3000
SLOT_B = 0x7E000


def entry(d, at):
    e = bytearray(d[at:at + 32])
    enc(e, 0, 32)
    hc, dc, off, size, fl, rv, idx = struct.unpack_from('<HHIIBBH', e)
    name = bytes(e[16:32]).split(b'\0')[0]
    return crc16(bytes(e[2:])) == hc, dict(dcrc=dc, off=off, size=size, flags=fl, resvd=rv, idx=idx, name=name)


def directory(d):
    ok, _ = entry(d, 0)
    assert ok, 'JLFS header CRC bad'
    out = []
    for i in range(1, 8):
        ok, e = entry(d, 32 * i)
        if not ok:
            break
        out.append(e)
    return out


def slot(d, at):
    ok, h = entry(d, at)
    assert ok, 'slot header at %#x: CRC bad' % at
    area = bytearray(d[at + 32:at + 32 + h['size']])
    assert crc16(bytes(area)) == h['off'], 'slot %#x: CRC of the stored area bad' % at
    sfc(area, 0, len(area), 0, CHIP_KEY)
    assert crc16(bytes(area)) == h['dcrc'], 'slot %#x: CRC of the decoded area bad' % at
    files = {}
    for k in range(8):
        hc, dc, o, s, f, r, ix = struct.unpack_from('<HHIIBBH', area, 32 * k)
        name = bytes(area[32 * k + 16:32 * k + 32]).split(b'\0')[0]
        files[name] = (o, s)
        if ix == 1 and k:
            break
    return h, files


WANT = [(b'uboot.boot', 0xC0), (b'isd_config.ini', 0x20A8), (b'app_dir_head', 0x3020),
        (b'app_dir_head2', 0x7E020), (b'key_mac', 0xFF000)]


def probe(backup):
    """Does a full-flash backup have the Nova's layout (and a valid slot A)?"""
    global CHIP_KEY
    b = open(backup, 'rb').read()
    assert len(b) == 0x100000, 'backup is not 1 MB: not a Nova'
    got = [(e['name'], e['off']) for e in directory(b)]
    assert got == WANT, 'flash directory is not the Nova layout this firmware is for: %r' % got
    CHIP_KEY = chipkey_decode(b[ISD_AT:ISD_AT + 32])
    assert CHIP_KEY == NOVA_KEY, 'chip key %#x is not the Nova\'s %#x: not a Nova' % (CHIP_KEY, NOVA_KEY)
    h, files = slot(b, SLOT_A)
    print('backup has the GameSir Nova (T4n) layout and chip key; slot A %#x bytes, CRCs ok' % h['size'])


def check_slota(img):
    """A slot A image (0x7B000 bytes, written at 0x3000): valid for the Nova?"""
    global CHIP_KEY
    assert len(img) == SLOT_B - SLOT_A, 'slot A image is %d bytes, not %d' % (len(img), SLOT_B - SLOT_A)
    CHIP_KEY = NOVA_KEY
    d = b'\xff' * SLOT_A + bytes(img)
    h, files = slot(d, SLOT_A)
    assert files[b'app.bin'][0] == 0xC0, 'app.bin not at area + 0xC0'
    return h['size'], files[b'app.bin'][1]


def slota(built, out):
    n = open(built, 'rb').read()
    assert len(n) <= SLOT_B, 'image runs into slot B'
    n = n + b'\xff' * (SLOT_B - len(n))
    img = n[SLOT_A:SLOT_B]
    size, app = check_slota(img)
    open(out, 'wb').write(img)
    print('slot A: %#x bytes, app.bin %#x bytes, CRCs ok -> %s' % (size, app, out))


def main(built, backup, out):
    n = bytearray(open(built, 'rb').read())
    b = open(backup, 'rb').read()
    assert len(b) == 0x100000, 'backup is not 1 MB'
    global CHIP_KEY
    CHIP_KEY = chipkey_decode(b[ISD_AT:ISD_AT + 32])
    assert len(n) <= SLOT_B, 'image runs into slot B'
    want = [(b'uboot.boot', 0xC0), (b'isd_config.ini', 0x20A8), (b'app_dir_head', 0x3020),
            (b'app_dir_head2', 0x7E020), (b'key_mac', 0xFF000)]
    got = [(e['name'], e['off']) for e in directory(b)]
    assert got == want, 'backup directory not as expected: %r' % got
    assert [(e['name'], e['off']) for e in directory(n)] == want, 'built image directory differs'
    n[:BOOT_END] = b[:BOOT_END]
    h, files = slot(n, SLOT_A)
    assert files[b'app.bin'][0] == 0xC0, 'app.bin at area + %#x, not 0xC0: build with CONFIG_APP_AT_C0' % files[b'app.bin'][0]
    print('boot 0..0x3000: the backup\'s (stock header, uboot.boot, isd_config)')
    print('slot A: %#x bytes, app.bin %#x bytes at area + 0xC0, CRCs ok' % (h['size'], files[b'app.bin'][1]))
    print('written range: 0x0..%#x (0x0..0x3000 unchanged from the backup)' % len(n))
    n = n + b'\xff' * (SLOT_B - len(n))
    open(out, 'wb').write(n)
    root, ext = os.path.splitext(out)
    open(root + '_slotA' + ext, 'wb').write(n[SLOT_A:SLOT_B])
    print('wrote %s and %s_slotA%s (%#x bytes, what gets flashed at 0x3000)' % (out, root, ext, SLOT_B - SLOT_A))


if __name__ == '__main__':
    if len(sys.argv) == 4 and sys.argv[1] == '--slota':
        slota(sys.argv[2], sys.argv[3])
        sys.exit(0)
    if len(sys.argv) == 3 and sys.argv[1] == '--probe':
        probe(sys.argv[2])
        sys.exit(0)
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
