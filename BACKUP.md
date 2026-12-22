# BassMax 备份说明（2026-11-02 定稿）

> 用户试听结论：**"效果好了很多 已经非常接近 OctIMAX"**、**"之前测试曲目效果不错"**、
> **"高音加+3效果不错"**、**"慢释放确实更好"**、**"很好"**（双图标 + 右键开关）。
> 本快照为测试基线：核心参数、界面、托盘交互均已定稿，请勿随意改动 `bassmax_core.hpp` 的标定参数。

## 一、版本标识

| 项目 | 值 |
|---|---|
| DSP 版本 | v4（简化拉伸模型）+ 2026-11-03 高采样率修复 |
| DspVer（注册表） | 1.0.1 已删除（取消参数迁移，见第 14 节） |
| 编译产物 | `bassmax_dshow/bassmax_dshow.ax`（187,904 字节，2026-11-05 23:39，1.0.4） |
| 部署路径 | `<安装根>\Codecs\bassmax_dshow.ax` |
| 基线对照 | 原版 OctIMAX，**驱动 100**（= 驱动滑块满格） |

## 二、算法核心（v4）

每样本流程：

```
DC 阻断 → 三段分频 LR4 → 各段电平检测 → 线性拉伸 → 增益平滑
        → 段内 tanh 饱和 → 合并 × make-up → 慢速归一化 → 软削波 → 硬限幅兜底
```

1. **线性拉伸**（用户提出的模型，替代旧的 10 点曲线表 + 段预算）：
   ```cpp
   gain = clamp(S * (T - level), FLOOR, CAP)
   ```
   电平低于目标 T 就抬，抬到 CAP 封顶；已经高于 T 的反而压回 T。
   “应用最大值后还不到 −0.1 dB 的也就不再提升”—— 即 CAP 上限（用户原话，指 −0.1 dBFS）。
2. **电平检测**：低频用峰值跟随（5 ms / 200 ms），避免 40–60 Hz 逐周期起伏；
   中高频用 50 ms 能量（RMS）平滑。
3. **增益平滑**：收 30 ms、放 **400 ms** —— 专治“波浪起伏 / 不平稳”。
   2026-11-02 用户试听定稿：250 ms 在吉他连续分解和弦（风雨无阻）下仍有轻微起伏，400 ms 明显更稳且不发闷。
4. **末端**：慢速峰值归一化（50 ms / 1 s，目标 0.98）+ 软削波 knee 0.93 + 硬限幅 0.99。
   旧的“全带硬限幅压 6 dB”是“突发低音糊掉”的根因，已废弃；改为段内饱和。

### 分段参数

| 段 | 分频 | 斜率 S | 目标 T | 上限 C | 段内饱和上限 |
|---|---|---|---|---|---|
| LO | < 120 Hz | 0.50 | −1.0 dB | +17.5 dB | 0.82 |
| MID | 120–2500 Hz | 0.80 | −12.5 dB | +27.0 dB | 0.75 |
| HI | > 2500 Hz | 0.50 | −12.5 dB | +28.0 dB | 0.67 |

**高频段独立时间常数**（2026-11-02 加）：`ENV_HI=10ms`、`G_ATT_HI=20ms`、`G_REL_HI=150ms`。
低频与中频仍用 400 ms 释放（吉他弦音稳定靠这个），只有高频段快收快放。原因：高频瞬态短、
混响尾巴长，400 ms 释放会把尾巴整体托住，听感就是「回音变重」。实测电子乐（Aqua）高频
2.5k+ 瞬态后 80 ms 衰减：慢释放 5.8 dB → 快释放 10.9 dB（原版音效 12.9，原版 9.1）。

时间常数：`ENV_MS=50`、`LO_ATT=5 / LO_REL=200`、`G_ATT=30 / G_REL=400`、
`LIM_LOOK=5 / LIM_ATT=0.3 / LIM_REL=90`、`CEILING=0.99`、`SOFT_KNEE=0.93`、`MAKEUP_DB=2.5`。

## 三、用户界面

- **总开关**（2026-11-02 补）：勾选才处理；未勾选时整条链路画到旁路，逐样本原样输出，其余控件置灰但参数保留。
- **驱动**：0–10 共 11 档（每档 0.1）。**驱动 = 0 时逐样本完全旁路，无任何染色**（已验证最大误差 1.2e-7）。
- **低音**：−12..+12 dB，100 Hz 低架。
- **高音**（2026-11-02 补）：−12..+12 dB，9 kHz 高架。给「高音不够 / 空气感不足」一个手动出口，默认 +2。
  **必须做成后置 EQ**（放在三段合成之后、限幅之前），不能加进预设 EQ 里——加前面会抬高高频段的检测电平，
  压缩器跟着改高频增益，用户会听到「波浪起伏」回来。当前实测：+3 只改 9k 以上（16k +3.3dB、12.5k +2.3dB），
  2.5k–9k 仅 +0.16dB，低+中 −0.14dB，峰值仍 0.979（−0.19 dBFS）。
- **6 个 EQ 预设**：标准乐 / 古典乐 / 俱乐部 / 流行乐 / **爵士乐** / 摇滚乐。
  `preset4 = 爵士乐 = {+3.0, +1.5, −1.0, +2.0, +3.5}`，三首参考音逐条实测最接近（谱差 0.74 dB），
  **不要再和 preset5 对调**——2026-11-02 曾误对调，用户当场听出「电话音效」（preset5 在 200–630 Hz 有 −3~−4 dB 坑）。
- **定稿默认值**（2026-11-02）：爵士乐 + 低音 +2 dB + 高音 +2 dB + 驱动 100%，总开关开。
  只在全新安装时写入注册表（1.0.1 起取消了按 `DspVer` 的强制迁移，已有配置原样沿用）。
- **托盘交互**（2026-11-02 定稿）：**左键单击** = 打开/收起设置窗口；**右键单击** = 直接切总开关
  （开启 <-> 关闭，参数全部保留）。关闭时托盘图标变灰，开启时是彩色，一眼可辨。
  设置窗口里的勾选框、属性页、右键开关三处改动都会同步托盘图标（窗口内即时刷新；
  外部改动由托盘线程 400ms 轮询注册表兜底）。
- **窗口位置**：弹出时居中于当前显示器工作区（`MONITORINFO::rcWork`，自动避开任务栏），不再落在左上角。
- **图标**：`make_icon.py` 生成两套 `ICO`（16/20/24/32/40/48/64/128/256 九档，每档单独超采样绘制）。
  - `bassmax.ico` = `IDI_APP`（301），开启态：深色圆角底 + 三条递升圆头竖柱（蓝→青），
    最长柱顶一个亮点，对应「拉伸到 −0.1 dBFS 封顶」。
  - `bassmax_off.ico` = `IDI_APP_OFF`（302），关闭态：同形状灰阶，亮点压暗。
  - 16/20 px 自动简化成两根柱，否则小尺寸下三条会糊成一片。

### 注册表项（`HKEY_CURRENT_USER\Software\BassMax`，写入统一 REG_SZ，读取兼容 REG_DWORD）

| 值名 | 当前值 | 范围 | 含义 |
|---|---|---|---|
| `Bass` | `2.0` | −12.0 … +12.0 | 低音，100 Hz 低架（dB），**在预设 EQ 链内，参与电平检测** |
| `Treble` | `2.0` | −12.0 … +12.0 | 高音，9 kHz 高架（dB），**后置 EQ，不进压缩** |
| `Drive` | `1.00` | 0.00 … 1.00 | 驱动（界面 0–100%，共 11 档）；0 = 逐样本旁路 |
| `Preset` | `4` | 0 … 5 | 风格：0 标准乐 / 1 古典乐 / 2 俱乐部 / 3 流行乐 / **4 爵士乐** / 5 摇滚乐 |
| `Enabled` | `1` | 0 / 1 | 总开关；0 时 DSP 参数全部按零处理，逐样本原样输出 |
| `TrayIcon` | `1` | 0 / 1 | 是否显示托盘图标，默认 1（**首次运行显性写入**）；改 0 后 400ms 内图标消失，改 1 立刻回来 |

> 恢复定稿默认：删掉整个 `BassMax` 键再重启宿主，会自动重建为「爵士 +2 / +2 / 100% / 开启」。
> **写入用 REG_SZ，读取同时认 REG_DWORD**——手改时新建哪种类型都行。
> 播放器在跑时改完 **400ms 内热加载**，不用重开文件；播放器没跑则是下次启动生效。
> 超范围的值会被钳住，不会出错。

## 四、三曲评测（定稿默认：爵士 / 低音+2 / 高音+2 / 驱动 100，2026-11-02 23:44 实测）

| 曲目 | 包络相关 | 响度差 | 峰因（本版 / 原版） | 峰值 |
|---|---|---|---|---|
| Rewrite The Stars | 0.968 | −0.18 dB | 3.53 / 3.54 | 0.979 |
| 风雨无阻 | 0.888 | −0.34 dB | 3.75 / 3.64 | 0.979 |
| Here I Am（极端） | 0.971 | +0.18 dB | 3.69 / 3.86 | 0.979 |

三首峰值均 0.979（−0.19 dBFS），对应原版「限制到 −0.1 dBFS」，差 0.09 dB。
低频活跃度与原版一致（0.95–0.99 倍），说明拉伸出力方向正确。
风雨无阻的包络相关 0.888 是唯一偏低项，原因是高频段独立时间常数（10/150 ms）比全局 400 ms 快，
评估脚本按全带算包络时会把这段算作偏差；用户实际试听认为 400 ms 低频 + 快高频的组合更好。

## 五、已知遗留问题（后续迭代方向）

1. 驱动档位之间的主观一致性只在驱动 100 上标定过，中间档位（1–9）为线性插值，未逐一校准。
2. 极端曲 `Here I Am` 末端限幅仍在较多帧动作（最深约 −6 dB），用户长测未报告可闻问题，暂不动。
3. 电子乐类素材（混响多）的「空旷感」只减轻了一部分：高频段已改快收快放，
   剩下约 1.8 dB 的差异来自拉伸强度本身，属于与原版的取舍，未再压。
4. VST3 版本已暂停（用户明确不需要），`bassmax_vst3/` 仅留骨架，未参与编译。

## 六、目录结构

