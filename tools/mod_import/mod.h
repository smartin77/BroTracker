#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mod_import {
struct Cell {
    uint16_t period=0;
    uint8_t sample=0, effect=0, operand=0;
};
struct Sample {
    std::array<uint8_t,22> name{};
    uint8_t finetune=0, volume=0; // Original header values; no normalization.
    uint32_t loop_start=0, loop_length=0; // Bytes, converted from header words.
    std::vector<uint8_t> pcm; // Original signed PCM8 bit patterns.
};
struct Module {
    std::array<uint8_t,20> title{};
    std::array<Sample,31> samples;
    uint8_t restart=0;
    std::vector<uint8_t> orders; // Repetitions retained.
    std::vector<std::array<Cell,64*4>> patterns;
    size_t trailing_bytes=0;
};
// Transactional: output is unchanged on invalid/unsupported input.
// Only four-channel, 31-sample M.K.; no variant autodetection.
bool Parse(const std::vector<uint8_t>& bytes, Module& output, std::string& error);
// WAV PCM8 uses unsigned samples; this mapping preserves all eight bits.
std::vector<uint8_t> UnsignedPcm(const std::vector<uint8_t>& signed_pcm);
}
