# bassmax_relay — 给 mpv 用的 BassMax 中继

`bassmax_relay.exe`（306,688 字节 ≈ 300 KB，`/MT` 静态链接，无 VC 运行库依赖）

## 为什么需要这个东西

mpv **没有任何外部音频 DSP 的挂载点**。这不是"没找到正确做法"，是查证过的结论：

| 可能的接法 | 实测结果 |
|---|---|
| `--af=lavfi=[ladspa]` 加载外部 LADSPA 插件 | `No such filter: 'ladspa'` —— 本机构建未编入 |
| `--af=lavfi=[lv2]` | 同上，未编入 |
| 换掉 `OpenAL32.dll` 做代理 | mpv.exe 导入表里**没有** OPENAL32.dll，openal AO 是静态链接进去的 |
| `--ao=pcm` 写命名管道，外部接力 | mpv 的 pcm AO 是 **untimed**（实测 30 秒音频 164 ms 写完），mpv 会关掉 A/V 同步 |
| 自己编 mpv 加一个 `af=bassmax` | 唯一"干净"的做法，需要 MSYS2 + mingw + 全套依赖，且要替换现有 shinchiro 构建 |

四个 AO（wasapi / openal / null / pcm）全部静态链接，连换 DLL 的机会都没有。
所以唯一能落地的位置是**设备层**：

```
mpv --audio-device=wasapi/{CABLE Input}
        │
        ▼
   VB-Audio Virtual Cable          （虚拟线缆，声卡驱动层）
        │
        ▼
   bassmax_relay.exe               ◄── 本程序
   采集 CABLE Output → bassmax::Core → 渲染到默认播放设备
        │
        ▼
   扬声器 (Realtek USB Audio)
```

关键点：mpv 面对的仍然是一个**真实的 WASAPI 端点**，时钟是真的。所以 A/V 同步、
拖动进度、变速、循环全部正常，代价只是一段固定延迟（用 mpv 的 `audio-delay` 抵消）。

## 用法

```bat
bassmax_relay.exe                    :: 默认: 采 CABLE Output -> 默认播放设备
bassmax_relay.exe --list             :: 列出所有端点 (含 device id)
bassmax_relay.exe --selftest         :: 只跑 DSP 自检, 不碰设备
bassmax_relay.exe --capture "CABLE Output" --render "扬声器"
bassmax_relay.exe --dump out.wav     :: 把处理后音频另存, 便于离线比对
bassmax_relay.exe --ring 60          :: 环形缓冲目标深度 (ms), 默认 40
bassmax_relay.exe --idle 180         :: 静音多久自动退出, 0 = 常驻
bassmax_relay.exe --detach           :: 断开控制台 (被 mpv/脚本拉起时用)
bassmax_relay.exe -v                 :: 日志同时打到控制台
```

参数（低音 / 高音 / 驱动 / 预设 / 总开关）**与 DirectShow 滤镜共用**
`HKCU\Software\BassMax`，播放中改，500 ms 内生效。`Enabled=0` 时本进程纯透传，
不会把声音弄没，只是多一段延迟。

## 在 mpv 里怎么接

`MyMPC\MediaPlayer\mpv\portable_config` 下已配好：

| 文件 | 作用 |
|---|---|
| `bassmax.conf` | `audio-device` 兜底指向线缆、`audio-delay=-0.09`、`audio-channels=auto` |
| `scripts/bassmax-relay.lua` | 按描述解析端点、守护中继进程；`Ctrl+b` 实时切换；`Ctrl+←/→` 调音画偏移 |
| `script-opts/bassmax-relay.conf` | 上面那个脚本的可调参数（exe 路径、端点描述、force） |
| `bassmax_relay/bassmax_relay.exe` | 本程序 |

`mpv.conf` 里通过 `include=~~/bassmax.conf` 引入，位置在 `audio.conf` 之后。

> **`audio-channels` 必须是 `auto`，不能是 `auto-safe`。**
> `audio.conf` 的 mode 0 写的是 `auto-safe`，那个值在 VB-Cable 端点上会让 WASAPI AO
> 初始化失败，而 mpv 的反应是**静默丢掉整条音轨**（`aid` 停在 `auto`，没有声音也没有
> 报错，`audio-out-params` 不可用）。实测对比：`auto-safe` → 无声；`auto` →
> `96000 Hz stereo float`。所以 `bassmax.conf` 里显式覆盖成 `auto`。
> 代价是 `audio.conf` 的 mode 1/2 在中继路径下失效 —— 但 VB-Cable 本身就是 2 声道设备，
> 那两个模式在这条路上本来就没有意义。

### 端点解析不再依赖写死的 GUID

`audio-device` 用 GUID 写死有个隐蔽的坏处：换线缆之后**旧 GUID 可能依然存在**
（比如你还留着一对录音用的 CABLE），此时"设备不存在才纠正"的逻辑不会触发，
声音就静悄悄地送进了错的那条。所以现在的规则是：

- `script-opts/bassmax-relay.conf` 里 `cable=CABLE Input` 写**描述片段**，
  脚本启动时按它匹配设备；也能写 `wasapi/{GUID}`（存在时优先认，失效自动回退）。
