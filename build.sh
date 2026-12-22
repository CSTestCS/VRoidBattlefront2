#!/bin/bash
# Developer build (Linux, mingw-w64). Players never need this: the release zip is ready to use.
#   apt-get install g++-mingw-w64-i686 g++-mingw-w64-x86-64 zip && ./build.sh
set -e; cd "$(dirname "$0")"; O=build; mkdir -p $O dist
X=x86_64-w64-mingw32; D=-D__USE_MINGW_ANSI_STDIO=1; F="-O2 $D -std=c++17 -Wall -Wextra -Wno-missing-field-initializers -Wno-misleading-indentation"; P=()
[ -f $O/ufbx.o ] || { $X-gcc -O2 -c third_party/ufbx/ufbx.c -o $O/ufbx.o & P+=($!); }
for f in simplifier indexgenerator vcacheoptimizer allocator; do [ -f $O/$f.o ] || { $X-g++ -O2 -c third_party/meshoptimizer/$f.cpp -o $O/$f.o & P+=($!); }; done
for f in common gamedata writers avatar rig mixamo builder main_win; do $X-g++ $F -c src/converter/$f.cpp -o $O/$f.o & P+=($!); done
i686-w64-mingw32-g++ $D -std=c++17 -O2 -Wall -Wextra -Wno-cast-function-type -Wno-misleading-indentation -shared -static -s -o $O/dinput8.dll src/loader/dinput8.cpp src/loader/dinput8.def & P+=($!)
$X-windres -I src/converter src/converter/converter.rc $O/rc.o
for p in "${P[@]}"; do wait $p; done
$X-g++ -static -s -municode -mwindows -o "$O/VRoid Converter.exe" $O/{common,gamedata,writers,avatar,rig,mixamo,builder,main_win,ufbx,simplifier,indexgenerator,vcacheoptimizer,allocator,rc}.o -lcomctl32
[ -f package.sh ] && ./package.sh || true
