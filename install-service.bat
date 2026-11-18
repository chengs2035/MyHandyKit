@echo off
setlocal EnableExtensions
title MyHandyKit Service Manager

rem Keep SERVICE_NAME in sync with [service] name in config.ini
set "SERVICE_NAME=MyHandyKit"
set "EXE=%~dp0MyHandyKit.exe"
set "CFG=%~dp0config.ini"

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
if /i "%~1"=="console"   goto action_console
if /i "%~1"=="help"      goto show_help
echo [ERROR] Unknown argument: %~1
goto show_help

:show_help
echo Usage: install-service.bat [install^|uninstall^|start^|stop^|status^|console]
echo Run without arguments to show the interactive menu.
exit /b 0

:cfg_missing
echo.
echo [ERROR] Config not found: "%CFG%"
echo          Copy config.example.ini to config.ini and fill it in first.
goto action_done_fail

:menu
cls
echo ============================================
echo  MyHandyKit Service Manager
echo ============================================
echo  Service : %SERVICE_NAME%
echo  Program : %EXE%
echo.
echo   1  Install service   (register and start)
echo   2  Uninstall service (stop and remove)
echo   3  Start service
echo   4  Stop service
echo   5  Query status
echo   6  Run in console    (debug)
echo   0  Exit
echo.
set "SEL="
set /p "SEL=Select [0-6]: "
set "ACTION="
if "%SEL%"=="1" set "ACTION=install"
if "%SEL%"=="2" set "ACTION=uninstall"
if "%SEL%"=="3" set "ACTION=start"
if "%SEL%"=="4" set "ACTION=stop"
if "%SEL%"=="5" set "ACTION=status"
if "%SEL%"=="6" set "ACTION=console"
if "%SEL%"=="1" goto action_install
if "%SEL%"=="2" goto action_uninstall
if "%SEL%"=="3" goto action_start
if "%SEL%"=="4" goto action_stop
if "%SEL%"=="5" goto action_status
if "%SEL%"=="6" goto action_console
if "%SEL%"=="0" exit /b 0
echo [ERROR] Invalid selection
pause
goto menu

:action_install
echo.
echo [INSTALL] %SERVICE_NAME%
call :require_admin
if errorlevel 1 goto action_done_fail
if not exist "%CFG%" goto cfg_missing
"%EXE%" --install-service
if errorlevel 1 goto action_done_fail
echo Registered. Starting service...
net start %SERVICE_NAME%
if errorlevel 1 goto action_done_fail
goto action_done_ok

:action_uninstall
echo.
echo [UNINSTALL] %SERVICE_NAME%
call :require_admin
if errorlevel 1 goto action_done_fail
net stop %SERVICE_NAME% >nul 2>&1
"%EXE%" --uninstall-service
if errorlevel 1 goto action_done_fail
goto action_done_ok

:action_start
echo.
echo [START] %SERVICE_NAME%
call :require_admin
if errorlevel 1 goto action_done_fail
net start %SERVICE_NAME%
if errorlevel 1 goto action_done_fail
goto action_done_ok

:action_stop
echo.
echo [STOP] %SERVICE_NAME%
call :require_admin
if errorlevel 1 goto action_done_fail
net stop %SERVICE_NAME%
if errorlevel 1 goto action_done_fail
goto action_done_ok

:action_status
echo.
echo [STATUS] %SERVICE_NAME%
"%EXE%" --query-service
if errorlevel 1 goto action_done_fail
goto action_done_ok

:action_console
echo.
echo [CONSOLE] Press Ctrl+C to exit
"%EXE%" --console
if errorlevel 1 goto action_done_fail
goto action_done_ok

:require_admin
net session >nul 2>&1
if not errorlevel 1 exit /b 0
echo Not elevated. Requesting administrator privileges...
set "SELF=%~f0"
set "ARGS=%ACTION%"
powershell -NoProfile -Command "Start-Process -FilePath $env:SELF -ArgumentList $env:ARGS -Verb RunAs" >nul 2>&1
exit /b 1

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
