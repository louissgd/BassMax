# BassMax 音频滤镜 · 塞进 mpv.exe 的完整方法

> 这份文档的目的：**半年后 mpv 出新版，你只需要照着第 3 节跑三条命令**，
> 就能重新得到一个带 BassMax 的 mpv.exe，不用重新想一遍。

产物：`--af=bassmax`，一个 mpv 原生音频滤镜。没有虚拟声卡、没有额外进程、
不占录音设备、不亮麦克风图标、零延迟。

---

## 一、文件清单

| 文件 | 作用 |
|---|---|
| `af_bassmax.c` | 滤镜本体（注册进 `--af` 列表，纯 C） |
| `bassmax_core_c.cpp` | C ABI 薄层：只有它碰 C++ 和 `<windows.h>` |
| `bassmax_core.hpp` | DSP 核心（header-only C++，与 DShow 滤镜/中继同一份源码） |
| `bassmax.patch` | 上面三个文件 + 三处注册改动，打成一个补丁 |
| `apply.sh` | 把补丁打进任意 mpv 源码树，幂等 |
| `build.sh` | **一键重建**：装补丁步骤 → 清残留 → cmake → 工具链 → 编 mpv → 验收 |

`bassmax_core.hpp` 是**唯一**的 DSP 实现。DirectShow 滤镜、中继
`bassmax_relay.exe`、mpv 滤镜三者共用它，改音色只改这一处，
然后重新复制到各自目录。

---

## 二、一次性环境（只在换机器时做一次）

目标机假设：Windows + D 盘有 10 GB 空间。全部装在 `D:\mpvbuild`，不动 C 盘。

### 2.1 装 MSYS2

下载 `msys2-x86_64-20260927.exe`（清华镜像，约 85 MB）：

```
https://mirrors.tuna.tsinghua.edu.cn/msys2/distrib/x86_64/
```

装到 **`D:\msys64`**。装完把弹出的终端关掉，后面全部从外部脚本驱动。

### 2.2 换镜像（两个坑，别写错）

`/etc/pacman.d/mirrorlist.msys` 用 `$arch`：

```
Server = https://mirrors.tuna.tsinghua.edu.cn/msys2/msys/$arch/
Server = https://mirrors.ustc.edu.cn/msys2/msys/$arch/
Server = https://mirror.msys2.org/msys/$arch/
```

`/etc/pacman.d/mirrorlist.mingw` 用 **`$repo`**（写成 `$arch` 会让
ucrt64/clang64 全部 404，这是第一次踩的坑）：

```
Server = https://mirrors.tuna.tsinghua.edu.cn/msys2/mingw/$repo/
Server = https://mirrors.ustc.edu.cn/msys2/mingw/$repo/
Server = https://mirror.msys2.org/mingw/$repo/
```

再把 `/etc/pacman.conf` 里的 `[mingw32]`、`[mingw64]` 两个仓库段整段注释掉。
mpv-winbuild-cmake 官方要求"不要从 mingw 仓库装任何包"，混进去会链接到
另一套运行时，编出来的 exe 直接崩。

### 2.3 装工具链

```bash
pacman -Syu --noconfirm
pacman -S --needed --noconfirm \
  base-devel cmake gcc yasm nasm git mercurial subversion gyp tar \
  gmp-devel mpc-devel mpfr-devel python zlib-devel unzip zip p7zip meson \
  re2c ninja
```

87 个包，约 700 MB。`ragel` / `rst2pdf` / `libjpeg` 官方 README 里提到，但它们只在
mingw 仓库、且只有编文档时才用，**先跳过**，真报错再补。

### 2.4 拉构建脚本

```bash
git clone --depth 1 https://github.com/shinchiro/mpv-winbuild-cmake /d/mpvbuild/mpv-winbuild-cmake
```

### 2.5 配置 + 下载 + 编工具链

**必须显式 `export MSYSTEM=MSYS`**。从 Git Bash 里调 `msys64\usr\bin\bash.exe`
时会继承外层的 `MSYSTEM=MINGW64`，meson 会报
*"This python3 seems to be msys/python... you are in a MinGW environment"* 直接罢工。

