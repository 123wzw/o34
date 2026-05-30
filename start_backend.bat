@echo off
echo ========================================
echo   Backend API Server
echo ========================================

setlocal

if not exist "src\backend\venv" (
    echo Creating virtual environment...
    python -m venv src\backend\venv
)

echo Activating virtual environment...
call src\backend\venv\Scripts\activate.bat

echo Installing dependencies...
pip install -r src\backend\requirements.txt

echo.
echo Starting backend server on http://localhost:8000
echo.

set PYTHONPATH=%CD%\src\backend
python src\backend\app.py

endlocal