```
bassmax_core.hpp              DSP 核心（单头文件，无依赖）
bassmax_core_v2/v3.hpp.bak    旧方案留档（不入库）
bassmax.ico / bassmax_off.ico 图标源文件（开启 / 关闭），make_icon.py 生成
icon_compare.png              两套图标并排对比图（文档用）

bassmax_dshow/                DirectShow 滤镜（ax 宿主）
  bassmax_core.hpp            核心副本（编译前从上级复制）
  bassmax_filter.cpp          采样处理与参数下发 / 总开关旁路
  bassmax_settings.cpp/.h     注册表持久化（Bass/Treble/Drive/Preset/Enabled/TrayIcon）
  bassmax_ui.h                控件读写 + 预设按钮 + 总开关灰化
  bassmax_tray.cpp/.h         托盘线程（左键设置 / 右键开关 / 双图标 / 窗口居中）
  bassmax_page.cpp/.h         滤镜属性页
  bassmax.rc / resource.h     资源（6 预设按钮 + 3 滑块 + 总开关 + 两套图标）
  bassmax.ico / bassmax_off.ico  编进资源的图标副本
  build.sh                    插件编译脚本
  install.bat / uninstall.bat 注册脚本（需右键管理员运行）

render_wav.cpp                离线渲染工具（离线试听/标定用）
dump_gain.cpp                 逐样本导出增益曲线
build_tools.sh                离线工具编译脚本
make_icon.py                  两套 ICO + 对比图生成
metrics.py                    三曲联合评测
fit_simple.py / fit_joint.py / fit_bins.py   线性拉伸模型拟合
pair_io.py / wcut.py          wav 读写、试听片段切分
部署新版本.bat                宿主机运行中也能换 ax（先结束 MPC 再覆盖）
```

## 七、重新编译

插件（需 MSVC + Windows SDK）：

```bash
cd bassmax_dshow && cp ../bassmax_core.hpp . && bash build.sh
```

离线工具：

```bash
bash build_tools.sh      # 生成 render_wav.exe / dump_gain.exe
```

注册（先彻底退出 MPC-HC 等宿主）：

```
右键 bassmax_dshow/install.bat → 以管理员身份运行
```

## 八、2026-11-02 清理记录

工程目录从 9.8 GB 清到 0.8 GB，删除的都是可再生成的中间产物与一次性脚本。

**保留**（全部是必要的）：

- 8 个原始素材 wav（Rewrite / 风雨无阻 / Bryan / Eagles 的 原始 + 音效配对）
- `单文件版\dsp_OctiMax.dll`、`多文件版\Dsp_omxe.dll / dsp_omxw.dll / vis_omx.dll` —— 原版插件本体，标定基准，不可再生
- 全部源码、`bassmax_dshow.ax`、`bassmax_core_v2/v3.hpp.bak`（旧方案留档）
- 保留脚本：`metrics.py`、`fit_simple.py`、`fit_joint.py`、`fit_bins.py`、`pair_io.py`、`wcut.py`、`an_wave2.py`、`an_bryan.py`
- `fit_simple.json`（当前拉伸参数的实际取值）

**已删**（git 历史里都有，`git checkout 84752b0 -- 文件名` 可随时取回）：

- 149 个中间输出 wav（8.4 GB）：整曲渲染、扫参试听、A/B/C 片段
- 21 个 CSV 追踪日志、3 个 npy、`curve.json` / `dyn.json` / `fit_simple_input.json`
- 38 个一次性探索脚本（旧拟合/调试/分析脚本）
- 6 个 exe + 4 个 obj、`calib/`、`calib_out/`、`measure_out/`、`test_signals/`
- `bassmax_vst3/build_nm/`（290 MB CMake 缓存，VST3 已暂停）

### 第二轮清理（2026-11-02 23:44，定稿后）

删除全部测试与临时产物，工程目录 981 MB → 864 MB（剩下 860 MB 全是 10 个素材 wav）：

- `*.pk` 3 个（播放器峰值缓存）
- `试听/` `试听A/` 共 114 MB 的 A/B 对照片段
- `render_wav.exe/.obj`、`dump_gain.exe/.obj`（`bash build_tools.sh` 一条命令重建）
- `bassmax_dshow/obj/`、3 个 `build_*.log`、`.exp`、`.lib`、`设置界面预览.bmp`
- `bassmax_dshow/` 里 9 个旧测试程序源码（`test_com/test_formats/test_props/test_reg/test_reg2/test_shot/test_transform/test_tray/unreg.cpp`）
- 12 个诊断脚本（`an_*.py`、`sweep_*.py`、`mk_probe.py`）——git 历史里都有，
  `git checkout <提交> -- 文件名` 可单取
- 6 个图标预览 png 精简为 `icon_compare.png` 一张（`python make_icon.py` 重新生成）
- `base_core.hpp`（与 `bassmax_core.hpp` 完全相同的残留副本）

**保留**：10 个素材 wav、原版 OctIMAX 本体（`单文件版/` `多文件版/`）、全部源码与 `bassmax_dshow.ax`、
标定与评测脚本、`bassmax_core_v2/v3.hpp.bak`、`部署新版本.bat`。

**重建方式**：

```
bash build_tools.sh                          # render_wav.exe / dump_gain.exe
cd bassmax_dshow && cp ../bassmax_core.hpp . && bash build.sh   # bassmax_dshow.ax
python wcut.py                               # 重新切试听片段
python metrics.py                            # 三曲指标
```

## 九、git 与快照

本目录已初始化为 git 仓库，首个提交 `84752b0` 是最初的 v4 基线，此后每次调参单独提交。
音频素材、CSV、中间产物、构建缓存均已忽略（见 `.gitignore`）。

**定稿快照**：`<用户目录>\Desktop\BassMax_定稿_2026-11-02`（另有同名 zip，21 MB）

```
bin\  bassmax_dshow.ax            定稿产物（172,544 字节，MD5 a31ae3d0…）
       bassmax_dshow_已部署.ax    从 MyMPC\Codecs 取回的一份，两者 MD5 一致
       bassmax.ico / bassmax_off.ico / icon_compare.png
source\ 完整源码（等价于 git archive 定稿提交）
试听样本\ 三首开头 20 秒，按定稿默认值渲染（风雨无阻 / Hotel California / Aqua）
备份说明.md  即本文档
```

