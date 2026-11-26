# bassmax_tray — 独立托盘开关

一个只有 9 MB 内存的小常驻程序：右下角一个图标，**左键或右键单击都只切总开关**。

## 为什么要有它

DShow 滤镜自带托盘，但那个线程活在**滤镜 DLL 里**——只有 DirectShow 播放器
（MPC-HC / PotPlayer）建了图才会启动。mpv 走的是 `bassmax_relay.exe` 或内置
`af_bassmax` 滤镜，没有 DShow 实例，所以右下角一直什么都不显示。

这个程序不依赖任何播放器，自己的生命周期跟着播放器走（见下）。

## 交互

| 操作 | 结果 |
|---|---|
| 左键单击 | 开 / 关总开关 |
| 右键单击 | 开 / 关总开关（**不弹菜单**） |
| 左键双击 | 打开设置窗口 |
| 中键单击 | 菜单：设置 / 退出 |

双击之所以不会把状态来回切两次：Windows 的双击消息序列是
`LBUTTONUP(切一次) → LBUTTONDBLCLK(开设置) → LBUTTONUP(又切一次)`，
两次切换正好抵消，净效果是"状态不变 + 打开设置"。所以不用为了判定双击
去加 500 ms 延时——那样每次单击开关都会有半秒延迟。

## 谁拉起它、什么时候退出

**不再开机自启。** 由 `mplayerl.exe` 在启动播放器时顺手拉起：

```
mplayerl.exe                     ← 读 mplayerl.ini 的 MainPlayer
  └─ Codecs\bassmax_tray.exe --follow "mpv.exe"
  └─ ShellExecute 播放器
```

`--follow <exe名[,exe名]>` 是跟随模式（进程名大小写不敏感，逗号可给多个）：

| 情形 | 行为 |
|---|---|
| 播放器进程出现 | 正常驻留 |
| 播放器全部退出，持续 2.5 s | 自己退出（留 2.5 s 给切歌/重开的间隙） |
| 起不来：30 s 内一直没等到播放器 | 自己退出，不留空图标 |
| 不带 `--follow` 手动双击 | 旧的常驻行为，不会自己退 |

`mplayerl.exe` 只在 `MainPlayer` 的文件名是 `mpv*.exe` 时才拉托盘；
其它播放器（MPC-HC / PotPlayer）完全走原来的逻辑，不受影响。

老版本写进 `HKCU\...\Run\BassMaxTray` 的值会在第一次跟随启动时被删掉。

## 状态在哪

`HKCU\Software\BassMax\Enabled`，字符串 `"0"` / `"1"`（和其他三个形态同一份）：

- 托盘切了 → 中继 500 ms 轮询、mpv 滤镜 200 ms 轮询，各自跟上
- 别处改了（属性页 / 注册表 / CLI）→ 托盘 500 ms 轮询把图标颜色改回来

图标：开启用 `bassmax.ico`（彩色），关闭用 `bassmax_off.ico`（灰色），
和 DShow 托盘、发布包里用的是同一对。

## 设置窗口从哪来

对话框在 `bassmax_dshow.ax` 里，托盘用系统自带的 `rundll32` 调它的导出
`BassMaxConfig`（和快捷方式走的是同一条路，不复制一份 UI）。ax 路径按三级找：

1. `HKCR\CLSID\{C41F7D22-…-C9B1}\InprocServer32` 的默认值（最准）
2. 和自己同目录的 `bassmax_dshow.ax`
3. `HKCU\Software\BassMax\AxPath`（手写兜底）

## 编译

```bash
bash build.sh          # 产物 dist/bassmax_tray.exe
```

MSVC / `/MT` 静态链接，单文件无依赖。资源里塞了两个 ico 和一个版本块。

## 部署

放在滤镜旁边就行（这样第 2 级兜底能找到 ax）：

```
C:\Users\Administrator\MyMPC\Codecs\bassmax_tray.exe
```

## Win11 的坑：图标默认在溢出区

**第一次运行时图标不会出现在任务栏上，而是在 `^` 溢出区里。** 这是 Win11
对所有新托盘程序的默认策略，跟程序本身无关。

两个办法让它常驻（任选，只做一次，之后永久记住）：

- 点 `^` 打开溢出区，把 BassMax 图标**拖到**任务栏上
- 设置 → 个性化 → 任务栏 → 其他系统托盘图标 → BassMax 打开

系统把"哪些图标常驻"记在 `HKCU\Control Panel\NotifyIconSettings\<哈希>` 里，
哈希由 shell 自己生成，第三方程序没法可靠地预先写入——所以只能手动拖一次。

## 已知限制

- 单实例：`Local\BassMaxTraySingleton` 互斥量，重复启动直接退出（不弹窗）
- 退出只能走中键菜单（左右键都给了开关，没有第三次点击可分配）
- 图标显隐不看注册表的 `TrayIcon` 值（那是 DShow 托盘的开关；本程序的意义
  就是"一直看得见"）
