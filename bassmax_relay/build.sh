#!/bin/bash
# 编译 bassmax_relay.exe  (MSVC 2022+, /MT 静态链接, 单文件, 无 VC 运行库依赖)
# 依赖: Visual Studio + Windows SDK; DSP 核心与参数存储来自 ../bassmax_dshow/
set +e
export MSYS_NO_PATHCONV=1
MSVC="D:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/MSVC/14.51.36231"
SDK="C:/Program Files (x86)/Windows Kits/10"
export INCLUDE="$SDK/Include/10.0.26100.0/um;$SDK/Include/10.0.26100.0/shared;$SDK/Include/10.0.26100.0/ucrt;$MSVC/include"
export LIB="$SDK/Lib/10.0.26100.0/um/x64;$SDK/Lib/10.0.26100.0/ucrt/x64;$MSVC/lib/x64"
CL="$MSVC/bin/Hostx64/x64/cl.exe"
DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$DIR"
mkdir -p obj dist

echo "==== 同步 DSP 核心 (与 bassmax_dshow 保持同一份) ===="
cp -f ../bassmax_core.hpp ./bassmax_core.hpp
cp -f ../bassmax_dshow/bassmax_settings.h ./bassmax_settings.h
cp -f ../bassmax_dshow/bassmax_settings.cpp ./bassmax_settings.cpp
echo "core md5: $(md5sum bassmax_core.hpp | cut -d' ' -f1)"

echo "==== COMPILE ===="
"$CL" /nologo /c /utf-8 /MT /O2 /EHsc /GS- /DNDEBUG /W3 \
  bassmax_relay.cpp bassmax_settings.cpp /Foobj/ 2>&1 | tee build.log
rc=${PIPESTATUS[0]}
echo "compile exit: $rc"
[ $rc -ne 0 ] && exit 1

echo "==== LINK ===="
"$CL" /nologo /MT /O2 /DNDEBUG obj/bassmax_relay.obj obj/bassmax_settings.obj \
  /Fedist/bassmax_relay.exe \
  kernel32.lib user32.lib ole32.lib oleaut32.lib uuid.lib advapi32.lib \
  propsys.lib avrt.lib mmdevapi.lib winmm.lib \
  /link /SUBSYSTEM:CONSOLE /OPT:REF /OPT:ICF 2>&1 | tee -a build.log
rc=${PIPESTATUS[0]}
echo "link exit: $rc"
ls -l dist/bassmax_relay.exe 2>/dev/null