已实测该校验：把 `source\` 单独拷到临时目录，`bash build_tools.sh` 与
`cd bassmax_dshow && bash build.sh` 都一次通过，产出 `bassmax_dshow.ax` 与快照里那份
**大小相同、仅 4 个字节不同**（PE 链接时间戳/校验和），说明备份自洽、不依赖本机残留。

**回退方式**（在工作目录里执行）：

```
git checkout -- .              # 只丢弃未提交的改动
git reset --hard v5-定稿       # 彻底回到定稿（tag 指向本快照对应的提交）
git log --oneline              # 看历史，挑任意提交
```

---

## 十、高采样率 / DSD 修复（2026-11-03）

**症状**：DSD 播放断断续续；修掉卡顿后音质又极差（用户描述"比 128K 的 MP3 还差"）。
44.1k/48k 用户无任何异常，问题只在 176.4k 以上暴露。

### 10.1 限幅器复杂度 O(sr²) → O(1)

`Limiter::run()` 每个样本线性扫描整窗，窗口 `W = 5ms × sr`，每秒开销随采样率平方增长。

改为**单调双端队列**求滑动窗口最大值，摊还 O(1)。窗口长度、取值、平滑系数全部不变，
因此输出与线性扫描**逐位相同**（`limiter_eq.cpp` 覆盖 7 采样率 × 4 信号形态 = 28/28 一致）。

### 10.2 DC 阻断器系数随采样率漂移

原代码 `dcy = x - dcx + 0.995 * dcy` 硬编码 0.995，截止频率 = `0.000796 × sr`：

| 采样率 | 实际截止 |
|---|---|
| 44.1k | 35 Hz（设计值） |
| 352.8k | 281 Hz |
| 705.6k | 562 Hz |

高采样率下低音被当直流滤掉。改为 `dcR = powf(0.995f, 44100.0f / sr)`，时间常数与采样率无关。
44.1k 下 `powf(x, 1) == x`，基准音色不变。

### 10.3 DSD 超声噪声喂进非线性段

DSD 噪声整形把量化噪声推到 20kHz 以上。实测 `Wham! - Careless Whisper.dsf` 的 1-bit 码流：
超声段（20k–100k）总能量比可听段（0–20k）**高 9.1 dB**，60–100k 处几乎与音乐同响。

这些能量进 tanh 段内饱和器会互调出可听失真，电平检测器也被顶满、把高音段整段压下去。
OctIMAX 是纯线性 EQ，超声噪声原样穿过，所以它"没事"。

修法：`process` 入口串 4 级二阶（8 阶巴特沃斯）低通，截止 20kHz，**仅 sr ≥ 176400 时启用**。
44.1k/48k/88.2k/96k 完全不进入该路径。

### 10.4 验收数据

以 `Wham! - Careless Whisper.dsf`（ffmpeg 解出 352800 Hz）为准，相对 44.1k 参考链的频段偏差：

| 频段 | 修复后 352.8k | 修复前 352.8k |
|---|---|---|
| 40–80 Hz | -0.6 dB | **-10.3 dB** |
| 80–160 Hz | -0.1 dB | -4.4 dB |
| 2.5–5 kHz | 0.0 dB | -3.9 dB |
| 5–10 kHz | +0.2 dB | **-8.5 dB** |
| 10–16 kHz | -0.3 dB | **-10.2 dB** |

实时倍率（preset 4 / drive 1.0）：

| 采样率 | 修复前 | 修复后 | 提升 |
|---|---|---|---|
| 44100 | 50.5x | 213.0x | 4.2× |
| 48000 | 44.0x | 200.7x | 4.6× |
| 96000 | 11.9x | 99.4x | 8.4× |
| 176400 | 3.7x | 51.0x | 13.8× |
| 352800 | 0.95x | 25.8x | 27× |
| 705600 | 0.24x | 13.1x | 54× |

**44.1k 兼容性**：与定稿版核心在同一参数下渲染 30 秒，输出**逐位相同**
（`3b6b28a9dce6dcf0040b9a8fb461e66f`），已有用户听感零变化。
（这是本节那一版的状态；之后第十一节的 double 系数改造带来 ≤0.007 dB 的频段平衡差异，
已单独量化。）

**新增工具**（保留在仓库）：`bench.cpp`（性能回归）、`limiter_eq.cpp`（限幅器等价性）。

---

## 十一、DSD256 支持 + 滤波器系数精度（2026-11-03 追加）

### 11.1 采样率上限 768,000 → 1,536,000

`bassmax_filter.cpp` 的 `ParseFmt` 里只有一个上限判断，改这一处就能覆盖 DSD256
（5,644,800/4 = 1,411,200 Hz）。缓冲是按需 `resize`，没有定长数组，不存在溢出点。

**活体验证**（`pin_test.cpp`：`LoadLibrary` + `DllGetClassObject` + `IPin::QueryAccept`，
走的正是播放器协商时那条 `CheckInputType → ParseFmt` 路径）：

| 采样率 | 结果 |
|---|---|
| 44.1k / 96k / 192k / 352.8k / 705.6k | 接受 |
| **1,411,200（DSD256）** | **接受** |
| 1,536,000（新上限） | 接受 |
| 2,822,400（DSD512） | 拒绝 `S_FALSE` |

性能 5.26x 实时（`bench.exe`），10 秒满刻度超声噪声无 NaN/失控。

### 11.2 真正的坑：float 系数在极低归一化频率下失效

只改上限是不够的。分频低点 120 Hz 在 1,411,200 Hz 下归一化频率只有 **8.5e-5**，
`make_butter_lp` 用 float 算 `cos(w0)` 时，`1-cw` 只剩 1~2 位有效数字——**系数本身就错了**。

`biquad_prec.cpp` 实测（120 Hz 低通，同一组系数）：

| 频率 | float 运算 | 理想值 | 误差 |
|---|---|---|---|
| 40 Hz @1.41M | -1.73 dB | -0.05 dB | **1.7 dB** |
| 120 Hz @1.41M | -4.52 dB | -3.01 dB | 1.5 dB |
| 40 Hz @705.6k | +0.84 dB | -0.05 dB | 0.9 dB |

注意：即使用 double 累加也没用（同表第二列），因为**误差在系数生成阶段就产生了**。
这类问题在小波器书上属于经典陷阱——只要 `f0/sr` 太小，float 的 `1-cos(w0)` 就废了。

**修法**：`Biquad` 的系数与状态、以及全部 `make_*` 系数生成函数改为 double。
44.1k 输出相对上一版变化 **max|Δ| = 1.7e-3（-45 dBFS 峰值）、rms 差 -61.7 dB**，
且差异能量 93% 落在 20–160 Hz——各频段平衡变化 **≤0.007 dB**，等同不可闻。

### 11.3 结果

- **1,411,200 与 705,600 的频段平衡差 ≤0.05 dB**（修复前 1.41M 在 80–160 Hz 掉 2.4 dB）
- 与 44.1k 相比残留 ≤1.65 dB 的偏亮，来源是升采样后**峰值因数**变化（0.99 → 1.16）
  导致分段检测器读数不同，是动态模型固有行为，不是采样率缺陷
- 44.1k 性能 213x → 184x（double 的代价约 15%），1.41M 5.26x

**新增工具**：`pin_test.cpp`（活体格式协商）、`us_test.cpp`（超声链响应+稳定性）、
`biquad_prec.cpp`（系数精度对照）、`dsd256_check.py`（DSD256 端到端音质对照）。

**已知边界**：上限 1,536,000，DSD512（2,822,400）仍会被拒。

---

## 十二、独立设置程序 + 注册表显性化 / 热加载（2026-11-03 追加）

### 12.1 原来的问题

1. `TrayIcon` 只在初始化时**被读取**，从来不写：注册表里根本没这个值（实测 `GetValueNames()`
   只有 Bass / Drive / DspVer / Preset / Enabled / Treble），想改也无从下手。
2. 托盘线程在 `BassMaxFilter` 构造函数里按 `TrayEnabled()` 决定启不启动，
   **播放器不启动就完全没有入口**调设置。
3. 参数只在滤镜构造时读一次，之后改注册表要等下次开文件才生效。

### 12.2 改法

**a) 六项值全部显性落盘。** `InitOnce` 里带 `KEY_WRITE` 打开键，读完后若发现缺项
（或发现整键被删）就整套 `SaveTo()` 写回，`TrayIcon` 从此固定存在。

**b) 读值同时接受 REG_SZ 与 REG_DWORD。** `ReadNum()` 两种类型都认，
手改注册表时新建"字符串值"或"DWORD 值"都能生效，不必猜类型。

**c) 托盘线程常驻 + 400ms 轮询。**
- 构造函数无条件 `StartTray()`（不再按开关跳过），图标是否出现交给线程判断；
- 定时器里 `ReloadFromRegistry()` → 有任何一项变化就递增变更代号 → 音频线程下一拍 `ApplySettings()`；
- 同一拍里按 `TrayEnabled()` 调 `ShowIcon()` / `HideIcon()`，所以 `TrayIcon` 0↔1 **实时**生效；
- 顺带补了 `TaskbarCreated` 广播处理：资源管理器重启后图标自动重新挂上。

**d) 独立设置入口 —— 只用 `.ax` 自己的导出，不附加 EXE。**
`.ax` 导出 `BassMaxConfig`（`extern "C" __declspec(dllexport)`，签名 `void CALLBACK(HWND, HINSTANCE, LPSTR, int)`，
即 rundll32 的标准形态；x64 下与 `LPWSTR` 版本 ABI 完全一致）。导出函数内部自建消息循环，关窗即返回：

```cmd
rundll32.exe "…\bassmax_dshow.ax",BassMaxConfig
```

配同一个 `IDD_BASSMAX_POPUP` 对话框，改完立即写注册表。开头会先 `EnumWindows` 找同名窗口
（标题取 `IDS_TITLE`），已开过就 `ShowWindow` + `SetForegroundWindow` + `FlashWindow` 拉到前面，
连点两次不会出现第二个窗口。

> 历史：中途做过一个 46 KB 的 `BassMaxConfig.exe` 启动器（负责定位 .ax 再 LoadLibrary），
> 但那就是把 rundll32 干的事重写一遍，多一个文件、多一次杀软误报面，随即撤掉。
> `config_main.cpp` / `BassMaxConfig.rc` / `config.manifest` 已删除，`build.sh` 里对应的
> 「CONFIG EXE」段一并移除（顺带没了 `obj/exe` 通配符污染 DLL 链接、以及缺 `mt.exe` 需手嵌清单的坑）。

**e) 验收方式：** 用临时探针程序照系统加载器的做法（`LoadLibrary` + `GetProcAddress` + 调用）验证，
不依赖被安全策略拦住的 `rundll32.exe` 命令行 —— 窗口标题「BassMax 音频增强」出现且 `IsWindowVisible`，
发送 `WM_CLOSE` 后函数返回（1.64 s），消息循环收尾正确。

**f) 独立运行时的外观差异（用户实测发现）：** 同一份对话框，在播放器里是主题化的，
用系统加载器单独打开却是 Win95 经典外观、字体发虚。两个原因都在宿主：

| 现象 | 原因 | 修法 |
|---|---|---|
| 按钮凸起方块、滑块灰色粗条、无蓝色高亮 | `rundll32.exe` 没有 comctl32 v6 清单，`CreateDialog` 拿到的还是 v5 的窗口类 | `.ax` 内嵌 `bassmax.manifest`（`1 24`），`RunStandaloneSettings` 里 `CreateActCtx` + `ActivateActCtx` 之后**才** `LoadLibrary("comctl32.dll")`（按激活的清单解析到 WinSxS v6）+ `InitCommonControlsEx` + `SetThemeAppProperties(0x7)` |
| 文字有锯齿 / 像点阵宋体 | `rundll32` 是 DPI-unaware，整窗被系统位图拉伸 | 建窗前 `SetProcessDPIAware()`（进程已决定过就失败，无害） |

关键时序：清单必须赶在 `comctl32` **首次加载之前**激活 —— 所以 `.ax` 不能静态导入 comctl32
（实测导入表里只有 ole32/user32/kernel32/advapi32/shell32 + VC 运行库），全部走 `LoadLibrary` + `GetProcAddress`。
若宿主已经把 comctl32 按 v5 加载了，`GetModuleHandleW` 能查到，此时直接放弃（换不掉，也不会更差）。

验证：探针进程（无 v6 清单）调用导出后，`GetWindowTheme(Button)` 与 `GetWindowTheme(msctls_trackbar32)`
均非空，`PrintWindow` 抓图与播放器内属性页外观一致（蓝底选中按钮、细滑块、ClearType）。

### 12.3 验收

`settings_test.cpp`（与 `bassmax_settings.cpp` 一起编译，16 项全过）：

| 用例 | 结果 |
|---|---|
| 初始化后六项值都存在于注册表 | PASS |
| 外部改 `Bass` 字符串 → `ReloadFromRegistry` 代号+1、值变 5.5 | PASS |
| 外部用 DWORD 写 `Bass=7` → 同样识别 | PASS |
| `TrayIcon=0` → `TrayEnabled()` false；回 1 → true | PASS |
| 删掉某一项时本次不采纳（代号不变，避免刷成默认） | PASS |
| 删掉 `TrayIcon` 后新进程启动自动补回 | PASS（实测 `GetValueNames()` 又出现 `TrayIcon = 1`） |
| 超范围 `Bass=99` → 钳到 +12 | PASS |

活体验收：
- 探针调用 `BassMaxConfig` 导出 → 出现窗口标题「BassMax 音频增强」→ `WM_CLOSE` 后正常返回（消息循环正确收尾）
- 三处副本（源码产物 / 已安装 `~\MyMPC\Codecs\` / D 盘母版 `D:\MyMPC_CG_x86_x64\3.Core\1.Core\`）
  `bassmax_dshow.ax` 均为 180,736 B，SHA256 前 16 位一致：`18ce74f263f72590`
- `TrayIcon=0` 状态下创建滤镜（pin_test）**不崩不挂**，退出码 0
- `.ax` 导出表：`BassMaxConfig`（ordinal 1）+ `DllGetClassObject` / `DllCanUnloadNow` / `DllRegisterServer` / `DllUnregisterServer`
- 两处的 `BassMaxConfig.exe` 已从部署目录删除，安装包只带 `.ax` + `install.bat` / `uninstall.bat`

**没动 DSP**：这次只碰设置层与 UI 入口，`bassmax_core.hpp` 一字未改，音色零变化。

---

## 13. 1.0.0 定版（2026-11-03）

### 13.1 版本号落地

- 新增 `bassmax_dshow/version.h` 作为唯一来源：`BASSMAX_VER_MAJOR/MINOR/PATCH/BUILD = 1/0/0/0`，
  字符串宏 `BASSMAX_VER_STR`（`"1.0.0"`）与 `BASSMAX_VER_STR_W`。
- `bassmax.rc` 增加 `VS_VERSION_INFO` 资源（`FILETYPE 0x2L` = VFT_DLL，Translation 0x804/1200），
  字段 `FileVersion` / `ProductVersion` = `1.0.0.0`，`ProductName` = BassMax Audio Enhancer。
  资源管理器 → 属性 → 详细信息可直接看到；脚本可用
  `(Get-Item bassmax_dshow.ax).VersionInfo.FileVersion` 核对部署版本。
- 托盘提示文字带上版本：`BassMax 1.0.0 · 已开启 / 已关闭`（鼠标悬停即可确认当前装的是哪版）。
- 注意：注册表 `DspVer` **不是**产品版本，它是 DSP 参数迁移版本，改动会触发参数迁移逻辑，
  所以版本号没有复用它（该值已在 1.0.1 删除，见第 14 节）。

### 13.2 收尾清理

删除（源码可从 git 历史恢复）：

| 类别 | 文件 |
|---|---|
| 一次性基准/诊断工具 | `bench.cpp`、`limiter_eq.cpp`、`diag_rate.cpp`、`dump_gain.cpp`、`biquad_prec.cpp`、`us_test.cpp`、`pin_test.cpp` 及其 `.exe` |
| DSP 调参脚本 | `analyze.py`、`dsd_probe.py`、`dsf_psd.py`、`dsd256_check.py`、`fit_bins.py`、`fit_joint.py`、`fit_simple.py/.json` |
| 旧快照 | `bassmax_core_v2.hpp.bak`、`bassmax_core_v3.hpp.bak`、`bassmax_dshow.ax.bak`、两处部署目录的 `.bak_20261103` |
| 构建中间物 | `bassmax_dshow/obj/`、`build_*.log`、`*.exp`、`*.lib`、`settings_test.exe` |
| 图标预览 | `bassmax_icon_preview.png`、`bassmax_icon_off_preview.png`、`icon_compare.png` |
| **VST3 分支** | 整个 `bassmax_vst3/` 目录（含 `CMakeLists.txt`、`Source/`、`build.sh`、`test_vst3.cpp`） |

保留：`bassmax_core.hpp`、`bassmax_dshow/`（源码 + `settings_test.cpp` 回归）、
`render_wav.cpp` + `pair_io.py` / `metrics.py` / `wcut.py`（A/B 链）、`make_icon.py`、`build_tools.sh`。

VST3 分支此前只是并行验证，DSP 核心与 DirectShow 版共用同一份 `bassmax_core.hpp`；
移除后项目只剩一个产物，README 已相应改写为 1.0.0 的正式自述。

### 13.3 定版快照

- `.ax` 183,808 B，`machine=0x8664`，`FileVersion 1.0.0.0`，SHA256 前 16 位 `c53568be4c3f80e7`。
- 四处一致：源码产物 / `_release` 归档 / `~\MyMPC\Codecs\` / `D:\MyMPC_CG_x86_x64\3.Core\1.Core\`。
- 归档：`_release/BassMax_1.0.0_2026-11-03/`（README.md + BACKUP.md + bin/ + src/ + tools/）
  与同名 `.zip`；git 打标签 `v1.0.0`。

---

## 14. 1.0.1（2026-11-03）— 删除 `DspVer` 与参数迁移

### 14.1 为什么删

`DspVer` 从来不是产品版本（产品版本在 `.ax` 的 `VERSIONINFO` 里），它唯一的用途是
「注册表里那串 `Drive=0.6` 是按哪版语义写的」——因为 Drive 的含义从「0–1 比例」
改成过「电平拉伸量」、Preset 列表也调整过。

但这个标记有个反噬：**它只在迁移发生时才被写入**（`ver >= 4` 且六项齐全时完全不写）。
所以它一旦消失——手工删掉、注册表清理工具清掉、换 Windows 用户配置——下次启动就会
重跑 `ver < 4` 分支，把 `Bass/Treble/Drive/Preset` 一次性覆盖成「爵士 +2 / +2 / 100%」。
**删一个值等于把用户的调音重置**，隐患比它解决的问题更麻烦。

另外 `ver < 4` 那段严格说不是迁移，是「把定稿偏好强制写一遍」，混在迁移逻辑里，
对 1.0.0 用户纯粹是雷。真正的语义迁移只有 `ver < 3` 那段。

### 14.2 改法

`bassmax_settings.cpp` 的 `InitOnce` 里整段迁移删除（约 20 行），换成：

```cpp
// 参数语义迁移已取消 (1.0.1)。
// 全新安装不需要迁移: 读不到值就用默认值并整套写回;
// 已有配置原样沿用, 不再有任何"隐性改写"。
RegDeleteValueW(hk, L"DspVer");    // 顺手清掉遗留值, 免得注册表留一个没有代码支撑的项
```

行为对照：

| 场景 | 旧（≤1.0.0） | 新（1.0.1） |
|---|---|---|
| 全新安装（无 `BassMax` 键） | 迁移分支写入「爵士 +2/+2/100%」 | 直接写默认值，结果相同 |
| 已有配置，六项齐全 | 原样沿用 | 原样沿用 |
| 已有配置，`DspVer` 被删/被清 | **参数被覆盖成默认值** | 原样沿用，只删掉 `DspVer` |
| 六项缺一项 | 整套重写（缺的用默认值） | 同一行为 |

`RegSetValueExW` 只写六项，`DspVer` 不再出现在任何写入路径上；首次运行后注册表里
就是 `Bass / Treble / Drive / Preset / Enabled / TrayIcon`，没有第七项。

### 14.3 回归测试（`settings_test` 16 → 29 项）

`InitSettings` 每进程只跑一次（`INIT_ONCE`），验证"启动时的读写行为"必须另起进程，
所以测试程序新增 `--probe` 子进程模式：把结果写临时文件，父进程 `CreateProcess` 调用后读回。

新增两组：

- **9) 遗留 `DspVer=1` + 自定义参数（Bass −5.0 / Treble 7.5 / Drive 0.35 / Preset 1）**
  → 子进程读到的值与写进去的完全一致，`DspVer` 已不存在。旧版这里会变成 +2/+2/1.00/4。
- **10) `RegDeleteTreeW` 整键删除后** → 六项落到 1.0.1 默认值（+2 / +2 / 1.00 / 4 爵士 / 开 / 托盘开），
  并全部显性写回。

结果 29/29 通过；跑完后注册表还原成测试前的值。

### 14.4 版本与部署

- `version.h` → `1.0.1`，新增 `BASSMAX_VER_STR4`（`"1.0.1.0"`）供 `.rc` 的
  `FileVersion` / `ProductVersion` 引用——`rc.exe` 的预处理器不支持 `##` 拼接，
  所以四段式文本单独定义一份，改版本时四处一起改。
