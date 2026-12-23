#!/bin/bash
# Opened by the app: FILE > Install the AI engine (or the INSTALL button on the start screen).
clear
echo
echo " Installing the AlienCovers AI engine (stem separation + MIDI transcription)."
echo " This is a one-time download of about 1 GB."
echo " Keep this window open until it says it's ready."
/bin/bash "$(dirname "$0")/Engine/setup_engine.sh"
echo