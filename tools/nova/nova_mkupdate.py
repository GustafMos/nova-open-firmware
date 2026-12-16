#!/usr/bin/env python3
"""nova_mkupdate.py: the Bluetooth update file from a slot A image.

  python3 tools/nova/nova_mkupdate.py firmware/build/nova_slotA.bin firmware/build/nova_update.bin

The update is the bank image itself: the bank's directory head (32 B) and its
area, up to the area's end (the rest of slot A is 0xFF padding). The pad
writes it into its other flash bank and checks it there (src/core/gp_update.h).
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import nova_stockboot as nb  # noqa: E402


def main(src, out):
    img = open(src, 'rb').read()
    size, app = nb.check_slota(img)
    upd = img[:32 + size]
    open(out, 'wb').write(upd)
    print('update: %d bytes (bank head + area %#x, app.bin %#x) -> %s' % (len(upd), size, app, out))


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
