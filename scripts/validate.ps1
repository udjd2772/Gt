# Runs the Standalone smoke test and pluginval (pinned version and hash) on the VST3.
param([string]$BuildDir = "build/windows-release", [string]$Config = "Release")
$ErrorActionPreference = "Stop"
$reports = Join-Path $PWD "reports"
New-Item -ItemType Directory -Force $reports | Out-Null

$exe = Join-Path $PWD "$BuildDir/SfimStandalone_artefacts/$Config/SFIM Instrument.exe"
$p = Start-Process -FilePath $exe -ArgumentList "--smoke-test" -PassThru
if (-not $p.WaitForExit(120000)) { $p.Kill(); throw "standalone smoke test timed out" }
if ($p.ExitCode -ne 0) { throw "standalone smoke test failed ($($p.ExitCode))" }

$zip = Join-Path $reports "pluginval.zip"
Invoke-WebRequest "https://github.com/Tracktion/pluginval/releases/download/v1.0.4/pluginval_Windows.zip" -OutFile $zip
$expected = "c08e61ce3b96db41636f8ec7e76f4c7e2c13ebdac7fa1b5a1f52b4f32ec715ab"
if ((Get-FileHash $zip -Algorithm SHA256).Hash.ToLower() -ne $expected) { throw "pluginval hash mismatch" }
Expand-Archive $zip -DestinationPath (Join-Path $reports "pluginval") -Force
$vst3 = Join-Path $PWD "$BuildDir/SfimPlugin_artefacts/$Config/VST3/SFIM Instrument.vst3"
$log = Join-Path $reports "pluginval.log"
$p = Start-Process -FilePath (Join-Path $reports "pluginval/pluginval.exe") -PassThru -NoNewWindow `
    -ArgumentList "--strictness-level","8","--timeout-ms","300000","--validate","`"$vst3`"" `
    -RedirectStandardOutput $log -RedirectStandardError "$log.err"
$null = $p.Handle
if (-not $p.WaitForExit(1200000)) { $p.Kill(); throw "pluginval timed out" }
Get-Content $log -Tail 60
if ($p.ExitCode -ne 0) { Get-Content "$log.err"; throw "pluginval failed ($($p.ExitCode))" }
