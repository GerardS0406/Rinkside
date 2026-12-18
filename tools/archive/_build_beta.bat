@echo off
call "%~dp0..\build\_env.bat" || exit /b 1
cmake --build "%REPO_ROOT%\out\build\win-amd64-relwithdebinfo" --target nhllegacy
echo BUILD_EXIT=%ERRORLEVEL%
