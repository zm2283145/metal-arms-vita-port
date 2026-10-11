param([int]$Port = 18201, [string]$Dir = "$PSScriptRoot\shots")
# Receives PS5 app screenshots (L3 + R3 in game): each connection is one BMP, saved as BMP and PNG.
Add-Type -AssemblyName System.Drawing
New-Item -ItemType Directory -Force $Dir | Out-Null
$listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Any, $Port)
$listener.Start()
while ($true) {
  $client = $listener.AcceptTcpClient()
  $name = "ps5_" + (Get-Date -Format "yyyyMMdd_HHmmss")
  $ms = New-Object IO.MemoryStream
  try { $client.GetStream().CopyTo($ms) } catch {}
  $client.Close()
  [IO.File]::WriteAllBytes("$Dir\$name.bmp", $ms.ToArray())
  try { $img = [Drawing.Image]::FromFile("$Dir\$name.bmp"); $img.Save("$Dir\$name.png", [Drawing.Imaging.ImageFormat]::Png); $img.Dispose() } catch {}
}
