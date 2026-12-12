#!/usr/bin/env bash
# Run inside the wuc24-builder image with this directory as the first argument.
set -euo pipefail
cd -- "$1"
P=/opt/devkitpro
export PATH="$P/devkitPPC/bin:$P/tools/bin:$PATH"
powerpc-eabi-gcc -O2 -Wall -Wextra -DESPRESSO -D__WIIU__ -D__WUT__ -mcpu=750 -meabi -mhard-float \
    -I"$P/wut/include" -I"$P/wut/usr/include" main.c -o dump.elf -specs="$P/wut/share/wut.specs" \
    -L"$P/wut/lib" -L"$P/wut/usr/lib" -lmocha -lwut
elf2rpl dump.elf dump.rpx
wuhbtool dump.rpx wuc24-iosu-dump.wuhb --name="wuc24 IOSU dump" --short-name="wuc24 dump" --author="wuc24"
