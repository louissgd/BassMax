// bassmax_relay.cpp — BassMax × mpv 音频中继
//
// 为什么需要它:
//   mpv 没有任何外部音频 DSP 的挂载点 —— 内置音频滤镜只有 lavfi 桥 (本机构建未编入
//   ladspa / lv2), 四个 AO (wasapi / openal / null / pcm) 全部静态链接进 mpv.exe,
//   连换 DLL 的机会都没有。唯一剩下的路就是在音频设备这一层插入。
//
// 架构:
//   mpv --audio-device=wasapi/{CABLE Input}  →  VB-Cable  →  本进程  →  真实声卡
//                                              (采集 CABLE Output)
//   中继路径上跑 bassmax::Core。因为 mpv 面对的仍然是一个真实的 WASAPI 端点 (时钟真实),
//   A/V 同步、拖动进度、变速全部不受影响, 代价只是一段固定延迟 (用 mpv 的 audio-delay 抵消)。
//
// 参数: 与 DirectShow 滤镜共用 HKCU\Software\BassMax (Bass / Treble / Drive / Preset /
//       Enabled), 播放中改注册表 500ms 内生效。Enabled=0 时本进程纯透传, 不会把声音弄没。
//
// 构建: build.bat (MSVC 2022+, /MT 静态链接, 单文件, 无 VC 运行库依赖)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <avrt.h>
#include <mmreg.h>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <clocale>
#include <cmath>
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <thread>
#include <algorithm>

#include "bassmax_core.hpp"
#include "bassmax_settings.h"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "avrt.lib")
#pragma comment(lib, "propsys.lib")

// KSDATAFORMAT_SUBTYPE_* 本地定义, 避免依赖 ksguid.lib
static const GUID kBmSubFloat = { 0x00000003, 0x0000, 0x0010,
                                  { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
static const GUID kBmSubPcm   = { 0x00000001, 0x0000, 0x0010,
                                  { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };

// ---------------------------------------------------------------- 日志
static FILE*            g_log = nullptr;
static CRITICAL_SECTION g_logCs;
static bool             g_verbose = false;

static void LogOpen(const wchar_t* path) {
    InitializeCriticalSection(&g_logCs);
    // _SH_DENYNO: 运行中也能用记事本/type 看日志 (fopen 默认独占, 调试时很碍事)
    g_log = _wfsopen(path, L"wb", _SH_DENYNO);
    // 不要在这里 setvbuf: MSVC 的 _IOLBF 配 size=0 会触发 invalid parameter -> __fastfail
    // (0xC0000409, 表现为进程静默秒退)。每行后面显式 fflush 就够了。
}

static void LogV(const char* fmt, va_list ap) {
    char body[2048];
    vsnprintf(body, sizeof(body), fmt, ap);
    SYSTEMTIME st; GetLocalTime(&st);
    char line[2200];
    snprintf(line, sizeof(line), "[%02d:%02d:%02d.%03d] %s\n",
             st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, body);
    EnterCriticalSection(&g_logCs);
    if (g_log) { fputs(line, g_log); fflush(g_log); }
    if (g_verbose) { fputs(line, stderr); }
    LeaveCriticalSection(&g_logCs);
}

static void Log(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt); LogV(fmt, ap); va_end(ap);
}

// ---------------------------------------------------------------- 格式
struct Fmt {
    int  ch     = 2;
    int  rate   = 48000;
    int  bytes  = 4;     // 每样本容器字节数 (按 nBlockAlign/nChannels 反推, 不信 wBitsPerSample)
    bool isFloat = true;
};

static Fmt FmtFrom(const WAVEFORMATEX* wf) {
    Fmt f;
    f.ch    = wf->nChannels ? wf->nChannels : 2;
    f.rate  = wf->nSamplesPerSec ? (int)wf->nSamplesPerSec : 48000;
    f.bytes = (wf->nBlockAlign && f.ch) ? wf->nBlockAlign / f.ch : 0;

    bool isFloat = false;
    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
        isFloat = true;
    } else if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        const WAVEFORMATEXTENSIBLE* we = (const WAVEFORMATEXTENSIBLE*)wf;
        isFloat = (IsEqualGUID(we->SubFormat, kBmSubFloat) != FALSE);
    }
    // 位深一律按容器字节数算: 24-in-32 只有 nBlockAlign/nChannels 能说清, 用 wBitsPerSample
    // 会算出 3 字节步进 -> 帧长偏移 -> 越界 (老版本 DirectShow 滤镜踩过这个坑)
    if (f.bytes <= 0) f.bytes = isFloat ? 4 : 2;
    f.isFloat = isFloat;
    return f;
}

// 读一个样本 -> float
static inline float ReadSample(const BYTE* p, int bytes, bool isFloat) {
    if (isFloat) {
        float v; memcpy(&v, p, 4); return v;
    }
    switch (bytes) {
    case 1: return ((int)p[0] - 128) * (1.0f / 128.0f);
    case 2: { short v; memcpy(&v, p, 2); return v * (1.0f / 32768.0f); }
    case 3: { int v = (int)((unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16));
              if (v & 0x800000) v |= (int)0xFF000000;
              return (float)(v * (1.0 / 8388608.0)); }
    case 4: { int v; memcpy(&v, p, 4); return (float)(v * (1.0 / 2147483648.0)); }
    default: return 0.f;
    }
}

