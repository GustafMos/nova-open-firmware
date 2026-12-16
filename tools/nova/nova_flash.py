#!/usr/bin/env python3
"""nova_flash.py: flash the open firmware onto a GameSir Nova (T4n), or restore a backup.

Windows and Linux. Talks to the pad's JieLi USB loader through kagaimiq's
jl-uboot-tool (fetched by Flash-Nova / fw-re/get-uboot-tool.sh, not shipped here).
On Windows run it as administrator; on Linux as root.

  nova_flash.py flash nova_slotA.bin   back up the whole pad, check it is a Nova, write slot A,
                                       read it back, restart only on a match
  nova_flash.py backup                 only the backup
  nova_flash.py restore BACKUP.bin     write a backup's own firmware (0x3000..0x7E000) back
  nova_flash.py reset                  leave the loader

Options: --tool DIR (jl-uboot-tool), --backups DIR (default: ./backups next to this script),
         --device PATH (skip the search).

Put the pad in its loader first: pad off and unplugged, hold L3 (press the left
stick in), plug the cable in, keep holding ~5 s. The lights stay dark.
Only 0x3000..0x7E000 is ever written, plus (when slot B holds a firmware) the
first 4 KB of slot B is erased: the pad boots the newer of its two banks, and a
Bluetooth update (tools/nova/nova_btupdate.ps1) may have left the newer one in
slot B. The pad's header, uboot, isd_config, calibration (VM), pairing data and
MAC are left as they are.
"""
import argparse
import datetime
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import nova_stockboot as nv  # noqa: E402

FULL = 0x100000
SLOT_A, SLOT_B = nv.SLOT_A, nv.SLOT_B
SLOT_LEN = SLOT_B - SLOT_A


def die(msg):
    print('\n!!! ' + msg)
    sys.exit(1)


class Pad:
    def __init__(self, tool, device=None):
        self.tool = tool
        if not os.path.isfile(os.path.join(tool, 'jluboottool.py')):
            die('jl-uboot-tool not found in %s (Flash-Nova fetches it; on Linux run fw-re/get-uboot-tool.sh)' % tool)
        self.device = device or self.wait()

    def wait(self, secs=120):
        sys.path.insert(0, self.tool)
        from jldevfind import find_jl_devices
        print('Waiting for the Nova in its USB loader (pad off, hold L3, plug in) ...')
        t0 = time.time()
        while time.time() - t0 < secs:
            devs = find_jl_devices()
            if len(devs) == 1:
                print('found: ' + devs[0]['name'])
                return devs[0]['path']
            if len(devs) > 1:
                die('more than one JieLi loader is connected: unplug the others (or pass --device)')
            time.sleep(1)
        die('no pad in loader mode found. Is it plugged in with L3 held, lights dark? '
            'On Windows: did you run as administrator?')

    def run(self, *cmds):
        cmd = [sys.executable, 'jluboottool.py', '--chip', 'br23', '--device', self.device] + list(cmds)
        r = subprocess.run(cmd, cwd=self.tool, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           stdin=subprocess.DEVNULL, universal_newlines=True)
        if r.returncode != 0:
            print(r.stdout)
            die('jl-uboot-tool failed (%s)' % ' '.join(cmds))
        return r.stdout

    def read(self, addr, length):
        fd, path = tempfile.mkstemp(suffix='.bin')
        os.close(fd)
        try:
            self.run('read %#x %#x %s' % (addr, length, path))
            data = open(path, 'rb').read()
        finally:
            os.remove(path)
        if len(data) != length:
            die('read %#x+%#x gave %d bytes' % (addr, length, len(data)))
        return data

    def write(self, addr, data):
        fd, path = tempfile.mkstemp(suffix='.bin')
        with os.fdopen(fd, 'wb') as f:
            f.write(data)
        try:
            self.run('write %#x %s' % (addr, path))
        finally:
            os.remove(path)

    def erase(self, addr, length):
        self.run('erase %#x %#x' % (addr, length))

    def reset(self):
        try:
            self.run('reset')
        except SystemExit:
            pass


