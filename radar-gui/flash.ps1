# Flash the radar + pan firmware to the ESP32 on COM8.
#
# Run:  powershell -ExecutionPolicy Bypass -File .\flash.ps1
#
# The CP2102's DTR/RTS lines drive EN and GPIO0, so esptool enters download mode
# and restarts the app on its own -- no BOOT button, no RST tap. `pio run -t
# upload` does the same thing through PlatformIO.
#
# Only if an upload stalls at "Connecting...": hold BOOT, tap RST, release BOOT,
# then rerun this script with -Port COM8.

param([string]$Port = "COM8")

$ErrorActionPreference = "Stop"

$et  = "$env:USERPROFILE\.platformio\packages\tool-esptoolpy\esptool.py"
$fw  = "$env:USERPROFILE\.platformio\packages\framework-arduinoespressif32"
$bld = Join-Path $PSScriptRoot ".pio\build\esp32dev"

if (-not (Test-Path -LiteralPath "$bld\firmware.bin")) {
    throw "No build found. Run: py -3.12 -m platformio run"
}

py -3.12 $et --chip esp32 --port $Port --baud 460800 --before default_reset --after hard_reset `
    write_flash -z --flash_mode dio --flash_freq 40m --flash_size 4MB `
    0x1000  "$bld\bootloader.bin" `
    0x8000  "$bld\partitions.bin" `
    0xe000  "$fw\tools\partitions\boot_app0.bin" `
    0x10000 "$bld\firmware.bin"

Write-Host ""
Write-Host "Flash done, the board is already running the new image." -ForegroundColor Yellow
Write-Host "Then open http://192.168.4.1/ - auto-tracking starts as soon as a target appears." -ForegroundColor Yellow
