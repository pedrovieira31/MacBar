@echo off
rem Compila o MacBar com o Visual Studio (abra o "x64 Native Tools Command Prompt for VS").
rem Alternativa: MSYS2/MinGW-w64 -> make
setlocal
if not exist build mkdir build
rc /nologo /fo build\MacBar.res res\MacBar.rc || goto :err
cl /nologo /std:c++17 /O1 /GS- /EHsc /MT /utf-8 /DUNICODE /D_UNICODE /Fo:build\ src\*.cpp build\MacBar.res ^
   /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /OUT:MacBar.exe || goto :err
echo.
echo OK: MacBar.exe gerado.
exit /b 0
:err
echo Falha na compilacao.
exit /b 1
