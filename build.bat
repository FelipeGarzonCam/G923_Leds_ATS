@echo off
rem Compila g923_leds.dll y el simulador de pruebas con MinGW-w64 (gcc).
rem Resultado en build\
cd /d "%~dp0"
if not exist build mkdir build
gcc -O2 -Wall -Wextra -Wno-format-truncation -shared -static -s -o build\g923_leds.dll src\g923_leds.c -lhid -lsetupapi || exit /b 1
gcc -O2 -Wall -o build\test_host.exe tools\test_host.c || exit /b 1
echo Listo: build\g923_leds.dll
