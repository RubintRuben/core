@echo off
rem Core Engine command line entry point. See CLAUDE.md for the full command list.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\core.ps1" %*
exit /b %ERRORLEVEL%
