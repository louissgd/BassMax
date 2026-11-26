// af_bassmax.c  —  BassMax 音效滤镜 (mpv 原生, 无外部依赖)
//
// 用法:
//   --af=bassmax
//   --af=bassmax=drive=0.6:bass=4:treble=2:preset=4
//
// 参数默认跟随 HKCU\Software\BassMax (与 DShow 滤镜 / 托盘 / CLI 共用同一份),
// 每 200 ms 查一次, 托盘里改完立刻生效。命令行给了值就以命令行为准。
//
// 信号链: 输入 -> [EQ: 6 预设 + 低音/高音旋钮] -> DC 阻断 -> 三段分频
//        -> 各段电平拉伸 -> 相加 -> 峰值保护 -> 软保护 -> 输出
// 实现在 bassmax_core.hpp (header-only C++), 经 bassmax_core_c.cpp 的 C ABI 调用。
//
// 多声道: 核心算法是立体声的, 所以这里按声道对拆开处理 ——
//   FL/FR、BL/BR、SL/SR、TFL/TFR ... 每一对用独立的 bm_handle,
//   LFE 原样放过(不参与增强), 单声道(如 FC)用一条把样点复制成立的临时对来处理。
//   这样 5.1 / 7.1 不再被下混成立体声, 声道布局原样保留。

#include <stdbool.h>
#include <stdint.h>

#include "audio/aframe.h"
#include "audio/chmap.h"
#include "audio/format.h"
#include "common/common.h"
#include "filters/f_autoconvert.h"
#include "filters/filter_internal.h"
#include "filters/user_filters.h"
#include "options/m_option.h"
#include "osdep/timer.h"

// ---- C ABI (bassmax_core_c.cpp) ----
struct bm_handle;
struct bm_handle *bm_new(void);
void bm_free(struct bm_handle *h);
void bm_reset(struct bm_handle *h, float sr);
void bm_set(struct bm_handle *h, float drive, float bass, float treble,
            int preset, float sr);
void bm_process(struct bm_handle *h, float *buf, int frames, float sr);
int bm_registry(float *bass, float *treble, float *drive, int *preset,
                int *enabled);
void bm_publish_input(int nch, int rate, const char *layout_utf8);

// 选项缺省值 = "跟随注册表"
#define BM_AUTO (-1000.0)

// 无注册表时用的默认值, 与 bassmax_settings.cpp 保持一致
#define BM_DEF_BASS    2.0f
#define BM_DEF_TREBLE  2.0f
#define BM_DEF_DRIVE   1.0f
#define BM_DEF_PRESET  4

// 多声道 (>2ch) 驱动上限: 与其他播放器一致, 最高只给 60%。
// 立体声/单声道每对能量集中, 多声道是若干对独立增强后叠加,
// 同样的驱动值在多声道下整体增益更猛, 所以单独收一刀。
#define BM_MULTI_DRIVE_MAX 0.6f

// 声道分组: 最多 32 个组, 常见布局 (7.1.4) 也够用
#define BM_MAX_GROUPS 32

enum {
    BM_G_PAIR = 1,      // 一个左右声道对
    BM_G_MONO,          // 单声道 (FC / BC / 单声道音源)
    BM_G_SKIP,          // 原样放过 (LFE)
};

struct bm_group {
    int kind;
    int a, b;                   // 声道索引; b 仅 BM_G_PAIR 有效
    struct bm_handle *h;
};

struct priv {
    struct mp_pin *in_pin;

    // 选项 (命令行)
    double o_drive, o_bass, o_treble;
    int o_preset;
    int o_enabled;          // 0=跟随注册表 1=强制开 2=强制关
    bool poll;

    // 已生效的参数
    float drive, bass, treble;
    float drive_eff;        // 按声道数钳过的实际驱动值
    int preset;
    bool enabled;

    // 已下发给核的采样率 / 参数指纹, 用来判断是否真的要重建系数
    float sr;
    float a_drive, a_bass, a_treble;
    int a_preset;
    bool applied_once;

    int64_t last_poll;

    // 声道分组 (布局变化时重建)
    struct bm_group groups[BM_MAX_GROUPS];
    int num_groups;
    struct mp_chmap cur_chmap;
    int cur_nch;
    bool plan_valid;

    // 声道对搬运用的临时缓冲 (n 帧 x 2 声道)
    float *scratch;
    int scratch_frames;

    // 统计
    int64_t frames;
    int64_t last_publish;   // 输入声道上报节流 (1 s)
};