def backup(pad, outdir):
    os.makedirs(outdir, exist_ok=True)
    print('Backing up the whole flash (1 MB, read twice) ...')
    a = pad.read(0, FULL)
    b = pad.read(0, FULL)
    if a != b:
        die('the two reads differ (USB trouble?). Nothing was written. Try again.')
    name = os.path.join(outdir, 'nova_backup_%s.bin' % datetime.datetime.now().strftime('%Y%m%d_%H%M%S'))
    open(name, 'wb').write(a)
    print('backup saved: %s' % name)
    try:
        nv.probe(name)
    except AssertionError as e:
        die('this does NOT look like a GameSir Nova (T4n): %s\nNothing was written.' % e)
    ok, _ = nv.entry(a, SLOT_B)
    if ok:
        print('note: slot B holds a firmware too (from a Bluetooth or official update); it is set aside '
              'after the write, so the pad boots what you flash')
    return name, a


def write_slot(pad, img):
    print('Writing the firmware (%d KB at 0x3000) ...' % (len(img) // 1024))
    pad.write(SLOT_A, img)
    print('Reading it back ...')
    if pad.read(SLOT_A, SLOT_LEN) != img:
        die('VERIFY FAILED: the pad is still in its loader and was NOT restarted. Run the same thing again.')
    print('WRITE VERIFIED.')
    ok, _ = nv.entry(pad.read(SLOT_B, 32), 0)
    if ok:
        # The pad boots the newer of its two banks; slot B's may be newer (a
        # Bluetooth update): erase its head so slot A, just written, is the one.
        print('Setting aside the firmware in slot B (erasing its first 4 KB) ...')
        pad.erase(SLOT_B, 0x1000)
        if pad.read(SLOT_B, 32) != b'\xff' * 32:
            die('slot B did not erase; the pad may keep booting it. Run the same thing again.')
    print('Restarting the pad ...')
    pad.reset()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--tool', default=os.environ.get('NOVA_JLTOOL') or next(
        (p for p in (os.path.join(HERE, '.flasher', 'jl-uboot-tool'), os.path.join(HERE, '..', '..', 'fw-re', 'jl-uboot-tool'))
         if os.path.isdir(p)), os.path.join(HERE, '.flasher', 'jl-uboot-tool')))
    ap.add_argument('--backups', default=os.path.join(HERE, 'backups'))
    ap.add_argument('--device')
    ap.add_argument('cmd', choices=['flash', 'backup', 'restore', 'reset'])
    ap.add_argument('file', nargs='?')
    a = ap.parse_args()

    if a.cmd == 'flash':
        if not a.file:
            die('usage: flash nova_slotA.bin')
        img = open(a.file, 'rb').read()
        try:
            size, app = nv.check_slota(img)
        except AssertionError as e:
            die('%s is not a valid Nova firmware image: %s' % (a.file, e))
        print('image OK: app %d KB' % (app // 1024))
        pad = Pad(a.tool, a.device)
        backup(pad, a.backups)
        write_slot(pad, img)
        print('\nDone. Pair "Nova SI" over Bluetooth (Home + Capture 3 s), or tap Home + Capture on the cable.')
    elif a.cmd == 'backup':
        backup(Pad(a.tool, a.device), a.backups)
        print('Leave the loader with: nova_flash.py reset (or unplug and hold Home)')
    elif a.cmd == 'restore':
        if not a.file:
            die('usage: restore BACKUP.bin')
        try:
            nv.probe(a.file)
        except AssertionError as e:
            die('%s is not a Nova backup: %s' % (a.file, e))
        bk = open(a.file, 'rb').read()
        pad = Pad(a.tool, a.device)
        if pad.read(0, SLOT_A) != bk[:SLOT_A]:
            die('this pad\'s boot area differs from %s: that backup is from another pad. Nothing written.' % a.file)
        write_slot(pad, bk[SLOT_A:SLOT_B])
        print('\nRestored. Remove the pad in Windows Bluetooth settings and pair it again.')
    else:
        Pad(a.tool, a.device).reset()
        print('reset sent')


if __name__ == '__main__':
    main()