- `.ax` 183,808 B，`machine=0x8664`，`FileVersion 1.0.1.0`，SHA256 前 16 位 `adc3ee0b32107dd5`。
- 三处一致：源码产物 / `~\MyMPC\Codecs\` / `D:\MyMPC_CG_x86_x64\3.Core\1.Core\`。
- 载入验证：`LoadLibraryEx` 成功，5 个导出（4 个 COM 入口 + `BassMaxConfig`）齐全，
  `VERSIONINFO` 资源存在。
- 归档：`_release/BassMax_1.0.1_2026-11-03/`（README + BACKUP + `bin/` 成品 + `src/` 源码 + `tools/`）
  与同名 `.zip`；两者的 SHA256 记在 `_release/SHA256SUMS.txt`（zip 的哈希不能写进 zip 自己，
  否则每次写哈希都会改变哈希）。git 标签 `v1.0.1`。
- 1.0.0 的归档已删除（从 tag `v1.0.0` 可复现），`_release/` 只留 1.0.1，避免两份成品并存。

---

## 15. 1.0.2（2026-11-03）— 多声道适用范围写进界面与文档

### 15.1 起因

用户用耳机实测 7.1 文件：**滤镜确实生效，但增幅被放大，听感发糊、一直顶着上限**。

原因是结构性的，不是参数问题：

- 滤镜按声道对独立处理，7.1 = 4 对 = 4 套检测器 + 4 路限幅，每对各自把动态拉到接近满电平
- 耳机/立体声输出会把这些声道下混求和，4 路都接近满电平的信号相加必然超过 0 dBFS
- 限幅器因此反复触发、谐波堆积 → 「糊 + 顶着上限」

正确用法是在**下混之后、进滤镜之前**把多声道收成 2.0，滤镜只处理 1-2 声道。

### 15.2 改动

- `bassmax.rc`：`IDD_BASSMAX` 与 `IDD_BASSMAX_POPUP` 高度 160 → 172，底部新增第 4 行说明
  （`IDC_HINT4`，`resource.h` 新增 ID `1021`）：
  `只建议 1-2 声道; 多声道请先用 LAV 混缩为立体声`
- 属性页（子窗口）与独立托盘窗口是两份同样布局的模板，都改了；`CBasePropertyPage` 的页面尺寸
  取模板大小，加高 12 DLU 后属性表会跟着长高，无裁剪（截图验证：四行说明完整、无重叠、底部留白正常）。
- README：新增「多声道素材（5.1 / 7.1）请先混缩成 2.0」小节，给出 LAV Audio Decoder 的
  `Mixing → Enable Mixing → Output Speaker Configuration = Stereo` 具体路径；
  「在播放器中使用」的声道/采样率两条同步改正（采样率上限旧文写的 768 kHz 已过时，实际 1.536 MHz）。
  顺带修掉两处遗留的 v1 文案（「低音=+4.5dB、驱动=45%」「两个滑块、120 Hz」）。

### 15.3 版本与部署

- `version.h` → `1.0.2`；`.ax` 183,808 B，`FileVersion 1.0.2.0`，SHA256 前 16 位 `c606bb7ae66efb4e`。
- 三处一致：源码产物 / `~\MyMPC\Codecs\` / `D:\MyMPC_CG_x86_x64\3.Core\1.Core\`。
- 归档：`_release/BassMax_1.0.2_2026-11-03/` + zip + `SHA256SUMS.txt`；git 标签 `v1.0.2`。
- 1.0.1 归档删除（tag `v1.0.1` 可复现）。DSP 核心与滤镜处理逻辑**一行未动**，只改了资源与文档。

---

## 16. 1.0.3（2026-11-03）— 多声道自动限制驱动

### 16.1 动机

用户实测 7.1 文件（耳机）：**滤镜生效但增幅被放大，发糊、一直顶着上限**。1.0.2 只是在界面上写了
「建议 1-2 声道」，没有代码层面的保护——用户设 100% 时多声道照样过载。

### 16.2 改法

`bassmax_filter.h` 新增纯函数（放在类外，脱离 DirectShow 就能单测）：

```cpp
static const float kBassMaxMultiChDriveCap = 0.60f;