static inline void WriteSample(BYTE* p, int bytes, bool isFloat, float v) {
    if (isFloat) { memcpy(p, &v, 4); return; }
    switch (bytes) {
    case 1: p[0] = (BYTE)((int)lrintf(bassmax::clampf(v, -1.f, 1.f) * 127.f) + 128); break;
    case 2: { short s = (short)lrintf(bassmax::clampf(v, -1.f, 1.f) * 32767.f); memcpy(p, &s, 2); } break;
    case 3: { int s = (int)lrintf(bassmax::clampf(v, -1.f, 1.f) * 8388607.f);
              p[0] = (BYTE)(s & 0xFF); p[1] = (BYTE)((s >> 8) & 0xFF); p[2] = (BYTE)((s >> 16) & 0xFF); } break;
    case 4: { int s = (int)llrint((double)bassmax::clampf(v, -1.f, 1.f) * 2147483647.0); memcpy(p, &s, 4); } break;
    default: break;
    }
}

// 任意格式 -> 交错立体声 float
static void ToStereoF(const BYTE* src, UINT32 frames, const Fmt& f, float* dst) {
    const BYTE* p = src;
    if (f.ch == 2) {
        for (UINT32 i = 0; i < frames; ++i) {
            dst[2 * i]     = ReadSample(p, f.bytes, f.isFloat); p += f.bytes;
            dst[2 * i + 1] = ReadSample(p, f.bytes, f.isFloat); p += f.bytes;
        }
    } else if (f.ch == 1) {
        for (UINT32 i = 0; i < frames; ++i) {
            float v = ReadSample(p, f.bytes, f.isFloat); p += f.bytes;
            dst[2 * i] = dst[2 * i + 1] = v;
        }
    } else {
        // >2 声道: 取前两声道 + 中置按 -3dB 并入 (VB-Cable 实际只会给 1~2 声道, 这里只做兜底)
        for (UINT32 i = 0; i < frames; ++i) {
            float l = ReadSample(p, f.bytes, f.isFloat);
            float r = ReadSample(p + f.bytes, f.bytes, f.isFloat);
            if (f.ch >= 3) {
                float c = ReadSample(p + 2 * f.bytes, f.bytes, f.isFloat) * 0.7071f;
                l += c; r += c;
            }
            dst[2 * i] = l; dst[2 * i + 1] = r;
            p += f.bytes * f.ch;
        }
    }
}

// 交错立体声 float -> 任意格式
static void FromStereoF(const float* src, UINT32 frames, const Fmt& f, BYTE* dst) {
    BYTE* p = dst;
    if (f.ch == 2) {
        for (UINT32 i = 0; i < frames; ++i) {
            WriteSample(p, f.bytes, f.isFloat, src[2 * i]);     p += f.bytes;
            WriteSample(p, f.bytes, f.isFloat, src[2 * i + 1]); p += f.bytes;
        }
    } else if (f.ch == 1) {
        for (UINT32 i = 0; i < frames; ++i) {
            WriteSample(p, f.bytes, f.isFloat, 0.5f * (src[2 * i] + src[2 * i + 1]));
            p += f.bytes;
        }
    } else {
        for (UINT32 i = 0; i < frames; ++i) {
            WriteSample(p, f.bytes, f.isFloat, src[2 * i]);     p += f.bytes;
            WriteSample(p, f.bytes, f.isFloat, src[2 * i + 1]); p += f.bytes;
            for (int c = 2; c < f.ch; ++c) { WriteSample(p, f.bytes, f.isFloat, 0.f); p += f.bytes; }
        }
    }
}

// ---------------------------------------------------------------- 环形缓冲 (SPSC)
class Ring {
public:
    void init(size_t frames) {
        buf_.assign(frames * 2, 0.f);
        cap_ = buf_.size();
        rd_.store(0, std::memory_order_relaxed);
        wr_.store(0, std::memory_order_relaxed);
    }
    size_t level() const {
        size_t w = wr_.load(std::memory_order_acquire);
        size_t r = rd_.load(std::memory_order_acquire);
        return (w >= r ? (w - r) : (cap_ - r + w)) / 2;
    }
    size_t push(const float* src, size_t frames) {
        size_t w = wr_.load(std::memory_order_relaxed);
        size_t r = rd_.load(std::memory_order_acquire);
        // 注意: 不能用 (cap - w + r) % cap 求空闲量 —— 环空时它算出 0, 变成"永远推不进去"
        size_t used  = (w >= r) ? (w - r) : (cap_ - r + w);
        size_t freeF = (cap_ - used) / 2;
        size_t n = (std::min)(frames, freeF);
        if (!n) return 0;
        size_t pos = w;
        size_t first = (std::min)(n * 2, cap_ - pos);
        memcpy(buf_.data() + pos, src, first * sizeof(float));
        if (first < n * 2) memcpy(buf_.data(), src + first, (n * 2 - first) * sizeof(float));
        wr_.store((pos + n * 2) % cap_, std::memory_order_release);
        return n;
    }
    size_t pop(float* dst, size_t frames) {
        size_t r = rd_.load(std::memory_order_relaxed);
        size_t w = wr_.load(std::memory_order_acquire);
        size_t availF = ((w >= r) ? (w - r) : (cap_ - r + w)) / 2;
        size_t n = (std::min)(frames, availF);
        if (!n) return 0;
        size_t first = (std::min)(n * 2, cap_ - r);
        memcpy(dst, buf_.data() + r, first * sizeof(float));
        if (first < n * 2) memcpy(dst + first, buf_.data(), (n * 2 - first) * sizeof(float));
        rd_.store((r + n * 2) % cap_, std::memory_order_release);
        return n;
    }
    void drop(size_t frames) {
        size_t r = rd_.load(std::memory_order_relaxed);
        size_t w = wr_.load(std::memory_order_acquire);
        size_t availF = ((w >= r) ? (w - r) : (cap_ - r + w)) / 2;
        size_t n = (std::min)(frames, availF);
        rd_.store((r + n * 2) % cap_, std::memory_order_release);
    }
    void clear() { rd_.store(wr_.load(std::memory_order_acquire), std::memory_order_release); }
private:
    std::vector<float> buf_;
    size_t cap_ = 0;
    std::atomic<size_t> rd_{ 0 }, wr_{ 0 };
};