```bash
export MSYSTEM=MSYS
export http_proxy=http://127.0.0.1:10808      # 按自己的代理改
export https_proxy=$http_proxy

cd /d/mpvbuild
cmake -DTARGET_ARCH=x86_64-w64-mingw32 \
      -DGCC_ARCH=x86-64-v3 \
      -DSINGLE_SOURCE_LOCATION=/d/mpvbuild/packages \
      -DRUSTUP_LOCATION=/d/mpvbuild/rustup \
      -G Ninja -B build64 -S mpv-winbuild-cmake

cd build64
ninja download      # 下 180 个源码包, 约 1.5 GB, 走代理 10~30 分钟
ninja gcc           # 编交叉工具链 + rustup, 20~40 分钟, 一辈子只跑一次
```

第一次 `ninja download` 之前最好把 `packages/mpv.cmake` 的补丁步骤装好（见第 3 节），
否则 mpv 源码已经解出来了，补丁要手动打一次。

---

## 三、升级 mpv 时怎么做（**半年后照这一段抄**）

### 3.1 装好补丁步骤（只需做一次）

把 `bassmax.patch` 复制到构建仓库的 **`packages/`** 目录（这个是坑：
`PATCH_COMMAND` 里的 `${CMAKE_CURRENT_SOURCE_DIR}` 指 `packages/`，不是仓库根）：

```bash
cp /d/MyMPC_CG_x64/bassmax/bassmax_filter/bassmax.patch \
   /d/mpvbuild/mpv-winbuild-cmake/packages/
```

在 `packages/mpv.cmake` 的 `UPDATE_COMMAND ""` 那行后面插一行：

```cmake
    PATCH_COMMAND ${EXEC} bash -c "patch -p1 -N --no-backup-if-mismatch -i ${CMAKE_CURRENT_SOURCE_DIR}/bassmax.patch || true"
```

`|| true` 是有意的：补丁已经打过时 `patch -N` 会返回 1，不能让构建停下来。

### 3.2 更新并重编

```bash
export MSYSTEM=MSYS
export http_proxy=http://127.0.0.1:10808 https_proxy=http://127.0.0.1:10808
cd /d/mpvbuild/build64

# 让 mpv 源码重新拉一遍(会触发 PATCH_COMMAND)
rm -rf ../packages/mpv
ninja mpv
```

`ninja mpv` 在工具链已就绪的情况下是 **纯 mpv 编译，10~20 分钟**；
依赖没变的话不会重编 ffmpeg / libplacebo。

### 3.3 产物在哪

```
D:\mpvbuild\build64\install\bin\mpv.exe          ← 本体(带 BassMax)
D:\mpvbuild\build64\install\bin\libmpv-2.dll
D:\mpvbuild\build64\mpv-x86_64-v3-<日期>\        ← 打包好的完整一份
```

### 3.4 换成新的

```bash
cp /d/mpvbuild/build64/install/bin/mpv.exe \
   "/c/Users/Administrator/MyMPC/MediaPlayer/mpv/mpv.exe"
```

`portable_config` 不用动。旧 exe 先备份成 `mpv.exe.old` 再覆盖。

---

## 四、补丁失败怎么手工改

mpv 升版后如果 `apply.sh` 报冲突，把这三个文件直接塞进源码树：

```
audio/filter/af_bassmax.c
audio/filter/bassmax_core_c.cpp
audio/filter/bassmax_core.hpp
```

然后手工改三处（都只有一两行，注入点基本不会变）：

**1. `meson.build` 顶部** —— 加 C++ 语言支持（`bassmax_core.hpp` 是 C++）：

```meson
project('mpv',
        'c',
        'cpp',          # ← 加这一行
```

**2. `meson.build` 的 `sources = files(` 里**，`audio/filter/af_scaletempo2_internals.c` 之后：

```meson
    'audio/filter/af_bassmax.c',
    'audio/filter/bassmax_core_c.cpp',
```

**3. `filters/user_filters.h` / `.c`** —— 注册：

```c
extern const struct mp_user_filter_entry af_bassmax;      // .h, 放在 af_drop 后面
```

