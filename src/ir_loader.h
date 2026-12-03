// Convolver Tuber - impulse response loader (WAV / .irs with PCM or IEEE float data).
// Copyright (C) 2026 subsoloundergroundx-sudo
// Licensed under the GNU GPL v2 or (at your option) any later version. See LICENSE.
#pragma once

#include <string>
#include <vector>

struct CtIrData {
    std::vector<float> left;
    std::vector<float> right;   // equal to left when the file is mono
    unsigned sampleRate = 0;
    unsigned fileChannels = 0;  // channels in the file (extra channels are ignored)
};

// Reads the file on the calling thread. Returns false and fills err on failure.
bool ct_load_ir(const std::string &path, CtIrData &out, std::string &err);