// ---------------------------------------------------------------- 线性插值重采样
// 只在采集端与渲染端采样率不同时启用 (常见情况两端都是 48k, 此时完全不介入)
class Resampler {
public:
    void reset() { pos_ = 0.0; primed_ = false; last_[0] = last_[1] = 0.f; }
    // ratio = 输出率 / 输入率
    size_t process(const float* in, size_t nIn, double ratio, std::vector<float>& out) {
        out.clear();
        if (nIn == 0) return 0;
        if (!primed_) { last_[0] = in[0]; last_[1] = in[1]; primed_ = true; }
        double step = 1.0 / ratio;
        for (;;) {
            size_t i = (size_t)pos_;
            if (i >= nIn) break;
            double fr = pos_ - (double)i;
            float l0 = (i == 0) ? last_[0] : in[2 * (i - 1)];
            float r0 = (i == 0) ? last_[1] : in[2 * (i - 1) + 1];
            float l1 = in[2 * i], r1 = in[2 * i + 1];
            out.push_back(l0 + (l1 - l0) * (float)fr);
            out.push_back(r0 + (r1 - r0) * (float)fr);
            pos_ += step;
        }
        pos_ -= (double)nIn;
        if (pos_ < 0) pos_ = 0;
        last_[0] = in[2 * (nIn - 1)];
        last_[1] = in[2 * (nIn - 1) + 1];
        return out.size() / 2;
    }
private:
    double pos_ = 0.0;
    bool   primed_ = false;
    float  last_[2] = { 0.f, 0.f };
};

// ---------------------------------------------------------------- 设备查找
static std::wstring DeviceName(IMMDevice* dev) {
    std::wstring name;
    IPropertyStore* ps = nullptr;
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &ps)) && ps) {
        PROPVARIANT pv; PropVariantInit(&pv);
        if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR)
            name = pv.pwszVal;
        PropVariantClear(&pv);
        ps->Release();
    }
    return name;
}

static bool ContainsNoCase(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return true;
    if (hay.empty()) return false;
    std::wstring h = hay, n = needle;
    CharLowerBuffW(&h[0], (DWORD)h.size());
    CharLowerBuffW(&n[0], (DWORD)n.size());
    return h.find(n) != std::wstring::npos;
}

// substr 为空 -> 默认设备
static IMMDevice* FindDevice(IMMDeviceEnumerator* en, EDataFlow flow, const std::wstring& needle) {
    IMMDevice* dev = nullptr;
    if (needle.empty()) {
        if (FAILED(en->GetDefaultAudioEndpoint(flow, eConsole, &dev))) return nullptr;
        return dev;
    }
    IMMDeviceCollection* col = nullptr;
    if (FAILED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &col)) || !col) return nullptr;
    UINT n = 0; col->GetCount(&n);
    IMMDevice* first = nullptr;
    for (UINT i = 0; i < n; ++i) {
        IMMDevice* d = nullptr;
        if (FAILED(col->Item(i, &d)) || !d) continue;
        std::wstring nm = DeviceName(d);
        if (ContainsNoCase(nm, needle)) {
            Log("  匹配设备: %ls", nm.c_str());
            col->Release();
            return d;
        }
        if (!first) first = d; else d->Release();
    }
    col->Release();
    if (first) { Log("  未找到含 \"%ls\" 的设备, 退回第一个", needle.c_str()); return first; }
    return nullptr;
}

static void PrintW(const wchar_t* s) {
    char buf[1024];
    int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, buf, sizeof(buf) - 1, nullptr, nullptr);
    if (n > 0) { buf[n - 1] = 0; fputs(buf, stdout); }
}

static void ListDevices() {
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), (void**)&en)) || !en) {
        printf("枚举器创建失败\n"); return;
    }
    const wchar_t* flows[2] = { L"输出 (播放)", L"输入 (录音)" };
    EDataFlow fl[2] = { eRender, eCapture };
    for (int k = 0; k < 2; ++k) {
        printf("\n== %ls ==\n", flows[k]);
        IMMDeviceCollection* col = nullptr;
        if (FAILED(en->EnumAudioEndpoints(fl[k], DEVICE_STATE_ACTIVE, &col)) || !col) continue;
        UINT n = 0; col->GetCount(&n);
        for (UINT i = 0; i < n; ++i) {
            IMMDevice* d = nullptr;
            if (FAILED(col->Item(i, &d)) || !d) continue;
            LPWSTR id = nullptr; d->GetId(&id);
            printf("  ");
            PrintW(DeviceName(d).c_str());
            printf("\n      ");
            if (id) PrintW(id);
            printf("\n");
            if (id) CoTaskMemFree(id);
            d->Release();
        }
        col->Release();
    }
    IMMDevice* defR = nullptr;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &defR)) && defR) {
        printf("\n默认播放设备: "); PrintW(DeviceName(defR).c_str()); printf("\n");
        defR->Release();
    }
    en->Release();
}

