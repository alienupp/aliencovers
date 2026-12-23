# Contributing

Bug reports, fixes and ideas are welcome. For a bug, please say which Windows version and graphics card (or which Mac and macOS version) you have, what you
did, and what happened. Don't attach copyrighted songs.

By contributing you agree that your contribution is licensed under the AGPL-3.0, like the rest of the project.

## Layout

| Path | What |
|---|---|
| `Source/` | The app and plugin (C++, JUCE 8) |
| `Source/CoverPlayer.*` | Audio engine: synths, stems, mixer |
| `Source/PluginProcessor.*` | Projects, editing, recording, export |
| `Source/PluginEditor.*`, `PianoRoll.*`, `TempoMatchView.*`, `HelpView.*` | The interface |
| `engine/` | Stem separation and transcription (Python). Runs as a separate process and prints progress lines |
| `package/` | Files and scripts for the Windows and Mac zips |
| `Tests/`, `Tools/` | Test programs, the tempo/key command line tool, and `make_drums.py` |
| `Resources/drums/` | The built-in kits. Change them in `Tools/make_drums.py`, then run it again |
| `Resources/lang/strings.txt` | Every text in English, Spanish and French. Run `python Tools/check_languages.py` after changing it |
| `docs/` | Website and donation page (GitHub Pages) |

## Tests

```powershell
AlienCoversSoundCheck <outDir>                                  # every instrument, kit and editing function
AlienCoversClaimCheck stems <copyOfAProject> <workDir>          # also: edit, record, export, vst, lang (with ALIENCOVERS_LANG=fr)
AlienCoversShots <outDir> <copyOfAProject>                      # screenshots of every screen
AlienCoversClaimCheck styles <folder>                           # opens and measures every restyled project in it
python Tests\restyle_test.py <copyOfAProject> <outDir>          # makes and checks every RESTYLE preset
AlienCoversDemo <song.wav> <name> <workDir> <ffmpeg> <out.mp4>  # records the demo video
```

Always give the tests a **copy** of a project: they save into it.

## Release

```powershell
cmake -S . -B <build> -DALIENCOVERS_DEV_ENGINE=OFF -DALIENCOVERS_REPO_URL=<url> -DALIENCOVERS_DONATE_URL=<url>
cmake --build <build> --config Release --clean-first --target AlienCovers_Standalone AlienCovers_VST3 AlienCoversTempo
powershell -ExecutionPolicy Bypass -File package\make_portable.ps1 -Build <build> -Out <folder>
```

On a Mac: `bash package/make_mac.sh <folder>`.

Always build a release with `--clean-first`: a partly rebuilt program can crash.

The two links appear in Help > Licence and about, and stay hidden while empty.