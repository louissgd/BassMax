// bassmax_page.cpp  —  DirectShow 属性页 (播放器里右键滤镜 -> 属性)
#include "bassmax_page.h"
#include "bassmax_ui.h"
#include "resource.h"

CBassMaxPage::CBassMaxPage(LPUNKNOWN pUnk, HRESULT* phr)
    : CBasePropertyPage("BassMax property page", pUnk, IDD_BASSMAX, IDS_TITLE) {
    if (phr) *phr = S_OK;
}

CUnknown* WINAPI CBassMaxPage::CreateInstance(LPUNKNOWN pUnk, HRESULT* phr) {
    CBassMaxPage* p = new CBassMaxPage(pUnk, phr);
    if (!p && phr) *phr = E_OUTOFMEMORY;
    return p;
}

HRESULT CBassMaxPage::OnActivate() {
    if (m_Dlg) {
        bassmax::UiLoadFromSettings(m_Dlg);
        bassmax::UiUpdateInput(m_Dlg);
        SetTimer(m_Dlg, 2, 500, nullptr);     // 刷新「滤镜输入声道」
    }
    return S_OK;
}

HRESULT CBassMaxPage::OnApplyChanges() {
    if (m_Dlg) {
        bassmax::SetSettings(bassmax::UiReadSettings(m_Dlg));
        m_bDirty = FALSE;
    }
    return S_OK;
}

INT_PTR CBassMaxPage::OnReceiveMessage(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
        case WM_TIMER:
            if (wParam == 2) { bassmax::UiUpdateInput(hwnd); return TRUE; }
            break;
        case WM_DESTROY:
            KillTimer(hwnd, 2);
            break;
        case WM_HSCROLL:
            bassmax::UiUpdateLabels(hwnd);
            m_bDirty = TRUE;
            if (m_pPageSite) m_pPageSite->OnStatusChange(PROPPAGESTATUS_DIRTY);
            return TRUE;
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == IDC_CHK_ON) {                 // 总开关: 只置脏, 点"应用"才生效
                bassmax::UiUpdateLabels(hwnd);
                m_bDirty = TRUE;
                if (m_pPageSite) m_pPageSite->OnStatusChange(PROPPAGESTATUS_DIRTY);
                return TRUE;
            }
            if (bassmax::UiPresetClicked(hwnd, id) >= 0) {
                bassmax::UiUpdateLabels(hwnd);
                m_bDirty = TRUE;
                if (m_pPageSite) m_pPageSite->OnStatusChange(PROPPAGESTATUS_DIRTY);
                return TRUE;
            }
            break;
        }
    }
    return FALSE;
}
