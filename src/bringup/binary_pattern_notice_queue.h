#pragma once

#include "bringup/binary_pattern.h"
#include "bringup/pattern_control.h"

namespace BroTracker::BinaryPattern {

// Foreground-owned. Only occupied slots are ever read.
class NoticeQueue {
public:
    static constexpr unsigned kCapacity = 51;
    static constexpr unsigned kAdmissionReserve = 5 * kPatternRequestCapacity + 4;

    constexpr NoticeQueue() noexcept : entries_{} {
        // Keep the empty storage in BSS despite Notice's nonzero defaults.
        for (auto& notice : entries_) {
            notice.phase = PatternRequest::Start;
            notice.occurrence.absolute_tick = 0;
        }
    }

    unsigned Count() const noexcept { return count_; }
    bool Room(unsigned entries) const noexcept { return entries <= kCapacity - count_; }
    bool CanAdmit() const noexcept { return Room(kAdmissionReserve); }

    bool Push(const Notice& notice) noexcept {
        if (!Room(1)) return false;
        entries_[(head_ + count_) % kCapacity] = notice;
        ++count_;
        return true;
    }

    bool Pop(Notice& notice) noexcept {
        if (!count_) return false;
        notice = entries_[head_];
        head_ = (head_ + 1) % kCapacity;
        --count_;
        return true;
    }

    void Clear() noexcept { head_ = count_ = 0; }

private:
    Notice entries_[kCapacity];
    unsigned head_ = 0;
    unsigned count_ = 0;
};

static_assert(sizeof(Notice) == 64, "Production Pattern notice layout");
static_assert(sizeof(NoticeQueue) == 3272, "Production Pattern notice queue budget");

}