```c
const struct mp_user_filter_entry *af_list[] = {
    ...
    &af_drop,
    &af_bassmax,        // ← 加这一行
};
```

改完重新生成补丁，下次就不用手工了：

```bash
cd /d/mpvbuild/packages/mpv
git add -N audio/filter/af_bassmax.c audio/filter/bassmax_core_c.cpp audio/filter/bassmax_core.hpp
git diff -- meson.build filters/user_filters.c filters/user_filters.h \
            audio/filter/af_bassmax.c audio/filter/bassmax_core_c.cpp \
            audio/filter/bassmax_core.hpp > /d/mpvbuild/bassmax.patch
```

---

## 五、怎么用

```bash
mpv.exe --af=bassmax                      # 参数跟随注册表 HKCU\Software\BassMax
mpv.exe --af=bassmax=drive=1:bass=6       # 临时覆盖
```

写进 `mpv.conf` 就全局生效（和 `v` 互不影响，af 是音频滤镜）：

```
af=bassmax
```

运行时可开关：`cycle af` 或者在右键菜单「音频 → BassMax 低音增强」里点。

### 参数

| 参数 | 默认 | 说明 |
|---|---|---|
| `drive` | 跟随注册表 | 驱动 0..1，0 = 整条链旁路（逐样本不变） |
| `bass` | 跟随注册表 | 低音旋钮 dB，-12..+12（100 Hz 低架） |
| `treble` | 跟随注册表 | 高音旋钮 dB，-12..+12（9 kHz 高架，不参与压缩） |
| `preset` | 跟随注册表 | EQ 风格 0..5：标准/古典/俱乐部/流行/爵士/摇滚 |
| `enabled` | `auto` | `auto` 跟随注册表；`yes`/`no` 强制 |
| `poll` | `yes` | 每 200 ms 读一次注册表，托盘里改完立刻生效 |

「跟随注册表」的意思是：命令行不给值（默认 `-1000`）就去读
`HKCU\Software\BassMax` 的 `Bass` / `Treble` / `Drive` / `Preset` / `Enabled`，
和 DirectShow 滤镜、托盘图标、`bassmax_relay.exe` 读的是同一套值。
键不存在时用内置默认：低音 +2、高音 +2、驱动 100%、爵士。

### 一个必须知道的取舍

BassMax 是立体声算法，滤镜用 `mp_autoconvert` **强制把输入转成
interleaved float 立体声**。所以 5.1 素材会被下混成 2.0 再处理。
想保留多声道就不要用这个滤镜（中继方案靠 VB-Cable 天然 2 声道，同样会下混）。

---

## 六、验证清单（编完先跑这一串）

```bash
# 1. 滤镜注册成功?
mpv.exe --af=help 2>&1 | grep -i bassmax

# 2. 播一段, 看参数有没有下发
mpv.exe -v --af=bassmax test.wav 2>&1 | grep -i "bassmax"

# 3. 听感对比: 同一段把 af 切掉
mpv.exe --af=bassmax test.wav          # 有增强
mpv.exe test.wav                       # 无增强
```

日志里应该能看到：

```
[cplayer] afmt: 96000 Hz stereo float (2ch) -> ...
[af_bassmax] drive=1.00 bass=+2.0dB treble=+2.0dB preset=4 sr=96000
```

如果 `--af=help` 里没有 bassmax，说明 meson 那两行没生效 —— 重新
`meson setup --reconfigure`（或直接删掉 `build64/mpv-prefix` 重来）。

---

## 七、踩过的坑

