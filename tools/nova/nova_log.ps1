# nova_log.ps1: read the Nova's USB debug log (CDC serial) and optionally send commands.
#   powershell -File tools\nova_log.ps1 [-Port COM3] [-Seconds 3] [-Cmd "rumble 255 0 1000","port"] [-Gap 1.5]
param([string]$Port = "COM3", [double]$Seconds = 3, [string[]]$Cmd = @(), [double]$Gap = 1.5)
$sp = New-Object System.IO.Ports.SerialPort $Port, 115200, 'None', 8, 'One'
$sp.DtrEnable = $true; $sp.RtsEnable = $true; $sp.ReadTimeout = 200; $sp.NewLine = "`r`n"
$Cmd = @($Cmd | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$sp.Open()
function Read-For([double]$s) {
    $end = (Get-Date).AddSeconds($s)
    while ((Get-Date) -lt $end) {
        try { $t = $sp.ReadExisting(); if ($t) { [Console]::Write($t) } } catch {}
        Start-Sleep -Milliseconds 50
    }
}
try {
    Read-For 0.5
    foreach ($c in $Cmd) {
        Write-Host ">>> $c"
        $sp.Write("$c`r`n")
        Read-For $Gap
    }
    Read-For $Seconds
} finally { try { $sp.Close() } catch {} }
