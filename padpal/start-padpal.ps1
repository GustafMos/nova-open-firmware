# Pad Pal launcher: starts the little local web server (hidden) if it isn't running,
# then opens Pad Pal in its own Edge app window (no tabs, no address bar).
$ErrorActionPreference = 'Stop'
$app  = $PSScriptRoot
$port = 8765
$url  = "http://localhost:$port/"

function Test-Port {
  try { $c = New-Object Net.Sockets.TcpClient; $c.Connect('127.0.0.1', $port); $c.Close(); return $true } catch { return $false }
}

if (-not (Test-Port)) {
  $py = Get-Command python -ErrorAction SilentlyContinue
  if (-not $py) { $py = Get-Command py -ErrorAction SilentlyContinue }
  if (-not $py) { Add-Type -AssemblyName PresentationFramework; [System.Windows.MessageBox]::Show('Pad Pal needs Python to run its little server, and Python was not found.', 'Pad Pal') | Out-Null; exit 1 }
  # Only this PC can reach it (127.0.0.1).
  Start-Process -FilePath $py.Source -WorkingDirectory $app -WindowStyle Hidden `
    -ArgumentList @('-m', 'http.server', "$port", '--bind', '127.0.0.1')
  for ($i = 0; $i -lt 50 -and -not (Test-Port); $i++) { Start-Sleep -Milliseconds 100 }
}

$edge = @("${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe",
          "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if ($edge) {
  Start-Process -FilePath $edge -ArgumentList @("--app=$url", '--window-size=1400,860')
} else {
  Start-Process $url
}