- `force=yes` 让脚本在启动时**无条件**把 `audio-device` 改到解析结果，
  不再依赖 `bassmax.conf` 里那行兜底值。
- 采集端（中继的 `--capture`）由发送端描述把 `Input` 换成 `Output` 推导，
  不写也能对上；命名不规则时用 `capdevice=` 显式指定。

换成专用线缆只需要改一个词：`cable=CABLE-A Input`（其余自动跟随）。

### 线缆：给 mpv 单独一路，别和录音共用

同一对线缆是两个方向互相污染的：

| 方向 | 后果 |
|---|---|
| mpv 写入 `CABLE Input` | 你从 `CABLE Output` 录到的东西里混进片子声音 |
| 别人往 `CABLE Input` 送素材 | 中继当成"该播的声音"，过 BassMax 从扬声器放出来，可能啸叫 |
| 你的录音工具用**独占模式** | 打不开——中继以共享模式先占着这条线 |

所以推荐 **VB-CABLE A+B**（同一家驱动，新增独立的 `CABLE-A`/`CABLE-B` 两对，
不碰现有 CABLE）；它是 donationware，要捐款拿下载链接。免费替代是 **VoiceMeeter**，
但它必须常驻运行才有声，等于给音频链多加一个依赖。

> 中继的渲染端默认是**系统默认播放设备**，不是写死的扬声器。本机上它就是
> `27G7K-Ultra (NVIDIA High Definition Audio)`（HDMI 那一路）。要钉死就加
> `--render "扬声器"`（描述片段）到 `args=`。

## 五个坑（都已踩过并修掉）

### 1. 采集端挂 `AUTOCONVERTPCM` 会少 9% 的帧

本机 VB-Cable 的设备格式是 **96000 Hz**，真实播放设备是 48000 Hz。第一版让采集端
用 `AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM` 由引擎做 96k→48k，结果：

| 测试 | 墙钟 | 采到的音频 |
|---|---|---|
| 空载 30.7 s | 30.7 s | **28 s** |
| 播放 112 s | 112 s | **102 s** |

少的那 9% 在渲染端被"补静音"掩盖，听感是持续轻微断续。**渲染端做同样的换算没有这个
问题**，所以现在：采集端一律用设备原生格式（96k），转换交给渲染端（请求 96k +
`AUTOCONVERTPCM`）。修完 31 s 墙钟采到 31 s 音频，`ins`/`drop`/`underrun` 全 0。

### 2. 环形缓冲的"满/空"判断

```cpp
size_t freeF = ((cap_ - w + r) % cap_) / 2;   // 错: 环空时算出 0, 永久推不进去
size_t used  = (w >= r) ? (w - r) : (cap_ - r + w);   // 对
size_t freeF = (cap_ - used) / 2;
```
第一版写成上面那行，现象是采集端有数据、渲染端一路补静音、`ring` 恒为 0。

### 3. `setvbuf(f, nullptr, _IOLBF, 0)` 会让进程静默秒退

MSVC 的 CRT 把 `_IOLBF` + `size=0` 判为无效参数 → `_invalid_parameter` → `__fastfail`，
进程退出码 `0xC0000409`，没有任何错误输出（连日志文件都已经创建好了但为空）。
日志改成每行显式 `fflush`，不用 `setvbuf`。

### 4. 从 mpv 里拉起常驻进程，不能用同步的 `subprocess`

mpv 的 `subprocess` 命令是**同步**的：`mp.command_native` 会一直阻塞到子进程退出。
中继用 `--idle 0` 是常驻不退出的，于是脚本在加载阶段就把 mpv 卡死——现象是脚本自己的
`msg` 打完就再没下文，没有 `AO:`、没有 `A:` 进度、也没有任何报错。

这个坑很容易误判，因为**中继已经在跑的时候一切正常**：新启动的实例撞上
`Local\BassMaxRelayInstance` 互斥量后立刻返回，同步调用瞬间就结束了。所以"手动先开中继
再放片子"永远测不出来，只有冷启动（mpv 自己拉）才复现。

修法是换异步 + 让子进程扔掉控制台：

```lua
mp.command_native_async({
    name = "subprocess", args = args,
    playback_only = false,        -- 不随播放结束被杀
    capture_stdout = false,       -- 常驻进程的输出没有意义, 别让 mpv 攒在内存里
    capture_stderr = false,
}, function(success, res, err) ... end)
```

同时 exe 加了 `--detach`：把继承来的 stdin/stdout/stderr 全部 `freopen` 到 `NUL`。
**这一半是给调用方兜底的**：Windows 下子进程会继承父进程的标准句柄，常驻子进程只要
活着，父进程那根管道的写端就不关，于是 `timeout mpv ... | cat`、`$(mpv ...)` 这类
写法会等不到 EOF 而挂住（mpv 早退出了，shell 还在等）。实测加 `--detach` 后
`timeout 10 mpv --loop-file=inf | cat` 准时 10 s 返回；不加则会一直挂着。