1. **`$repo` 不是 `$arch`**：`mirrorlist.mingw` 写 `$arch` → ucrt64/clang64 全 404。
2. **`MSYSTEM` 被外层污染（两处都要命，不只是 meson）**：从 Git Bash 调
   `msys64\usr\bin\bash.exe` 会继承 `MSYSTEM=MINGW64`。

   - 后果一：meson 报 *"you are in a MinGW environment"* 直接拒绝运行。
   - 后果二（更隐蔽）：`config.guess` 看到 `uname -s` 是 `MINGW64_NT-10.0-…`，
     把**宿主**判成 `x86_64-w64-mingw32`，于是 binutils 的 libiberty 走
     `pex-win32.c` 分支，用 MSYS 的 gcc 去编需要 `_open` / `_O_RDONLY` /
     `_pipe` 的代码 —— 全 undeclared，构建在 `all-libiberty` 挂掉。

   **只在命令里 `export MSYSTEM=MSYS` 不够可靠**（我们实测有一次没传下去）。
   稳的写法是把变量设在 bash **进程启动时**：

   ```bash
   MSYSTEM=MSYS /d/msys64/usr/bin/bash.exe -lc 'cd /d/mpvbuild/build64 && ninja gcc'
   ```

   验证是否生效：`grep "system type" .../gcc-binutils-configure-out.log`
   应该是 `x86_64-pc-cygwin`（MSYS 本身就是 cygwin 派生）；如果是
   `x86_64-w64-mingw32` 就一定会在 libiberty 炸。
3. **别把 C++ 头塞进 C 滤镜**：mpv 的 C 头里有 `new`、`this` 之类的成员名，
   g++ 编会把它们当关键字。所以中间隔一层 `bassmax_core_c.cpp`，滤镜侧只看到
   一个 `void*`。
4. **`meson.build` 要同时声明 `'cpp'`**：只在 sources 里加 `.cpp` 而不改
   `project()`，meson 会报 "No C++ compiler found"。
5. **`patch -N` 重复打会返回 1**：构建脚本里必须 `|| true`，否则第二次
   configure 就"失败"了。
6. **`bassmax_core.hpp` 用 double 存双二阶状态**：改采样率（96k/44.1k）时
   `setParams` 必须重算系数，滤镜里用「参数指纹 + 采样率」判断是否重建，
   否则切换音轨会失真。
7. **`install/` 里的残留会让下一次构建直接失败**：`gcc-binutils` 有个
   `basedirs` 步骤要建 `install/mingw` → `install/x86_64-w64-mingw32` 和
   `install/x86_64-w64-mingw32/lib64` → `lib` 两个目录符号链接。本机
   `cmake -E create_symlink` 对**目录**是回退成「复制一份空目录」的，
   于是这两处变成真目录；下次再跑就报

   ```
   failed to create symbolic link '.../install/mingw' because existing path
   cannot be removed: Is a directory
   ```

   处理办法（每次都管用）：

   ```bash
   rm -rf /d/mpvbuild/build64/install
   ```

   这两个别名目录在框架里除了 `basedirs` 自己之外没人引用
   （`MINGW_INSTALL_PREFIX` 真正指的是 `install/x86_64-w64-mingw32`），
   所以是复制还是链接对结果没影响。

8. **别用 `timeout` 掐 `rm -rf` 大目录**：清理 `gcc-binutils-prefix`（约 950 MB）
   时被 SIGTERM 打断会留下半删除状态的树，后续报的错看着毫不相干。

---

## 八、和中继方案的关系

两条路都保留，互不干扰：

| | 中继（bassmax_relay.exe） | 原生滤镜（本文） |
|---|---|---|
| 延迟 | ≈90 ms，要 `audio-delay` 抵 | 0 |
| 虚拟声卡 | 必须（VB-Cable） | 不需要 |
| 麦克风图标 | 亮 | 不亮 |
| 抢录音设备 | 会 | 不会 |
| 多声道 | 下混 2ch | 下混 2ch |

装好原生滤镜后，`portable_config/bassmax.conf` 那套 `audio-device=CABLE Input`
就可以整个关掉：把 `mpv.conf` 里的 `include=~~/bassmax.conf` 注释掉，
再在 `mpv.conf` 里加 `af=bassmax`。想回退就把这两行换回来。

---

## 九、2026-11-11 实际构建记录（照这个复现）

首次完整构建约 3 小时（含下载）。产物在
`/d/mpvbuild/build64/mpv-x86_64-v3-<日期>-git-<hash>/`。

### 9.1 先一次性装齐这些 MSYS2 包

