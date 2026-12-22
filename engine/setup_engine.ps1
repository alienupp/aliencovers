# Installs the AlienCovers AI engine (stem separation + MIDI transcription) for this Windows user.
# Everything goes into %LOCALAPPDATA%\AlienCovers; delete that folder to uninstall. No admin rights,
# no changes to PATH or the registry, and no Python needed beforehand. Safe to run again: it
# continues an interrupted installation and updates an existing one.
#   powershell -ExecutionPolicy Bypass -File setup_engine.ps1 [-Cpu]
param([switch]$Cpu)   # -Cpu: skip the NVIDIA build even if there is an NVIDIA card (smaller download)
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"   # the progress bar makes Windows PowerShell downloads crawl
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Join-Path $env:LOCALAPPDATA "AlienCovers"
$venv = Join-Path $root "venv"
$py   = Join-Path $venv "Scripts\python.exe"

function Run([string]$what) { if ($LASTEXITCODE -ne 0) { throw "$what failed (exit $LASTEXITCODE)" } }
function Step([string]$text) { Write-Host ""; Write-Host $text -ForegroundColor Cyan }

try {
    if (-not [Environment]::Is64BitOperatingSystem) { throw "AlienCovers needs 64-bit Windows." }
    New-Item -ItemType Directory -Force $root | Out-Null
    $free = (New-Object IO.DriveInfo ([IO.Path]::GetPathRoot($root))).AvailableFreeSpace / 1GB
    if (-not (Test-Path $py) -and $free -lt 5) { throw ("Only {0:N1} GB free on this drive. The AI engine needs about 5 GB (10 GB with an NVIDIA card)." -f $free) }

    # --- 1. A private copy of Python 3.12 (python.org's official NuGet package, checked by hash) -----
    if (-not (Test-Path $py)) {
        Step "Step 1 of 5: Python"
        $pyDir = Join-Path $root "python"
        $base = Join-Path $pyDir "tools\python.exe"
        if (-not (Test-Path $base)) {
            $zip = Join-Path $root "python-download.zip"
            Invoke-WebRequest "https://api.nuget.org/v3-flatcontainer/python/3.12.10/python.3.12.10.nupkg" -OutFile $zip -UseBasicParsing
            if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne "0EB85C2DFCCCCF1B17352DE4C397F69194035B7D37149EACC16F1147D93DE3B8") {
                Remove-Item $zip -Force
                throw "The Python download is damaged. Please run this again."
            }
            Expand-Archive $zip -DestinationPath $pyDir -Force
            Remove-Item $zip -Force
        }
        & $base -m venv $venv; Run "Setting up Python"
    }
    & $py -m pip install --disable-pip-version-check --quiet --upgrade pip; Run "Updating pip"

    # --- 2. PyTorch: CUDA build for NVIDIA GPUs, CPU build otherwise ---------------------------------
    $hasNvidia = $false
    if (-not $Cpu) { try { nvidia-smi -L 2>$null | Out-Null; $hasNvidia = ($LASTEXITCODE -eq 0) } catch {} }
    if ($hasNvidia) {
        Step "Step 2 of 5: PyTorch for your NVIDIA graphics card (about 3 GB)"
        & $py -m pip install --disable-pip-version-check "torch==2.7.1" "torchaudio==2.7.1" --index-url https://download.pytorch.org/whl/cu128; Run "PyTorch (NVIDIA)"
    } else {
        Step "Step 2 of 5: PyTorch (about 200 MB). Songs will be split on the processor."
        & $py -m pip install --disable-pip-version-check "torch==2.7.1" "torchaudio==2.7.1" --index-url https://download.pytorch.org/whl/cpu; Run "PyTorch"
    }

    # --- 3. Audio tools ---------------------------------------------------------------------------
    Step "Step 3 of 5: audio and MIDI tools"
    & $py -m pip install --disable-pip-version-check -r (Join-Path $here "requirements.txt") -c (Join-Path $here "constraints.txt"); Run "Audio tools"
    # basic-pitch pins TensorFlow < 2.15.1 (no wheels for new Pythons). It ships an ONNX model,
    # so install it without deps and let it run on onnxruntime.
    & $py -m pip install --disable-pip-version-check --no-deps "basic-pitch==0.4.0"; Run "Basic Pitch"

    # --- 4. Models ----------------------------------------------------------------------------------
    Step "Step 4 of 5: stem separation models (about 500 MB)"
    & $py -c "from demucs.pretrained import get_model; get_model('htdemucs_6s'); get_model('htdemucs'); get_model('htdemucs_ft')"; Run "Model download"
    & $py -c "import torch, librosa, basic_pitch, torchcrepe, pretty_midi, soundfile; print('PyTorch', torch.__version__, '- graphics card:', torch.cuda.is_available())"; Run "Final check"
    # Copied last: the app takes this file as the sign that the engine is ready.
    Copy-Item (Join-Path $here "aliencovers_engine.py") $root -Force

    # --- 5. AI voice (optional): Seed-VC singing voice conversion, GPL-3.0, downloaded from its repository
    # at a fixed commit and run as a separate program by aliencovers_voice.py. Its models download on
    # first use (~1 GB). A failure here doesn't stop the rest of the engine from working.
    Step "Step 5 of 5: AI voice (optional extra)"
    try {
        $voiceDir = Join-Path $root "voice"
        $seed = Join-Path $voiceDir "seed-vc"
        $commit = "51383efd921027683c89e5348211d93ff12ac2a8"
        if (-not (Test-Path (Join-Path $seed "inference.py"))) {
            New-Item -ItemType Directory -Force $voiceDir | Out-Null
            $zip = Join-Path $root "seed-vc-download.zip"
            Invoke-WebRequest "https://codeload.github.com/Plachtaa/seed-vc/zip/$commit" -OutFile $zip -UseBasicParsing
            Expand-Archive $zip -DestinationPath $voiceDir -Force
            Move-Item (Join-Path $voiceDir "seed-vc-$commit") $seed -Force
            Remove-Item $zip -Force
        }
        # only what its inference needs (its own requirements pin an old PyTorch)
        & $py -m pip install --disable-pip-version-check "transformers>=4.46,<5" "huggingface-hub>=0.28.1" munch einops pyyaml regex -c (Join-Path $here "constraints.txt"); Run "AI voice packages"
        Copy-Item (Join-Path $here "aliencovers_voice.py") $root -Force
    } catch {
        Write-Host "The AI voice extra could not be installed ($_). Everything else works; run this again later to add it." -ForegroundColor Yellow
    }
    Write-Host ""
    Write-Host "The AlienCovers AI engine is ready. You can close this window and split a song." -ForegroundColor Green
    exit 0
} catch {
    Write-Host ""
    Write-Host "Installation stopped: $_" -ForegroundColor Red
    Write-Host "Check your internet connection and run this again. It continues where it stopped." -ForegroundColor Yellow
    exit 1
}