> 两个改动是独立的：Lua 的异步解决 mpv 自己被阻塞，`--detach` 解决调用方管道不 EOF。

### 5. `printf` 里的 `%ls` 会吞掉整行

默认 `"C"` locale 下 printf/vsnprintf 的 `%ls` 无法把中文转成多字节，MSVC 的处理是
**整个调用返回 −1 且一个字节都不输出**——不是输出乱码，是整行凭空消失。
现象：`--list` 的 `== 输出 (播放) ==` 只剩 `==`，日志里
`采集: %ls | 渲染: %ls | ring=%dms idle=%ds` 那行变成空行。

```cpp
setlocale(LC_ALL, ".UTF-8");   // wmain 第一句, 之后 %ls 全都正常 (UTF-8 控制台)
```

`PrintW()` 那种手工 `WideCharToMultiByte(CP_UTF8)` 不受影响，两条路可以并存。

## 稳定性实测

440 Hz 正弦、96k 采集 → 96k 渲染、`--idle 0`、连续播放：

| 指标 | 值 |
|---|---|
| 时长 / 采集 | 41 s 入 / 41 s 出（10 s 心跳比对） |
| underrun / drop / 补静音 | 0 / 0 / 0 |
| ring 水位 | 3522 帧（36.7 ms），全程不动 |
| 峰入 → 峰出 | 0.244 → 0.406（DSP 生效） |
| 实时性 | 30 s 文件播放耗时 30.1 s |

DSP 输出与 `bassmax_cli` 参考实现对照（同一源、同一参数）：

| | 中继 | CLI |
|---|---|---|
| 稳态 RMS | −10.65 dBFS | −10.67 dBFS |
| 峰值 | 0.406 | 0.4061 |

> **开头 20 ms 会冲到限幅天花板（0.978）**，这是 BassMax 算法本身的冷启动行为，不是
> 中继引入的：静音期间向上压缩的增益被推到最大，声音一起来就先过冲一下，然后被限幅器
> 压住。用 CLI 处理"4 秒静音 + 音调"得到同样的 0.975 峰值，可以复现。

### 冷启动 + 跨循环边界（脚本自启中继，`--loop-file=inf`）

测试信号是 220 Hz + 440 Hz 混合（理论峰值 0.1985），30 s 文件循环播放 41 s：

| 指标 | 值 |
|---|---|
| 中继启动耗时（mpv 拉起 → 首帧到达） | 290 ms |
| 采集 / 播放 | 41 s 入 / 41 s 出 |
| underrun / drop | 0 / 0 |
| ring 水位 | 1730 帧（18 ms），过循环边界后不变 |
| 峰入 → 峰出 | 0.199 → 0.572（+9.1 dB；理论峰值 0.1985 说明采集端样本级正确） |
| 30 s 文件自然播放 | 耗时 30 s，exit 0 |
| `timeout 10 mpv --loop-file=inf \| cat` | 10 s 准时返回（不再挂管道） |

跨循环边界那一次关键：mpv 在 seek/loop 时会冲刷 AO 缓冲，`underrun` 仍为 0，说明
中继的 ring 深度（40 ms）足以吸收这一下。

## 构建

```bash
cd bassmax_relay
bash build.sh      # MSVC 2022+ / Windows SDK 10；/MT 静态链接
# 产物: dist/bassmax_relay.exe
```

`build.sh` 每次会从 `../bassmax_core.hpp` 和 `../bassmax_dshow/` 同步 DSP 核心与参数存储，
保证三个形态永远是同一份 DSP。源码分工：

| 文件 | 内容 |
|---|---|
| `bassmax_relay.cpp` | WASAPI 采集/渲染、环形缓冲、漂移修正、格式转换、自检 |
| `bassmax_settings.cpp/.h` | 注册表参数（与 DirectShow 版共用同一份，含热加载） |
| `bassmax_core.hpp` | DSP 核心（构建时同步过来，勿在此目录直接改） |

## 已知限制

- **只支持立体声**：VB-Cable 是 2 声道设备，多声道内容由 mpv 先下混（与 BassMax
  设计目标一致，见主 README 的「多声道素材」）。
- **与 `audio-spdif` 直通互斥**：比特流不是 PCM，中继会把它当 PCM 处理成噪声。
  开直通前先 `Ctrl+b` 切直连。
- **端点 GUID 写死在配置里**：VB-Cable 重装后 GUID 会变，用
  `mpv --audio-device=help` 查新的，改 `bassmax.conf` 与
  `script-opts/bassmax-relay.conf` 两处。
- **中继的生命周期跟着 mpv 走**：它由 mpv 的 subprocess 拉起，mpv 退出时会被一并回收
  （`playback_only=false` 只保证"播放结束不杀"，不管 mpv 整个退出）。
  所以同时开两个 mpv 时，先退出的那个会把中继带走，另一个就没声了。单实例使用无影响；
  真要多开，就把 `enabled=no` 关掉脚本自动拉起，自己先手动跑一个常驻中继。
- 中继常驻时约占 15 MB 内存与 <1% CPU（96 kHz 立体声）。
