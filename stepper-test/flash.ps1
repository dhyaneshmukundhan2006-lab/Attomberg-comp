# Flash the stepper bench test to the ESP32 on COM8.
#
# The DevKit's auto-reset circuit is broken, so esptool cannot put it into
# download mode. Do this first, by hand:
#
#   1. Hold BOOT
#   2. Tap RST
#   3. Release BOOT
#
# Then run:  powershell -ExecutionPolicy Bypass -File .\flash.ps1
#
# After flashing, "--after hard_reset" does nothing on this board: tap RST (or
# replug USB) or the chip stays in the ROM loader, silent.

param([string]$Port = "COM8")

$ErrorActionPreference = "Stop"

$et  = "$env:USERPROFILE\.platformio\packages\tool-esptoolpy\esptool.py"
$fw  = "$env:USERPROFILE\.platformio\packages\framework-arduinoespressif32"
$bld = Join-Path $PSScriptRoot ".pio\build\esp32dev"

if (-not (Test-Path -LiteralPath "$bld\firmware.bin")) {
    throw "No build found. Run: py -3.12 -m platformio run"
}

py -3.12 $et --chip esp32 --port $Port --baud 57600 --before no_reset --after hard_reset `
    write_flash -z --flash_mode dio --flash_freq 40m --flash_size 4MB `
    0x1000  "$bld\bootloader.bin" `
    0x8000  "$bld\partitions.bin" `
    0xe000  "$fw\tools\partitions\boot_app0.bin" `
    0x10000 "$bld\firmware.bin"

Write-Host ""
Write-Host "Flash done. TAP RST (or replug USB) - the demo starts 2 s after boot." -ForegroundColor Yellow
