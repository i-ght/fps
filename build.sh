#!/bin/sh
# ./build.sh          debug build
# ./build.sh release  optimized build
set -eu
cd "$(dirname "$0")"

case "${1:-debug}" in
    debug)   opt="-O0 -g3 -fsanitize=address,undefined" ;;
    release) opt="-O2" ;;
    *)       echo "usage: $0 [debug|release]" >&2; exit 1 ;;
esac

sdl=$(pkg-config --cflags --libs sdl3)

mkdir -p bin
gcc -std=c17 -Wall -Wextra $opt -Iinclude src/*.c -o bin/fps $sdl -lm
echo "built bin/fps"
