@echo off
cd /d "%~dp0"
set PY=python
where python >nul 2>nul || set PY=py -3
if not exist "extracted\suit_painter\models\list.json" (
  %PY% "tools\suit_painter\server.py" %*
  if errorlevel 1 pause
  exit /b
)
where pythonw >nul 2>nul && (start "" pythonw "tools\suit_painter\server.py" %*) || (start "" /min %PY% "tools\suit_painter\server.py" %*)
