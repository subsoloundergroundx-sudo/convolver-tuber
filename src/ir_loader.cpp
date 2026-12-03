// Convolver Tuber - impulse response loader.
// Copyright (C) 2026 subsoloundergroundx-sudo
// Licensed under the GNU GPL v2 or (at your option) any later version. See LICENSE.

#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"

#include "ir_loader.h"

bool ct_load_ir(const std::string &path, CtIrData &out, std::string &err)
{
    unsigned int channels = 0;
    unsigned int sampleRate = 0;
    drwav_uint64 frames = 0;

    float *data = drwav_open_file_and_read_pcm_frames_f32(path.c_str(), &channels, &sampleRate, &frames, nullptr);
    if (!data) {
        err = "Nao foi possivel ler o arquivo. Use WAV ou .irs (PCM ou float).";
        return false;
    }
    if (channels == 0 || frames == 0) {
        drwav_free(data, nullptr);
        err = "Arquivo de impulso vazio.";
        return false;
    }

    out.sampleRate = sampleRate;
    out.fileChannels = channels;
    out.left.resize(static_cast<size_t>(frames));
    out.right.resize(static_cast<size_t>(frames));

    for (drwav_uint64 i = 0; i < frames; ++i) {
        const float *frame = data + i * channels;
        out.left[static_cast<size_t>(i)] = frame[0];
        out.right[static_cast<size_t>(i)] = channels >= 2 ? frame[1] : frame[0];
    }

    drwav_free(data, nullptr);
    return true;
}
