# Configure, build and test one preset.  Usage: scripts/build.ps1 -Preset windows-release
param([string]$Preset = "windows-release")
$ErrorActionPreference = "Stop"
function Invoke-Checked { & $args[0] $args[1..($args.Length-1)]; if ($LASTEXITCODE -ne 0) { throw "$args failed ($LASTEXITCODE)" } }
Invoke-Checked cmake --preset $Preset
Invoke-Checked cmake --build --preset $Preset
Invoke-Checked ctest --preset $Preset