// ---------------------------------------------------------------- WAV 导出 (调试)
struct WavDump {
    FILE* f = nullptr;
    UINT64 frames = 0;
    bool open(const wchar_t* path, int rate) {
        _wfopen_s(&f, path, L"wb");
        if (!f) return false;
        DWORD zero = 0;
        fwrite("RIFF", 1, 4, f);
        fwrite(&zero, 4, 1, f);
        fwrite("WAVEfmt ", 1, 8, f);
        DWORD sz = 16; fwrite(&sz, 4, 1, f);
        WORD tag = 3, ch = 2, ba = 8; DWORD br = (DWORD)rate * 8, sr = (DWORD)rate, bits = 32;
        fwrite(&tag, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f);
        fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
        fwrite("data", 1, 4, f);
        fwrite(&zero, 4, 1, f);
        return true;
    }
    void write(const float* pcm, size_t frames_) {
        if (!f) return;
        fwrite(pcm, sizeof(float) * 2, frames_, f);
        this->frames += frames_;
    }
    void close() {
        if (!f) return;
        DWORD dsz = (DWORD)(frames * 8);
        DWORD riff = dsz + 36;
        fseek(f, 4, SEEK_SET);  fwrite(&riff, 4, 1, f);
        fseek(f, 40, SEEK_SET); fwrite(&dsz, 4, 1, f);
        fclose(f); f = nullptr;
    }
};

// ---------------------------------------------------------------- 运行时
struct Runner {
    std::wstring capName, renName;
    int  ringMs   = 40;
    int  idleSec  = 180;
    bool dump     = false;
    WavDump wav;

    Ring ring;
    bassmax::Core core;
    Resampler     rs;
    std::mutex    pmx;
    bassmax::Params params;
    std::atomic<bool> paramsDirty{ false };
    std::atomic<bool> dspOn{ true };
    std::atomic<bool> stop{ false };

    std::atomic<long long> framesIn{ 0 }, framesOut{ 0 }, underruns{ 0 }, drops{ 0 }, inserts{ 0 };
    std::atomic<long long> lastSoundTick{ 0 };
    std::atomic<double> peakIn{ 0 }, peakOut{ 0 };

    // 采集端
    IAudioClient*            capClient = nullptr;
    IAudioCaptureClient*     capSvc    = nullptr;
    HANDLE                   capEvent  = nullptr;
    WAVEFORMATEX*            capFmt    = nullptr;
    Fmt                      capF;
    UINT32                   capBuf    = 0;
    int                      capRate   = 48000;

    // 渲染端
    IAudioClient*            renClient = nullptr;
    IAudioRenderClient*      renSvc    = nullptr;
    HANDLE                   renEvent  = nullptr;
    WAVEFORMATEX*            renFmt    = nullptr;
    Fmt                      renF;
    UINT32                   renBuf    = 0;
    int                      renRate   = 48000;

    std::vector<float> scratch, scratch2, rsBuf;
    bool started = false;
};

static int  g_ringTarget = 0, g_ringHi = 0, g_ringLo = 0;

// 目标流格式: 48k / 2ch / float32。配合 AUTOCONVERTPCM, 重采样与声道转换交给音频引擎
// (比自己写线性插值干净得多, 也省掉一整条分支)。96kHz 的 VB-Cable 就是这样落到 48k 的。
#define BM_RATE 48000
#define BM_CH   2

static WAVEFORMATEXTENSIBLE* MakeTargetFmt(int rate) {
    WAVEFORMATEXTENSIBLE* w = (WAVEFORMATEXTENSIBLE*)CoTaskMemAlloc(sizeof(WAVEFORMATEXTENSIBLE));
    if (!w) return nullptr;
    memset(w, 0, sizeof(*w));
    w->Format.wFormatTag      = WAVE_FORMAT_EXTENSIBLE;
    w->Format.nChannels       = BM_CH;
    w->Format.nSamplesPerSec  = (DWORD)rate;
    w->Format.wBitsPerSample  = 32;
    w->Format.nBlockAlign     = BM_CH * 4;
    w->Format.nAvgBytesPerSec = (DWORD)rate * BM_CH * 4;
    w->Format.cbSize          = 22;
    w->Samples.wValidBitsPerSample = 32;
    w->dwChannelMask          = 0x3;   // SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT
    w->SubFormat              = kBmSubFloat;
    return w;
}

static bool InitCapture(Runner& R, IMMDevice* dev) {
    if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&R.capClient)))
        return false;

    WAVEFORMATEX* mix = nullptr;
    if (FAILED(R.capClient->GetMixFormat(&mix)) || !mix) return false;
    {
        Fmt m = FmtFrom(mix);
        Log("采集设备混音格式: %d ch, %d Hz, %d 字节/样本, %s",
            m.ch, m.rate, m.bytes, m.isFloat ? "float" : "int");
    }

    // 一律按设备混音格式采集, 不用 AUTOCONVERTPCM。
    // 实测: 采集端挂 AUTOCONVERTPCM 做 96k->48k 时, 引擎只交出约 91% 的帧率
    // (16:23 空载测试: 30.7 秒墙钟只收 28 秒音频), 结果就是整条链慢 9% 并在
    // 渲染端被"补静音"掩盖成断续。渲染端做同样的换算没有这个问题, 所以转换放渲染端。
    HRESULT hr = R.capClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                         AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 0, 0, mix, nullptr);
    if (FAILED(hr)) { Log("采集 Initialize 失败 hr=0x%08X", (unsigned)hr); CoTaskMemFree(mix); return false; }
    WAVEFORMATEX* used = mix;
    R.capFmt  = used;
    R.capF    = FmtFrom(R.capFmt);
    R.capRate = R.capF.rate;
    Log("采集中继格式: %d ch, %d Hz, %d 字节/样本, %s",
        R.capF.ch, R.capF.rate, R.capF.bytes, R.capF.isFloat ? "float" : "int");

    R.capEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!R.capEvent || FAILED(R.capClient->SetEventHandle(R.capEvent))) return false;
    if (FAILED(R.capClient->GetBufferSize(&R.capBuf))) return false;
    if (FAILED(R.capClient->GetService(__uuidof(IAudioCaptureClient), (void**)&R.capSvc)))
        return false;
    Log("采集缓冲: %u 帧 (%.1f ms)", R.capBuf, 1000.0 * R.capBuf / R.capF.rate);
    return true;
}