inline float BassMaxEffectiveDrive(float drive, int channels) {
    if (channels > 2 && drive > kBassMaxMultiChDriveCap) return kBassMaxMultiChDriveCap;
    return drive;
}
```

`bassmax_filter.cpp` 两处：

- `ApplySettings()`：`m_params.drive = BassMaxEffectiveDrive(s.drive, m_ch);`
- `SetMediaType(INPUT)` 末尾：`ApplyToAllCores()` → `ApplySettings()`。
  原来那里只重算系数、不重读设置，`m_ch` 更新后驱动上限不会跟着变——这是必须一起改的点。

三条设计约束：

| 约束 | 原因 |
|---|---|
| 只压不抬 | 用户本来就设得比 60% 低（如 35%），不该被抬到 60% |
| 不写注册表 | 换成 2.0 输入要能立刻恢复用户原本的驱动；写回就把用户的设置改坏了 |
| 参数本身不动 | `Bass` / `Treble` / `Preset` 一律不变，用户要求「其他不变」 |

### 16.3 验证

纯函数单测 10/10 通过（临时探针，未入库）：

| 输入 | 输出 |
|---|---|
| 1 声道 / 2 声道，drive=1.00 | 1.00（不干预） |
| 4 / 6 / 8 声道，drive=1.00 | 0.60 |
| 8 声道，drive=0.35 | 0.35（只压不抬） |
| 6 声道，drive=0.60 / 0.61 | 0.60 / 0.60（边界） |
| 8 声道，drive=0.00 | 0.00（旁路态不被抬起来） |

界面：`IDC_HINT4` 文案改成「多声道自动限驱动到 60%; 仍建议用 LAV 混缩为立体声」，
用户截图确认四行说明完整、末行未被右边界裁切。

### 16.4 版本与部署

- `version.h` → `1.0.3`；`.ax` 183,808 B，`FileVersion 1.0.3.0`，SHA256 前 16 位 `7ad9d5fd80df44f7`。
- 三处一致：源码产物 / `~\MyMPC\Codecs\` / `D:\MyMPC_CG_x86_x64\3.Core\1.Core\`。
- 载入验证：`LoadLibraryEx` 成功，5 个导出齐全，`VERSIONINFO` 资源存在。
- 归档：`_release/BassMax_1.0.3_2026-11-03/` + 同名 zip + `SHA256SUMS.txt`（zip 与 `.ax` 的
  SHA256 都在这个清单里，不写回文档以免自我指涉），另存界面截图 `_release/dialog-1.0.3.png`；
  git 标签 `v1.0.3`。
- 1.0.2 归档删除（tag `v1.0.2` 可复现）。

**这是 1.0.x 里唯一一次改动 DSP 生效参数**（前两次 1.0.1 / 1.0.2 只动设置层与资源），
2.0 输入下的输出与 1.0.2 逐位相同。

### 16.5 文档更正：WAV 走不到 LAV（同日发现）

用户问「LAV 对 WAV 不起作用？Formats 列表里没有 WAV」。两件事分开：

1. **Formats 页是 codec 列表，不是容器列表**，所以永远没有 `wav`。WAV 里的流是
   `pcm`（Raw PCM Types）或 `mspcm`（MS ADPCM / A-Law），两项默认已勾选。
2. **真正原因**：PCM 是未压缩数据，DirectShow 链路里不需要解码器，播放器用自己的 PCM
   解码器直通到渲染器，**LAV Audio 实例根本不会被创建**，`Mixing` 设置对 WAV 无效。
   `Formats` 里 `pcm` 的勾只影响「LAV 被选为 PCM 解码器」的场合。

所以 15.2 / 16.2 里「用 LAV 混缩成立体声」的建议**对 WAV 不成立**，README 已补例外说明，
给两条可行路径（`ffmpeg -ac 2` 预转 / 转成需要解码的格式让 LAV 接管）。

顺带确认用户当时的 LAV 设置（`HKCU\Software\LAV\Audio`）：

```
Mixing = 1           已开
MixingLayout = 3     3 = 5.1，不是 Stereo
MixingFlags = 4      削波保护
```

`MixingLayout` 枚举：Mono(0) / Stereo(1) / 4.0(2) / 5.1(3) / 6.1(4) / 7.1(5)。
设成 Stereo 后应为 `1`，仍是 `3` 就说明选的还是 5.1 —— 即便 LAV 参与，也只是 7.1 → 5.1，
到滤镜手上依然多声道。

**代码零改动**，`.ax` 与 1.0.3 首个提交完全相同（183,808 B，SHA256 `7ad9d5fd80df44f7…`），
只更新 README 与归档。

## 17. 1.0.4（2026-11-05）— 多音轨切换让整条流停摆

### 17.1 现象（用户报告）

多音轨文件在播放中切换音轨，**画面和声音一起停住**；把音效总开关关掉也没用；
把滤镜从播放器移除 → 切好音轨 → 再把滤镜加回去，这个文件仍然播不了，
**必须彻底移除滤镜才能恢复播放**。播放器 MPC-HC / PotPlayer 表现一致，解码器 LAV 全套。

用户第一反应是"是不是有缓存机制"。不是。进程内没有任何跨文件的格式缓存，
`DllCanUnloadNow` 恒 `S_FALSE` 只是钉住 DLL 不被卸载，与格式协商无关。

### 17.2 根因：基类选错（`CTransformFilter` → `CTransInPlaceFilter`）

1.0.3 及之前用 `CTransformFilter`（拷贝式变换）：输入/输出各有一套媒体类型，
**输出类型只能由 `GetMediaType` 静态生成**。当输出引脚已连接、输入引脚又被塞进一个新
格式时，基类会拿新输入类型去比对**已经过期的输出类型**：

```
CheckTransform(新输入类型, m_pOutput->CurrentMediaType())   // baseclasses/transfrm.cpp
```

旧的 `CheckTransform` 要求 isFloat / 位深 / 声道 / 采样率**全部相等**。LAV 切音轨后
只要其中任意一项变了（LAV Audio Decoder 常见：5.1→2.0、32f→16i、48k→44.1k），
这条精确比对必然失败 → `QueryAccept` 返回 `S_FALSE` → 动态切换失败。

万一硬连上了更糟：**输入已换成新格式、输出引脚还停在旧格式**，下游渲染器按旧块长
收新数据，整条音频链错位，播放器判定音频流坏死并把整个图停掉 —— 所以画面也一起停。

三个现象全部对上：

| 现象 | 实际原因 |
|---|---|
| 关音效也没用 | `Enabled=0` 只把 DSP 参数归零，滤镜仍在图里参与格式协商 |
| 移除滤镜 → 切好音轨 → 再加回，仍播不了 | 该文件当前音轨的格式和滤镜协商结果对不上，同一位置再次失败 |
| 必须把插件彻底移除才能播 | 换了一条不含本滤镜的链路 |

### 17.3 改法

1. **基类换成 `CTransInPlaceFilter`**（就地变换，本来就是它该干的活）。它把输入引脚的
   `CheckMediaType` 直接转发下游 `QueryAccept`，`CompleteConnect` 发现输入/输出类型
   不一致会自动 `ReconnectPin` 把新类型推下去。顺手删掉 `GetMediaType` /
   `CheckTransform` / `DecideBufferSize` 三个易错点，也不再需要输出分配器与样本拷贝。
2. **宽进透传**：任何 `MEDIATYPE_Audio` + `FORMAT_WaveFormatEx` 都接受；改不动的格式
   （AC3/DTS passthrough、>8 声道、怪位深）原样放过，`Transform` 恒返回 `S_OK`。
   音效滤镜不该成为图建不起来的原因。
3. 运行中格式变更有**两条入口**都处理：`SetMediaType(PINDIR_INPUT)`，以及采样自带的
   `AM_MEDIA_TYPE`（`IMediaSample::GetMediaType`）。
4. `nBlockAlign` 不再一刀切拒绝，24-in-32 这类容器填充按 `nBlockAlign / ch` 走。
5. 顺带拆掉 `bassmax_tray.cpp` 的定时炸弹：析构里的 `WaitForSingleObject(2000)` 删除
   （它跑在播放器拆图线程上，等 2 秒 = 画面卡 2 秒）；托盘线程改为每进程一个、
   活到进程结束，不再出现新旧线程抢 `g_nid` / `HICON`。

### 17.4 验证

新增 `bassmax_dshow/test/test_host.cpp`（LoadLibrary + `DllGetClassObject` 直接建图，
不依赖注册表）：WAV → BassMax → Null Renderer，2ch / 6ch 交替跑 5 轮。

| 检查项 | 1.0.3 | 1.0.4 |
|---|---|---|
| `QueryAccept(6ch/48k/float)` 运行中切换 | `S_FALSE` (1) | `S_OK` (0) |
| 滤镜拆除耗时（图释放） | 约 2000 ms | 0 ms |
| 整图跑通 | — | 5/5 轮 `PASS` |

用户实测：MPC-HC / PotPlayer + LAV 全套，MKV 多音轨来回切换正常，不再停流。

### 17.5 版本与部署

- `version.h` → `1.0.4`；`.ax` **187,904 B**，`FileVersion 1.0.4.0`，
  SHA256 前 16 位 `0dbcea5d8b8e8eab`。
- 归档：`_publish/bassmax_dshow.ax` 同步为 1.0.4；git 标签 `v1.0.4`，GitHub Release
  `BassMax 1.0.4` 附带三个产物。
- `bassmax_core.hpp` **一行未改**，DSP 输出与 1.0.3 逐位相同；本次只动滤镜内核与托盘线程。


---

## 18. mpv 集成（2026-11-11）— `bassmax_relay.exe`

### 18.1 出发点

mpv 无法挂任何外部音频 DSP，逐条查证过：

| 尝试 | 结果 |
|---|---|
| `--af=lavfi=[ladspa]` / `[lv2]` | `No such filter` —— shinchiro 构建未编入 |
| 替换 `OpenAL32.dll` 代理 | mpv.exe 导入表无 OPENAL32.dll，openal AO 静态链接 |
| `--ao=pcm` 写命名管道接力 | pcm AO 是 untimed（30 秒音频 164 ms 写完），mpv 关闭 A/V 同步 |
| 重编 mpv 加 `af=bassmax` | 唯一干净解，但需 MSYS2/mingw 全套依赖，且要顶掉现有构建 |

四个 AO 全静态 → 只能插在设备层。本机已装 VB-Audio Virtual Cable，
于是：`mpv -> CABLE Input -> 中继 -> 扬声器`。

### 18.2 实现要点

- 采集 CABLE Output（原生格式，本机 96 kHz float），跑同一份 `bassmax_core.hpp`，
  渲染到默认播放设备并请求 96 kHz + `AUTOCONVERTPCM`，由引擎做 96k->48k。
- 环形缓冲 1 秒容量，目标水位 40 ms，漂移修正每次回调 ≤64 帧（0.67 ms），
  不会出现大段补静音的可闻断层。
- 参数走 `HKCU\Software\BassMax`（与滤镜共用），500 ms 轮询热加载；`Enabled=0` 纯透传。
- 命名互斥量 `Local\BassMaxRelayInstance` 单实例；**互斥量检查在 LogOpen 之前**，
  否则 mpv 每次开文件拉一次中继都会把在跑实例的日志截断。

### 18.3 五个坑

1. **采集端 `AUTOCONVERTPCM` 掉 9% 帧率**：空载 30.7 s 只收到 28 s 音频，
   表现为整链慢 9% + 渲染端持续补静音。改法：采集端用原生格式，转换放渲染端。
   修完 31 s 墙钟收 31 s 音频，`ins`/`drop`/`underrun` 全 0。
2. **环形缓冲满/空判断**：`(cap - w + r) % cap` 在环空时算出 0，永久推不进去；
   改成先算 `used` 再取 `(cap - used)/2`。
3. **`setvbuf(f, nullptr, _IOLBF, 0)`**：MSVC CRT 判无效参数 → `__fastfail`，
   退出码 `0xC0000409`，无任何输出（日志文件已创建但为空）。改为每行显式 `fflush`。
4. **从 mpv 拉起常驻进程不能用同步 `subprocess`**：`mp.command_native` 会阻塞到
   子进程退出，而中继 `--idle 0` 永不退出 → mpv 卡死在脚本加载阶段（脚本 msg 打完
   就没了下文，无 `AO:`、无 `A:` 进度、无报错）。之所以"手动先开中继再放片"测不出来：
   新实例撞上 `Local\BassMaxRelayInstance` 互斥量立刻返回，同步调用瞬间结束。
   两条独立修复：
   - Lua 改 `mp.command_native_async`，并 `capture_stdout/stderr=false`
     （常驻进程的输出会让 mpv 一直攒在内存里）。
   - exe 加 `--detach`，把继承来的 stdin/stdout/stderr `freopen` 到 `NUL`。
     Windows 子进程会继承父进程标准句柄，常驻子进程活着就会让
     `timeout mpv ... | cat` / `$(mpv ...)` 等不到 EOF —— mpv 早退出了 shell 还挂着。
     实测 `timeout 10 mpv --loop-file=inf | cat`：加 `--detach` 准时 10 s 返回，不加则一直挂。
5. **`printf` 的 `%ls` 吞整行**：默认 `"C"` locale 无法把中文宽串转多字节，
   MSVC 的处理是整个 printf 返回 −1 且零输出（不是乱码，是整行消失）。
   现象：`--list` 的 `== 输出 (播放) ==` 只剩 `==`，日志里
   `采集: %ls | 渲染: %ls | ring=%dms idle=%ds` 变成空行。
   wmain 第一句加 `setlocale(LC_ALL, ".UTF-8")` 解决（exe 增大约 31 KB，
   因为拉进了 locale 支持的 CRT 代码，可接受）。

### 18.4 mpv 侧

`portable_config` 新增 `bassmax.conf`（`include` 在 `audio.conf` 之后）、
`scripts/bassmax-relay.lua`、`script-opts/bassmax-relay.conf`，
`input.conf` 加 `Ctrl+b`(切换) / `Ctrl+←/→`(音画偏移)。

**`audio-channels` 必须是 `auto`**：`audio.conf` 的 mode 0 写的是 `auto-safe`，
该值在 VB-Cable 端点上会让 WASAPI AO 初始化失败，mpv 静默丢弃整条音轨
（`aid` 停在 `auto`，无声音无报错，`audio-out-params` 不可用）。

**端点解析改成按描述匹配（2026-11-11 晚）**：原来 `cable=` 写死
`wasapi/{GUID}`，靠"设备不存在才纠正"兜底。这个逻辑在换线缆时是**危险**的——
旧 GUID 可能依然存在（用户本来就有一对录音用的 CABLE），于是条件不成立，
声音被静悄悄送进错的那条。现在的规则：

- `cable=CABLE Input` 写描述片段，启动时匹配；写 `wasapi/{GUID}` 时优先认、
  失效自动回退到 `pattern`。
- 新增 `force=yes`：启动时**无条件**把 `audio-device` 改到解析结果。
- 采集端 `--capture` 由发送端描述把 `Input` 换成 `Output` 推导
  （VB-Audio 的命名是成对的），可用 `capdevice=` 覆盖。
- 实测：单线缆环境下解析出 `CABLE Output (VB-Audio Virtual Cable)`，
  峰入 0.199 / 峰出 0.572 不变。

**线缆共用问题（用户提出）**：VB-Cable 是用户自己装的、用于录音的设备，
mpv 与中继共用同一对会双向污染：录到的东西混进片子声；别人往 Input 送的素材
被中继当"该播的"放出来（可能啸叫）；对方用独占模式则直接打不开（中继先占）。
结论是给 mpv 单独一路（VB-CABLE A+B 的 CABLE-A），用户已选此方案，
待其安装后把 `cable=` 改成 `CABLE-A Input` 即可，其余自动跟随。

> 另注：中继渲染端是"系统默认设备"，本机实测为
> `27G7K-Ultra (NVIDIA High Definition Audio)`（HDMI），不是 Realtek 扬声器。
> 要钉死用 `args=... --render "扬声器"`。

### 18.5 验证

| 项 | 结果 |
|---|---|
| DSP 自检（旁路/驱动 0-100%/满幅限幅） | 旁路逐样本偏差 0；满幅 60 Hz 峰值 0.9786 未溢出 |
| 与 `bassmax_cli` 参考对照 | 稳态 RMS −10.65 vs −10.67 dBFS；峰值 0.406 vs 0.4061 |
| 连续播放 41 s | 入 41 s / 出 41 s，underrun 0、drop 0、补静音 0，ring 3522 帧不动 |
| 实时性 | 30 s 文件播放耗时 30.1 s |
| `Ctrl+b` 实时切换 | 中继峰入 0.244 → 切直连 0.000 → 切回 0.244，切换过程无爆音 |
| 冷启动（中继未跑，脚本自启） | 匹配设备→首帧 290 ms；峰入 0.199 / 峰出 0.572，underrun 0 drop 0 |
| 跨循环边界 41 s（`--loop-file=inf`） | 入 41 s / 出 41 s，underrun 0 drop 0，ring 1730 帧过边界不变 |
| 管道场景 | `timeout 10 mpv --loop-file=inf \| cat` 10 s 准时返回，不挂 shell |

> 冷启动用的是自造 220 Hz + 440 Hz 混合信号（理论峰值 0.1985），实测峰入 0.199，
> 说明采集链是样本级正确的；峰出 0.572 即 +9.1 dB，DSP 确实在链路里。

> 开头约 20 ms 会冲到限幅天花板 0.978，属算法冷启动行为（静音期间向上压缩增益顶到最大），
> 用 CLI 处理"4 秒静音 + 音调"可复现同样的 0.975 峰值，与中继无关。

## 19. mpv 右键菜单汉化 + 增项（2026-11-11）

**现象**：mpv 右键菜单全是英文。

**结论**：不用改 exe。菜单项来自一个纯文本 `menu.conf`
（`player/lua/select.lua` 里 `menu_conf_path = "~~/menu.conf"`）；
`mpv.exe` 里编进去的英文版只是**兜底**（源码 `etc/menu.conf` → 编译期转成
`etc/menu.conf.inc` 塞进 `default-menu` 属性）。外部文件存在就整个覆盖它。

所以做法是：新建 `portable_config/menu.conf`，重启 mpv 生效。

### 19.1 格式（照抄时最容易错的三点）

```
标题<TAB>命令<TAB>状态条件...
```

- **缩进用 Tab**，一层一个 Tab；空格不算层级（`%s*` 会被剥掉再比长度）。
- **空行 = 分隔线**，但它属于哪一层由**下一行**的缩进决定 —— 分隔线后紧跟的行
  必须是同一层，否则菜单结构会错位。
- **不支持 `#` 注释**！`select.lua` 逐行解析，`#` 开头的行会变成一个标题为
  `#...` 的菜单项。要写说明就放这个文档里，别放 menu.conf。
