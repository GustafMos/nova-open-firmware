#!/usr/bin/env python3
"""nova_mkupdate.py: the Bluetooth update file from a slot A image.

  python3 tools/nova/nova_mkupdate.py firmware/build/nova_slotA.bin firmware/build/nova_update.bin

The update is the bank's area as it sits in flash (encrypted with the chip
key), without slot A's 32-byte bank head in front and without the 0xFF
padding after it: the same layout as GameSir's own update files (ota.bin).
The pad's update library writes it into the other flash bank, checks it there
and writes that bank's head itself (src/core/gp_update.h).
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import nova_stockboot as nb  # noqa: E402


def main(src, out):
    img = open(src, 'rb').read()
    size, app = nb.check_slota(img)
    upd = img[32:32 + size]
    open(out, 'wb').write(upd)
    print('update: %d bytes (the bank area, app.bin %#x) -> %s' % (len(upd), app, out))


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
