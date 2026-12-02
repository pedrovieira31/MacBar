@echo off
rem Use se o MacBar for fechado a forca e a barra de tarefas do Windows nao voltar.
taskkill /im MacBar.exe /f >nul 2>&1
start "" "%~dp0MacBar.exe" --restore
