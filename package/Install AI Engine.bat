@echo off
title AlienCovers - AI engine setup
echo.
echo  Installing the AlienCovers AI engine (stem separation + MIDI transcription).
echo  This is a one-time download of about 1 GB (3.5 GB with an NVIDIA graphics card).
echo  Keep this window open until it says it's ready.
echo.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Engine\setup_engine.ps1"
echo.
pause