- `&` 是助记键（中文标题写成 `播放(&P)`，Windows 会显示成"播放(P)"带下划线）；
  `&&` 才是真的 `&`。
- 状态条件：`checked=…` / `disabled=…` / `hidden=…`，值是 mpv 表达式，
  可用 `p["current-tracks/video/image"]`、`speed`、`idle_active` 等。
- `$playlist` `$tracks` `$chapters` `$editions` `$profiles` `$audio-devices`
  `$video-tracks` `$audio-tracks` `$sub-tracks` 是内置动态子菜单。

### 19.2 这次加的东西

在原版英文菜单 1:1 翻译的基础上，多出两个分组（原版没有）：

| 位置 | 项 | 命令 |
|---|---|---|
| 画面 → HDR | HDR 直通 / 色调映射 | `script-message hdr-toggle`（= F7） |
| | 当前 HDR 状态 | `script-message hdr-status`（= F6） |
| | 恢复系统 HDR | `script-message hdr-restore`（= F8） |
| | 直通档位 A/B 对比 | `script-message tone-ab`（= F5） |
| 音频 → BassMax | 开启 / 关闭增强 | `script-binding bassmax-toggle`（= Ctrl+B） |
| | 音画提前 10 毫秒 | `script-binding bassmax-delay-plus`（= Ctrl+→） |
| | 音画延后 10 毫秒 | `script-binding bassmax-delay-minus`（= Ctrl+←） |

另外把原版分散的项归了类：硬解放进「画面」，截图三项放一起，
「画面居中」「不做缩放」改成能看懂的中文。

### 19.3 怎么验证菜单真的解析对了

菜单解析出错时 mpv 只弹一句 `menu.conf is malformed`，很容易漏。
可靠的验证办法是把它 dump 出来看：

```lua
-- 临时脚本, 用完删掉
local utils = require "mp.utils"
local done = false
mp.observe_property("vo-configured", "bool", function(_, v)
    if v and not done then
        done = true
        mp.add_timeout(0.4, function ()
            local f = io.open("D:/menu_dump.json", "w")
            f:write(utils.format_json(mp.get_property_native("menu-data") or {}))
            f:close()
            mp.command("quit")
        end)
    end
end)
```

```bash
mpv.exe --no-audio --window-minimized=yes --image-display-duration=5 \
        --script=D:/dump.lua D:/test.png
```

`menu_dump.json` 里能看到树形结构、每项的 `cmd` / `state`。
实测本机导出 18 个顶层菜单、125 个可执行项，中文全部正常。

### 19.4 一个已知限制

原版菜单里的「打开文件」是不存在的：mpv 没有 `open-file` 命令，
上游也没提供文件对话框。所以这一项没有加，只保留了「剪贴板内容」。
要文件对话框得靠 AHK 壳或者第三方脚本。

## 20. 独立托盘开关（bassmax_tray.exe，2026-11-11）

**需求**：右下角要有 BassMax 图标，**左键和右键单击都只切总开关**（右键菜单属锦上添花）。

### 20.1 为什么不能复用 DShow 的托盘

`bassmax_dshow/bassmax_tray.cpp` 里的托盘线程活在**滤镜 DLL 内部**：只有
`StartTray()` 被调用（= 有实例被 `CoCreateInstance` 出来）才启动，线程还靠
`g_ref` 计数决定图标显不显示。mpv 用 `bassmax_relay.exe` 或内置 `af_bassmax`，
根本没有 DShow 实例，`g_ref` 恒为 0，图标永远不出现。

结论：**必须有一个独立进程**。新建 `bassmax_tray/`，217 KB，`/MT` 静态链接，
资源里塞 `bassmax.ico` / `bassmax_off.ico` + 版本块。

### 20.2 交互设计（四个键位都要想清楚）