static bool InitRender(Runner& R, IMMDevice* dev) {
    if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&R.renClient)))
        return false;

    WAVEFORMATEX* mix = nullptr;
    if (FAILED(R.renClient->GetMixFormat(&mix)) || !mix) return false;
    {
        Fmt m = FmtFrom(mix);
        Log("渲染设备混音格式: %d ch, %d Hz, %d 字节/样本, %s",
            m.ch, m.rate, m.bytes, m.isFloat ? "float" : "int");
    }

    const DWORD convFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                            AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                            AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    WAVEFORMATEX* used = nullptr;
    HRESULT hr = E_FAIL;
    WAVEFORMATEXTENSIBLE* tgt = MakeTargetFmt(R.capRate);   // 跟随采集端采样率, 转换交给渲染引擎
    if (tgt) {
        hr = R.renClient->Initialize(AUDCLNT_SHAREMODE_SHARED, convFlags, 0, 0,
                                     (WAVEFORMATEX*)tgt, nullptr);
        if (SUCCEEDED(hr)) used = (WAVEFORMATEX*)tgt;
        else CoTaskMemFree(tgt);
    }
    if (!used) {
        Log("AUTOCONVERTPCM 不可用 (hr=0x%08X), 退回设备混音格式", (unsigned)hr);
        hr = R.renClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                     AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 0, 0, mix, nullptr);
        if (FAILED(hr)) { Log("渲染 Initialize 失败 hr=0x%08X", (unsigned)hr); CoTaskMemFree(mix); return false; }
        used = mix; mix = nullptr;
    }
    CoTaskMemFree(mix);
    R.renFmt  = used;
    R.renF    = FmtFrom(R.renFmt);
    R.renRate = R.renF.rate;
    Log("渲染中继格式: %d ch, %d Hz, %d 字节/样本, %s",
        R.renF.ch, R.renF.rate, R.renF.bytes, R.renF.isFloat ? "float" : "int");

    R.renEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!R.renEvent || FAILED(R.renClient->SetEventHandle(R.renEvent))) return false;
    if (FAILED(R.renClient->GetBufferSize(&R.renBuf))) return false;
    if (FAILED(R.renClient->GetService(__uuidof(IAudioRenderClient), (void**)&R.renSvc)))
        return false;
    Log("渲染缓冲: %u 帧 (%.1f ms)", R.renBuf, 1000.0 * R.renBuf / R.renF.rate);
    return true;
}

static void ApplyParams(Runner& R) {
    bassmax::Settings s = bassmax::GetSettings();
    bassmax::Params p;
    if (s.enabled) {
        p.bass   = s.bass;
        p.drive  = s.drive;
        p.preset = s.preset;
        p.trim9k = s.treble;
    }
    {
        std::lock_guard<std::mutex> lk(R.pmx);
        R.params = p;
    }
    // 全平 (驱动=0 且 EQ 不动) -> Core 内部本来就 bypass, 这里直接跳过调用
    bool on = s.enabled && (p.drive > 0.f || p.bass != 0.f || p.trim9k != 0.f || p.preset != 0);
    R.dspOn.store(on);
    R.paramsDirty.store(true);
    Log("参数: Enabled=%d Bass=%+.1f Treble=%+.1f Drive=%.2f Preset=%d -> DSP %s",
        (int)s.enabled, s.bass, s.treble, s.drive, s.preset, on ? "开" : "透传");
}

static void CaptureLoop(Runner& R) {
    DWORD taskIdx = 0;
    HANDLE mm = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);

    const size_t capFrames = 4096;
    std::vector<float> tmp(capFrames * 2);
    std::vector<float> post(capFrames * 2);
    Resampler rs;
    rs.reset();

    const double ratio = (double)R.renRate / (double)R.capRate;

    while (!R.stop.load(std::memory_order_relaxed)) {
        DWORD w = WaitForSingleObject(R.capEvent, 200);
        if (w != WAIT_OBJECT_0) continue;

        for (;;) {
            UINT32 pkt = 0;
            if (FAILED(R.capSvc->GetNextPacketSize(&pkt))) { R.stop = true; break; }
            if (pkt == 0) break;

            BYTE*  data  = nullptr;
            UINT32 nRead = 0;
            DWORD  flags = 0;
            if (FAILED(R.capSvc->GetBuffer(&data, &nRead, &flags, nullptr, nullptr))) break;
            if (nRead == 0) { R.capSvc->ReleaseBuffer(0); continue; }
            if (nRead > capFrames) nRead = (UINT32)capFrames;

            if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                memset(tmp.data(), 0, sizeof(float) * 2 * nRead);
            } else {
                ToStereoF(data, nRead, R.capF, tmp.data());
            }
            R.capSvc->ReleaseBuffer(nRead);

            // DSP
            if (R.paramsDirty.exchange(false)) {
                bassmax::Params p;
                { std::lock_guard<std::mutex> lk(R.pmx); p = R.params; }
                R.core.setParams(p, (float)R.capRate);
                rs.reset();
            }
            float* out = tmp.data();
            if (R.dspOn.load(std::memory_order_relaxed)) {
                memcpy(post.data(), tmp.data(), sizeof(float) * 2 * nRead);
                R.core.process(post.data(), (int)nRead, (float)R.capRate);
                out = post.data();
            }

            // 峰值统计
            float pi = 0.f, po = 0.f;
            for (UINT32 i = 0; i < nRead; ++i) {
                pi = (std::max)(pi, std::fabs(tmp[2 * i]));
                po = (std::max)(po, std::fabs(out[2 * i]));
            }
            R.peakIn.store(pi); R.peakOut.store(po);
            if (pi > 1e-5f) R.lastSoundTick.store(GetTickCount64());

            // 采样率不同才重采样
            if (R.renRate != R.capRate) {
                rs.process(out, nRead, ratio, R.rsBuf);
                if (!R.rsBuf.empty()) R.ring.push(R.rsBuf.data(), R.rsBuf.size() / 2);
            } else {
                R.ring.push(out, nRead);
            }
            if (R.framesIn.load() == 0) Log("首帧到达, 采集链路通");
            R.framesIn += nRead;
        }
    }
    if (mm) AvRevertMmThreadCharacteristics(mm);
}

