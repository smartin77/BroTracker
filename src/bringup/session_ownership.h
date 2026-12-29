#pragma once

#include "btt_session_format.h"
#include "checkpoint_restart_lease.h"
#include "pattern_target_usb.h"

namespace BroTracker {

constexpr uint32_t kRestartClaimRetryMs=250;
constexpr unsigned kRestartClaimAttempts=3;

inline bool EncodeSessionCheckpoint(const CompleteSessionInfo& info,uint32_t activation,
    uint32_t edit,bool contextual,uint8_t* bytes) noexcept {
    bytes[0]=contextual?'C':'S';
    PatternFilePut32(bytes+1,activation);
    if(!EncodeCompleteSession(info,bytes+5))return false;
    if(contextual)PatternFilePut32(bytes+325,edit);
    return true;
}

// Boot-local proof. The storage and audio owners validate these facts at every
// ownership boundary, independently of the connection's framing protocol.
struct RestartProof : CheckpointRestartLease {
    uint32_t context=0, pattern=0, edit=0, published=0, generation=0;
    uint32_t bytes=0, raw=0, crc=0, tempo_id=0, mute_id=0;
    uint16_t tempo=0;
    uint8_t mute=0;

    bool Matches(const PatternBringUpStatus& status, const UsbPatternTargetState& targets,
                 uint32_t musical_generation, bool saved, bool lineage_persisted) const noexcept {
        return Valid() && saved && lineage_persisted && generation==musical_generation &&
            published==status.published_id && tempo==status.tempo && tempo_id==status.applied_tempo_id &&
            mute==status.mute_mask && mute_id==status.applied_mute_id &&
            targets.MatchesCheckpoint(status,context,pattern,edit) && !targets.incoming.request;
    }

    bool ReleaseChecked(const Bulk::Id& link, uint32_t activation, uint32_t revision,
                        uint32_t checkpoint_crc, bool ready) noexcept {
        return ready && context==activation && edit==revision && crc==checkpoint_crc && Release(link);
    }

    void Record(const Bulk::Id& link, const Bulk::Descriptor& d, const PatternBringUpStatus& status,
                const UsbPatternTargetState& targets, uint32_t musical_generation) noexcept {
        if(Sequence()==UINT32_MAX) { Invalidate(); return; }
        context=status.pattern_context;pattern=targets.active_pattern;
        edit=status.working_id;published=status.published_id;generation=musical_generation;
        bytes=d.total;raw=d.raw_crc;crc=d.btt_crc;
        tempo=uint16_t(status.tempo);tempo_id=status.applied_tempo_id;
        mute=uint8_t(status.mute_mask);mute_id=status.applied_mute_id;
        Saved(link);
    }
};

inline bool ContextCheckpointMatches(const Bulk::Descriptor& d, const PatternBringUpStatus& status,
    const UsbPatternTargetState& targets, uint32_t reconciled_edit, bool protected_context) noexcept {
    const auto* path=d.path.data;
    return protected_context && path && d.path.size==329 && path[0]=='C' &&
        status.working_id==reconciled_edit && status.mute_mask==path[33] &&
        targets.MatchesCheckpoint(status,PatternFileU32(path+1),PatternFileU32(path+21),
                                  PatternFileU32(path+325));
}

struct RecoveryOffer {
    Bulk::Id link{};
    uint32_t context=0,edit=0,stamp=0,pattern=0;

    template<class Loader>
    bool Apply(Loader& loader, RestartProof& proof, const Bulk::Id& scope,
               const PatternBringUpStatus& status, uint32_t activation, uint32_t expected) noexcept {
        const auto prior=*this;
        *this={};
        if(prior.link!=scope || prior.context!=status.pattern_context || prior.edit!=status.working_id ||
           activation!=prior.context || expected!=prior.stamp ||
           !loader.BeginCanonical(prior.pattern,prior.stamp,true)) return false;
        proof.Invalidate();
        return true;
    }
};

inline bool RecoveryReady(const PatternBringUpStatus& status, const UsbPatternTargetState& targets,
                          bool protected_context, bool settled, bool released_current) noexcept {
    return protected_context && settled && status.transport==PatternTransportState::Stopped &&
        !targets.incoming.request && !targets.accepted.request && !released_current;
}

template<class Target>
bool RestartHostContextMatches(const Target* state, bool stopped, bool settled, bool lineage,
    bool mute_known, unsigned mute, uint32_t context, uint32_t pattern, uint32_t edit,
    unsigned expected_mute) noexcept {
    return stopped && settled && state && state->protected_preview && state->context==context &&
        state->pattern==pattern && state->working==edit && !state->pending && !state->pending_edit &&
        lineage && mute_known && mute==expected_mute;
}

}