```bash
pacman -S --needed texinfo autoconf automake libtool m4 \
                    gettext gettext-devel gperf python-jinja
```

| 包 | 不装会怎样 |
|---|---|
| `texinfo` | binutils `doc/bfd.info 错误 127` |
| `autoconf/automake/libtool/m4` | crt 的 `autoreconf` 退出 127 |
| `gettext(-devel)` | xz `autopoint: archive.dir.tar.xz not found` |
| `gperf` | fontconfig 交叉编译时自建 gperf 子项目，宿主 gcc 16 默认 C23 直接 `too many arguments to strncmp` |
| `python-jinja` | libplacebo `ModuleNotFoundError: No module named 'jinja2'` |

### 9.2 目录上必须手工补的两个 junction

`rm -rf build64/install` 之后不会被自动重建：

```
install\mingw   -> install\x86_64-w64-mingw32
install\include -> install\x86_64-w64-mingw32\include
```

前者缺失时 gcc 报 `BUILD_SYSTEM_HEADER_DIR ... does not exist`；
后者缺失时 crt 找不到 `direct.h`（它用 `--with-sysroot` 推出 `-Iinstall/include`）。

> `cmake -E create_symlink` 在这台机器没有符号链接权限时会**退化成复制目录**，
> 看着"链接建好了"，其实是副本，后面库装进真目录它就过期。
> 一律用 ntfs junction（`New-Item -ItemType Junction`）。

`packages/shaderc/third_party/{glslang,spirv-headers,spirv-tools}` 同理：
shaderc 的 symlink 步骤报 `existing path cannot be removed: Is a directory`，
删目录改 junction 后 touch 对应 stamp 即可。

### 9.3 生成脚本里的坑

1. **`MAKEJOBS` 改了不生效**：`set(MAKEJOBS ${CPU_COUNT} CACHE ...)`，已生成的
   `*-build-.cmake` 里写死 `make -j24`。必须重跑
   `cmake -S ... -B build64 -G Ninja -DMAKEJOBS=4` 才会重写。
   降到 4 是为了躲 MSYS2 的 `fork: Resource temporarily unavailable`。
2. **`ninja -C <BINARY_DIR>` 不带 `-j`**：包内 ninja 按 24 核开满，同样触发 fork 崩。
   已全局改成 `ninja -j${MAKEJOBS} -C <BINARY_DIR>`（62 个包）。
3. **cargo 链接器路径**：`cargo_config.in` 用 `${CMAKE_INSTALL_PREFIX}`（MSYS 的 `/d/...`），
   rustc 会解析成 `D:/d/...`。改成 `cygpath -m` 得到的 `WIN_INSTALL_PREFIX`，
   并指向 `cross-g++.exe`（`x86_64-w64-mingw32-g++` 是无扩展名硬链接，Windows 不能直接 exec）。
4. **没有 `libgcc_eh.a`**：x86_64 + SEH 下 gcc 不生成它，但 Rust 无条件 `-lgcc_eh`。
   手工补一个带桩符号的归档（空归档不算数，ld 会说 `cannot find`）：

   ```bash
   printf 'int __gcc_eh_stub;\n' > /tmp/eh.c
   cross-gcc -c /tmp/eh.c -o /tmp/eh.o
   cross-ar crs .../lib/gcc/x86_64-w64-mingw32/14.4.0/libgcc_eh.a /tmp/eh.o
   ```

### 9.4 各包的具体改动

| 包 | 改动 | 原因 |
|---|---|---|
| `libvpl` | `git am --3way` → `git apply \|\| true` | 补丁首行 sha1 全 0，且上游已自带同等修复 |
| `ngtcp2` | 从包列表与 curl 依赖里删掉 | 要求 BoringSSL 式 QUIC API，OpenSSL 4.1 没有 |
| `curl` | `USE_NGHTTP3/NGTCP2/ECH/PROXY_HTTP3` 全关 | 同上 |
| `curl` | `lib/vtls/openssl.c` 里 `ASN1_STRING_get_length` 强制走兼容封装 | 版本号 ≥4.1 但该 API 不存在 |
| `ffmpeg` | `--enable-cuda-llvm` → `--disable-cuda-llvm` | 需要 clang 的 CUDA，工具链是 gcc；nvdec/nvenc 不受影响 |
| `mpv` | `-Dpdf-build=disabled` | 否则 meson 要求 `rst2pdf` |
| `mpv` | 打包的 fonts.conf / manual.pdf 拷贝改用 `packages/mpv-copy-extra.sh` | `cmake -E copy` 遇到已存在文件直接失败；`bash -c` 带空格会被拆成多个参数 |

