// Convolver Tuber - CLAP plugin: IR convolver (James DSP two-stage core) + optional tube stage.
// Copyright (C) 2026 subsoloundergroundx-sudo
// Licensed under the GNU GPL v2 or (at your option) any later version. See LICENSE.
//
// Threading model
//   - Main thread: loads impulse responses (file I/O, FFT setup) and publishes them.
//   - Audio thread: swaps in a published impulse response (pointer exchange only), then processes.
//   - Retired impulse responses are freed by the main thread, never while the audio thread can use them.

#include <clap/clap.h>
#include <clap/ext/audio-ports.h>
#include <clap/ext/gui.h>
#include <clap/ext/params.h>
#include <clap/ext/state.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include "TwoStageFFTConvolver.h"
#include "JamesVacuumTube.h"
}

#include "ir_loader.h"

#if defined(_WIN32)
#define CT_EXPORT __declspec(dllexport)
#else
#define CT_EXPORT __attribute__((visibility("default")))
#endif

#ifndef CT_ENABLE_GUI
#define CT_ENABLE_GUI 0
#endif

#if CT_ENABLE_GUI
#include "gui_win32.h"
#endif

namespace {

constexpr const char *kPluginId = "com.subsoloundergroundx.convolver-tuber";
constexpr const char *kPluginName = "Convolver Tuber";
constexpr double kMaxDelayMs = 200.0;

enum ParamIndex : uint32_t {
    P_MIX = 0,
    P_GAIN,
    P_DELAY_L,
    P_DELAY_R,
    P_BYPASS,
    P_TUBE_ON,
    P_TUBE_DRIVE,
    P_TUBE_FATNESS,
    P_COUNT
};

struct ParamDef {
    const char *name;
    const char *module;
    double min;
    double max;
    double def;
    uint32_t flags;
};

const ParamDef kParams[P_COUNT] = {
    {"Dry/Wet", "IR", 0.0, 1.0, 1.0, CLAP_PARAM_IS_AUTOMATABLE},
    {"Gain", "IR", -12.0, 12.0, 0.0, CLAP_PARAM_IS_AUTOMATABLE},
    {"Delay L", "IR", 0.0, kMaxDelayMs, 0.0, CLAP_PARAM_IS_AUTOMATABLE},
    {"Delay R", "IR", 0.0, kMaxDelayMs, 0.0, CLAP_PARAM_IS_AUTOMATABLE},
    {"Bypass", "IR", 0.0, 1.0, 0.0, CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_BYPASS},
    {"Tube On", "Tube", 0.0, 1.0, 0.0, CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_STEPPED},
    {"Tube Drive", "Tube", -3.0, 12.0, 0.0, CLAP_PARAM_IS_AUTOMATABLE},
    {"Tube Fatness", "Tube", 0.0, 1.0, 0.40, CLAP_PARAM_IS_AUTOMATABLE},
};

// An impulse response ready for the audio thread. Built and freed on the main thread.
struct IrPayload {
    TwoStageFFTConvolver1x2 conv;
    unsigned sampleRate = 0;
    unsigned length = 0;
    std::string path;
};

IrPayload *build_payload(const CtIrData &data, const std::string &path)
{
    auto *p = new IrPayload();
    TwoStageFFTConvolver1x2Init(&p->conv);
    const unsigned len = static_cast<unsigned>(data.left.size());
    const unsigned headBlock = (len <= 16384U) ? 128U : 256U;
    const unsigned tailBlock = (len <= 48000U) ? 2048U : 4096U;
    if (!TwoStageFFTConvolver1x2LoadImpulseResponse(&p->conv, headBlock, tailBlock,
                                                    data.left.data(), data.right.data(), len)) {
        TwoStageFFTConvolver1x2Free(&p->conv);
        delete p;
        return nullptr;
    }
    p->sampleRate = data.sampleRate;
    p->length = len;
    p->path = path;
    return p;
}

void free_payload(IrPayload *p)
{
    if (!p) return;
    TwoStageFFTConvolver1x2Free(&p->conv);
    delete p;
}

struct CtPlugin;

#if CT_ENABLE_GUI
bool gui_bridge_load_ir(void *owner, const std::string &path);
std::string gui_bridge_status(void *owner);

const ct_gui_bridge kGuiBridge = {gui_bridge_load_ir, gui_bridge_status};
#endif

struct CtPlugin {
    clap_plugin_t plugin{};
    const clap_host_t *host = nullptr;

