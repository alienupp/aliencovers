#!/bin/bash
# Installs the AlienCovers AI engine (stem separation + MIDI transcription) for this Mac user.
# Everything goes into ~/Library/Application Support/AlienCovers; delete that folder to uninstall.
# No password, no Homebrew, and no Python needed beforehand. Safe to run again: it continues an
# interrupted installation and updates an existing one. (The Windows version is setup_engine.ps1.)
set -u
here="$(cd "$(dirname "$0")" && pwd)"
root="$HOME/Library/Application Support/AlienCovers"
venv="$root/venv"
py="$venv/bin/python3"

step() { printf '\n\033[36m%s\033[0m\n' "$1"; }
stop() {
    printf '\n\033[31mInstallation stopped: %s\033[0m\n' "$1"
    printf '\033[33mCheck your internet connection and run this again. It continues where it stopped.\033[0m\n'
    exit 1
}
pip() { "$py" -m pip install --disable-pip-version-check "$@"; }
# get <url> <sha256 or -> <file>
get() {
    curl --fail --location --retry 3 --silent --show-error --output "$3" "$1" || return 1
    [ "$2" = "-" ] && return 0
    if [ "$(shasum -a 256 "$3" | cut -d ' ' -f 1)" != "$2" ]; then rm -f "$3"; echo "The download is damaged."; return 1; fi
}

[ "$(uname -s)" = "Darwin" ] || stop "this installer is for Macs."
[ "$(sysctl -n hw.optional.arm64 2>/dev/null)" = "1" ] || stop "the AI engine needs a Mac with an Apple chip (M1 or newer)."
[ "$(sw_vers -productVersion | cut -d . -f 1)" -ge 14 ] || stop "the AI engine needs macOS 14 (Sonoma) or newer."
mkdir -p "$root" || stop "can't write to $root"
free=$(df -g "$root" | awk 'NR == 2 { print $4 }')
if [ ! -x "$py" ] && [ "$free" -lt 5 ]; then stop "only $free GB free on this Mac. The AI engine needs about 5 GB."; fi

# --- 1. A private copy of Python 3.12 (python-build-standalone, checked by hash) ---------------------
if ! "$py" -c "" 2>/dev/null; then
    step "Step 1 of 5: Python"
    base="$root/python/bin/python3.12"
    if [ ! -x "$base" ]; then
        tgz="$root/python-download.tar.gz"
        get "https://github.com/astral-sh/python-build-standalone/releases/download/20261215/cpython-3.12.16%2B20261215-aarch64-apple-darwin-install_only_stripped.tar.gz" \
            "608715a9847420a9928bdf8d2fb8138b85fdd688880a5f957c25513160597255" "$tgz" || stop "Python could not be downloaded."
        rm -rf "$root/python"
        tar -xzf "$tgz" -C "$root" || stop "Python could not be unpacked."
        rm -f "$tgz"
    fi
    "$base" -m venv --clear "$venv" || stop "setting up Python failed."
fi
pip --quiet --upgrade pip || stop "updating pip failed."

# --- 2. PyTorch (uses the graphics part of Apple chips by itself) -------------------------------------
step "Step 2 of 5: PyTorch (about 70 MB)"
pip "torch==2.7.1" "torchaudio==2.7.1" -c "$here/constraints.txt" || stop "PyTorch failed."

# --- 3. Audio tools -----------------------------------------------------------------------------------
step "Step 3 of 5: audio and MIDI tools"
pip -r "$here/requirements.txt" -c "$here/constraints.txt" || stop "the audio tools failed."
# basic-pitch pins an old TensorFlow. It ships an ONNX model, so install it without its dependencies.
pip --no-deps "basic-pitch==0.4.0" || stop "Basic Pitch failed."

# --- 4. Models ----------------------------------------------------------------------------------------
step "Step 4 of 5: stem separation models (about 500 MB)"
"$py" -c "from demucs.pretrained import get_model; get_model('htdemucs_6s'); get_model('htdemucs'); get_model('htdemucs_ft')" || stop "the models could not be downloaded."
"$py" -c "import torch, librosa, basic_pitch, torchcrepe, pretty_midi, soundfile; print('PyTorch', torch.__version__, '- graphics chip:', torch.backends.mps.is_available())" || stop "the final check failed."
# Copied last: the app takes this file as the sign that the engine is ready.
cp "$here/aliencovers_engine.py" "$root/" || stop "can't write to $root"

# --- 5. AI voice (optional): Seed-VC singing voice conversion, GPL-3.0, downloaded from its repository
# at a fixed commit and run as a separate program by aliencovers_voice.py. Its models download on
# first use (~1 GB). A failure here doesn't stop the rest of the engine from working.
step "Step 5 of 5: AI voice (optional extra)"
voice() {
    local commit="51383efd921027683c89e5348211d93ff12ac2a8" dir="$root/voice"
    if [ ! -f "$dir/seed-vc/inference.py" ]; then
        mkdir -p "$dir" && get "https://codeload.github.com/Plachtaa/seed-vc/tar.gz/$commit" - "$root/seed-vc-download.tar.gz" || return 1
        rm -rf "$dir/seed-vc" "$dir/seed-vc-$commit"
        tar -xzf "$root/seed-vc-download.tar.gz" -C "$dir" && mv "$dir/seed-vc-$commit" "$dir/seed-vc" || return 1
        rm -f "$root/seed-vc-download.tar.gz"
    fi
    # only what its inference needs (its own requirements pin an old PyTorch)
    pip "transformers>=4.46,<5" "huggingface-hub>=0.28.1" munch einops pyyaml regex -c "$here/constraints.txt" || return 1
    cp "$here/aliencovers_voice.py" "$root/"
}
voice || printf '\033[33mThe AI voice extra could not be installed. Everything else works; run this again later to add it.\033[0m\n'

printf '\n\033[32mThe AlienCovers AI engine is ready. You can close this window and split a song.\033[0m\n'