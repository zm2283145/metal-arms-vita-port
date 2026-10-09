# deploy_app.ps1 - install the PS5 app folder title over ma_put (tools/ps5/ma_put.c, port 9045).
#   deploy_app.ps1 -Zip PPSA99710.zip [-Data <gamedata\files>] [-EbootOnly]
# Sends ma_put.elf (-PutElf)  to the ELF loader (9021), uploads the title to /data/homebrew/<id> (eboot.bin
# and param.json last, so ShadowMountPlus never sees half a title) plus the game data.
param([Parameter(Mandatory)][string]$Zip, [string]$Data = "", [string]$Ps5 = "10.1.1.94", [switch]$EbootOnly, [string]$PutElf = "")
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$tmp = Join-Path $env:TEMP ("ps5app-" + [guid]::NewGuid())
Expand-Archive $Zip -DestinationPath $tmp
$root = Get-ChildItem $tmp -Directory | Select-Object -First 1
$tid = $root.Name
$base = "/data/homebrew/$tid"
$pairs = @()
if ($Data -and -not $EbootOnly) {
  Get-ChildItem $Data -File | Where-Object { $_.Extension -in '.mst','.wvs' } | ForEach-Object { $pairs += $_.FullName; $pairs += "$base/" + $_.Name }
}
Get-ChildItem $root.FullName -Recurse -File |
  Where-Object { -not $EbootOnly -or $_.Name -eq 'eboot.bin' } |
  Sort-Object { if ($_.Name -in 'eboot.bin','param.json') {1} else {0} } | ForEach-Object {
    $pairs += $_.FullName; $pairs += "$base/" + $_.FullName.Substring($root.FullName.Length + 1).Replace('\','/') }
$elf = if ($PutElf) { $PutElf } else { Join-Path $here "ma_put.elf" }   # build tools/ps5/ma_put.c with the payload SDK
$c = New-Object Net.Sockets.TcpClient($Ps5, 9021); $st = $c.GetStream(); $b = [IO.File]::ReadAllBytes($elf); $st.Write($b, 0, $b.Length); $c.Client.Shutdown('Send'); Start-Sleep 3; $c.Close()
python (Join-Path $here "ma_put.py") $Ps5 @pairs --quit
if ($LASTEXITCODE) { throw "upload failed" }
Remove-Item $tmp -Recurse -Force
"deployed $tid ($($pairs.Count / 2) files)"

