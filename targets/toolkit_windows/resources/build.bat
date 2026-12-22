@echo off
setlocal EnableExtensions DisableDelayedExpansion
cd /d "%~dp0" || exit /b 1
set "AUTOMATIC="
if "%~1"=="" set "AUTOMATIC=1"
if not "%~4"=="" goto usage
set "TA_INPUT=%~1"
set "QMCS_INPUT=%~2"
set "OUTPUT_DIR=%~3"
if not defined TA_INPUT set "TA_INPUT=images\uefisecapp.img"
if not defined QMCS_INPUT set "QMCS_INPUT=images\qmcs.img"
if not defined OUTPUT_DIR set "OUTPUT_DIR=output"
set "TA_INPUT=%TA_INPUT:/=\%"
set "QMCS_INPUT=%QMCS_INPUT:/=\%"
set "OUTPUT_DIR=%OUTPUT_DIR:/=\%"
if not defined AUTOMATIC goto inputs_ready
if not exist "%TA_INPUT%" set "TA_INPUT=-"
if not exist "%QMCS_INPUT%" set "QMCS_INPUT=-"
set "OUTPUT_NUMBER=1"
set "OUTPUT_DIR=.hawi-work-1"
:choose_output
if not exist "%OUTPUT_DIR%" goto inputs_ready
set /a OUTPUT_NUMBER+=1 >nul
set "OUTPUT_DIR=.hawi-work-%OUTPUT_NUMBER%"
goto choose_output
:inputs_ready
if not "%TA_INPUT%"=="-" if not exist "%TA_INPUT%" goto usage
if not "%QMCS_INPUT%"=="-" if not exist "%QMCS_INPUT%" goto usage
if "%TA_INPUT%"=="-" if "%QMCS_INPUT%"=="-" goto usage
if exist "%OUTPUT_DIR%" (
  echo Output directory must be new
  goto failed
)
mkdir "%OUTPUT_DIR%" || goto failed
mkdir "%OUTPUT_DIR%\efisp" "%OUTPUT_DIR%\qmcs\EFI\Boot" || goto failed
copy /Y "efisp\BOOTENTRIES" "efisp\continue.efi" "%OUTPUT_DIR%\efisp" >nul
if errorlevel 1 goto failed
xcopy /E /I /Y "efisp\tools" "%OUTPUT_DIR%\efisp\tools" >nul
if errorlevel 1 goto failed
copy /Y "bootmenu.efi" "%OUTPUT_DIR%\qmcs\EFI\Boot\BootMenu.efi" >nul
if errorlevel 1 goto failed
copy /Y "mempatch.efi" "%OUTPUT_DIR%\qmcs\EFI\Boot\MemPatch.efi" >nul
if errorlevel 1 goto failed
bin\hawi_image.exe settings "%OUTPUT_DIR%\efisp\settings.fat"
if errorlevel 1 goto failed
if "%TA_INPUT%"=="-" (
  echo Skipped: uefisecapp.img
  goto qmcs_patch
)
bin\hawi_ta.exe "%TA_INPUT%" "%OUTPUT_DIR%\uefisecapp.img"
if errorlevel 1 goto failed
:qmcs_patch
if "%QMCS_INPUT%"=="-" (
  echo Skipped: qmcs.img
  goto completed
)
bin\hawi_image.exe geometry "%QMCS_INPUT%" >"%OUTPUT_DIR%\geometry.tmp"
if errorlevel 1 goto failed
for /f "usebackq tokens=1" %%S in ("%OUTPUT_DIR%\geometry.tmp") do set "SECTOR_BYTES=%%S"
del "%OUTPUT_DIR%\geometry.tmp"
if not defined SECTOR_BYTES goto failed
bin\hawi_image.exe qmcs "%QMCS_INPUT%" "%SECTOR_BYTES%" "%OUTPUT_DIR%\qmcs.img" BootMenu.efi=bootmenu.efi MemPatch.efi=mempatch.efi
if errorlevel 1 goto failed
:completed
if not defined AUTOMATIC goto report
if exist "%OUTPUT_DIR%\uefisecapp.img" (
  move /Y "%OUTPUT_DIR%\uefisecapp.img" "uefisecapp.img" >nul
  if errorlevel 1 goto failed
)
if not exist "efisp" mkdir "efisp"
move /Y "%OUTPUT_DIR%\efisp\BOOTENTRIES" "efisp\BOOTENTRIES" >nul
if errorlevel 1 goto failed
move /Y "%OUTPUT_DIR%\efisp\continue.efi" "efisp\continue.efi" >nul
if errorlevel 1 goto failed
if exist "efisp\settings.fat" (
  del "%OUTPUT_DIR%\efisp\settings.fat" || goto failed
) else (
  move /Y "%OUTPUT_DIR%\efisp\settings.fat" "efisp\settings.fat" >nul
  if errorlevel 1 goto failed
)
xcopy /E /I /Y "%OUTPUT_DIR%\efisp\tools" "efisp\tools" >nul
if errorlevel 1 goto failed
if not exist "%OUTPUT_DIR%\qmcs.img" goto cleanup
if not exist "qmcs\EFI\Boot" mkdir "qmcs\EFI\Boot"
move /Y "%OUTPUT_DIR%\qmcs.img" "qmcs.img" >nul
if errorlevel 1 goto failed
move /Y "%OUTPUT_DIR%\qmcs\EFI\Boot\BootMenu.efi" "qmcs\EFI\Boot\BootMenu.efi" >nul
if errorlevel 1 goto failed
move /Y "%OUTPUT_DIR%\qmcs\EFI\Boot\MemPatch.efi" "qmcs\EFI\Boot\MemPatch.efi" >nul
if errorlevel 1 goto failed
:cleanup
rmdir "%OUTPUT_DIR%\efisp\tools" "%OUTPUT_DIR%\efisp" "%OUTPUT_DIR%\qmcs\EFI\Boot" "%OUTPUT_DIR%\qmcs\EFI" "%OUTPUT_DIR%\qmcs" "%OUTPUT_DIR%" 2>nul
set "OUTPUT_DIR=."
:report
if not "%TA_INPUT%"=="-" echo Completed: "%OUTPUT_DIR%\uefisecapp.img"
echo Completed: "%OUTPUT_DIR%\efisp\settings.fat"
if not "%QMCS_INPUT%"=="-" echo Completed: "%OUTPUT_DIR%\qmcs.img"
if defined AUTOMATIC pause
exit /b 0
:usage
echo Put any supported images in images, then double-click build.bat. Missing images are skipped.
echo Supported: uefisecapp.img, qmcs.img.
echo Usage: build.bat ^<uefisecapp.img or -^> ^<qmcs.img or -^> [new-output-dir]
:failed
echo Patch failed.
if defined OUTPUT_DIR if exist "%OUTPUT_DIR%" echo Details: "%OUTPUT_DIR%"
if defined AUTOMATIC pause
exit /b 1
