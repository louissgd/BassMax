// bassmax_ui.h  —  属性页与托盘设置窗口共用的控件读写
#pragma once
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include "bassmax_settings.h"
#include "resource.h"

namespace bassmax {

// 低音: 滑块 0..240 -> -12.0 .. +12.0 dB
// 驱动: 滑块 0..10  -> 0 / 10 / ... / 100 %   (每级一个固定值)
inline Settings UiReadSettings(HWND hwnd) {
    Settings s;
    int b = (int)SendDlgItemMessageW(hwnd, IDC_SLD_BASS,   TBM_GETPOS, 0, 0);
    int t = (int)SendDlgItemMessageW(hwnd, IDC_SLD_TREBLE, TBM_GETPOS, 0, 0);
    int d = (int)SendDlgItemMessageW(hwnd, IDC_SLD_DRIVE,  TBM_GETPOS, 0, 0);
    s.bass   = (b - 120) / 10.0f;
    s.treble = (t - 120) / 10.0f;
    s.drive  = d / 10.0f;
    s.preset = 0;
    for (int i = 0; i < 6; ++i) {
        if (IsDlgButtonChecked(hwnd, IDC_PRE0 + i) == BST_CHECKED) { s.preset = i; break; }
    }
    s.enabled = (IsDlgButtonChecked(hwnd, IDC_CHK_ON) == BST_CHECKED);
    return s;
}

inline void UiUpdateLabels(HWND hwnd) {
    Settings s = UiReadSettings(hwnd);
    wchar_t buf[32];
    swprintf_s(buf, L"%+.1f dB", s.bass);
    SetDlgItemTextW(hwnd, IDC_TXT_BASS, buf);
    swprintf_s(buf, L"%+.1f dB", s.treble);
    SetDlgItemTextW(hwnd, IDC_TXT_TREBLE, buf);
    swprintf_s(buf, L"%d %%", (int)(s.drive * 100.f + 0.5f));
    SetDlgItemTextW(hwnd, IDC_TXT_DRIVE, buf);
    // 总开关关掉时, 其余控件置灰 (参数保留, 重新勾上就恢复)
    const int kids[] = { IDC_SLD_BASS, IDC_SLD_DRIVE, IDC_SLD_TREBLE,
                         IDC_TXT_BASS, IDC_TXT_DRIVE, IDC_TXT_TREBLE,
                         IDC_PRE0, IDC_PRE1, IDC_PRE2, IDC_PRE3, IDC_PRE4, IDC_PRE5 };
    for (int k = 0; k < 12; ++k) {
        HWND h = GetDlgItem(hwnd, kids[k]);
        if (h) EnableWindow(h, s.enabled ? TRUE : FALSE);
    }
}

inline void UiLoadFromSettings(HWND hwnd) {
    Settings s = GetSettings();
    SendDlgItemMessageW(hwnd, IDC_SLD_BASS,   TBM_SETRANGE, TRUE, MAKELPARAM(0, 240));
    SendDlgItemMessageW(hwnd, IDC_SLD_TREBLE, TBM_SETRANGE, TRUE, MAKELPARAM(0, 240));
    SendDlgItemMessageW(hwnd, IDC_SLD_DRIVE,  TBM_SETRANGE, TRUE, MAKELPARAM(0, 10));
    SendDlgItemMessageW(hwnd, IDC_SLD_BASS,   TBM_SETPOS, TRUE, (LPARAM)(int)((s.bass + 12.f) * 10.f + 0.5f));
    SendDlgItemMessageW(hwnd, IDC_SLD_TREBLE, TBM_SETPOS, TRUE, (LPARAM)(int)((s.treble + 12.f) * 10.f + 0.5f));
    SendDlgItemMessageW(hwnd, IDC_SLD_DRIVE, TBM_SETPOS, TRUE, (LPARAM)(int)(s.drive * 10.f + 0.5f));
    CheckDlgButton(hwnd, IDC_CHK_ON, s.enabled ? BST_CHECKED : BST_UNCHECKED);
    for (int i = 0; i < 6; ++i)
        CheckDlgButton(hwnd, IDC_PRE0 + i, (s.preset == i) ? BST_CHECKED : BST_UNCHECKED);
    UiUpdateLabels(hwnd);
}

// 红框里的「滤镜输入声道」: 读注册表里滤镜上报的真实布局。
// 未播放 / 超过 5 s 没刷新 -> channels=0 -> 显示 "—"。
inline void UiUpdateInput(HWND hwnd) {
    InputInfo in = GetInputInfo();
    wchar_t buf[96];
    if (in.channels <= 0) {
        SetDlgItemTextW(hwnd, IDC_TXT_INPUT, L"—");
        SetDlgItemTextW(hwnd, IDC_TXT_INPUT_SUB, L"未播放");
        return;
    }
    swprintf_s(buf, L"%dch", in.channels);
    SetDlgItemTextW(hwnd, IDC_TXT_INPUT, buf);
    if (in.layout[0] && in.rate > 0)
        swprintf_s(buf, L"%s · %.1fkHz", in.layout, in.rate / 1000.0);
    else if (in.layout[0])
        swprintf_s(buf, L"%s", in.layout);
    else
        swprintf_s(buf, L"%d Hz", in.rate);
    SetDlgItemTextW(hwnd, IDC_TXT_INPUT_SUB, buf);
}

// 点击预设按钮后重新勾选 (单选按钮组在对话框里会自动取消其它项, 这里只做兜底)
inline int UiPresetClicked(HWND hwnd, int id) {
    if (id < IDC_PRE0 || id > IDC_PRE5) return -1;
    for (int i = 0; i < 6; ++i)
        CheckDlgButton(hwnd, IDC_PRE0 + i, (IDC_PRE0 + i == id) ? BST_CHECKED : BST_UNCHECKED);
    return id - IDC_PRE0;
}

} // namespace bassmax
