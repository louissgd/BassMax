#!/bin/bash
# 编译 bassmax_tray.exe (MSVC, /MT 静态链接, 单文件, 无外部依赖)
# 依赖: Visual Studio + Windows SDK; 图标来自 ../bassmax.ico 与 ../bassmax_off.ico
set +e
export MSYS_NO_PATHCONV=1
MSVC="D:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/MSVC/14.51.36231"
SDK="C:/Program Files (x86)/Windows Kits/10"
export INCLUDE="$SDK/Include/10.0.26100.0/um;$SDK/Include/10.0.26100.0/shared;$SDK/Include/10.0.26100.0/ucrt;$MSVC/include"
export LIB="$SDK/Lib/10.0.26100.0/um/x64;$SDK/Lib/10.0.26100.0/ucrt/x64;$MSVC/lib/x64"
CL="$MSVC/bin/Hostx64/x64/cl.exe"
RC="$SDK/bin/10.0.26100.0/x64/rc.exe"

cd "$(dirname "$0")"
mkdir -p obj dist

echo "==== RESOURCE ===="
"$RC" /nologo /I.. /fo obj/bassmax_tray.res bassmax_tray.rc
rc=${PIPESTATUS[0]}
[ $rc -ne 0 ] && { echo "rc 失败"; exit 1; }

echo "==== COMPILE ===="
"$CL" /nologo /c /utf-8 /MT /O2 /GS- /DNDEBUG /W3 \
  bassmax_tray.cpp /Fo:obj/ > build.log 2>&1
rc=$?
cat build.log
echo "compile exit: $rc"
[ $rc -ne 0 ] && exit 1

echo "==== LINK ===="
"$CL" /nologo /MT /O2 /DNDEBUG obj/bassmax_tray.obj obj/bassmax_tray.res \
  /Fedist/bassmax_tray.exe \
  kernel32.lib user32.lib shell32.lib advapi32.lib \
  /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF 2>&1 | tee -a build.log
echo "link exit: $?"
ls -l dist/bassmax_tray.exe 2>/dev/null