// 从注册表 + 选项算出最终参数
static void resolve_params(struct priv *p)
{
    float rb = BM_DEF_BASS, rt = BM_DEF_TREBLE, rd = BM_DEF_DRIVE;
    int rp = BM_DEF_PRESET, re = 1;

    if (p->poll)
        bm_registry(&rb, &rt, &rd, &rp, &re);

    p->bass   = p->o_bass   == BM_AUTO ? rb : (float)p->o_bass;
    p->treble = p->o_treble == BM_AUTO ? rt : (float)p->o_treble;
    p->drive  = p->o_drive  == BM_AUTO ? rd : (float)p->o_drive;
    p->preset = p->o_preset < 0 ? rp : p->o_preset;

    if (p->o_enabled == 1)
        p->enabled = true;
    else if (p->o_enabled == 2)
        p->enabled = false;
    else
        p->enabled = re != 0;

    p->drive_eff = p->drive;
}

// 按声道数收敛驱动值: 多声道上限 60%
static void clamp_drive(struct priv *p, int nch)
{
    p->drive_eff = p->drive;
    if (nch > 2 && p->drive_eff > BM_MULTI_DRIVE_MAX)
        p->drive_eff = BM_MULTI_DRIVE_MAX;
}

static bool params_changed(struct priv *p)
{
    return !p->applied_once
        || p->a_drive  != p->drive_eff
        || p->a_bass   != p->bass
        || p->a_treble != p->treble
        || p->a_preset != p->preset;
}

// 左右配对: 返回该声道的对侧声道 ID, 没有则 -1
static int pair_of(int sp)
{
    switch (sp) {
    case MP_SPEAKER_ID_FL:  return MP_SPEAKER_ID_FR;
    case MP_SPEAKER_ID_FR:  return MP_SPEAKER_ID_FL;
    case MP_SPEAKER_ID_BL:  return MP_SPEAKER_ID_BR;
    case MP_SPEAKER_ID_BR:  return MP_SPEAKER_ID_BL;
    case MP_SPEAKER_ID_SL:  return MP_SPEAKER_ID_SR;
    case MP_SPEAKER_ID_SR:  return MP_SPEAKER_ID_SL;
    case MP_SPEAKER_ID_FLC: return MP_SPEAKER_ID_FRC;
    case MP_SPEAKER_ID_FRC: return MP_SPEAKER_ID_FLC;
    case MP_SPEAKER_ID_TFL: return MP_SPEAKER_ID_TFR;
    case MP_SPEAKER_ID_TFR: return MP_SPEAKER_ID_TFL;
    case MP_SPEAKER_ID_TBL: return MP_SPEAKER_ID_TBR;
    case MP_SPEAKER_ID_TBR: return MP_SPEAKER_ID_TBL;
    case MP_SPEAKER_ID_TSL: return MP_SPEAKER_ID_TSR;
    case MP_SPEAKER_ID_TSR: return MP_SPEAKER_ID_TSL;
    case MP_SPEAKER_ID_WL:  return MP_SPEAKER_ID_WR;
    case MP_SPEAKER_ID_WR:  return MP_SPEAKER_ID_WL;
    case MP_SPEAKER_ID_SDL: return MP_SPEAKER_ID_SDR;
    case MP_SPEAKER_ID_SDR: return MP_SPEAKER_ID_SDL;
    case MP_SPEAKER_ID_BFL: return MP_SPEAKER_ID_BFR;
    case MP_SPEAKER_ID_BFR: return MP_SPEAKER_ID_BFL;
    default:                return -1;
    }
}

static void group_add(struct priv *p, int kind, int a, int b)
{
    if (p->num_groups >= BM_MAX_GROUPS)
        return;
    struct bm_group *g = &p->groups[p->num_groups++];
    g->kind = kind;
    g->a = a;
    g->b = b;
    // 句柄保留, 复用已有的, 避免每帧重建设置
    if (!g->h)
        g->h = bm_new();
}

// 按声道布局建立分组计划
static void plan_build(struct priv *p, int nch, const struct mp_chmap *ch)
{
    p->num_groups = 0;
    p->cur_nch = nch;
    if (ch)
        p->cur_chmap = *ch;
    else
        mp_chmap_set_unknown(&p->cur_chmap, nch);
    p->plan_valid = true;

    if (nch <= 0)
        return;

    if (!ch || mp_chmap_is_unknown(ch)) {
        // 没有布局信息: 按顺序两两成对, 落单的自己一组
        for (int i = 0; i < nch; i += 2) {
            if (i + 1 < nch)
                group_add(p, BM_G_PAIR, i, i + 1);
            else
                group_add(p, BM_G_MONO, i, -1);
        }
        return;
    }

    bool used[MP_NUM_CHANNELS] = {0};
    for (int i = 0; i < nch; i++) {
        if (used[i])
            continue;
        used[i] = true;
        int sp = ch->speaker[i];

        if (sp == MP_SPEAKER_ID_LFE || sp == MP_SPEAKER_ID_LFE2) {
            group_add(p, BM_G_SKIP, i, -1);
            continue;
        }

        int want = pair_of(sp);
        int j = -1;
        if (want >= 0) {
            for (int k = i + 1; k < nch; k++) {
                if (!used[k] && ch->speaker[k] == want) {
                    j = k;
                    break;
                }
            }
        }
        if (j >= 0) {
            used[j] = true;
            group_add(p, BM_G_PAIR, i, j);
        } else {
            group_add(p, BM_G_MONO, i, -1);
        }
    }
}