    std::atomic<double> params[P_COUNT];

    // Impulse response hand-off. See threading model above.
    std::atomic<IrPayload *> pending{nullptr};
    std::atomic<IrPayload *> active{nullptr};
    std::atomic<IrPayload *> retired{nullptr};

    // Main-thread state.
    std::string irPath;
    std::string irStatus = "Nenhum IR carregado";
    double hostSampleRate = 44100.0;

    // Audio-thread state.
    double sampleRate = 44100.0;
    uint32_t maxFrames = 0;
    JamesVacuumTube tube{};
    bool tubeReady = false;
    bool tubeWasOn = false;
    double tubeAppliedDrive = -1e9;
    double tubeAppliedFatness = -1e9;
    std::vector<float> mono, wetL, wetR;
    std::vector<float> delayBufL, delayBufR;
    size_t delayCap = 0;
    size_t delayWrite = 0;

#if CT_ENABLE_GUI
    ct_gui_state gui{};
#endif

    CtPlugin(const clap_host_t *h) : host(h)
    {
        for (uint32_t i = 0; i < P_COUNT; ++i) params[i].store(kParams[i].def);
        plugin.desc = nullptr; // set by factory
        plugin.plugin_data = this;
#if CT_ENABLE_GUI
        gui.owner = this;
        gui.bridge = &kGuiBridge;
#endif
    }

    ~CtPlugin()
    {
        free_payload(pending.exchange(nullptr));
        free_payload(active.exchange(nullptr));
        free_payload(retired.exchange(nullptr));
    }

    // Main thread. Returns false and sets irStatus on failure.
    bool load_ir(const std::string &path)
    {
        CtIrData data;
        std::string err;
        if (!ct_load_ir(path, data, err)) {
            irStatus = err;
            return false;
        }
        IrPayload *p = build_payload(data, path);
        if (!p) {
            irStatus = "Falha ao preparar o convolver para este IR.";
            return false;
        }
        // The retired slot is only read by the main thread and only set by the audio thread
        // after a swap, so it is safe to free it here.
        free_payload(retired.exchange(nullptr));
        free_payload(pending.exchange(p));

        irPath = path;
        char buf[512];
        std::snprintf(buf, sizeof(buf), "%s - %u Hz, %.1f ms%s", basename_of(path).c_str(),
                      data.sampleRate, 1000.0 * static_cast<double>(data.left.size()) / data.sampleRate,
                      (data.sampleRate != static_cast<unsigned>(hostSampleRate))
                          ? " (sem reamostragem: taxa diferente do host)"
                          : "");
        irStatus = buf;
        return true;
    }

    static std::string basename_of(const std::string &path)
    {
        size_t pos = path.find_last_of("/\\");
        return pos == std::string::npos ? path : path.substr(pos + 1);
    }

    // Audio thread. Swaps in a pending impulse response, but only when the previous one was released.
    void take_pending_ir()
    {
        if (retired.load(std::memory_order_acquire) != nullptr) return;
        IrPayload *p = pending.exchange(nullptr, std::memory_order_acq_rel);
        if (!p) return;
        IrPayload *old = active.exchange(p, std::memory_order_acq_rel);
        retired.store(old, std::memory_order_release);
    }

