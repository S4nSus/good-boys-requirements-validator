@echo off
setlocal
pushd "%~dp0"
g++ -std=c++17 -O1 -static -municode -I. main.cpp document.cpp gemini.cpp session.cpp audit.cpp report.cpp pdfium.dll -lwinhttp -lbcrypt -o validator.exe
set "rc=%errorlevel%"
popd
exit /b %rc%
