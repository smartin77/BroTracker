#pragma once

#include "bulk/bulk.h"

namespace BroTracker {
// Device-boot-local handoff. Canonical and realtime identities are verified
// by the caller before each operation that grants authority.
class CheckpointRestartLease {
    enum class State : uint8_t { Invalid, Saved, Released, Downloaded, Claimed };
    Bulk::Id owner_{}, reader_{};
    uint32_t sequence_=0;
    State state_=State::Invalid;

public:
    uint32_t Sequence() const noexcept { return sequence_; }
    bool Valid() const noexcept { return state_!=State::Invalid; }
    bool Released() const noexcept { return state_==State::Released || state_==State::Downloaded; }
    void Invalidate() noexcept { state_=State::Invalid; }
    void PlaybackRequested() noexcept {
        if(Released())Invalidate();
        else if(state_==State::Claimed)state_=State::Saved;
    }
    void Saved(const Bulk::Id& link) noexcept {
        if(sequence_==UINT32_MAX){Invalidate();return;}
        ++sequence_;
        owner_=link;reader_={};state_=State::Saved;
    }
    bool Release(const Bulk::Id& link) noexcept {
        if(!Valid() || owner_!=link)return false;
        if(!Released()){state_=State::Released;reader_={};}
        return true;
    }
    bool Open(const Bulk::Id& link) noexcept {
        if(!Released() || owner_==link)return false;
        if(reader_!=link)state_=State::Released;
        reader_=link;return true;
    }
    bool Reading(const Bulk::Id& link) const noexcept {
        return Released() && reader_==link;
    }
    void DownloadFinished(const Bulk::Id& link,bool ok) noexcept {
        if(Reading(link))state_=ok?State::Downloaded:State::Released;
    }
    bool Claim(const Bulk::Id& link,uint32_t sequence) noexcept {
        if(!sequence || sequence!=sequence_)return false;
        if(state_==State::Claimed)return owner_==link;
        if(state_!=State::Downloaded || reader_!=link)return false;
        owner_=link;reader_={};state_=State::Claimed;return true;
    }
};
}
