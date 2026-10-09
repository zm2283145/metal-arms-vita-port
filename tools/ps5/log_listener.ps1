param([int]$Port = 18200, [string]$Out = "$PSScriptRoot\app_live.log")
# Receives the PS5 app's log stream (MA_PS5_LOG_HOST builds); each connection starts a new section.
$listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Any, $Port)
$listener.Start()
while ($true) {
  $client = $listener.AcceptTcpClient()
  Add-Content $Out ("===== connection " + (Get-Date -Format s) + " from " + $client.Client.RemoteEndPoint)
  $reader = [IO.StreamReader]::new($client.GetStream())
  try { while (($line = $reader.ReadLine()) -ne $null) { Add-Content $Out $line } } catch {}
  $client.Close()
}
