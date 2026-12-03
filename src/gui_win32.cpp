// Convolver Tuber - minimal Win32 editor.
// Copyright (C) 2026 subsoloundergroundx-sudo
// Licensed under the GNU GPL v2 or (at your option) any later version. See LICENSE.
//
// Deliberately small: a dark panel with the loaded impulse response name and a "Carregar IR" button.
// All other controls are the host's generic parameter view (see the parameter list in plugin.cpp).

#include "gui_win32.h"

#include <windows.h>
#include <commdlg.h>

#include <cstdint>
#include <cstring>

namespace {

constexpr const char *kClassName = "ConvolverTuberGui";
constexpr int kWidth = 360;
constexpr int kHeight = 130;
constexpr int kIdButton = 101;
constexpr COLORREF kBg = RGB(22, 22, 24);
constexpr COLORREF kText = RGB(170, 170, 178);
constexpr COLORREF kAccent = RGB(96, 96, 104);

HBRUSH g_bgBrush = nullptr;
HBRUSH g_accentBrush = nullptr;

void refresh_label(ct_gui_state *st)
{
    if (!st->label || !st->bridge) return;
    std::string text = st->bridge->status(st->owner);
    SetWindowTextA(static_cast<HWND>(st->label), text.c_str());
}

void open_ir_dialog(HWND hwnd, ct_gui_state *st)
{
    char file[MAX_PATH] = {0};
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = "Impulsos (*.wav;*.irs)\0*.wav;*.irs\0Todos os arquivos (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    ofn.lpstrTitle = "Carregar impulso";
    if (GetOpenFileNameA(&ofn) && st->bridge) {
        st->bridge->load_ir(st->owner, file);
    }
    refresh_label(st);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    auto *st = reinterpret_cast<ct_gui_state *>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_CREATE: {
        auto *cs = reinterpret_cast<CREATESTRUCTA *>(lp);
        st = static_cast<ct_gui_state *>(cs->lpCreateParams);
        SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

        HFONT font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        HWND title = CreateWindowExA(0, "STATIC", "CONVOLVER TUBER", WS_CHILD | WS_VISIBLE,
                                     16, 12, 320, 18, hwnd, nullptr, nullptr, nullptr);
        HWND label = CreateWindowExA(0, "STATIC", "Nenhum IR carregado", WS_CHILD | WS_VISIBLE,
                                     16, 40, 328, 36, hwnd, nullptr, nullptr, nullptr);
        HWND button = CreateWindowExA(0, "BUTTON", "Carregar IR", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                      16, 84, 140, 28, hwnd, reinterpret_cast<HMENU>(kIdButton), nullptr, nullptr);
        for (HWND c : {title, label, button}) SendMessageA(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        st->label = label;
        refresh_label(st);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == kIdButton && HIWORD(wp) == BN_CLICKED && st) {
            open_ir_dialog(hwnd, st);
        }
        return 0;
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wp), kText);
        SetBkColor(reinterpret_cast<HDC>(wp), kBg);
        return reinterpret_cast<LRESULT>(g_bgBrush);
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect(reinterpret_cast<HDC>(wp), &rc, g_bgBrush);
        // thin accent line under the title
        HDC dc = reinterpret_cast<HDC>(wp);
        RECT line{16, 34, kWidth - 16, 35};
        FillRect(dc, &line, g_accentBrush);
        return 1;
    }
    case WM_DESTROY:
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

bool register_class()
{
    static bool registered = false;
    if (registered) return true;
    g_bgBrush = CreateSolidBrush(kBg);
    g_accentBrush = CreateSolidBrush(kAccent);
    WNDCLASSA wc{};
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = kClassName;
    wc.hbrBackground = g_bgBrush;
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    if (!RegisterClassA(&wc)) return false;
    registered = true;
    return true;
}

} // namespace

bool ct_gui_win32_set_parent(ct_gui_state *st, void *parentHwnd)
{
    if (!register_class() || !parentHwnd) return false;
    if (st->hwnd) return true;
    HWND hwnd = CreateWindowExA(0, kClassName, "", WS_CHILD | WS_CLIPCHILDREN,
                                0, 0, kWidth, kHeight, static_cast<HWND>(parentHwnd),
                                nullptr, GetModuleHandleA(nullptr), st);
    if (!hwnd) return false;
    st->hwnd = hwnd;
    return true;
}

void ct_gui_win32_destroy(ct_gui_state *st)
{
    if (st->hwnd) {
        DestroyWindow(static_cast<HWND>(st->hwnd));
        st->hwnd = nullptr;
        st->label = nullptr;
    }
}

void ct_gui_win32_show(ct_gui_state *st, bool show)
{
    if (st->hwnd) ShowWindow(static_cast<HWND>(st->hwnd), show ? SW_SHOW : SW_HIDE);
}

void ct_gui_win32_get_size(uint32_t *w, uint32_t *h)
{
    *w = kWidth;
    *h = kHeight;
}
