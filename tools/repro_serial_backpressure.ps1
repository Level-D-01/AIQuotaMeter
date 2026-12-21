# Regression helper for the v0.1.1 USB-CDC backpressure fix.
# It only sends the read-only 'status' command and reads the resulting log.
# No credentials are sent, changed, or printed.
param([string]$Port='COM3',[int]$FloodSeconds=30,[int]$ReadSeconds=25,[string]$OutPath=(Join-Path $env:TEMP 'aiquota_backpressure_after.txt'))
$sp = New-Object System.IO.Ports.SerialPort -ArgumentList @($Port,115200,([System.IO.Ports.Parity]::None),8,([System.IO.Ports.StopBits]::One))
$sp.ReadTimeout = 250; $sp.WriteTimeout = 500
$sw=[System.Diagnostics.Stopwatch]::StartNew(); $sb=New-Object System.Text.StringBuilder
$sent=0; $timeouts=0
try {
  $sp.Open()
  Start-Sleep -Milliseconds 250
  while($sw.Elapsed.TotalSeconds -lt $FloodSeconds){
    try { $sp.WriteLine('status'); $sent++ } catch { $timeouts++ }
    Start-Sleep -Milliseconds 15
  }
  Write-Output ('FLOOD_DONE elapsed=' + $sw.Elapsed.TotalSeconds.ToString('F2') + ' sent=' + $sent + ' write_timeouts=' + $timeouts + ' bytesWaiting=' + $sp.BytesToRead)
  $end=$sw.Elapsed.TotalSeconds + $ReadSeconds
  while($sw.Elapsed.TotalSeconds -lt $end){ $chunk=$sp.ReadExisting(); if($chunk.Length -gt 0){ [void]$sb.Append($chunk) }; Start-Sleep -Milliseconds 30 }
} finally { if($sp.IsOpen){$sp.Close()} }
[System.IO.File]::WriteAllText($OutPath,$sb.ToString(),[System.Text.Encoding]::ASCII)
Write-Output ('READ_CHARS=' + $sb.Length + ' elapsed=' + $sw.Elapsed.TotalSeconds.ToString('F2') + ' capture=' + $OutPath)
($sb.ToString() -split "`n" | Where-Object { $_ -match '^\[heartbeat\] ' } | Select-Object -Last 6) | ForEach-Object { Write-Output $_ }
Write-Output 'PASS requires: frames advances with t and loopMax stays far below 1 second; dropped log lines alone are not a failure.'