static void apply_to_all(struct priv *p, int rate)
{
    for (int g = 0; g < p->num_groups; g++) {
        struct bm_group *gr = &p->groups[g];
        if (gr->kind == BM_G_SKIP || !gr->h)
            continue;
        bm_set(gr->h, p->drive_eff, p->bass, p->treble, p->preset, (float)rate);
    }
}

static void af_bassmax_process(struct mp_filter *f)
{
    struct priv *p = f->priv;

    if (!mp_pin_in_needs_data(f->ppins[1]))
        return;

    struct mp_frame frame = mp_pin_out_read(p->in_pin);
    if (frame.type != MP_FRAME_AUDIO) {
        mp_pin_in_write(f->ppins[1], frame);
        return;
    }

    struct mp_aframe *fr = frame.data;

    if (p->poll && mp_time_ns() - p->last_poll > MP_TIME_MS_TO_NS(200)) {
        p->last_poll = mp_time_ns();
        resolve_params(p);
    }

    int rate = mp_aframe_get_rate(fr);
    int nch = mp_aframe_get_channels(fr);

    // 把滤镜真实拿到的输入声道布局上报给注册表, 面板据此显示。
    // 必须在下混之前读: AO 拿到的 stereo 是后面系统混音器的结果,
    // 而驱动钳位 (60%) 用的是这里的 nch。
    if (nch > 0 && rate > 0 &&
        mp_time_ns() - p->last_publish > MP_TIME_MS_TO_NS(1000))
    {
        struct mp_chmap pub_ch;
        bool have_pub = mp_aframe_get_chmap(fr, &pub_ch);
        bm_publish_input(nch, rate,
                         have_pub ? mp_chmap_to_str(&pub_ch) : "unknown");
        p->last_publish = mp_time_ns();
    }

    if (p->enabled && rate > 0 && nch > 0 &&
        mp_aframe_get_format(fr) == AF_FORMAT_FLOAT &&
        mp_aframe_get_planes(fr) == 1)
    {
        struct mp_chmap ch;
        bool have_ch = mp_aframe_get_chmap(fr, &ch);

        if (!p->plan_valid || p->cur_nch != nch ||
            (have_ch && !mp_chmap_equals(&p->cur_chmap, &ch)))
        {
            plan_build(p, nch, have_ch ? &ch : NULL);
            p->applied_once = false;        // 新分组要重新下参数
            MP_VERBOSE(f, "chmap=%s\n", mp_chmap_to_str(&p->cur_chmap));
        }

        clamp_drive(p, nch);

        if (params_changed(p) || p->sr != (float)rate) {
            apply_to_all(p, rate);
            p->sr = (float)rate;
            p->a_drive  = p->drive_eff;
            p->a_bass   = p->bass;
            p->a_treble = p->treble;
            p->a_preset = p->preset;
            p->applied_once = true;
            MP_VERBOSE(f, "drive=%.2f%s bass=%+.1fdB treble=%+.1fdB preset=%d "
                          "sr=%d ch=%d groups=%d\n", p->drive_eff,
                          (nch > 2 && p->drive > BM_MULTI_DRIVE_MAX) ?
                              "(多声道限60%)" : "",
                          p->bass, p->treble, p->preset, rate, nch,
                          p->num_groups);
        }

        uint8_t **planes = mp_aframe_get_data_rw(fr);
        int n = mp_aframe_get_size(fr);
        if (planes && planes[0] && n > 0) {
            float *data = (float *)planes[0];

            if (p->scratch_frames < n) {
                p->scratch = talloc_realloc(p, p->scratch, float, n * 2);
                p->scratch_frames = n;
            }

            for (int g = 0; g < p->num_groups; g++) {
                struct bm_group *gr = &p->groups[g];
                if (gr->kind == BM_G_SKIP || !gr->h)
                    continue;
                if (gr->a >= nch || gr->b >= nch)
                    continue;

                if (gr->kind == BM_G_PAIR) {
                    // 取出这一对 -> 处理 -> 写回
                    for (int i = 0; i < n; i++) {
                        float *s = &data[i * nch];
                        p->scratch[i * 2 + 0] = s[gr->a];
                        p->scratch[i * 2 + 1] = s[gr->b];
                    }
                    bm_process(gr->h, p->scratch, n, (float)rate);
                    for (int i = 0; i < n; i++) {
                        float *s = &data[i * nch];
                        s[gr->a] = p->scratch[i * 2 + 0];
                        s[gr->b] = p->scratch[i * 2 + 1];
                    }
                } else {            // BM_G_MONO: 复制成一对再取左
                    for (int i = 0; i < n; i++) {
                        float v = data[i * nch + gr->a];
                        p->scratch[i * 2 + 0] = v;
                        p->scratch[i * 2 + 1] = v;
                    }
                    bm_process(gr->h, p->scratch, n, (float)rate);
                    for (int i = 0; i < n; i++)
                        data[i * nch + gr->a] = p->scratch[i * 2 + 0];
                }
            }
            p->frames += n;
        }
    }

    mp_pin_in_write(f->ppins[1], frame);
}