### 9.5 git 相关

- 未配 `user.name/email` 时 `git am` 直接失败，用环境变量传，不必改全局配置：

  ```bash
  export GIT_AUTHOR_NAME=mpvbuild GIT_AUTHOR_EMAIL=mpvbuild@localhost
  export GIT_COMMITTER_NAME=mpvbuild GIT_COMMITTER_EMAIL=mpvbuild@localhost
  ```
- GitHub 克隆经常 `RPC failed / fetch-pack unexpected disconnect`，
  用 `GIT_CONFIG_COUNT` 走 HTTP/1.1 + 本地代理：

  ```bash
  export GIT_CONFIG_COUNT=2 \
         GIT_CONFIG_KEY_0=http.version GIT_CONFIG_VALUE_0=HTTP/1.1 \
         GIT_CONFIG_KEY_1=http.proxy   GIT_CONFIG_VALUE_1=http://127.0.0.1:10808
  ```
- 克隆坏掉的仓库会报 `your current branch appears to be broken`；
  目录被占用时删除/重命名都会失败，先结束残留 `git.exe`。

### 9.6 最终命令与验收

```bash
MSYSTEM=MSYS /d/msys64/usr/bin/bash.exe -lc '
  export GIT_AUTHOR_NAME=mpvbuild GIT_AUTHOR_EMAIL=mpvbuild@localhost
  export GIT_COMMITTER_NAME=mpvbuild GIT_COMMITTER_EMAIL=mpvbuild@localhost
  cd /d/mpvbuild/build64 && ninja -j6 mpv'
```

```bash
./mpv.exe --version | head -1
./mpv.exe --af=help | grep bassmax
#   bassmax   BassMax bass enhancement (drive / EQ presets)

./mpv.exe "av://lavfi:sine=frequency=60:sample_rate=48000" \
          --no-video --ao=null --af=bassmax --length=2 -v
#   [bassmax] drive=1.00 bass=+2.0dB treble=+2.0dB preset=4 sr=48000
```

### 9.7 已部署到 MyMPC 的形态

```
MyMPC\MediaPlayer\mpv\mpv.exe            新构建（140 MB, 未 strip）
MyMPC\MediaPlayer\mpv\mpv.exe.relay-bak  旧 exe（中继方案，可回退）
portable_config\bassmax.conf             af=bassmax
portable_config\bassmax.conf.relay-bak   旧中继配置
portable_config\bassmax_relay\bassmax-relay.lua.disabled
input.conf                               Ctrl+b -> af toggle bassmax
```

`scripts/` 目录下不能留着 `.disabled` 后缀的 lua —— mpv 会把 scripts 里所有文件
都当脚本加载，报 `Can't load unknown script`，所以挪到了 `bassmax_relay/`。

---

## 十、2026-11-11 夜间事故：新版 mpv 一播放就闪退（0xc0000005）

### 症状

`--version`、`--af=help`、空转全都正常，**只要真正播放**（哪怕 `--no-config
--ao=null --no-video` 放一个 wav）立刻 0xc0000005 崩溃。旧版 mpv.exe 同配置正常。

### 定位过程（都是可复现的，下次照做）

1. 事件查看器 → `Application` → 事件 ID 1000，拿到「错误偏移量」，例如 `0x90cdd`。
2. 构建树里有 `mpv.debug`（`mpv_add_debuglink` 生成，36 万符号），用 RVA+VMA 反查：

   ```bash
   addr2line -f -C -i -e mpv.debug 0x140090cdd
   #   reinit_audio_filters_and_output
   #   .../player/audio.c:448
   ```

