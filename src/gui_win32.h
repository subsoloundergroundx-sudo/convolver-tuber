// Convolver Tuber - minimal Win32 editor (embedded CLAP window).
// Copyright (C) 2026 subsoloundergroundx-sudo
// Licensed under the GNU GPL v2 or (at your option) any later version. See LICENSE.
#pragma once

#include <cstdint>
#include <string>

// Callbacks into the plugin. The owner is the plugin instance; all calls happen on the main thread.
struct ct_gui_bridge {
    bool (*load_ir)(void *owner, const std::string &path);
    std::string (*status)(void *owner);
};

struct ct_gui_state {
    void *owner = nullptr;
    const ct_gui_bridge *bridge = nullptr;
    void *hwnd = nullptr;     // HWND of the embedded window, null until set_parent
    void *label = nullptr;    // HWND of the status label
};

// Win32 implementation. Called from the CLAP gui extension wrappers in plugin.cpp.
bool ct_gui_win32_set_parent(ct_gui_state *st, void *parentHwnd);
void ct_gui_win32_destroy(ct_gui_state *st);
void ct_gui_win32_show(ct_gui_state *st, bool show);
void ct_gui_win32_get_size(uint32_t *w, uint32_t *h);
