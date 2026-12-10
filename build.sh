#!/bin/sh
# Linux/macOS equivalent of build.ps1. Usage: sh build.sh [clean]
set -e
cd "$(dirname "$0")"
if [ "$1" = "clean" ]; then
    rm -rf build
fi
mkdir -p build
cmake -G "Ninja" -DCMAKE_BUILD_TYPE="RelWithDebInfo" -B build
cmake --build ./build
