@echo off
rem Needs LLVM 20 or newer and ps5-payload-sdk. Set PS5_PAYLOAD_SDK to its folder.
setlocal
if "%PS5_PAYLOAD_SDK%"=="" (
    echo PS5_PAYLOAD_SDK is not set.
    exit /b 1
)
set "VERSION=0.1.0"
set "ELF=ps5-presence-server.elf"
set "SCE_PROSPERO_SDK_DIR=%PS5_PAYLOAD_SDK%"
set "PATH=%PS5_PAYLOAD_SDK%\win;%PATH%;%ProgramFiles%\LLVM\bin"
cd /d "%~dp0"

rem Since version 20, clang adds the startup files of the SDK by itself.
clang -target x86_64-sie-ps5 -fvisibility-nodllstorageclass=default ^
    -isysroot "%PS5_PAYLOAD_SDK%" --sysroot "%PS5_PAYLOAD_SDK%" ^
    -isystem "%PS5_PAYLOAD_SDK%\target\include" -L "%PS5_PAYLOAD_SDK%\target\lib" ^
    -fno-stack-protector -fno-plt -femulated-tls ^
    -O2 -Wall -Wextra -Werror "-DVERSION=\"%VERSION%\"" ^
    -o "%ELF%" src\main.c ^
    -lc -lSceSystemService -lkernel_web -lSceLibcInternal -lSceNet || exit /b 1
llvm-strip "%ELF%" || exit /b 1
echo Built %ELF%
