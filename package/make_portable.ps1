# Builds AlienCovers-Portable-v<version>.zip and the instruction sheet (PDF) from a Release build.
#   powershell -ExecutionPolicy Bypass -File package\make_portable.ps1 -Build <buildDir> -Out <folder>
param([string]$Build = "$env:LOCALAPPDATA\AlienCovers\build", [string]$Out = (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)), [string]$Version = "")
$ErrorActionPreference = "Stop"
$src  = Split-Path -Parent $PSScriptRoot
if (-not $Version) { $Version = [regex]::Match((Get-Content "$src\CMakeLists.txt" -Raw), 'project\(AlienCovers VERSION (\d+\.\d+\.\d+)').Groups[1].Value }
$name = "AlienCovers-Portable-v$Version"
$work = Join-Path $env:TEMP "$name-build"
$stage = Join-Path $work "AlienCovers"
if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory -Force "$stage\Engine" | Out-Null
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path   # Edge needs a full path

# A dev build would look for the engine in the builder's own source folder.
$cache = Get-Content (Join-Path $Build "CMakeCache.txt") -Raw
if ($cache -notmatch 'ALIENCOVERS_DEV_ENGINE:BOOL=OFF') { throw "Configure with -DALIENCOVERS_DEV_ENGINE=OFF and rebuild first." }

$art = Join-Path $Build "AlienCovers_artefacts\Release"
Copy-Item "$art\Standalone\AlienCovers.exe" $stage
Copy-Item "$art\VST3\AlienCovers.vst3" $stage -Recurse
Get-ChildItem "$stage\AlienCovers.vst3" -Recurse -Include *.exp, *.lib, *.pdb | Remove-Item -Force
Copy-Item (Join-Path $Build "AlienCoversTempo_artefacts\Release\AlienCoversTempo.exe") "$stage\Engine"
foreach ($f in "aliencovers_engine.py", "aliencovers_voice.py", "requirements.txt", "constraints.txt", "setup_engine.ps1") { Copy-Item (Join-Path $src "engine\$f") "$stage\Engine" }
Copy-Item (Join-Path $PSScriptRoot "Install AI Engine.bat") $stage
Copy-Item (Join-Path $src "LICENSE") "$stage\LICENSE.txt"
Copy-Item (Join-Path $src "THIRD-PARTY-NOTICES.txt") $stage

# Instruction sheet: HTML -> PDF with Microsoft Edge (part of Windows)
$edge = @("${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe", "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $edge) { throw "Microsoft Edge is needed to make the instruction sheet." }
$html = Join-Path $PSScriptRoot "_instructions.html"
(Get-Content (Join-Path $PSScriptRoot "instructions.html") -Raw -Encoding UTF8).Replace("@VERSION@", $Version) | Set-Content $html -Encoding UTF8
$pdf = Join-Path $Out "AlienCovers Instructions.pdf"
if (Test-Path $pdf) { Remove-Item -Force $pdf }
Start-Process $edge -Wait -ArgumentList "--headless=new", "--disable-gpu", "--no-pdf-header-footer", "--user-data-dir=`"$work\edge`"", "--print-to-pdf=`"$pdf`"", ("`"file:///" + $html.Replace('\', '/').Replace(' ', '%20') + "`"")
for ($i = 0; $i -lt 50 -and -not (Test-Path $pdf); $i++) { Start-Sleep -Milliseconds 200 }
Remove-Item -Force $html
if (-not (Test-Path $pdf)) { throw "The instruction sheet wasn't created." }
Copy-Item $pdf $stage

# The AGPL asks for the source code to come with the program.
$code = Join-Path $work "source\AlienCovers"
New-Item -ItemType Directory -Force $code | Out-Null
Get-ChildItem $src -Force | Where-Object { $_.Name -notlike "*.zip" -and $_.Name -notin ".git", "build" } | Copy-Item -Destination $code -Recurse
Remove-Item "$code\docs\demo.mp4" -ErrorAction SilentlyContinue   # only the website needs the video
Get-ChildItem $code -Recurse -Force -Directory -Filter "__pycache__" | Remove-Item -Recurse -Force
Compress-Archive -Path $code -DestinationPath "$stage\Source code.zip" -CompressionLevel Optimal

$zip = Join-Path $Out "$name.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path $stage -DestinationPath $zip -CompressionLevel Optimal
Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
Write-Host "Wrote $zip ($([math]::Round((Get-Item $zip).Length / 1MB, 1)) MB)"
Write-Host "Wrote $pdf"