static void RenderLoop(Runner& R) {
    DWORD taskIdx = 0;
    HANDLE mm = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);

    const UINT32 prefill = (UINT32)(g_ringTarget);
    ULONGLONG t0 = GetTickCount64();
    while (R.ring.level() < prefill && !R.stop.load() && GetTickCount64() - t0 < 500)
        Sleep(2);

    std::vector<float> out;
    while (!R.stop.load(std::memory_order_relaxed)) {
        HANDLE ev = R.renEvent;
        DWORD w = WaitForSingleObject(ev, 200);
        if (w != WAIT_OBJECT_0) continue;

        UINT32 pad = 0;
        if (FAILED(R.renClient->GetCurrentPadding(&pad))) { R.stop = true; break; }
        UINT32 avail = R.renBuf - pad;
        if (avail == 0) continue;

        size_t lvl = R.ring.level();
        const size_t kMaxFix = 64;      // 每次回调最多修正 64 帧, 避免可闻的断层
        if (lvl > (size_t)g_ringHi) {
            size_t d = (std::min)(kMaxFix, lvl - (size_t)g_ringTarget);
            if (d) { R.ring.drop(d); R.drops += (long long)d; }
            lvl = R.ring.level();
        }
        size_t want = avail;
        if (lvl < (size_t)g_ringLo) {
            size_t ins = (std::min)(kMaxFix, (size_t)g_ringTarget - lvl);
            want = avail - ins;
            if (ins) R.inserts += (long long)ins;
        }

        if (out.size() < (size_t)avail * 2) out.resize((size_t)avail * 2);
        size_t got = want ? R.ring.pop(out.data(), want) : 0;
        if (got < avail) {
            memset(out.data() + got * 2, 0, sizeof(float) * 2 * (avail - got));
            if (got < want) R.underruns++;
        }
        if (R.dump && got) R.wav.write(out.data(), got);

        BYTE* dst = nullptr;
        if (FAILED(R.renSvc->GetBuffer(avail, &dst))) { R.stop = true; break; }
        FromStereoF(out.data(), avail, R.renF, dst);
        R.renSvc->ReleaseBuffer(avail, 0);
        R.framesOut += got;
    }
    if (mm) AvRevertMmThreadCharacteristics(mm);
}

static void ReleaseAll(Runner& R) {
    if (R.capClient) R.capClient->Stop();
    if (R.renClient) R.renClient->Stop();
    if (R.capSvc)    { R.capSvc->Release();    R.capSvc = nullptr; }
    if (R.renSvc)    { R.renSvc->Release();    R.renSvc = nullptr; }
    if (R.capClient) { R.capClient->Release(); R.capClient = nullptr; }
    if (R.renClient) { R.renClient->Release(); R.renClient = nullptr; }
    if (R.capEvent)  { CloseHandle(R.capEvent); R.capEvent = nullptr; }
    if (R.renEvent)  { CloseHandle(R.renEvent); R.renEvent = nullptr; }
    if (R.capFmt)    { CoTaskMemFree(R.capFmt); R.capFmt = nullptr; }
    if (R.renFmt)    { CoTaskMemFree(R.renFmt); R.renFmt = nullptr; }
}

