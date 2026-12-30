#!/usr/bin/env bash
# Build the project and put it on the board.   Usage: ./flash.sh
set -e
cd "$(dirname "$0")"
export PATH="/opt/homebrew/bin:$HOME/Library/Python/3.9/bin:$PATH"
[ -f build/Debug/build.ninja ] || cmake --preset Debug
cmake --build --preset Debug
openocd -f interface/stlink.cfg -f target/stm32f3x.cfg \
        -c "program build/Debug/USV_Compass.elf verify reset exit"