    void process_block(const float *inL, const float *inR, float *outL, float *outR, uint32_t n)
    {
        const double mix = params[P_MIX].load(std::memory_order_relaxed);
        const double gainLin = std::pow(10.0, params[P_GAIN].load(std::memory_order_relaxed) / 20.0);
        const bool bypass = params[P_BYPASS].load(std::memory_order_relaxed) > 0.5;
        IrPayload *ir = active.load(std::memory_order_acquire);

        if (bypass || !ir || mix <= 0.0) {
            if (outL != inL) std::memcpy(outL, inL, n * sizeof(float));
            if (outR != inR) std::memcpy(outR, inR, n * sizeof(float));
            return;
        }

        // Stereo IR path: mono sum into the 1x2 convolver, as the render's James-based module does.
        for (uint32_t i = 0; i < n; ++i) mono[i] = 0.5f * (inL[i] + inR[i]);
        TwoStageFFTConvolver1x2Process(&ir->conv, mono.data(), wetL.data(), wetR.data(), n);

        // Tube stage (post-convolver, same order as the render module).
        const bool tubeOn = params[P_TUBE_ON].load(std::memory_order_relaxed) > 0.5;
        if (tubeOn) {
            if (!tubeWasOn) {
                JamesVTReset(&tube);
                tubeWasOn = true;
                tubeAppliedDrive = -1e9;
                tubeAppliedFatness = -1e9;
            }
            const double drive = params[P_TUBE_DRIVE].load(std::memory_order_relaxed);
            const double fat = params[P_TUBE_FATNESS].load(std::memory_order_relaxed);
            if (drive != tubeAppliedDrive) {
                JamesVTSetGain(&tube, drive);
                tubeAppliedDrive = drive;
            }
            if (fat != tubeAppliedFatness) {
                JamesVTSetFatness(&tube, static_cast<float>(fat));
                tubeAppliedFatness = fat;
            }
            JamesVTProcess(&tube, wetL.data(), wetR.data(), wetL.data(), wetR.data(), n);
        } else {
            tubeWasOn = false;
        }

        // Output gain.
        const float g = static_cast<float>(gainLin);
        // (gain applied to the wet path only; dry stays at unity)
        for (uint32_t i = 0; i < n; ++i) {
            wetL[i] *= g;
            wetR[i] *= g;
        }

        // Per-channel delay (integer samples, up to kMaxDelayMs).
        if (delayCap > 1) {
            const size_t dL = static_cast<size_t>(std::lround(params[P_DELAY_L].load(std::memory_order_relaxed) * sampleRate / 1000.0)) % delayCap;
            const size_t dR = static_cast<size_t>(std::lround(params[P_DELAY_R].load(std::memory_order_relaxed) * sampleRate / 1000.0)) % delayCap;
            for (uint32_t i = 0; i < n; ++i) {
                delayBufL[delayWrite] = wetL[i];
                delayBufR[delayWrite] = wetR[i];
                wetL[i] = delayBufL[(delayWrite + delayCap - dL) % delayCap];
                wetR[i] = delayBufR[(delayWrite + delayCap - dR) % delayCap];
                delayWrite = (delayWrite + 1) % delayCap;
            }
        }

        // Dry/wet mix.
        const float m = static_cast<float>(mix);
        const float d = 1.0f - m;
        for (uint32_t i = 0; i < n; ++i) {
            outL[i] = d * inL[i] + m * wetL[i];
            outR[i] = d * inR[i] + m * wetR[i];
        }
    }
};

// ---------- Parameters extension ----------

uint32_t params_count(const clap_plugin_t *) { return P_COUNT; }

bool params_get_info(const clap_plugin_t *, uint32_t index, clap_param_info_t *info)
{
    if (index >= P_COUNT) return false;
    const ParamDef &d = kParams[index];
    std::memset(info, 0, sizeof(*info));
    info->id = index;
    info->flags = d.flags;
    std::snprintf(info->name, sizeof(info->name), "%s", d.name);
    std::snprintf(info->module, sizeof(info->module), "%s", d.module);
    info->min_value = d.min;
    info->max_value = d.max;
    info->default_value = d.def;
    return true;
}

bool params_get_value(const clap_plugin_t *p, clap_id id, double *out)
{
    auto *self = static_cast<CtPlugin *>(p->plugin_data);
    if (id >= P_COUNT) return false;
    *out = self->params[id].load(std::memory_order_relaxed);
    return true;
}

bool params_value_to_text(const clap_plugin_t *, clap_id id, double value, char *out, uint32_t cap)
{
    if (id >= P_COUNT) return false;
    switch (id) {
    case P_MIX:
    case P_TUBE_FATNESS:
        std::snprintf(out, cap, "%.0f %%", value * 100.0);
        break;
    case P_GAIN:
    case P_TUBE_DRIVE:
        std::snprintf(out, cap, "%+.1f dB", value);
        break;
    case P_DELAY_L:
    case P_DELAY_R:
        std::snprintf(out, cap, "%.1f ms", value);
        break;
    default:
        std::snprintf(out, cap, "%s", value > 0.5 ? "On" : "Off");
        break;
    }
    return true;
}

bool params_text_to_value(const clap_plugin_t *, clap_id id, const char *text, double *out)
{
    if (id >= P_COUNT || !text) return false;
    char *end = nullptr;
    double v = std::strtod(text, &end);
    if (end == text) return false;
    *out = v;
    return true;
}

void params_flush_events(const clap_input_events_t *in, const clap_plugin_t *p)
{
    auto *self = static_cast<CtPlugin *>(p->plugin_data);
    const uint32_t count = in->size(in);
    for (uint32_t i = 0; i < count; ++i) {
        const clap_event_header_t *h = in->get(in, i);
        if (h->space_id != CLAP_CORE_EVENT_SPACE_ID || h->type != CLAP_EVENT_PARAM_VALUE) continue;
        auto *pv = reinterpret_cast<const clap_event_param_value_t *>(h);
        if (pv->param_id < P_COUNT) self->params[pv->param_id].store(pv->value, std::memory_order_relaxed);
    }
}

void params_flush(const clap_plugin_t *p, const clap_input_events_t *in, const clap_output_events_t *)
{
    params_flush_events(in, p);
}

const clap_plugin_params_t kParamsExt = {
    params_count, params_get_info, params_get_value, params_value_to_text, params_text_to_value, params_flush,
};

// ---------- Audio ports extension ----------

uint32_t ports_count(const clap_plugin_t *, bool) { return 1; }

bool ports_get(const clap_plugin_t *, uint32_t index, bool, clap_audio_port_info_t *info)
{
    if (index != 0) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = 0;
    std::snprintf(info->name, sizeof(info->name), "Main");
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = CLAP_INVALID_ID;
    return true;
}

const clap_plugin_audio_ports_t kPortsExt = {ports_count, ports_get};

// ---------- State extension ----------

constexpr char kStateMagic[4] = {'C', 'T', 'V', '1'};

bool state_save(const clap_plugin_t *p, const clap_ostream_t *stream)
{
    auto *self = static_cast<CtPlugin *>(p->plugin_data);
    if (stream->write(stream, kStateMagic, sizeof(kStateMagic)) != sizeof(kStateMagic)) return false;
    for (uint32_t i = 0; i < P_COUNT; ++i) {
        double v = self->params[i].load(std::memory_order_relaxed);
        if (stream->write(stream, &v, sizeof(v)) != sizeof(v)) return false;
    }
    uint32_t len = static_cast<uint32_t>(self->irPath.size());
    if (stream->write(stream, &len, sizeof(len)) != sizeof(len)) return false;
    if (len && stream->write(stream, self->irPath.data(), len) != static_cast<int64_t>(len)) return false;
    return true;
}

bool read_exact(const clap_istream_t *stream, void *dst, size_t n)
{
    size_t got = 0;
    auto *out = static_cast<char *>(dst);
    while (got < n) {
        int64_t r = stream->read(stream, out + got, n - got);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    return true;
}

bool state_load(const clap_plugin_t *p, const clap_istream_t *stream)
{
    auto *self = static_cast<CtPlugin *>(p->plugin_data);
    char magic[4];
    if (!read_exact(stream, magic, sizeof(magic)) || std::memcmp(magic, kStateMagic, sizeof(magic)) != 0) return false;
    for (uint32_t i = 0; i < P_COUNT; ++i) {
        double v;
        if (!read_exact(stream, &v, sizeof(v))) return false;
        self->params[i].store(v, std::memory_order_relaxed);
    }
    uint32_t len = 0;
    if (!read_exact(stream, &len, sizeof(len)) || len > 4096) return false;
    std::string path(len, '\0');
    if (len && !read_exact(stream, &path[0], len)) return false;
    if (!path.empty() && path != self->irPath) {
        // Main thread: a missing file is not a fatal state error, the plugin just runs without IR.
        self->load_ir(path);
    }
    return true;
}

const clap_plugin_state_t kStateExt = {state_save, state_load};

// ---------- GUI extension ----------

#if CT_ENABLE_GUI
bool gui_bridge_load_ir(void *owner, const std::string &path)
{
    return static_cast<CtPlugin *>(owner)->load_ir(path);
}

std::string gui_bridge_status(void *owner)
{
    return static_cast<CtPlugin *>(owner)->irStatus;
}

CtPlugin *self_of(const clap_plugin_t *p) { return static_cast<CtPlugin *>(p->plugin_data); }

bool gui_is_api_supported(const clap_plugin_t *, const char *api, bool isFloating)
{
    return !isFloating && std::strcmp(api, CLAP_WINDOW_API_WIN32) == 0;
}

bool gui_get_preferred_api(const clap_plugin_t *, const char **api, bool *isFloating)
{
    *api = CLAP_WINDOW_API_WIN32;
    *isFloating = false;
    return true;
}

bool gui_create(const clap_plugin_t *, const char *api, bool isFloating)
{
    return !isFloating && std::strcmp(api, CLAP_WINDOW_API_WIN32) == 0;
}

void gui_destroy(const clap_plugin_t *p) { ct_gui_win32_destroy(&self_of(p)->gui); }

bool gui_set_scale(const clap_plugin_t *, double) { return false; }

bool gui_get_size(const clap_plugin_t *, uint32_t *w, uint32_t *h)
{
    ct_gui_win32_get_size(w, h);
    return true;
}

bool gui_can_resize(const clap_plugin_t *) { return false; }
bool gui_get_resize_hints(const clap_plugin_t *, clap_gui_resize_hints_t *) { return false; }
bool gui_adjust_size(const clap_plugin_t *p, uint32_t *w, uint32_t *h) { return gui_get_size(p, w, h); }
bool gui_set_size(const clap_plugin_t *, uint32_t, uint32_t) { return false; }

bool gui_set_parent(const clap_plugin_t *p, const clap_window_t *window)
{
    return ct_gui_win32_set_parent(&self_of(p)->gui, window->win32);
}

bool gui_set_transient(const clap_plugin_t *, const clap_window_t *) { return false; }
void gui_suggest_title(const clap_plugin_t *, const char *) {}
bool gui_show(const clap_plugin_t *p) { ct_gui_win32_show(&self_of(p)->gui, true); return true; }
bool gui_hide(const clap_plugin_t *p) { ct_gui_win32_show(&self_of(p)->gui, false); return true; }

const clap_plugin_gui_t kGuiExt = {
    gui_is_api_supported, gui_get_preferred_api, gui_create, gui_destroy, gui_set_scale,
    gui_get_size, gui_can_resize, gui_get_resize_hints, gui_adjust_size, gui_set_size,
    gui_set_parent, gui_set_transient, gui_suggest_title, gui_show, gui_hide,
};
#endif

// ---------- Plugin lifecycle ----------

bool plugin_init(const clap_plugin_t *) { return true; }

void plugin_destroy(const clap_plugin_t *p)
{
    auto *self = static_cast<CtPlugin *>(p->plugin_data);
    delete self;
}

bool plugin_activate(const clap_plugin_t *p, double sampleRate, uint32_t, uint32_t maxFrames)
{
    auto *self = static_cast<CtPlugin *>(p->plugin_data);
    self->sampleRate = sampleRate;
    self->hostSampleRate = sampleRate;
    self->maxFrames = maxFrames;

    self->mono.assign(maxFrames, 0.0f);
    self->wetL.assign(maxFrames, 0.0f);
    self->wetR.assign(maxFrames, 0.0f);

    self->delayCap = static_cast<size_t>(kMaxDelayMs * sampleRate / 1000.0) + 2;
    self->delayBufL.assign(self->delayCap, 0.0f);
    self->delayBufR.assign(self->delayCap, 0.0f);
    self->delayWrite = 0;

    JamesVTInit(&self->tube, sampleRate);
    self->tubeReady = true;
    self->tubeWasOn = false;
    return true;
}

void plugin_deactivate(const clap_plugin_t *) {}
bool plugin_start_processing(const clap_plugin_t *) { return true; }
void plugin_stop_processing(const clap_plugin_t *) {}

void plugin_reset(const clap_plugin_t *p)
{
    auto *self = static_cast<CtPlugin *>(p->plugin_data);
    std::fill(self->delayBufL.begin(), self->delayBufL.end(), 0.0f);
    std::fill(self->delayBufR.begin(), self->delayBufR.end(), 0.0f);
    if (self->tubeReady) JamesVTReset(&self->tube);
    self->tubeWasOn = false;
}

clap_process_status plugin_process(const clap_plugin_t *p, const clap_process_t *proc)
{
    auto *self = static_cast<CtPlugin *>(p->plugin_data);

    if (proc->in_events) params_flush_events(proc->in_events, p);

    if (proc->audio_inputs_count == 0 || proc->audio_outputs_count == 0) return CLAP_PROCESS_CONTINUE;
    const clap_audio_buffer_t &in = proc->audio_inputs[0];
    const clap_audio_buffer_t &out = proc->audio_outputs[0];
    if (in.channel_count < 2 || out.channel_count < 2) return CLAP_PROCESS_CONTINUE;

    uint32_t n = proc->frames_count;
    if (n > self->maxFrames) n = self->maxFrames;

    self->take_pending_ir();
    self->process_block(in.data32[0], in.data32[1], out.data32[0], out.data32[1], n);
    return CLAP_PROCESS_CONTINUE;
}

const void *plugin_get_extension(const clap_plugin_t *, const char *id)
{
    if (std::strcmp(id, CLAP_EXT_PARAMS) == 0) return &kParamsExt;
    if (std::strcmp(id, CLAP_EXT_AUDIO_PORTS) == 0) return &kPortsExt;
    if (std::strcmp(id, CLAP_EXT_STATE) == 0) return &kStateExt;
#if CT_ENABLE_GUI
    if (std::strcmp(id, CLAP_EXT_GUI) == 0) return &kGuiExt;
#endif
    return nullptr;
}

void plugin_on_main_thread(const clap_plugin_t *) {}

const char *const kFeatures[] = {CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_STEREO, nullptr};

const clap_plugin_descriptor_t kDescriptorWithFeatures = {
    CLAP_VERSION_INIT, kPluginId, kPluginName, "subsoloundergroundx",
    "https://github.com/subsoloundergroundx-sudo/convolver-tuber", "", "",
    "0.1.0", "IR convolver with optional tube stage (James DSP two-stage core)", kFeatures,
};

// ---------- Factory and entry ----------

uint32_t factory_count(const clap_plugin_factory_t *) { return 1; }

const clap_plugin_descriptor_t *factory_descriptor(const clap_plugin_factory_t *, uint32_t index)
{
    return index == 0 ? &kDescriptorWithFeatures : nullptr;
}

const clap_plugin_t *factory_create(const clap_plugin_factory_t *, const clap_host_t *host, const char *id)
{
    if (!id || std::strcmp(id, kPluginId) != 0) return nullptr;
    auto *self = new CtPlugin(host);
    self->plugin.desc = &kDescriptorWithFeatures;
    self->plugin.init = plugin_init;
    self->plugin.destroy = plugin_destroy;
    self->plugin.activate = plugin_activate;
    self->plugin.deactivate = plugin_deactivate;
    self->plugin.start_processing = plugin_start_processing;
    self->plugin.stop_processing = plugin_stop_processing;
    self->plugin.reset = plugin_reset;
    self->plugin.process = plugin_process;
    self->plugin.get_extension = plugin_get_extension;
    self->plugin.on_main_thread = plugin_on_main_thread;
    return &self->plugin;
}

const clap_plugin_factory_t kFactory = {factory_count, factory_descriptor, factory_create};

bool entry_init(const char *) { return true; }
void entry_deinit() {}

const void *entry_get_factory(const char *id)
{
    return std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) == 0 ? &kFactory : nullptr;
}

} // namespace

extern "C" CT_EXPORT const clap_plugin_entry_t clap_entry = {
    CLAP_VERSION_INIT,
    entry_init,
    entry_deinit,
    entry_get_factory,
};
