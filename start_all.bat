@echo off
echo ========================================
echo   Metamaterial Simulation Platform
echo ========================================
echo.

setlocal

echo [1/3] Loading environment variables...
if exist .env (
    for /f "tokens=1,2 delims==" %%a in (.env) do (
        if not "%%a"=="" if not "%%a:~0,1%"=="#" (
            set "%%a=%%b"
        )
    )
    echo Environment variables loaded.
    echo CUDA_VISIBLE_DEVICES=%CUDA_VISIBLE_DEVICES%
) else (
    echo Warning: .env file not found, using defaults.
)

echo.
echo [2/3] Starting FEM Solver Server (background)...
start "FEM Solver" cmd /k start_solver.bat

echo.
echo [3/3] Starting Backend API Server...
timeout /t 2 /nobreak > nul
call start_backend.bat

endlocal
