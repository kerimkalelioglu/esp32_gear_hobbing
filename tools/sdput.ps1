# SD card access over USB serial (see src/debug_serial.h). Works while the
# controller sits in a menu.
#   powershell -File tools\sdput.ps1 -File firmware\fw_v0_1_1.bin      copy to SD root
#   powershell -File tools\sdput.ps1 -File x.bin -Name other.bin        under another name
#   powershell -File tools\sdput.ps1 -List                              list SD root
#   powershell -File tools\sdput.ps1 -Delete fw_v0_1_1.bin.bak          delete a file
#   powershell -File tools\sdput.ps1 -Get LIBRARY.TXT -Out lib.txt      copy from SD
#   powershell -File tools\sdput.ps1 -Reboot                            restart the board
param(
  [string]$Port = 'COM3',
  [string]$File = '',
  [string]$Name = '',
  [string]$Delete = '',
  [string]$Get = '',
  [string]$Out = '',
  [switch]$List,
  [switch]$Reboot
)
$ErrorActionPreference = 'Stop'

Add-Type -TypeDefinition @'
public static class Crc32 {
  public static uint Compute(byte[] data) {
    uint crc = 0xFFFFFFFF;
    foreach (byte b in data) {
      crc ^= b;
      for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (uint)(-(int)(crc & 1)));
    }
    return ~crc;
  }
}
'@

$sp = New-Object System.IO.Ports.SerialPort $Port, 115200
$sp.DtrEnable = $false
$sp.RtsEnable = $false
$sp.ReadTimeout = 15000
$sp.NewLine = "`n"
$sp.Open()

function Read-Reply([string]$prefix) {
  while ($true) {
    $line = $sp.ReadLine().Trim()
    if ($line.StartsWith('@@ERR')) { throw "board: $line" }
    if ($line.StartsWith($prefix)) { return $line }
  }
}

try {
  Start-Sleep -Milliseconds 300
  $sp.DiscardInBuffer()

  if ($File) {
    $bytes = [IO.File]::ReadAllBytes((Resolve-Path $File))
    if (-not $Name) { $Name = [IO.Path]::GetFileName($File) }
    $sp.Write("W$Name $($bytes.Length)`n")
    [void](Read-Reply '@@K')
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $off = 0
    while ($off -lt $bytes.Length) {
      $n = [Math]::Min(4096, $bytes.Length - $off)
      $sp.Write($bytes, $off, $n)
      $off += $n
      [void](Read-Reply '@@K')
      if (($off % 65536) -lt 4096) { Write-Host -NoNewline ("`r{0,3}%" -f [int](100 * $off / $bytes.Length)) }
    }
    $done = Read-Reply '@@DONE'
    Write-Host ''
    $want = '{0:x8}' -f [Crc32]::Compute($bytes)
    $got = $done.Split(' ')[2]
    if ($got -ne $want) { throw "CRC mismatch: board $got, file $want" }
    Write-Output ("wrote /{0}: {1} bytes in {2:N1} s, crc {3} OK" -f $Name, $bytes.Length, $sw.Elapsed.TotalSeconds, $got)
  }
  if ($Get) {
    $sp.Write("G$Get`n")
    $hdr = Read-Reply '@@DATA'
    $n = [int]$hdr.Split(' ')[1]
    $data = New-Object byte[] $n
    $got = 0
    while ($got -lt $n) { $got += $sp.Read($data, $got, $n - $got) }
    if (-not $Out) { $Out = [IO.Path]::GetFileName($Get) }
    [IO.File]::WriteAllBytes([IO.Path]::GetFullPath($Out), $data)
    Write-Output "read /$Get -> $Out ($n bytes)"
  }
  if ($Delete) {
    $sp.Write("X$Delete`n")
    [void](Read-Reply '@@OK')
    Write-Output "deleted /$Delete"
  }
  if ($List) {
    $sp.Write('L')
    while ($true) {
      $line = Read-Reply '@@'
      if ($line -eq '@@END') { break }
      if ($line.StartsWith('@@FILE ')) { Write-Output $line.Substring(7) }
    }
  }
  if ($Reboot) {
    $sp.Write('R')
    [void](Read-Reply '@@REBOOT')
    Write-Output 'rebooting'
  }
} finally {
  $sp.Close()
}
