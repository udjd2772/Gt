# Collects the Release binaries, licence and notices into dist/.
param([string]$BuildDir = "build/windows-release")
$ErrorActionPreference = "Stop"
Remove-Item dist -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force dist/SFIM/Standalone, dist/SFIM/VST3 | Out-Null
Copy-Item "$BuildDir/SfimStandalone_artefacts/Release/SFIM Instrument.exe" dist/SFIM/Standalone/
Copy-Item "$BuildDir/SfimPlugin_artefacts/Release/VST3/SFIM Instrument.vst3" dist/SFIM/VST3/ -Recurse
Copy-Item LICENSE, README.md, docs/THIRD_PARTY.md, docs/FEATURE_MATRIX.md, docs/INSTALL.md dist/SFIM/
Compress-Archive dist/SFIM -DestinationPath dist/SFIM-windows-x64.zip