static void af_bassmax_reset(struct mp_filter *f)
{
    struct priv *p = f->priv;
    p->applied_once = false;
    p->sr = 0;
    p->last_poll = 0;
    p->last_publish = 0;
    for (int g = 0; g < BM_MAX_GROUPS; g++) {
        if (p->groups[g].h)
            bm_reset(p->groups[g].h, 0.f);
    }
}

static void af_bassmax_destroy(struct mp_filter *f)
{
    struct priv *p = f->priv;
    for (int g = 0; g < BM_MAX_GROUPS; g++) {
        if (p->groups[g].h) {
            bm_free(p->groups[g].h);
            p->groups[g].h = NULL;
        }
    }
}

static const struct mp_filter_info af_bassmax_filter = {
    .name = "bassmax",
    .priv_size = sizeof(struct priv),
    .process = af_bassmax_process,
    .reset = af_bassmax_reset,
    .destroy = af_bassmax_destroy,
};

static struct mp_filter *af_bassmax_create(struct mp_filter *parent, void *options)
{
    struct mp_filter *f = mp_filter_create(parent, &af_bassmax_filter);
    if (!f) {
        talloc_free(options);
        return NULL;
    }

    mp_filter_add_pin(f, MP_PIN_IN, "in");
    mp_filter_add_pin(f, MP_PIN_OUT, "out");

    struct priv *p = f->priv;

    // options 是 m_config 单独分配的一份 struct priv, 只用来取选项值;
    // 拿完必须释放 (接口约定: callee 负责 free options)。
    if (options) {
        struct priv *o = options;
        p->o_drive   = o->o_drive;
        p->o_bass    = o->o_bass;
        p->o_treble  = o->o_treble;
        p->o_preset  = o->o_preset;
        p->o_enabled = o->o_enabled;
        p->poll      = o->poll;
        talloc_free(options);
    }

    p->last_poll = 0;
    resolve_params(p);

    // 只统一采样格式, 不再强制立体声:
    // 声道布局原样传给滤镜, 由 process 里按声道对分组处理
    struct mp_autoconvert *conv = mp_autoconvert_create(f);
    mp_autoconvert_add_afmt(conv, AF_FORMAT_FLOAT);

    mp_pin_connect(conv->f->pins[0], f->ppins[0]);
    p->in_pin = conv->f->pins[1];

    return f;
}

#define OPT_BASE_STRUCT struct priv

const struct mp_user_filter_entry af_bassmax = {
    .desc = {
        .description = "BassMax bass enhancement (drive / EQ presets)",
        .name = "bassmax",
        .priv_size = sizeof(OPT_BASE_STRUCT),
        .priv_defaults = &(const OPT_BASE_STRUCT) {
            .o_drive  = BM_AUTO,
            .o_bass   = BM_AUTO,
            .o_treble = BM_AUTO,
            .o_preset = -1,
            .o_enabled = 0,
            .poll = true,
        },
        .options = (const struct m_option[]) {
            {"drive",  OPT_DOUBLE(o_drive),  M_RANGE(-1000, 1)},
            {"bass",   OPT_DOUBLE(o_bass),   M_RANGE(-1000, 12)},
            {"treble", OPT_DOUBLE(o_treble), M_RANGE(-1000, 12)},
            {"preset", OPT_INT(o_preset),    M_RANGE(-1, 5)},
            {"enabled", OPT_CHOICE(o_enabled,
                {"auto", 0}, {"yes", 1}, {"no", 2})},
            {"poll", OPT_BOOL(poll)},
            {0}
        }
    },
    .create = af_bassmax_create,
};
