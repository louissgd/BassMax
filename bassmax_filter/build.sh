#!/usr/bin/env bash
# build.sh —— 一键重建「带 BassMax 音效的 mpv.exe」
#
# 前置条件（只在换机器时做一次，见 README 第二节）：
#   D:\msys64 已装好、pacman 包已装、源码已下过一遍。
#
# 用法（在 Git Bash 里）：
#   bash build.sh            # 全自动：装补丁 → 编 → 报告产物
#   bash build.sh --mpv-only # 跳过工具链，只重编 mpv（日常升级用）
#
# 设计要点（都是踩过坑之后才这么写的）：
#   1) MSYSTEM=MSYS 必须设在 bash **进程启动时**，不能在脚本里 export ——
#      否则 config.guess 会把宿主判成 mingw，binutils 在 libiberty 阶段炸。
#   2) 每次动手前清掉 build64/install —— 上次失败留下的真目录会挡住
#      basedirs 步骤的符号链接创建。
#   3) 补丁用 patch -N + || true，重复打不报错。

set -uo pipefail

MSYS_BASH="/d/msys64/usr/bin/bash.exe"
ROOT="/d/mpvbuild"
BUILD="$ROOT/build64"
SRC="$ROOT/mpv-winbuild-cmake"
KIT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

PROXY="${PROXY:-http://127.0.0.1:10808}"
MPV_ONLY=0
[ "${1:-}" = "--mpv-only" ] && MPV_ONLY=1

say() { printf '\n\033[1;36m==> %s\033[0m\n' "$*"; }
die() { printf '\n\033[1;31m[失败] %s\033[0m\n' "$*" >&2; exit 1; }

# 统一的执行入口：把 MSYSTEM / 代理设在进程启动时
inmsys() {
    MSYSTEM=MSYS http_proxy="$PROXY" https_proxy="$PROXY" \
        "$MSYS_BASH" -lc "$1"
}

# ---------------------------------------------------------------- 0. 体检
say "0/6 环境体检"
[ -x "$MSYS_BASH" ] || die "找不到 MSYS2：$MSYS_BASH"
[ -d "$SRC" ]       || die "找不到构建脚本仓库：$SRC（先 git clone）"
[ -f "$KIT/bassmax.patch" ] || die "找不到补丁：$KIT/bassmax.patch"
inmsys 'command -v gcc cmake ninja meson patch >/dev/null' \
    || die "MSYS 里缺工具（gcc/cmake/ninja/meson/patch），见 README 2.3"
echo "   MSYS2  : $($MSYS_BASH -lc 'pacman -Q msys2-runtime' 2>/dev/null)"
echo "   patch  : 已就绪"
echo "   proxy  : $PROXY（用 PROXY=xxx bash build.sh 可改）"

# ------------------------------------------------- 1. 装补丁步骤（幂等）
say "1/6 安装补丁步骤到 packages/mpv.cmake"
cp -f "$KIT/bassmax.patch" "$SRC/packages/bassmax.patch"
if grep -q "bassmax.patch" "$SRC/packages/mpv.cmake"; then
    echo "   已有 PATCH_COMMAND，跳过"
else
    inmsys "cd $SRC && python - <<'PY'
import io
p = 'packages/mpv.cmake'
s = io.open(p, encoding='utf-8').read()
old = '    GIT_CLONE_FLAGS \"--filter=tree:0\"\n    UPDATE_COMMAND \"\"\n'
new = old + ('    PATCH_COMMAND \${EXEC} bash -c \"patch -p1 -N '
             '--no-backup-if-mismatch -i \${CMAKE_CURRENT_SOURCE_DIR}/bassmax.patch || true\"\n')
assert s.count(old) == 1, 'mpv.cmake 结构变了，手工加 PATCH_COMMAND（见 README 3.1）'
io.open(p, 'w', encoding='utf-8', newline='\n').write(s.replace(old, new))
print('   PATCH_COMMAND 已写入')
PY" || die "写 PATCH_COMMAND 失败"
fi

# --------------------------------------------------------- 2. 清 install
say "2/6 清理上次残留的 install 目录"
if [ -d "$BUILD/install" ]; then
    rm -rf "$BUILD/install" || die "清不掉 build64/install（可能被占用）"
    echo "   已清掉（这一步不做，basedirs 会报 'cannot be removed: Is a directory'）"
else
    echo "   本来就是干净的"
fi

# ------------------------------------------------------------- 3. cmake
say "3/6 配置构建树（MAKEJOBS=8）"
inmsys "cd $ROOT && cmake -DTARGET_ARCH=x86_64-w64-mingw32 \
        -DGCC_ARCH=x86-64-v3 -DMAKEJOBS=8 \
        -DSINGLE_SOURCE_LOCATION=$ROOT/packages \
        -DRUSTUP_LOCATION=$ROOT/rustup \
        -G Ninja -B build64 -S mpv-winbuild-cmake" \
    || die "cmake 配置失败"

# ------------------------------------------------- 4. 工具链（可选跳过）
if [ "$MPV_ONLY" -eq 0 ]; then
    say "4/6 编交叉工具链（20~40 分钟，一台机器只需一次）"
    inmsys "cd $BUILD && ninja -j8 toolchain/gcc-binutils && ninja -j8 gcc" \
        || { echo; echo "提示：若报 'cannot compute sizeof' 或 libiberty 的 _open 未声明，"; \
             echo "      检查 configure 日志里的 host 是不是 x86_64-pc-cygwin（README 坑 2）"; \
             exit 1; }
else
    say "4/6 跳过工具链（--mpv-only）"
fi

# -------------------------------------------------------------- 5. mpv
say "5/6 编译 mpv（10~20 分钟）"
# 删掉旧源码树，逼 PATCH_COMMAND 重新执行
rm -rf "$ROOT/packages/mpv" 2>/dev/null
inmsys "cd $BUILD && ninja -j8 mpv" || die "mpv 编译失败"

# ------------------------------------------------------------ 6. 验收
say "6/6 验收"
MPVEXE="$BUILD/install/bin/mpv.exe"
[ -f "$MPVEXE" ] || die "没找到 $MPVEXE"

if MSYSTEM=MSYS "$MSYS_BASH" -lc "\"$(cygpath -u "$MPVEXE")\" --af=help" \
        2>/dev/null | grep -q bassmax; then
    echo "   ✔ 滤镜已注册：--af=bassmax"
else
    echo "   ✘ --af=help 里没有 bassmax —— meson 的 sources 或 user_filters 没生效"
    echo "     检查：MSYSTEM=MSYS bash -c 'meson setup --reconfigure ...'（README 第六节）"
    exit 1
fi

ls -l "$MPVEXE"
echo
echo "产物：$MPVEXE"
echo "换上去："
echo "  cp '$MPVEXE' '/c/Users/Administrator/MyMPC/MediaPlayer/mpv/mpv.exe'"
echo "（先把旧的备份成 mpv.exe.old）"
