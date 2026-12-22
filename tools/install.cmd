@echo off
rem tools\install.cmd <larp root>: copies ViceHook.dll, vimp.asi and vimp.ini into <larp root>\mods.
setlocal
set "ROOT=%~dp0.."
set "LARP=%~1"
if "%LARP%"=="" set "LARP=C:\larp"
if not exist "%LARP%\bin\larp.exe" (echo no larp.exe in "%LARP%\bin" & exit /b 1)
if not exist "%LARP%\mods" mkdir "%LARP%\mods"
copy /y "%ROOT%\third_party\vicehook\build\Release\ViceHook.dll" "%LARP%\mods\" >nul || exit /b 1
copy /y "%ROOT%\build\client\Release\vimp.asi" "%LARP%\mods\" >nul || exit /b 1
if not exist "%LARP%\mods\vimp.ini" copy /y "%ROOT%\client\vimp.ini.example" "%LARP%\mods\vimp.ini" >nul
echo Installed in %LARP%\mods: ViceHook.dll, vimp.asi, vimp.ini