3. 反汇编崩溃指令（注意 `mpv.debug` 只有调试段，要用 strip 过的 exe 反汇编）：

   ```bash
   objdump -d --start-address=0x140090cd0 --stop-address=0x140090ce0 mpv.exe
   #   140090cdd: c5 fd 7f 44 24 50   vmovdqa %ymm0,0x50(%rsp)
   ```

4. 看函数序言：`8×push` + `sub $0x3f8` —— 栈只保证 **16 字节**对齐，
   而 `vmovdqa` 要求 **32 字节**，且 `0x50` 相对 16 字节对齐帧正好偏 16。
   → 一执行就 #GP，Windows 报成访问违规。

### 根因

本机交叉工具链的 gcc 默认 `-march=x86-64-v3`（由 `-DGCC_ARCH=x86-64-v3`
烤进编译器默认值），在 **Win64 目标上 `-mpreferred-stack-boundary` 最大只能到 4
（16 字节）**，但 32 字节向量的栈槽仍然用了对齐版 `vmovdqa`。这是编译器层面的
栈对齐误判，不是 mpv/滤镜/LTO 的问题：

- 关 `-Db_lto=false` → 仍崩（排除了 LTO）
- 关 `-Dsubrandr` → 仍崩（排除了 Rust 字幕库）
- `-mpreferred-stack-boundary=4 -mincoming-stack-boundary=4` → **无效**，
  目标文件里照样是 `vmovdqa %ymm0,0x50(%rsp)`
- `-mpreferred-stack-boundary=5` → 直接被拒：`is not between 3 and 4`

用 ASan 之外的手段统计隐患面（`objdump -d` 抓 `vmovdqa %ymmN,off(%rsp)`）：

| 库 | 命中数 |
|---|---|
| libavcodec.a | 215 |
| libplacebo.a | 205 |
| libswscale.a | 42 |
| libavfilter.a | 26 |

### 处置

给 `ffmpeg` / `libplacebo` / `mpv` 三个包加 `-march=x86-64-v2`（SSE4.2，无 ymm），
其余依赖不动：

```cmake
# packages/ffmpeg.cmake
--extra-cflags='-Wno-error=int-conversion -march=x86-64-v2'
# packages/libplacebo.cmake
-Dc_args=-march=x86-64-v2
-Dcpp_args=-march=x86-64-v2
# packages/mpv.cmake
-Dc_args='-Wno-error=int-conversion -march=x86-64-v2'
-Dcpp_args=-march=x86-64-v2
```

验证：`audio.c` 重编后对齐 ymm 栈写入 **2 → 0**；成品 4K 视频 3 连跑、音频 2 连跑
全部 exit 0。

代价：这三个库不再走 AVX2（SSE4.2 上限）。要恢复 AVX2 得换一台能编出正常 prologue
的工具链（上游 README 推荐 **Linux / WSL**，MSYS2 只是「能编但更慢」）。

### 附带发现：源码补丁会被 update 步骤 reset

`mpv-*` 的 stamp 被删掉后重跑，`force_rebuild_git` 会把源码树 `git reset --hard`，
**`bassmax.patch` 打进去的改动全丢**，编出来的 exe 没有 `bassmax` 滤镜
（表现为 `Option af: 'bassmax' isn't supported`）。

所以 `packages/mpv.cmake` 里保留着：

```cmake
PATCH_COMMAND ${EXEC} bash -c "patch -p1 -N --no-backup-if-mismatch -i ${CMAKE_CURRENT_SOURCE_DIR}/bassmax.patch || true"
```

补丁文件必须在 `mpv-winbuild-cmake/packages/bassmax.patch`（41 KB）。
重建完先跑 `mpv.exe --af=help | grep bassmax` 确认，再谈播放测试。

### 一个打包坑

`mv packages/mpv-package ../mpv-x86_64-v3-<日期>` 这步在目标目录已存在时会失败，
失败后 `mpv-package` 已经被塞进目标目录里，下次再跑就报
`cannot stat 'packages/mpv-package'`。清理时要把
`build64/mpv-x86_64-v3-*/mpv-package` 这个嵌套目录一起删掉。
