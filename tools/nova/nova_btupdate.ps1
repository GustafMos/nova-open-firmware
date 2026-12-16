# nova_btupdate.ps1: update the Nova's firmware over Bluetooth (or USB), from Windows.
#
#   powershell -ExecutionPolicy Bypass -File tools\nova\nova_btupdate.ps1 nova_update.bin
#   powershell -ExecutionPolicy Bypass -File tools\nova\nova_btupdate.ps1 -Info
#
# The pad must be on and connected (it shows up as "Nova SI", 2E8A:10C6). The file is the
# update file tools/nova/nova_mkupdate.py makes from nova_slotA.bin. The pad writes it into its
# other flash bank, checks it there and only then switches to it; until then (and if anything
# fails or the link drops) it keeps running the firmware it has. Then it restarts by itself.
param([string]$File, [switch]$Info, [int]$Window = 8)
$ErrorActionPreference = 'Stop'

Add-Type -TypeDefinition @"
using System; using System.IO; using System.Threading; using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles; using System.Collections.Generic; using System.Collections.Concurrent;
public class NovaPad : IDisposable {
  [StructLayout(LayoutKind.Sequential)] struct SP_DID { public int cbSize; public Guid g; public int f; public IntPtr r; }
  [DllImport("hid.dll")] static extern void HidD_GetHidGuid(out Guid g);
  [DllImport("setupapi.dll")] static extern IntPtr SetupDiGetClassDevs(ref Guid g, IntPtr e, IntPtr h, int f);
  [DllImport("setupapi.dll")] static extern bool SetupDiEnumDeviceInterfaces(IntPtr s, IntPtr d, ref Guid g, int i, ref SP_DID did);
  [DllImport("setupapi.dll", CharSet=CharSet.Auto)] static extern bool SetupDiGetDeviceInterfaceDetail(IntPtr s, ref SP_DID did, IntPtr buf, int sz, out int req, IntPtr di);
  [DllImport("setupapi.dll")] static extern bool SetupDiDestroyDeviceInfoList(IntPtr s);
  [DllImport("kernel32.dll", SetLastError=true, CharSet=CharSet.Auto)] static extern SafeFileHandle CreateFile(string n, uint a, uint sh, IntPtr sec, uint cd, uint fl, IntPtr t);
  [DllImport("kernel32.dll", SetLastError=true)] static extern bool WriteFile(SafeFileHandle h, byte[] b, int n, out int done, IntPtr ov);
  public static string Find() {
    Guid g; HidD_GetHidGuid(out g);
    IntPtr s = SetupDiGetClassDevs(ref g, IntPtr.Zero, IntPtr.Zero, 0x12);
    try {
      for (int i = 0; ; i++) {
        var did = new SP_DID(); did.cbSize = Marshal.SizeOf(did);
        if (!SetupDiEnumDeviceInterfaces(s, IntPtr.Zero, ref g, i, ref did)) return null;
        int req; SetupDiGetDeviceInterfaceDetail(s, ref did, IntPtr.Zero, 0, out req, IntPtr.Zero);
        IntPtr buf = Marshal.AllocHGlobal(req); Marshal.WriteInt32(buf, IntPtr.Size == 8 ? 8 : 6);
        string p = null;
        if (SetupDiGetDeviceInterfaceDetail(s, ref did, buf, req, out req, IntPtr.Zero)) p = Marshal.PtrToStringAuto(buf + 4);
        Marshal.FreeHGlobal(buf);
        if (p != null && p.ToLower().Contains("vid&00022e8a_pid&10c6")) return p;
        if (p != null && p.ToLower().Contains("vid_2e8a&pid_10c6") && p.ToLower().Contains("mi_")) return p;
      }
    } finally { SetupDiDestroyDeviceInfoList(s); }
  }
  FileStream fs; SafeFileHandle hd; Thread rd; volatile bool stop; byte seq;
  BlockingCollection<byte[]> replies = new BlockingCollection<byte[]>();
  public NovaPad(string path) {
    var h = CreateFile(path, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
    if (h.IsInvalid) throw new Exception("can't open the pad (" + Marshal.GetLastWin32Error() + ")");
    hd = h; fs = new FileStream(h, FileAccess.Read, 64, false);   // reads on the reader thread, writes with WriteFile
    rd = new Thread(() => {
      var b = new byte[64];
      while (!stop) {
        int n; try { n = fs.Read(b, 0, 64); } catch { break; }
        if (n <= 0) break;
        if (b[0] == 2 && b[1] == 0xC0) replies.Add((byte[])b.Clone());
      }
      replies.CompleteAdding();
    });
    rd.IsBackground = true; rd.Start();
  }
  // Sends a request without waiting; returns its sequence number.
  public byte Send(byte op, byte[] payload) {
    seq = (byte)(seq % 250 + 1);
    var o = new byte[48]; o[0] = 3; o[1] = 0xC0; o[2] = seq; o[3] = op;
    if (payload != null) Array.Copy(payload, 0, o, 4, Math.Min(payload.Length, 44));
    int done;
    if (!WriteFile(hd, o, 48, out done, IntPtr.Zero)) throw new IOException("write to the pad failed (" + Marshal.GetLastWin32Error() + ")");
    return seq;
  }
  // Waits for the reply to request s (op): null on timeout. Earlier replies are skipped.
  public byte[] Wait(byte s, byte op, int timeoutMs) {
    var end = DateTime.UtcNow.AddMilliseconds(timeoutMs);
    while (true) {
      int left = (int)(end - DateTime.UtcNow).TotalMilliseconds;
      if (left <= 0) return null;
      byte[] r;
      if (!replies.TryTake(out r, left)) return null;
      if (r[2] == s && r[3] == op) { var a = new byte[63]; Array.Copy(r, 1, a, 0, 63); return a; }
    }
  }
  // Returns the reply (after the report ID: C0 seq op status payload), or null on timeout.
  public byte[] Request(byte op, byte[] payload, int timeoutMs) {
    Send(op, payload);
    var end = DateTime.UtcNow.AddMilliseconds(timeoutMs);
    while (true) {
      int left = (int)(end - DateTime.UtcNow).TotalMilliseconds;
      if (left <= 0) return null;
      byte[] r;
      if (!replies.TryTake(out r, left)) return null;
      if (r[2] == seq && r[3] == op) { var a = new byte[63]; Array.Copy(r, 1, a, 0, 63); return a; }
    }
  }
  public void Dispose() { stop = true; try { fs.Close(); } catch {} }
}
"@

function U32([byte[]]$b, [int]$at) { [BitConverter]::ToUInt32($b, $at) }
function B32([uint32]$v) { [BitConverter]::GetBytes($v) }

$path = [NovaPad]::Find()
if (-not $path) { Write-Host "No Nova SI pad found: turn it on and connect it (Bluetooth or cable)."; exit 1 }
$pad = New-Object NovaPad $path
try {
    $i = $pad.Request(0x00, $null, 2000)
    if (-not $i) { throw "the pad doesn't answer (is it in Steam mode?)" }
    $fw = [Text.Encoding]::ASCII.GetString($i, 5, 12).Trim([char]0)
    Write-Host ("Pad: firmware {0}, release {1}.{2}.{3}" -f $fw, $i[47], $i[48], $i[49])
    if ($Info) { return }
    if (-not $File) { throw "usage: nova_btupdate.ps1 <update file>" }
    $data = [IO.File]::ReadAllBytes((Resolve-Path $File))
    Write-Host ("Update: {0} ({1} bytes)" -f $File, $data.Length)

    $r = $pad.Request(0x33, $null, 1000)                             # a half-done earlier try: abort it first
    if ($r -and $r[3] -eq 0 -and $r[4] -ne 0 -and $r[4] -ne 7) { $null = $pad.Request(0x34, $null, 3000); Start-Sleep -Milliseconds 300 }
    $r = $pad.Request(0x30, (B32 ([uint32]$data.Length)), 15000)
    if (-not $r) { throw "no answer to the start of the update" }
    if ($r[3] -ne 0) { throw ("the pad refused the update (status {0})" -f $r[3]) }
    $names = 'idle', 'starting', 'receiving', 'writing', 'checking', 'switching', 'done', 'failed'
    $end = (Get-Date).AddSeconds(30)
    while ($true) {                                                  # the pad prepares its other bank
        Start-Sleep -Milliseconds 200
        $r = $pad.Request(0x33, $null, 1000)
        if ($r -and $r[4] -eq 2) { break }
        if ($r -and $r[4] -eq 7) { throw ("the pad can't take the update (error {0})" -f $r[13]) }
        if ((Get-Date) -gt $end) { throw "the pad didn't get ready for the update" }
    }

    # Data goes out in windows of $Window packets, without waiting for each answer: the pad
    # answers every packet with how far it has got (it takes them only in order), and the
    # answer to a window's last packet says where the next window starts.
    $off = 0; $t0 = Get-Date; $lastShow = 0; $tries = 0
    while ($off -lt $data.Length) {
        $at = $off; $s = 0
        for ($k = 0; $k -lt $Window -and $at -lt $data.Length; $k++) {
            $n = [Math]::Min(39, $data.Length - $at)
            $pl = New-Object byte[] (5 + $n)
            [Array]::Copy((B32 ([uint32]$at)), 0, $pl, 0, 4); $pl[4] = $n
            [Array]::Copy($data, $at, $pl, 5, $n)
            $s = $pad.Send(0x31, $pl)
            $at += $n
        }
        $r = $pad.Wait($s, 0x31, 1000)
        if (-not $r) {                                                   # that answer was lost: ask where the pad is
            $r = $pad.Request(0x33, $null, 1000)
            if (-not $r -or $r[4] -ne 2) { if (++$tries -gt 20) { throw "the pad stopped answering at byte $off" }; continue }
            $off = U32 $r 5; $tries++; continue
        }
        $got = U32 $r 4
        switch ($r[3]) {
            0 { $off = $got; $tries = 0 }
            7 { $off = $got; Start-Sleep -Milliseconds 20 }             # busy writing: the rest again
            4 { $off = $got; if (++$tries -gt 20) { throw "out of step at byte $off" } }   # resend from where the pad is
            default { throw ("the pad rejected data at byte {0} (status {1})" -f $off, $r[3]) }
        }
        if ($off - $lastShow -ge 8192 -or $off -eq $data.Length) {
            $lastShow = $off; $s = ((Get-Date) - $t0).TotalSeconds
            Write-Host ("  {0,3}%  {1}/{2} bytes  {3:0.0} KB/s" -f [int](100 * $off / $data.Length), $off, $data.Length, ($off / 1024 / [Math]::Max($s, 0.1)))
        }
    }
    $r = $pad.Request(0x32, $null, 3000)
    if (-not $r -or $r[3] -ne 0) { throw ("the pad didn't take the end of the update (status {0})" -f $(if ($r) { $r[3] } else { 'none' })) }
    Write-Host "All sent; the pad writes the rest, checks it and switches over..."
    $end = (Get-Date).AddSeconds(60); $last = -1
    while ((Get-Date) -lt $end) {
        Start-Sleep -Milliseconds 300
        $r = $pad.Request(0x33, $null, 1000)
        if (-not $r) { if ($last -eq 6) { break }; continue }
        $st = $r[4]
        if ($st -ne $last) { Write-Host ("  {0}" -f $names[$st]); $last = $st }
        if ($st -eq 7) { throw ("update failed on the pad (error {0}); it keeps its old firmware" -f $r[13]) }
        if ($st -eq 6) { Write-Host "Done: the pad restarts into the new firmware now."; break }
    }
    if ($last -ne 6) { throw "no 'done' from the pad within a minute" }
} finally { $pad.Dispose() }
