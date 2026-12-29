#pragma once

#include <cstdint>

namespace BroTracker::Bulk::Cobs {

// Includes the terminating delimiter and the final code after a full run.
constexpr unsigned WireCapacity(unsigned decoded) {
    return decoded + decoded / 254 + 2;
}

class Writer {
public:
    // The output must provide at least one byte for the initial code.
    Writer(uint8_t* output, unsigned capacity) : output_(output), capacity_(capacity) {}

    bool Put(uint8_t byte) {
        if (byte) {
            if (used_ >= capacity_) return false;
            output_[used_++] = byte;
            if (++code_ != 255) return true;
        }
        output_[code_at_] = code_;
        code_at_ = used_;
        if (used_ >= capacity_) return false;
        output_[used_++] = 0;
        code_ = 1;
        return true;
    }

    unsigned Finish() {
        if (used_ >= capacity_) return 0;
        output_[code_at_] = code_;
        output_[used_++] = 0;
        return used_;
    }

private:
    uint8_t* output_;
    unsigned capacity_;
    unsigned used_ = 1, code_at_ = 0;
    uint8_t code_ = 1;
};

// The caller handles delimiters, caps frame size and owns decoded storage.
template<class Append>
void FeedNonzero(uint8_t byte, uint8_t& remaining, uint8_t& zero, uint8_t& started,
                 Append append) {
    if (!remaining) {
        if (started && zero) append(0);
        started = 1;
        remaining = uint8_t(byte - 1);
        zero = byte != 255;
    } else {
        append(byte);
        --remaining;
    }
}

}
