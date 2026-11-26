// bassmax_core_c.cpp  —  把 header-only 的 BassMax 核心包成 C ABI
//
// mpv 本体是纯 C。bassmax_core.hpp 是 C++ (std::vector / 类), 直接让 C 文件
// include 它会牵扯整棵头文件树的 C++ 兼容性 (mpv 头里到处是 `new`、`this`
// 之类的成员名, 用 g++ 编会直接炸)。所以这里做一层最小的 C 桥:
// 只有本文件碰 C++ 和 <windows.h>, 滤镜侧只看到一个不透明指针。

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <new>

#include "bassmax_core.hpp"

struct bm_handle {
    bassmax::Core   core;
    bassmax::Params p;
    float           sr;
};

extern "C" {

struct bm_handle *bm_new(void)
{
    bm_handle *h = new (std::nothrow) bm_handle;
    if (h)
        h->sr = 0.f;
    return h;
}

void bm_free(struct bm_handle *h)
{
    delete h;
}

// 只清滤波状态, 不动系数
void bm_reset(struct bm_handle *h, float sr)
{
    if (h)
        h->core.reset(sr);
}

void bm_set(struct bm_handle *h, float drive, float bass, float treble,
            int preset, float sr)
{
    if (!h)
        return;
    bassmax::Params p;
    p.drive  = drive;
    p.bass   = bass;
    p.preset = preset;
    p.trim9k = treble;      // 高音旋钮 = 后置 9 kHz 高架 (不参与电平检测)
    h->p = p;
    h->core.setParams(p, sr);
    h->core.reset(0.f);     // setParams 已重建系数, 这里只清状态
    h->sr = sr;
}

// buf 必须是 interleaved stereo float
void bm_process(struct bm_handle *h, float *buf, int frames, float sr)
{
    if (!h || !buf || frames <= 0)
        return;
    h->core.process(buf, frames, sr);
}

// ---- 从 HKCU\Software\BassMax 读参数 (与 DShow 滤镜 / 托盘 / CLI 共用同一份) ----
// 返回 1 表示至少读到一项, 0 表示键不存在 (调用方保留默认值)。
// 单项缺失时保留传入值, 所以部分读也能用。

static bool read_num(HKEY hk, const wchar_t *name, double *out)
{
    DWORD type = 0, cb = 0;
    if (RegQueryValueExW(hk, name, nullptr, &type, nullptr, &cb) != ERROR_SUCCESS)
        return false;

    if (type == REG_DWORD) {
        DWORD v = 0, n = sizeof(v);
        if (RegQueryValueExW(hk, name, nullptr, &type, (BYTE *)&v, &n) != ERROR_SUCCESS)
            return false;
        *out = (double)v;
        return true;
    }
    if (type == REG_SZ || type == REG_EXPAND_SZ) {
        wchar_t buf[64] = {};
        DWORD n = cb < sizeof(buf) - 2 ? cb : (DWORD)(sizeof(buf) - 2);
        if (RegQueryValueExW(hk, name, nullptr, &type, (BYTE *)buf, &n) != ERROR_SUCCESS)
            return false;
        buf[63] = 0;
        *out = wcstod(buf, nullptr);
        return true;
    }
    return false;
}

// ---- 把滤镜真正收到的输入声道布局写进共享注册表 --------------------------
// 面板 (bassmax_dshow.ax) 的「滤镜输入声道」读的就是这几个键。
// 为什么必须从滤镜写: mpv 的 audio-out-params 是 AO 下混之后的结果 (本机永远 2ch),
// 而 BassMax 拿到的可能是 6ch —— 驱动会被限到 60%, 音量因此不同。
// stamp 用 GetTickCount64, 面板据此判断数据是否过期 (>5s 显示 "—")。
void bm_publish_input(int nch, int rate, const char *layout_utf8)
{
    HKEY hk = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\BassMax", 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &hk, nullptr) != ERROR_SUCCESS)
        return;

    DWORD d = (DWORD)(nch > 0 ? nch : 0);
    RegSetValueExW(hk, L"InputChannels", 0, REG_DWORD, (const BYTE *)&d, sizeof(d));
    d = (DWORD)(rate > 0 ? rate : 0);
    RegSetValueExW(hk, L"InputRate", 0, REG_DWORD, (const BYTE *)&d, sizeof(d));

    wchar_t wide[64] = {};
    if (layout_utf8 && *layout_utf8)
        MultiByteToWideChar(CP_UTF8, 0, layout_utf8, -1, wide, 64);
    RegSetValueExW(hk, L"InputLayout", 0, REG_SZ, (const BYTE *)wide,
                   (DWORD)((wcslen(wide) + 1) * sizeof(wchar_t)));

    ULONGLONG stamp = GetTickCount64();
    RegSetValueExW(hk, L"InputStamp", 0, REG_QWORD, (const BYTE *)&stamp, sizeof(stamp));
    RegCloseKey(hk);
}

int bm_registry(float *bass, float *treble, float *drive, int *preset,
                int *enabled)
{
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\BassMax", 0, KEY_READ, &hk)
        != ERROR_SUCCESS)
        return 0;

    double d = 0;
    if (bass && read_num(hk, L"Bass", &d))
        *bass = bassmax::clampf((float)d, -12.f, 12.f);
    if (treble && read_num(hk, L"Treble", &d))
        *treble = bassmax::clampf((float)d, -12.f, 12.f);
    if (drive && read_num(hk, L"Drive", &d))
        *drive = bassmax::clampf((float)d, 0.f, 1.f);
    if (preset && read_num(hk, L"Preset", &d))
        *preset = (int)bassmax::clampf((float)(int)d, 0, 5);
    if (enabled && read_num(hk, L"Enabled", &d))
        *enabled = (d != 0.0);

    RegCloseKey(hk);
    return 1;
}

} // extern "C"
