#!/bin/sh
# apply.sh — 把 BassMax 音频滤镜打进一份 mpv 源码树
#
#   ./apply.sh                      # 默认打到 /d/mpvbuild/packages/mpv
#   ./apply.sh /path/to/mpv-src     # 或者指定任意 mpv 源码目录
#
# 幂等: 已经打过的会跳过, 不会报错、不会重复插入。
# 需要 patch (MSYS2 / Git Bash 自带)。

set -e

DIR=$(cd "$(dirname "$0")" && pwd)
SRC=${1:-/d/mpvbuild/packages/mpv}

if [ ! -f "$SRC/meson.build" ] || [ ! -d "$SRC/audio/filter" ]; then
    echo "!! $SRC 不是 mpv 源码树" >&2
    exit 1
fi

if grep -q "af_bassmax" "$SRC/meson.build"; then
    echo "== 已经打过补丁, 跳过"
    exit 0
fi

echo "== 打补丁到 $SRC"
if patch -p1 -d "$SRC" -N --no-backup-if-mismatch -i "$DIR/bassmax.patch"; then
    echo "== 完成"
else
    echo "" >&2
    echo "!! 补丁失败 —— 上游改动冲突(mpv 升版后常见)。" >&2
    echo "   不要慌, 三处改动都只有 1-3 行, 按 README 的「四、补丁失败怎么手工改」逐条改就行。" >&2
    exit 2
fi