// ---------------------------------------------------------------- 自检
// 不碰设备, 只验证 DSP 通路: 生成 1kHz/-20dBFS 正弦, 过一遍 Core, 比较前后 RMS
static int SelfTest() {
    const float sr = 48000.f;
    const int   n  = (int)sr;
    std::vector<float> a((size_t)n * 2), b;
    for (int i = 0; i < n; ++i) {
        float v = 0.1f * sinf(2.f * 3.14159265f * 1000.f * i / sr);
        a[2 * i] = a[2 * i + 1] = v;
    }
    auto rms = [](const std::vector<float>& v, size_t from) {
        double s = 0; size_t c = 0;
        for (size_t i = from; i < v.size(); ++i) { s += (double)v[i] * v[i]; ++c; }
        return c ? sqrt(s / c) : 0.0;
    };
    printf("BassMax DSP 自检 (1kHz sine, -20dBFS, 48k)\n");
    int fails = 0;
    for (int drv = 0; drv <= 100; drv += 25) {
        bassmax::Core c;
        bassmax::Params p;
        p.drive = drv / 100.f;
        p.preset = 4; p.bass = 2.f; p.trim9k = 2.f;
        c.setParams(p, sr);
        b = a;
        c.process(b.data(), n, sr);
        double r0 = rms(a, 0), r1 = rms(b, (size_t)sr / 2);   // 跳过前 0.5s 让包络稳定
        double gain = 20.0 * log10((r1 + 1e-12) / (r0 + 1e-12));
        bool ok = std::isfinite(gain) && gain > -1.0 && gain < 30.0;
        if (!ok) ++fails;
        printf("  drive=%3d%%  out/in = %+6.2f dB  %s\n", drv, gain, ok ? "OK" : "!! 异常");
    }
    // 旁路必须逐样本相等
    {
        bassmax::Core c; bassmax::Params p;   // 全默认 = 全平
        c.setParams(p, sr);
        b = a; c.process(b.data(), n, sr);
        double d = 0;
        for (size_t i = 0; i < a.size(); ++i) d = (std::max)(d, (double)fabs(a[i] - b[i]));
        printf("  旁路逐样本最大偏差: %.9f  %s\n", d, d == 0.0 ? "OK" : "!! 应严格为 0");
        if (d != 0.0) ++fails;
    }
    // 限幅天花板: 0dBFS 满幅输入不得溢出
    {
        bassmax::Core c; bassmax::Params p; p.drive = 1.f; p.preset = 5; p.bass = 12.f;
        c.setParams(p, sr);
        b.resize(a.size());
        for (int i = 0; i < n; ++i) {
            float v = 0.999f * sinf(2.f * 3.14159265f * 60.f * i / sr);
            b[2 * i] = b[2 * i + 1] = v;
        }
        c.process(b.data(), n, sr);
        float pk = 0;
        for (float v : b) pk = (std::max)(pk, std::fabs(v));
        printf("  满幅 60Hz + drive100%% + bass+12: 峰值 %.4f  %s\n", pk,
               pk <= 1.0f ? "OK (未溢出)" : "!! 溢出");
        if (pk > 1.0f) ++fails;
    }
    if (fails) printf("\n自检失败 %d 项\n", fails);
    else       printf("\n自检通过\n");
    return fails ? 1 : 0;
}

// ---------------------------------------------------------------- main

// 把继承来的 stdin/stdout/stderr 全部换成 NUL。
// mpv 用 subprocess 拉起我们时子进程会继承 mpv 的 stdout 句柄; 中继是常驻进程,
// 只要它还活着, 父进程那根管道的写端就一直不关, 于是调用方 (timeout / 管道 /
// $(...) 命令替换) 永远等不到 EOF —— 表现为 mpv 已经退出、shell 却挂住。
// 自己的日志走 bassmax_relay.log, 不依赖控制台, 所以直接扔掉这三个句柄最干净。
static void DetachStdio() {
    FILE* f = nullptr;
    if (freopen_s(&f, "NUL", "r", stdin)  != 0 && f) { fclose(f); f = nullptr; }
    if (freopen_s(&f, "NUL", "w", stdout) != 0 && f) { fclose(f); f = nullptr; }
    if (freopen_s(&f, "NUL", "w", stderr) != 0 && f) { fclose(f); f = nullptr; }
}

