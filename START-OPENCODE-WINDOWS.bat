@echo off
cd /d "%~dp0"

echo.
echo MR18 DAW - OpenCode Windows Test Kit
echo Pasta do projeto: %CD%
echo.
echo Prompt pronto: OPENCODE-WINDOWS-PROMPT.md
echo Script de build: scripts\build-windows.ps1
echo.
echo Requisitos sugeridos:
echo - Windows 10/11 x64
echo - Visual Studio 2022 Build Tools + C++
echo - CMake + Git
echo - OpenCode Desktop Windows ou CLI
echo.

where opencode >nul 2>&1
if errorlevel 1 (
    echo OpenCode nao foi encontrado no PATH.
    echo Instale OpenCode Desktop ou CLI, feche e abra este arquivo de novo.
    echo.
    echo Ou abra manualmente esta pasta no OpenCode e diga:
    echo   Leia OPENCODE-WINDOWS-PROMPT.md e execute.
    echo.
    pause
    exit /b 1
)

echo Abrindo OpenCode nesta pasta...
echo No OpenCode, diga:
echo   Leia OPENCODE-WINDOWS-PROMPT.md e execute.
echo.

opencode
