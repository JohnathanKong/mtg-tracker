param(
    [Parameter(Mandatory=$true)][string]$Port
)
# Close the ESP-IDF monitor and desktop sync before using this port.
$serial = [System.IO.Ports.SerialPort]::new($Port,115200,'None',8,'One')
$serial.ReadTimeout = 1000
$serial.WriteTimeout = 3000
$serial.DtrEnable = $true
$serial.RtsEnable = $false

function Request-BatteryLine {
    param([string]$Command,[string]$Pattern)
    for ($attempt=1; $attempt -le 4; $attempt++) {
        $serial.Write($Command + [char]10)
        $deadline = [DateTime]::UtcNow.AddSeconds(2)
        while ([DateTime]::UtcNow -lt $deadline) {
            try { $line = $serial.ReadLine().Trim() }
            catch [System.TimeoutException] { break }
            if ($line -match $Pattern) { return $Matches[0] }
            if ($line -match 'MTG1 ERROR (BUSY|BATTERY_INDEX)') { throw $line }
            # Skip boot noise and late duplicate responses.
        }
    }
    throw "No matching reply to '$Command'. Check the S3 COM port and confirm the latest firmware was flashed."
}
try {
    $serial.Open()
    Start-Sleep -Milliseconds 500
    $serial.DiscardInBuffer()
    $serial.Write([string][char]10)
    $line = Request-BatteryLine 'MTG1 BATTERY SNAP' 'MTG1 BATTERY COUNT \d+$'
    if ($line -notmatch 'COUNT (\d+)$') { throw "Invalid count: $line" }
    $expected = [int]$Matches[1]
    if ($expected -gt 360) { throw "Invalid history length: $expected" }
    $rows = @(
        for ($i=0; $i -lt $expected; $i++) {
            $line = Request-BatteryLine "MTG1 BATTERY GET $i" ("MTG1 BATTERY ROW " + $i + ' \d+ -?\d+ -?\d+ -?\d+$')
            if ($line -notmatch 'ROW (\d+) (\d+) (-?\d+) (-?\d+) (-?\d+)$') { throw "Invalid sample: $line" }
            [pscustomobject]@{
                UptimeSeconds = [int]$Matches[2]
                RawADC = [int]$Matches[3]
                PinMillivolts = [int]$Matches[4]
                DividerInputMillivolts = [int]$Matches[5]
            }
        }
    )
    if ($rows.Count -eq 0) { Write-Warning "No samples. Check mtg_battery startup logs or retry after 5 seconds." }
    else {
        $rows | Format-Table -AutoSize
        $file = Join-Path (Get-Location) ("battery-" + (Get-Date -Format 'yyyyMMdd-HHmmss') + ".csv")
        $rows | Export-Csv -Path $file -NoTypeInformation
        Write-Host "Saved $file"
    }
} finally {
    if ($serial.IsOpen) { $serial.Close() }
    $serial.Dispose()
}