| 操作 | 结果 | 为什么这么定 |
|---|---|---|
| 左键单击 | 切开关 | 用户明确要求 |
| 右键单击 | 切开关 | 同上，**不弹菜单** |
| 左键双击 | 设置窗口 | 双击序列会"切两次"，净效果正好抵消，不用加延时判定 |
| 中键单击 | 菜单（设置 / 开机启动 / 退出） | 左右键都占满了，退出没地方放 |

双击那条**实测过**：`Enabled` 双击前后都是 1，同时弹出「BassMax 音频增强」窗口。
若改用 `SetTimer(GetDoubleClickTime())` 去等双击判定，每次单击都要等半秒，
手感直接废掉。

### 20.3 状态同步（三方共用一个值）

`HKCU\Software\BassMax\Enabled`（REG_SZ `"0"`/`"1"`，与 `bassmax_settings.cpp`
里 `WriteStr` 的格式一致）。实测时间线：

```
18:42:58.150  参数: Enabled=1 ... -> DSP 开
18:43:03.250  参数: Enabled=0 ... -> DSP 透传     <- 托盘左键点击
18:43:06.804  参数: Enabled=1 ... -> DSP 开       <- 托盘右键点击
18:43:08.321  状态: 入 10s 出 10s | underrun 0 drop 0 | 峰入 0.199 峰出 0.564
```

中继 500 ms、mpv 滤镜 200 ms 各自轮询，托盘点完不到半秒就生效；反方向也通
（属性页改了，托盘 500 ms 内换图标颜色）。

### 20.4 设置窗口复用 ax 里的对话框

不复制 UI：托盘 `ShellExecute` 起系统自带的 `rundll32`（家族目录下的那个），
参数是 `"<ax路径>",BassMaxConfig` —— 和独立设置入口走同一条路。ax 路径三级兜底：

1. `HKCR\CLSID\{C41F7D22-…-C9B1}\InprocServer32` 的默认值（最准）
2. 和自己同目录的 `bassmax_dshow.ax`
3. `HKCU\Software\BassMax\AxPath`（手写兜底）

本机 ax 实际在 `<安装根>\Codecs\bassmax_dshow.ax`，
托盘就装在同一目录（这样第 2 级必然命中）。

### 20.5 Win11 的坑：新图标落在溢出区

**第一次运行时图标不在任务栏上，在 `^` 溢出区里。** 截图核对过：主托盘当时只有
`^`、一个柱状图图标、WorkBuddy、红圈 V、QQ、微信、显示器和时钟，没有 BassMax。

这是 shell 对所有新托盘程序的默认策略，与程序无关。让图标常驻只有一条路：
点 `^` 把它**拖到**任务栏上（或在 设置 → 个性化 → 任务栏 → 其他系统托盘图标 里打开）。
shell 把"哪些常驻"记在 `HKCU\Control Panel\NotifyIconSettings\<哈希>`，
哈希由 shell 自己算（本机现有条目如 `14259807322220025806`、`3808503084256728877`），
第三方没法可靠地预先写 `IsPromoted=1`，所以这一步只能手动做一次、之后永久记住。

另一个坑：从 shell 里 `Popen` 起的托盘，父进程结束时会被一起带走（本机实测进程
几分钟后消失）。要常驻得用独立方式拉起（`Start-Process` 或双击）。

### 20.6 两个编译期小坑

1. `.rc` 里必须 `#include <winver.h>`，否则 `VOS_NT_WINDOWS32` 报 `RC2104`。
2. `swprintf_s` 需要 `<stdio.h>`；`HMENU g_menu` 别漏声明 —— 这两个是首次编译的实际报错。

### 20.7 部署与启动

```
<安装根>\Codecs\bassmax_tray.exe
```

开机自启走程序自己的中键菜单（写 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\BassMaxTray`），
不额外塞快捷方式。

> 上面这条 20.7 已被 21 节取代：托盘改由 `mplayerl.exe` 拉起，不再开机自启。

---

## 21. 托盘生命周期改由播放器引导器托管（2026-11-11）

**需求**：启动 mpv 并不会自动带出 `bassmax_tray.exe`。与其让它开机自启常驻，
不如让引导器 `mplayerl.exe` 顺手拉起来，播放器关掉它自己也退。

### 21.1 两处改动

| 程序 | 改动 |
|---|---|
| `mplayerl.exe`（`2026-11-03-00-16-22/native64/src/mplayerl.c`） | 启动播放器前先拉起 `Codecs\bassmax_tray.exe --follow "<播放器文件名>"` |
| `bassmax_tray.exe`（`bassmax_tray/bassmax_tray.cpp`） | 新增 `--follow` 跟随模式；去掉中键菜单里的"开机自动启动" |

**只对 mpv 生效**：`mplayerl.exe` 只在 `mplayerl.ini` 的 `MainPlayer` 文件名以
`mpv` 开头时才拉托盘，MPC-HC / PotPlayer 走完全原来的逻辑。

### 21.2 跟随模式的三条时间线

| 情形 | 行为 | 常量 |
|---|---|---|
| 播放器进程在 | 正常驻留 | — |
| 播放器全部退出 | 2.5 s 后自退 | `2500 ms` |
| 30 s 内一直没等到播放器 | 自退（启动失败不留空图标） | `30000 ms` |

判定用 `CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS)` 比对 `szExeFile`，
逗号分隔支持多个名字，大小写不敏感。快照失败时按"还在"处理，避免把自己误杀。

**为什么不是等 PID**：mpv 可能一次开多个实例，PID 只能盯一个；
按进程名盯着才能一次覆盖所有实例，而 `mplayerl` 每次启动都会尝试再拉一次托盘，
单实例互斥量（`Local\BassMaxTraySingleton`）保证第二个立刻退出、不会多出图标。

### 21.3 不再需要开机自启

老版本往 `Run` 里写过 `BassMaxTray`。跟随模式启动时会把这条值删掉
（`DeleteLegacyStartup()`），中键菜单也只剩「设置 / 退出」。

### 21.4 验证记录

| 场景 | 结果 |
|---|---|
| `--follow mpv.exe` + ping 冒充 mpv，10 s 后结束 | 托盘随之退出 |
| `--follow mpv.exe`，mpv 根本不存在 | 30 s 后自退 |
| 同时起两个托盘实例 | 进程数始终 1（互斥量生效） |
| `MainPlayer=ping.exe`（非 mpv） | 托盘 0，播放器正常起来 |
| `MainPlayer=…\mpv\mpv.exe`（真实 mpv） | mpv 1 / 托盘 1；kill mpv 后 5 s 内托盘 0 |
| 本机 `MainPlayer=mpc-hc64.exe` | 托盘不启动 —— 符合"其它播放器按原逻辑" |

### 21.5 编译

```bash
# 托盘
cd bassmax_tray && bash build.sh          # dist/bassmax_tray.exe

