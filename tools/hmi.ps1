# Drives the controller over USB serial (see src/debug_serial.h) and saves a
# screenshot as PNG.
#   powershell -File tools\hmi.ps1 -Port COM3 -Keys "ddo" -Shot screen.png
#   -Keys: u d o l x (UP, DOWN, OK, OK long, STOP), '.' = wait 500 ms
param(
  [string]$Port = 'COM3',
  [string]$Keys = '',
  [string]$Shot = '',
  [int]$KeyDelayMs = 400,
  [switch]$Log
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$sp = New-Object System.IO.Ports.SerialPort $Port, 115200
$sp.DtrEnable = $false
$sp.RtsEnable = $false
$sp.ReadTimeout = 20000
$sp.Open()
try {
  Start-Sleep -Milliseconds 300
  $sp.DiscardInBuffer()
  foreach ($k in $Keys.ToCharArray()) {
    if ($k -eq '.') { Start-Sleep -Milliseconds 500; continue }
    $sp.Write([string]$k)
    Start-Sleep -Milliseconds $KeyDelayMs
  }
  if ($Log) { Start-Sleep -Milliseconds 300; Write-Output $sp.ReadExisting() }
  if ($Shot) {
    $sp.DiscardInBuffer()
    $sp.Write('p')
    # Header line
    $line = ''
    while ($true) {
      $line = $sp.ReadLine()
      if ($line.StartsWith('@@FRAME')) { break }
    }
    $parts = $line.Trim().Split(' ')
    $w = [int]$parts[1]; $h = [int]$parts[2]; $n = [int]$parts[3]
    if ($w -eq 0) { throw 'no frame buffer (PSRAM missing)' }
    $data = New-Object byte[] $n
    $got = 0
    while ($got -lt $n) { $got += $sp.Read($data, $got, $n - $got) }
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $rect = New-Object System.Drawing.Rectangle 0, 0, $w, $h
    $bd = $bmp.LockBits($rect, 'WriteOnly', [System.Drawing.Imaging.PixelFormat]::Format32bppRgb)
    $px = New-Object int[] ($w * $h)
    $i = 0; $o = 0
    while ($i -lt $n) {
      $run = $data[$i]; $c = [int]$data[$i + 1] -bor ([int]$data[$i + 2] -shl 8); $i += 3
      $r = (($c -shr 11) -band 31) * 255 / 31; $g = (($c -shr 5) -band 63) * 255 / 63; $b = ($c -band 31) * 255 / 31
      $v = ([int]$r -shl 16) -bor ([int]$g -shl 8) -bor [int]$b
      for ($j = 0; $j -lt $run; $j++) { $px[$o++] = $v }
    }
    [System.Runtime.InteropServices.Marshal]::Copy($px, 0, $bd.Scan0, $px.Length)
    $bmp.UnlockBits($bd)
    $bmp.Save($Shot, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output "saved $Shot ($n bytes RLE)"
  }
} finally {
  $sp.Close()
}
