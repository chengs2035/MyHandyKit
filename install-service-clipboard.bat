@echo off
setlocal EnableExtensions
title MyHandyKit Clipboard Manager

rem The clipboard tool is a user-session tray app, NOT a Windows service
rem (Session 0 services cannot access the clipboard). "Install" means:
rem register HKCU Run key for autostart (no admin required) + start now.

set "APP_NAME=MyHandyKit.Clipboard"
set "EXE=%~dp0MyHandyKit.Clipboard.exe"
set "CFG=%~dp0clipboard.ini"

if "%~1"=="" (
    set "FROM_CLI=0"
    goto menu
)
set "FROM_CLI=1"
set "ACTION=%~1"
if /i "%~1"=="install"   goto action_install
if /i "%~1"=="uninstall" goto action_uninstall
if /i "%~1"=="start"     goto action_start
if /i "%~1"=="stop"      goto action_stop
if /i "%~1"=="status"    goto action_status
if /i "%~1"=="history"   goto action_history
if /i "%~1"=="clear"     goto action_clear
if /i "%~1"=="help"      goto show_help
echo [ERROR] Unknown argument: %~1
goto show_help

:show_help
echo Usage: install-service-clipboard.bat [install^|uninstall^|start^|stop^|status^|history^|clear]
echo   install   register autostart (HKCU Run) and start the app now
echo   uninstall stop the app and remove the autostart entry
echo   start     start the app now (tray resident)
echo   stop      kill the running app
echo   status    show autostart registration and process state
echo   history   print recent clipboard history (default 20)
echo   clear     clear all clipboard history (including pinned)
echo Run without arguments to show the interactive menu.
exit /b 0

:cfg_missing
echo.
echo [ERROR] Config not found: "%CFG%"
echo          Copy clipboard.example.ini to clipboard.ini and adjust it first.
goto action_done_fail

:menu
cls
echo ============================================
echo  MyHandyKit Clipboard Manager
echo ============================================
echo  Program   : %EXE%
echo  Autostart : HKCU Run key (no admin needed)
echo.
echo   1  Install   (register autostart and start)
echo   2  Uninstall (stop and remove autostart)
echo   3  Start now (tray resident)
echo   4  Stop now
echo   5  Query status
echo   6  Show recent history
echo   7  Clear all history
echo   0  Exit
echo.
set "SEL="
set /p "SEL=Select [0-7]: "
set "ACTION="
if "%SEL%"=="1" set "ACTION=install"
if "%SEL%"=="2" set "ACTION=uninstall"
if "%SEL%"=="3" set "ACTION=start"
if "%SEL%"=="4" set "ACTION=stop"
if "%SEL%"=="5" set "ACTION=status"
if "%SEL%"=="6" set "ACTION=history"
if "%SEL%"=="7" set "ACTION=clear"
if "%SEL%"=="1" goto action_install
if "%SEL%"=="2" goto action_uninstall
if "%SEL%"=="3" goto action_start
if "%SEL%"=="4" goto action_stop
if "%SEL%"=="5" goto action_status
if "%SEL%"=="6" goto action_history
if "%SEL%"=="7" goto action_clear
if "%SEL%"=="0" exit /b 0
echo [ERROR] Invalid selection
pause
goto menu

:action_install
echo.
echo [INSTALL] %APP_NAME%
if not exist "%CFG%" goto cfg_missing
if not exist "%EXE%" goto exe_missing
"%EXE%" --install-autostart
if errorlevel 1 goto action_done_fail
echo Registered. Starting app...
start "" "%EXE%"
ping -n 3 127.0.0.1 >nul
call :check_process
if errorlevel 1 goto action_done_fail
goto action_done_ok

:action_uninstall
echo.
echo [UNINSTALL] %APP_NAME%
taskkill /IM "%APP_NAME%.exe" /F >nul 2>&1
"%EXE%" --uninstall-autostart
if errorlevel 1 goto action_done_fail
goto action_done_ok

:action_start
echo.
echo [START] %APP_NAME%
if not exist "%CFG%" goto cfg_missing
start "" "%EXE%"
ping -n 3 127.0.0.1 >nul
call :check_process
if errorlevel 1 goto action_done_fail
goto action_done_ok

:action_stop
echo.
echo [STOP] %APP_NAME%
taskkill /IM "%APP_NAME%.exe" /F >nul 2>&1
echo Stopped.
goto action_done_ok

:action_status
echo.
echo [STATUS] %APP_NAME%
"%EXE%" --query-autostart
call :check_process
goto action_done

:action_history
echo.
echo [HISTORY] %APP_NAME%
"%EXE%" --history 20
if errorlevel 1 goto action_done_fail
goto action_done_ok

:action_clear
echo.
echo [CLEAR] Remove ALL clipboard history (including pinned)?
set "CONFIRM="
set /p "CONFIRM=Type YES to confirm: "
if /i not "%CONFIRM%"=="YES" (
    echo Cancelled.
    goto action_done
)
"%EXE%" --clear-history
if errorlevel 1 goto action_done_fail
goto action_done_ok

:exe_missing
echo.
echo [ERROR] Program not found: "%EXE%"
goto action_done_fail

:check_process
tasklist /FI "IMAGENAME eq %APP_NAME%.exe" 2>nul | "%SystemRoot%\System32\find.exe" /I "%APP_NAME%" >nul
if errorlevel 1 (
    echo Process  : not running
    exit /b 1
)
echo Process  : running
exit /b 0

:action_done_ok
echo.
echo [OK] Operation succeeded
goto action_done

:action_done_fail
echo.
echo [FAILED] See messages above
if "%FROM_CLI%"=="1" exit /b 1
pause
goto menu

:action_done
if "%FROM_CLI%"=="1" exit /b 0
pause
goto menu
