# AlienCovers

**Split a song into stems, get a MIDI version of every part, swap the sounds, and finish it in a multitrack DAW.**
Free and open source, for Windows and Mac, in English, Spanish and French. Standalone app, VST3 and Audio Unit plugin.

[**Download**](https://github.com/alienupp/aliencovers/releases/latest) · [Website](https://alienupp.github.io/aliencovers/) · [Donate on Ko-fi](https://ko-fi.com/alienupp)

![AlienCovers arrange view](docs/screenshot.png)

## What it does

- **Reads tempo and key.** Change the BPM or transpose, and stems, vocals and MIDI all follow in real time.
- **Splits stems**: vocals, drums, bass, guitar, piano, other (Demucs).
- **Writes MIDI for each part**, with separate kick, snare, hi-hat and percussion tracks, and the synth tune split from
  the chords.
- **Lets you swap the sounds**: 15 built-in synths, 4 drum kits, your own samples, or your own VST3 instruments.
- **Works like a DAW**: arrange view, piano roll, mixer, sidechain, cut, duplicate, quantize, undo.
- **Records new parts** from a MIDI keyboard, the on-screen keys, 16 drum pads or a microphone.
- **Hosts your 64-bit VST3 plugins**, effects and instruments.
- **Exports** the song, one WAV per track, the original stems, or MIDI (or drag the MIDI into your DAW).
- **Extras**: change the tempo or key of whole files in batches, pitch correction, AI voice conversion for voices you
  have the rights to, genre drum loops, and restyling a song in 16 styles (bachata, salsa, reggaeton, house, trap and more).

## Get it on Windows

1. Download the `AlienCovers-Portable` zip from the [Releases page](https://github.com/alienupp/aliencovers/releases/latest) and unzip it anywhere.
2. Run `AlienCovers.exe`. There's nothing to install.
3. To split songs, press **INSTALL** on the start screen once. It downloads the AI engine: about 1 GB, or about 3.5 GB with an
   NVIDIA graphics card. You don't need Python or admin rights.

Needs 64-bit Windows 10 or 11. An NVIDIA card is optional but much faster. Press **F1** in the app for the manual.

The app isn't code-signed, so Windows may show "unknown publisher". Choose *More info > Run anyway* if you trust the source.

**Uninstall (Windows):** delete the app folder and `%LOCALAPPDATA%\AlienCovers`. Your projects are in `Documents\AlienCovers`.

## Get it on a Mac

1. Download the `AlienCovers-Mac` zip from the [Releases page](https://github.com/alienupp/aliencovers/releases/latest), open it, and drag `AlienCovers.app` into Applications.
2. The app isn't signed with an Apple developer account, so macOS blocks it the first time. If you trust the source, try to
   open it, close the message, then choose *System Settings > Privacy & Security > Open Anyway*.
3. To split songs, press **INSTALL** on the start screen once. It downloads about 1 GB.

Needs an Apple chip (M1 or newer) and macOS 12, or macOS 14 to split songs. `READ ME FIRST.txt` in the zip explains how to add
the VST3 and Audio Unit plugins to your DAW.

## What to expect

- The MIDI is a strong starting point, not a finished score. Dense guitars and keyboards need the most tidying.
- The key is sometimes named as its relative (F minor shown as Ab major). The notes are the same.
- A song that changes key gets one main key.
- On Windows, an NVIDIA card is optional. On the processor, splitting took about 3 times the length of the song on a fast laptop
  (Intel i9-13900HX). Older PCs take longer. AMD and Intel graphics aren't used. Everything else runs the same.
- Only 64-bit VST3 plugins load. VST2 (`.dll`) and 32-bit plugins don't. Plugins run inside the app, so a crashing plugin
  can take it down, and plugin latency isn't compensated.
- The Mac version is new and has been tested on one Mac so far.
- The Spanish and French translations haven't been checked by native speakers yet. Corrections are welcome: they're all in
  [`Resources/lang/strings.txt`](Resources/lang/strings.txt).
- Time signature is assumed to be 4/4.

## Support the project

AlienCovers is free. If it's useful to you, you can [donate on Ko-fi](https://ko-fi.com/alienupp), star the repository, or report a bug.

## Licence

Copyright (C) 2026 AlienUPP

AlienCovers is free software under the [GNU Affero General Public License v3](LICENSE). You may use it for anything, including
commercial work, and you may share, change and sell it. If you distribute a changed version, or offer one as an online
service, you must provide its source code under the same licence.

**The music you make with it is yours.** The licence covers the software, not your music.

It comes with **no warranty**, to the extent permitted by law. Third-party components are listed in
[THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt). VST is a trademark of Steinberg Media Technologies GmbH.

### Covers and copyright (not legal advice)

- The MIDI version is a new performance and contains none of the original recording, unless you un-mute the stems. The
  app tells you when a mix contains them. Releasing audio made from stems needs permission from the recording's owner.
- The song itself still belongs to its writers. Releasing a cover normally needs a mechanical licence, which many
  distributors can arrange. Videos and karaoke usually need permission from the publisher.
- Only convert to a voice you have the rights to use.

## Build it yourself

You need Visual Studio 2022 with the C++ workload (it includes CMake) and Git. JUCE is fetched automatically.

```powershell
cmake -S . -B C:\dev\ac-build -G "Visual Studio 17 2022" -A x64
cmake --build C:\dev\ac-build --config Release --target AlienCovers_Standalone AlienCovers_VST3 AlienCoversTempo
powershell -ExecutionPolicy Bypass -File engine\setup_engine.ps1
```

On a Mac, install CMake and Apple's command line tools (`xcode-select --install`), then run `bash package/make_mac.sh`.

On Windows, keep the build folder path short: some tools fail on long Windows paths. See [CONTRIBUTING.md](CONTRIBUTING.md) for the
code layout, tests and packaging.