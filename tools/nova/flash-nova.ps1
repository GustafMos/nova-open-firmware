# Flash-Nova: one-click flasher for the GameSir Nova (T4n) open firmware, Windows.
# Start it with Flash-Nova.bat (it asks for administrator rights: the pad's loader is a
# USB disk that only an administrator may send raw commands to).
#
# First run: sets up a small Python environment in .flasher\ next to this file and
# downloads kagaimiq's jl-uboot-tool (MIT) at a pinned commit. Needs Python 3.8+ (python.org).
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$JLTOOL_REV = 'adb3f18889e88ac512ce0a3c4d8cc3d3cb30696a'   # the commit fw-re/get-uboot-tool.sh pins

$me = [Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
if (-not $me.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Start-Process powershell.exe -Verb RunAs -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"")
    exit
}
$Host.UI.RawUI.WindowTitle = 'Flash-Nova'

function Stop-WithPause([string]$msg) {
    Write-Host ''
    Write-Host $msg -ForegroundColor Red
    Read-Host 'Press Enter to close'
    exit 1
}

Write-Host ''
Write-Host '  Flash-Nova: open firmware for the GameSir Nova (T4n)' -ForegroundColor Cyan
Write-Host ''
Write-Host '  ONLY for the GameSir Nova, model T4n (sticker: GameSir-T4N, FCC ID 2AF9S-T4N).' -ForegroundColor Yellow
Write-Host '  NOT for the Nova Lite, Nova HD or any other pad.' -ForegroundColor Yellow
Write-Host '  This replaces your controller''s firmware AT YOUR OWN RISK. It can brick the pad.'
Write-Host '  Not affiliated with or supported by GameSir.'
Write-Host ''
if ((Read-Host '  Type YES to accept the risk and continue') -cne 'YES') { exit }

# ---- Python ------------------------------------------------------------------
$fl = Join-Path $here '.flasher'
$venvPy = Join-Path $fl 'venv\Scripts\python.exe'
if (-not (Test-Path $venvPy)) {
    $py = $null
    foreach ($c in @(@('py', '-3'), @('python'))) {
        if (Get-Command $c[0] -ErrorAction SilentlyContinue) {
            $args2 = @($c | Select-Object -Skip 1) + @('-c', 'import sys; print(sys.version_info >= (3, 8))')
            $ok = & $c[0] @args2 2>$null
            if ($ok -eq 'True') { $py = $c; break }
        }
    }
    if (-not $py) { Stop-WithPause 'Python 3.8 or newer is needed. Install it from https://www.python.org/downloads/ (tick "Add python.exe to PATH"), then run Flash-Nova again.' }
    Write-Host 'Setting up Python (first run only) ...'
    New-Item -ItemType Directory -Force $fl | Out-Null
    $venvArgs = @($py | Select-Object -Skip 1) + @('-m', 'venv', (Join-Path $fl 'venv'))
    & $py[0] @venvArgs
    if (-not (Test-Path $venvPy)) { Stop-WithPause 'Could not create the Python environment.' }
    & $venvPy -m pip install --quiet --disable-pip-version-check pyyaml crcmod pycryptodomex tqdm
    if ($LASTEXITCODE -ne 0) { Remove-Item -Recurse -Force (Join-Path $fl 'venv'); Stop-WithPause 'Installing the Python packages failed (internet connection?).' }
}

# ---- jl-uboot-tool -----------------------------------------------------------
$tool = Join-Path $fl 'jl-uboot-tool'
if (-not (Test-Path (Join-Path $tool 'jluboottool.py'))) {
    Write-Host 'Downloading jl-uboot-tool (first run only) ...'
    $zip = Join-Path $fl 'jl-uboot-tool.zip'
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    Invoke-WebRequest -UseBasicParsing "https://github.com/kagaimiq/jl-uboot-tool/archive/$JLTOOL_REV.zip" -OutFile $zip
    Expand-Archive -Force $zip $fl
    Remove-Item $zip
    Move-Item (Join-Path $fl "jl-uboot-tool-$JLTOOL_REV") $tool
}

# ---- the image -----------------------------------------------------------------
$img = @((Join-Path $here 'nova_slotA.bin'), (Join-Path $here '..\..\firmware\build\nova_slotA.bin')) |
    Where-Object { Test-Path $_ } | Select-Object -First 1
$backups = Join-Path $here 'backups'

function Invoke-Nova([string[]]$a) {
    & $venvPy (Join-Path $here 'nova_flash.py') --tool $tool --backups $backups @a
    return $LASTEXITCODE
}

$loaderHelp = @'

  Put the pad in its USB loader:
    1. Unplug the cable. Make sure the pad is fully off (press the reset pinhole ~2 s with a paperclip).
    2. Press the LEFT STICK in (L3) and keep holding it.
    3. Plug the USB cable in, keep holding L3 for about 5 seconds.
    4. The lights stay DARK: that is right, the pad is now in its loader.
'@

while ($true) {
    Write-Host ''
    Write-Host '  1  Flash the open firmware (makes a backup first)'
    Write-Host '  2  Back up only'
    Write-Host '  3  Restore a backup (go back to stock)'
    Write-Host '  4  Leave loader mode (restart the pad)'
    Write-Host '  Q  Quit'
    $choice = (Read-Host '  Choose').Trim().ToUpper()
    switch ($choice) {
        '1' {
            if (-not $img) { Write-Host 'nova_slotA.bin not found next to this script.' -ForegroundColor Red; continue }
            Write-Host $loaderHelp
            Invoke-Nova @('flash', $img) | Out-Null
            Write-Host "`nYour backups are in: $backups (keep the FIRST one: it is your stock firmware)." -ForegroundColor Green
        }
        '2' { Write-Host $loaderHelp; Invoke-Nova @('backup') | Out-Null }
        '3' {
            $list = @(Get-ChildItem $backups -Filter 'nova_backup_*.bin' -ErrorAction SilentlyContinue | Sort-Object Name)
            if (-not $list) { Write-Host "No backups in $backups." -ForegroundColor Red; continue }
            for ($i = 0; $i -lt $list.Count; $i++) { Write-Host ("  {0}  {1}" -f ($i + 1), $list[$i].Name) }
            Write-Host '  (the oldest one is normally your stock firmware)'
            $n = Read-Host '  Which backup'
            if ($n -notmatch '^\d+$' -or [int]$n -lt 1 -or [int]$n -gt $list.Count) { continue }
            Write-Host $loaderHelp
            Invoke-Nova @('restore', $list[[int]$n - 1].FullName) | Out-Null
        }
        '4' { Invoke-Nova @('reset') | Out-Null }
        'Q' { exit }
    }
}
