#!/bin/sh
# cross build (Linux, mingw-w64 i686) -> bin/Release/WinPresence.dll
set -e
cd "$(dirname "$0")"
mkdir -p obj/linux bin/Release
CXX=i686-w64-mingw32-g++
JSON=../tSIP/jsoncpp
FLAGS="-std=c++17 -Wall -Wextra -I$JSON/include -I../tSIP/tSIP/phone -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0601 -Os"
for f in main Config Presence SettingsDialog; do $CXX $FLAGS -c $f.cpp -o obj/linux/$f.o; done
for f in json_reader json_value json_writer; do $CXX $FLAGS -Wno-unused-parameter -c $JSON/src/lib_json/$f.cpp -o obj/linux/$f.o; done
$CXX -shared -static -s -Wl,--add-stdcall-alias -o bin/Release/WinPresence.dll obj/linux/*.o -lole32 -luuid -luser32
echo "OK: bin/Release/WinPresence.dll"