int wmain(int argc, wchar_t** argv) {
    // 必须先设: printf/vsnprintf 的 %ls 走 locale 转换, 默认 "C" 转换不了中文 ->
    // 整个 printf 返回 -1 且一个字节都不输出 (表现为日志整行凭空消失)。
    setlocale(LC_ALL, ".UTF-8");
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::wstring capName = L"CABLE Output";
    std::wstring renName;
    std::wstring dumpPath;
    int  ringMs  = 40;
    int  idleSec = 180;
    bool selfTest = false;
    bool list = false;
    bool detach = false;

    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        auto next = [&](std::wstring& dst) { if (i + 1 < argc) dst = argv[++i]; };
        if (a == L"--capture")      next(capName);
        else if (a == L"--render")  next(renName);
        else if (a == L"--dump")    next(dumpPath);
        else if (a == L"--ring")    ringMs = _wtoi(argv[++i]);
        else if (a == L"--idle")    idleSec = _wtoi(argv[++i]);
        else if (a == L"--selftest") selfTest = true;
        else if (a == L"--list")    list = true;
        else if (a == L"--detach")  detach = true;
        else if (a == L"-v" || a == L"--verbose") g_verbose = true;
        else if (a == L"--help" || a == L"-h") {
            printf("bassmax_relay — BassMax x mpv 音频中继\n"
                   "  --list              列出音频端点\n"
                   "  --capture <子串>    采集端点名 (默认 \"CABLE Output\")\n"
                   "  --render  <子串>    渲染端点名 (默认 \"\" = 系统默认)\n"
                   "  --ring <ms>         环形缓冲目标深度 (默认 40)\n"
                   "  --idle <秒>         静音多久自动退出 (默认 180, 0=不退出)\n"
                   "  --detach            断开控制台 (由 mpv/脚本拉起时用, 免得拖住父进程管道)\n"
                   "  --dump <out.wav>    把处理后音频另存 (调试)\n"
                   "  --selftest          只跑 DSP 自检, 不碰设备\n"
                   "  -v                  同时输出到控制台\n");
            return 0;
        }
    }

    // 必须在创建互斥量/开日志之前: 之后就不再碰控制台了
    if (detach) DetachStdio();

    // 单实例判断必须放在 LogOpen 之前: 日志用 "wb" 打开会截断文件,
    // 否则每次 mpv 开文件拉一次中继, 都会把正在跑的那个实例的日志清空。
    HANDLE once = CreateMutexW(nullptr, FALSE, L"Local\\BassMaxRelayInstance");
    if (once && GetLastError() == ERROR_ALREADY_EXISTS) {
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    wchar_t exePath[MAX_PATH] = { 0 };
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring dir = exePath;
    size_t slash = dir.find_last_of(L'\\');
    if (slash != std::wstring::npos) dir.resize(slash);
    std::wstring logPath = selfTest ? (dir + L"\\selftest.log") : (dir + L"\\bassmax_relay.log");
    LogOpen(logPath.c_str());

    if (selfTest) { int rc = SelfTest(); CoUninitialize(); return rc; }
    if (list)     { ListDevices(); CoUninitialize(); return 0; }

    Log("=== bassmax_relay 启动 ===");
    Log("采集: %ls | 渲染: %ls | ring=%dms idle=%ds",
        capName.empty() ? L"(默认)" : capName.c_str(),
        renName.empty() ? L"(默认)" : renName.c_str(), ringMs, idleSec);

    bassmax::InitSettings();

    int exitCode = 0;
    // 设备失效 (拔插 USB 声卡 / 切换默认设备) 时自动重建, 不影响 mpv
    for (int attempt = 0; attempt < 50; ++attempt) {
        Runner R;
        R.capName = capName;
        R.renName = renName;
        R.ringMs  = ringMs;
        R.idleSec = idleSec;

        IMMDeviceEnumerator* en = nullptr;
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      __uuidof(IMMDeviceEnumerator), (void**)&en);
        if (FAILED(hr) || !en) { Log("枚举器失败 hr=0x%08X", (unsigned)hr); exitCode = 3; break; }

        IMMDevice* capDev = FindDevice(en, eCapture, R.capName);
        IMMDevice* renDev = FindDevice(en, eRender,  R.renName);
        if (!capDev || !renDev) {
            Log("找不到设备 (采集=%p 渲染=%p), 5s 后重试", (void*)capDev, (void*)renDev);
            if (capDev) capDev->Release();
            if (renDev) renDev->Release();
            en->Release();
            Sleep(5000);
            continue;
        }
        if (!InitCapture(R, capDev) || !InitRender(R, renDev)) {
            Log("初始化失败, 5s 后重试");
            ReleaseAll(R);
            capDev->Release(); renDev->Release(); en->Release();
            Sleep(5000);
            continue;
        }
        capDev->Release(); renDev->Release(); en->Release();

        int capRate = R.capRate, renRate = R.renRate;
        double ms = (double)ringMs + 1000.0 * R.renBuf / renRate;
        Log("预计端到端延迟 ≈ %.0f ms (ring %d + 渲染缓冲 %.0f + 声卡/线缆开销)",
            ms, ringMs, 1000.0 * R.renBuf / renRate);

        g_ringTarget = (int)((double)ringMs * renRate / 1000.0);
        g_ringHi = g_ringTarget + (int)(0.020 * renRate);
        g_ringLo = (std::max)((int)(0.002 * renRate), g_ringTarget - (int)(0.020 * renRate));
        R.ring.init((size_t)renRate);  // 1 秒容量

        if (!dumpPath.empty()) {
            R.dump = true;
            if (R.wav.open(dumpPath.c_str(), renRate))
                Log("DSP 输出另存: %ls", dumpPath.c_str());
        }

        R.core.setParams(bassmax::Params(), (float)capRate);
        ApplyParams(R);

        hr = R.capClient->Start();
        if (FAILED(hr)) { Log("采集启动失败 hr=0x%08X", (unsigned)hr); ReleaseAll(R); Sleep(1000); continue; }
        hr = R.renClient->Start();
        if (FAILED(hr)) { Log("渲染启动失败 hr=0x%08X", (unsigned)hr); ReleaseAll(R); Sleep(1000); continue; }

        std::thread tc(CaptureLoop, std::ref(R));
        std::thread tr(RenderLoop, std::ref(R));

        // 主管线: 参数热加载 + 空闲退出 + 状态心跳
        ULONGLONG lastBeat = GetTickCount64();
        long long lastIn = 0;
        LONG lastGen = bassmax::SettingsGen();
        while (!R.stop.load()) {
            Sleep(500);
            LONG gen = bassmax::ReloadFromRegistry();
            if (gen != lastGen) { lastGen = gen; ApplyParams(R); }

            if (idleSec > 0) {
                ULONGLONG last = (ULONGLONG)R.lastSoundTick.load();
                if (last && GetTickCount64() - last > (ULONGLONG)idleSec * 1000) {
                    Log("静音 %d 秒, 自动退出", idleSec);
                    break;
                }
            }
            if (GetTickCount64() - lastBeat > 10000) {
                lastBeat = GetTickCount64();
                long long fi = R.framesIn.load();
                Log("状态: 入 %.0fs 出 %.0fs | ring %zu 帧 | underrun %lld drop %lld ins %lld | 峰入 %.3f 峰出 %.3f | rate %d->%d",
                    (double)fi / capRate, (double)R.framesOut.load() / renRate,
                    R.ring.level(), R.underruns.load(), R.drops.load(), R.inserts.load(),
                    R.peakIn.load(), R.peakOut.load(), R.capRate, R.renRate);
                if (fi == lastIn) Log("  (无新数据: mpv 可能没在往 CABLE Input 播)");
                lastIn = fi;
            }
        }

        R.stop = true;
        if (R.capEvent) SetEvent(R.capEvent);
        if (R.renEvent) SetEvent(R.renEvent);
        tc.join(); tr.join();
        R.wav.close();
        ReleaseAll(R);

        if (idleSec > 0) { Log("正常退出"); exitCode = 0; break; }
        Log("设备失效, 重建中...");
        Sleep(500);
    }

    if (once) CloseHandle(once);
    Log("=== 退出 ===");
    CoUninitialize();
    return exitCode;
}
