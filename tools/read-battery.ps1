param(
    [Parameter(Mandatory=$true)][string]$Port
)
# Close ESP-IDF Monitor and the desktop sync application before running.
$serial = [System.IO.Ports.SerialPort]::new($Port,115200,'None',8,'One')
$serial.ReadTimeout = 3000
$serial.WriteTimeout = 3000
$serial.DtrEnable = $true
$serial.RtsEnable = $false
try {
    $serial.Open()
    Start-Sleep -Milliseconds 250
    $serial.DiscardInBuffer()
    $serial.Write("MTG1 BATTERY`n")
    $rows = @()
    $expected = -1
    do {
        $line = $serial.ReadLine().Trim()
        if ($line -match '^MTG1 BATTERY BEGIN (\d+)$') {
            $expected = [int]$Matches[1]
        } elseif ($line -match '^MTG1 BATTERY (\d+) (-?\d+) (-?\d+) (-?\d+)$') {
            $rows += [pscustomobject]@{
                UptimeSeconds = [int]$Matches[1]
                RawADC = [int]$Matches[2]
                PinMillivolts = [int]$Matches[3]
                DividerInputMillivolts = [int]$Matches[4]
            }
        } elseif ($line -match '^MTG1 ERROR') {
            throw $line
        }
    } until ($line -eq 'MTG1 BATTERY END')
    if ($expected -lt 0 -or $rows.Count -ne $expected) {
        throw "Incomplete battery history: received $($rows.Count), expected $expected"
    }
    if ($rows.Count -eq 0) { Write-Warning "No samples. Check mtg_battery startup logs." }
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
