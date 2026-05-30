@echo off
echo ========================================
echo   Metamaterial FEM Solver Server
echo ========================================

setlocal

if "%CUDA_VISIBLE_DEVICES%"=="" (
    echo CUDA_VISIBLE_DEVICES is not set, using default
) else (
    echo CUDA_VISIBLE_DEVICES=%CUDA_VISIBLE_DEVICES%
)

echo.
echo Starting solver server...
echo Bind address: tcp://*:5555
echo.

if exist "build\bin\fem_solver_server.exe" (
    cd build\bin
    fem_solver_server.exe --address tcp://*:5555
) else (
    echo ERROR: fem_solver_server.exe not found!
    echo Please build the project first:
    echo   mkdir build
    echo   cd build
    echo   cmake ..
    echo   cmake --build . --config Release
)

endlocal
