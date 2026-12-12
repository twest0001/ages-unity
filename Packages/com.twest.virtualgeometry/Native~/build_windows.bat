@echo off
rem Run from an "x64 Native Tools Command Prompt for VS". Builds Editor\Plugins\Windows\x86_64\vgmeshopt.dll
cd /d "%~dp0"
set OUT=..\Editor\Plugins\Windows\x86_64
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /O2 /MT /LD /DNDEBUG "/DMESHOPTIMIZER_API=__declspec(dllexport)" meshoptimizer\src\*.cpp /Fe"%OUT%\vgmeshopt.dll"
del *.obj "%OUT%\vgmeshopt.lib" "%OUT%\vgmeshopt.exp" 2>nul