# 引导器 (MSVC, 显式指定 INCLUDE/LIB, 不用 vcvars64.bat)
#   见 native64/build.cmd；只需 /O1 /MT /utf-8 + wWinMainCRTStartup
```

部署位置：

```
<安装根>\mplayerl.exe
<安装根>\Codecs\bassmax_tray.exe
```

## 22. 1.0.7（2026-11-26）— 面板显示滤镜真实输入声道

### 起因
MpvSettings 1.0.4 曾断言「mpv 的 HDMI 只能 2ch，不是音效滤镜的问题」。2026-11-26 复测推翻：
mpv 的 `af=bassmax` 位于 AO 下混**之前**，5.1 音轨以 **6ch** 进入滤镜，驱动被 `clamp_drive()` 压到 60%；
AO 的 2ch 是下混之后的结果。`audio-out-params` 测不到这一点。
`--audio-channels=stereo` 也救不了（实测滤镜仍 6ch），必须先下混再进滤镜。

### 改动
- `af_bassmax.c`：`process()` 1 s 节流调用新增 `bm_publish_input()`，上报滤镜实际输入。
- `bassmax_core_c.cpp`：新增 `bm_publish_input()`，写 `HKCU\Software\BassMax`：
  `InputChannels` / `InputLayout` / `InputRate` / `InputStamp`（REG_QWORD，5 s 过期）。
- DShow 侧 `bassmax_settings.cpp/.h` 新增 `SetInputInfo()` / `GetInputInfo()`；
  `bassmax_dsp.cpp` 的 `SetFormat()` 写完整布局，`Tick()` 每秒续 stamp。
- `bassmax.rc`：两个对话框在预设按钮右侧新增「滤镜输入」只读文本；
  `bassmax_ui.h` 的 `UiUpdateInput()` + 两个 500 ms 定时器刷新。
- `version.h` → 1.0.7；`bassmax_dshow.ax` 191,488 B / md5 `bba08f93eca995b2cebe19c70630ac8d`。

### 验证
`MpvSettings\_verify\stage108_input_probe.py` 9/9：
未播放显示 `—`；6ch 播放显示 `6ch / 5.1(side) · 48.0kHz`；
lavfi 下混后显示 `2ch`；停止 6 s 回退 `—`。截图 `_verify\stage108_panel_6ch.png`。

### 边界
面板显示的是滤镜输入，不是最终输出——看到 `6ch` 而 AO 是 `2ch` 是正常的。
两个播放器同时播会竞争同一组注册表键，显示最后写入者。

## 23. 托盘双击与中键统一（2026-11-26）

### 起因
`bassmax_tray.exe` 双击直接调 `OpenSettings()` 开独立设置窗口，中键弹托盘菜单，两套 UI 观感不一致；
双击消息序列还会把总开关切两次（净效果抵消）。用户要求二者统一。

### 改动
- `bassmax_tray.cpp`：`WM_LBUTTONDBLCLK` 由 `OpenSettings()` 改为 `ShowMenu(hwnd)`，与中键完全一致。
- 菜单里点「设置」才进 `OpenSettings()`；悬浮提示改为「双击/中键 菜单」。
- 重编 `bassmax_tray.exe`（MSVC /MT），部署安装目录 `Codecs\` 与 `12.mpv\`，三处 md5
  `d420a49abeb804b41f3fb4a7d86ff010`。版本资源仍 1.0.0.0，未升版。

### 验证
`MpvSettings\_verify\stage_tray_gesture_probe.py`：真启动托盘后分别发双击/中键回调消息，
两者都是「菜单窗口=1，设置窗口=无」，PASS。备份 `_bak_tray_20261126_2358\`。

## 24. decoder 补齐：输入声道上报 + 双击开设置（2026-11-27）

### 起因
MPC-BE 播放时设置面板红框显示「未播放」，且 decoder 托盘没有设置入口（只能用外部
setting.exe 开）。根因两条，都源于昨天改动只覆盖了 dshow.ax：
1. `bassmax_decoder.ax` 停在 11-11 的旧构建，二进制里没有 `InputChannels` / `InputStamp`
   上报代码。它和 dshow.ax 共用 `bassmax_dsp.cpp` 源码，但只重编了后者。
2. decoder 托盘注释明写「没有设置对话框资源，不绑设置窗口」——当初为躲属性页 CLSID
   冲突砍的。用户拍板：不用重复集成界面，直接调通用命令即可。

### 改动
- `bassmax_decoder_tray.cpp`：新增 `FindDshowAx()`（CLSID 注册 > 同目录 > AxPath 三级兜底）
  与 `OpenSettings()`；`WM_LBUTTONDBLCLK` 调通用命令 `rundll32 "…\bassmax_dshow.ax",BassMaxConfig`；
  悬浮提示改「左/右键 开关　双击 设置」。左/右键单击仍是切总开关，双击两次 UP 抵消。
- 重编 `bassmax_decoder.ax`（带上新版 `bassmax_dsp.cpp` 的 `SetInputInfo` / `Tick` 续 stamp），
  182,784 B / md5 `d92952c8f5d04cc345413fe769980614`，部署 Codecs 与 `_publish`。
  二进制内 `InputChannels` / `BassMaxConfig` 均命中。
- 共用注册表是这套方案成立的前提：两个 .ax 读写同一份 `HKCU\Software\BassMax`，
  decoder 不需要自己的对话框资源。

### 验证
`MpvSettings\_verify\stage_decoder_20261127_probe.py` 10/10：
先清空 `InputChannels=0` / `InputStamp=0`，用现成 DirectShow host 播 5.1 测试片，
decoder 自行写回 `6ch / 48000Hz / 5.1` 且 stamp 新鲜；dshow.ax 导出 `BassMaxConfig`、
CLSID 注册路径存在；decoder.ax 含两项新字符串。备份 `_bak_dec_20261127_0018\`。

## 25. decoder 托盘加中键开设置（2026-11-27）

### 起因
decoder 托盘只有双击开设置。双击的消息序列是 `LBUTTONUP -> LBUTTONDBLCLK -> LBUTTONUP`，
前后两个 UP 各切一次开关，净效果虽然不变，但播放中能看到音效瞬间关-开、图标闪一下。
用户要求加中键：中键是单条 `WM_MBUTTONUP`，不碰开关，只开设置，更稳。

### 改动
- `bassmax_decoder_tray.cpp`：`kTrayMsg` 增加 `WM_MBUTTONUP -> OpenSettings()`；
  双击分支保留（兼容旧习惯）。悬浮提示改「左/右键 开关　中键 设置」，注释同步说明为什么主推中键。
- `OpenSettings()` 加 1 秒去重（`GetTickCount64`，非阻塞）：中键连点不会起两个设置宿主进程、
  两个窗口同时改注册表。被拦下时写 `OpenSettings: debounced (N ms)` 日志。
- 重编 `bassmax_decoder.ax`，182,784 B / md5 `ea6818071e72cc34dec519d756166881`，
  部署 Codecs 与 `_publish`。二进制内「中键 设置」命中 1 次，旧「双击 设置」为 0。

### 验证
`MpvSettings\_verify\stage_decoder_mb_20261127_probe.py` **10/10**：真起播放宿主，按 PID 找到
decoder 托盘窗口后直接投递回调消息——
中键「面板=1、开关不变」；连发两次中键「面板仍=1」（去重生效）；双击「面板=1、开关不变」；
左键「开关翻转并可还原」。备份 `_bak_dec_mb_20261127\`。

### 踩坑记录
探针第一版把 `WM_LBUTTONUP` 写成 `0x0201`（其实是 `WM_LBUTTONDOWN`），左键用例一直 FAIL，
一度怀疑新加的按键分支有问题。加日志打印常量后才发现 `WM_LBUTTONUP == 0x0202`。
教训：探针投递鼠标消息时先把 DOWN/UP 常量核对清楚，别用记忆值。

## 26. 三托盘统一最简交互 + 版本 1.0.8（2026-11-28）

### 起因
三个托盘各自演化出不同手势：独立 `bassmax_tray.exe` 左右键都切开关、双击/中键弹菜单
（菜单里才有「设置 / 退出」）；`decoder.ax` 左右键切开关、双击/中键开设置；
`dshow.ax` 左键设置、右键开关。用户要求全部收敛成「左键设置、右键开关」，
双击/中键一律不响应，也不保留退出项（关播放器自动退）。版本统一 1.0.8。

### 改动
- `bassmax_tray/bassmax_tray.cpp`：左键走 `OpenSettings()`，右键保留 `Toggle()`；
  删除 `ShowMenu()`、`IDM_SETTINGS/IDM_QUIT`、`WM_COMMAND` 菜单分支、双击/中键分支和
  `g_menu`。`OpenSettings()` 加 1 秒去重（双击 = 两次左键，只开一个窗口）。
- `bassmax_decoder/bassmax_decoder_tray.cpp`：左键由 `Toggle` 改为 `OpenSettings()`，
  右键保留 `Toggle()`（签名简化、日志固定 `RIGHT CLICK`）；删除双击/中键分支。
  `OpenSettings()` 原有 1 秒去重继续复用。
- `bassmax_dshow`：交互本来就是最简，**只改 `version.h` → 1.0.8**，托盘逻辑零改动。
- 版本资源统一 1.0.8.0：`bassmax_tray.rc` 由 1.0.0.0 升上来；`bassmax_decoder.rc`
  原本没有 VERSIONINFO，新增块并复用 `../bassmax_dshow/version.h` 作为唯一来源，
  `build.sh` 的 rc 命令补 `/I../bassmax_dshow`。
- 文档同步：`README.md`（版本、形态表、验证汇总、decoder 托盘节）、
  `bassmax_tray/README.md`（交互表、已知限制），新建根目录 `更新计划总览.md`。

### 验证
- 三个 `build.sh` 全部零错误重编：`bassmax_tray.exe` 218,112 B、
  `bassmax_decoder.ax` 183,808 B、`bassmax_dshow.ax` 191,488 B。
- `VersionInfo` 三件产物均为 `FileVersion=ProductVersion=1.0.8.0`；
  二进制内新提示串命中、旧串「双击/中键 菜单」「中键 设置」均为 0。
- 实测独立托盘（投递 WM_TRAY 回调）：右键翻转并还原 `Enabled`，中键/双击不改开关、
  不开面板，左键打开设置面板。注册表已还原原值。
- **待补**：decoder / dshow 真播放器里各点一遍（本次只做了构建与独立托盘实测）。
  按仓库惯例，部署 `<安装根>\Codecs\` 与 `<项目根>\12.mpv\`
  之后再跑一遍手势探针。

## 27. 修复托盘 FileDescription 乱码 + 版本 1.0.9 + 重装后首次全量编译（2026-12-22）

### 起因
Win11「设置 → 个性化 → 任务栏 → 其他系统托盘图标」里 BassMax 一行显示
`BassMax 鎵樼洏鍥炬爣 (宸﹂敭璁剧疆 / 鍙抽敭寮€鍏?`。悬浮弹窗提示
`BassMax · 已开启 / 左键 设置 右键 关闭` 正常，说明问题不在 C++ 的 `szTip`，
而在 VERSIONINFO 的 `FileDescription`（任务栏设置读的就是它）。
另要求验证 2026-12-21 重装 VS 后首次完整编译，版本统一升到 1.0.9。

### 改动
- `bassmax_tray/bassmax_tray.rc`：加 `#pragma code_page(65001)`。
  该文件是 UTF-8 无 BOM，rc.exe 默认按 ANSI(CP936) 解析，把源码里的中文 UTF-8 字节
  当 GBK 读进 Unicode 资源；`bassmax_dshow/bassmax.rc` 早有这条 pragma，所以只有托盘中招。
  版本字段 1.0.8.0 → 1.0.9.0。
- `bassmax_dshow/version.h`：`BASSMAX_VER_PATCH` 与四个版本宏 → 1.0.9 / 1.0.9.0。
  `bassmax_decoder.rc` 与 `bassmax.rc` 都 include 它，自动跟升。
- `bassmax_decoder/build.sh`、`bassmax_dshow/build.sh`：补 `cd "$(dirname "$0")"`。
  两个脚本原本依赖调用者先进入子目录，从仓库根目录按 `更新计划总览.md` 的 SOP 执行
  会找不到 `.rc` 和 `.cpp`；并在 link 阶段加非零退出，避免 `set +e` 下失败仍打印 `BUILD SCRIPT DONE`。
- 文档同步：`README.md`、`更新计划总览.md`、`R:\KB\03-独家插件\01-三件总览.md`、`R:\KB\90-记忆\MEMORY.md`。
- 旧产物备份：`D:\MyMPC_CG_x64\_bak_{tray,decoder,dshow}_108_20261222_222528\`、
  部署件备份 `D:\MyMPC_CG_x64\_bak_deploy_108_20261222_222636\`。

### 验证
- 清掉三个 `obj/` 和旧产物，用 VS 2026 / MSVC 14.52.37025 + SDK 10.0.26100.0
  从仓库根目录依次跑三个 `build.sh`，全部 0 错误（仅 4 条既有 LNK4104 warning）：
  `bassmax_tray.exe` 218,624 B、`bassmax_decoder.ax` 185,344 B、`bassmax_dshow.ax` 192,512 B。
- 三件 `FileVersion` / `ProductVersion` 均为 `1.0.9.0`；`bassmax_tray.exe` 的
  `FileDescription` = `BassMax 托盘图标 (左键设置 / 右键开关)`，乱码串 0 命中。
- 二进制 UTF-16LE 字符串：托盘 `左键 设置　　右键 开关` 命中，dshow `左键设置   右键关闭` 命中，
  旧串「双击/中键 菜单」「中键 设置」0 命中。
- 部署到 `C:\Users\Administrator\MyMPC\Codecs\`、`D:\MyMPC_CG_x64\12.mpv\`、
  `_publish\`，三处 md5 一致；注册表 CLSID 指向的 dshow.ax 已是 1.0.9.0。
- 独立托盘手势探针（投递 WM_TRAY=0x8001）：右键翻转并还原 `Enabled`、中键/双击不改开关也不开面板、
  左键打开单个 `BassMax 音频增强` 窗口；测试后已关闭窗口、结束托盘并还原注册表。

### 踩坑记录
- **桌面托盘有两条独立的文案链路**：`szTip` 是 C++ `L"..."` 宽字符（弹窗提示，正常）；
  任务栏设置页显示的是 EXE 的 `FileDescription` 版本资源（经 rc.exe 生成，乱码）。
  只查 C++ 源码会误判成「弹窗没问题就没事」。
- rc.exe 不吃 `/utf-8` 编译参数，`#pragma code_page(65001)` 或 UTF-8 BOM 二选一；
  `cl.exe /utf-8` 只管 C++，不管 `.rc`。
