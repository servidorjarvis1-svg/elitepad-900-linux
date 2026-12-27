@echo off
rem Al arrancar Windows, vuelve a Debian. Lo lanza la tarea "Back to Debian" (SYSTEM, al inicio).
rem Para quedarse en Windows una vez: crear quedarse-windows (lo hace "Reiniciar en Windows" de Debian).
rem salto-N cuenta los intentos; Debian los borra al arrancar. Con 3 sin llegar, se queda aqui.
setlocal
set D=C:\ubuntu\friday-dev
set L=%D%\logs\a-debian.log
if exist %D%\quedarse-windows (
  del /f /q %D%\quedarse-windows
  del /f /q %D%\salto-1 %D%\salto-2 %D%\salto-3 >nul 2>&1
  echo %date% %time% a posta: me quedo en Windows>>%L%
  exit /b 0
)
if exist %D%\salto-3 (
  del /f /q %D%\salto-1 %D%\salto-2 %D%\salto-3
  echo %date% %time% tres intentos sin llegar a Debian: me quedo en Windows>>%L%
  exit /b 0
)
if exist %D%\salto-2 (type nul>%D%\salto-3) else if exist %D%\salto-1 (type nul>%D%\salto-2) else (type nul>%D%\salto-1)
type nul>%D%\boot-debian
bcdedit /set {fwbootmgr} bootsequence {LINUX_BOOT_GUID} >>%L% 2>&1
if errorlevel 1 (
  echo %date% %time% fallo bcdedit: me quedo en Windows>>%L%
  exit /b 1
)
echo %date% %time% vuelvo a Debian>>%L%
shutdown /r /t 10 /f /c "Volviendo a Debian"
exit /b 0
