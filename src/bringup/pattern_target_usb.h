#pragma once

#include "pattern_preview.h"
#include "pattern_control.h"

namespace BroTracker {
struct UsbPatternTarget {
    std::uint32_t request=0, context=0, pattern=0;
    std::uint8_t entry=0;
};

struct UsbTargetMessage {
    PublicationMessage publication{};
    UsbPatternTarget target{};
};

// Strip the context envelope and leave an ordinary preview line for the
// existing full, sparse and snapshot parsers.
inline bool UnwrapContextualPreview(char* line,std::size_t& length,std::uint32_t& context) noexcept {
    constexpr char prefix[]="BTPREVIEW2 ";
    constexpr std::size_t prefix_length=sizeof(prefix)-1;
    if (length<=prefix_length || std::memcmp(line,prefix,prefix_length)) return false;
    auto first=prefix_length;
    std::uint32_t value=0;
    for (; first<length && line[first]>='0' && line[first]<='9'; ++first) {
        const auto digit=static_cast<unsigned>(line[first]-'0');
        if (value>(UINT32_MAX-digit)/10) return false;
        value=value*10+digit;
    }
    if (first==prefix_length || first+1>=length || line[first]!=' ') return false;
    std::memmove(line+prefix_length,line+first+1,length-first-1);
    length-=first+1-prefix_length;
    line[9]='1';
    line[length]='\0';
    context=value;
    return true;
}

inline bool ParseUsbTarget(const char* line, std::size_t length, UsbTargetMessage& message) noexcept {
    std::uint32_t f[7]{};
    if (SnapshotFields(line,length,"BTTARGET1 BEGIN 1 ",f,7)) {
        message={{PublicationKind::Begin,{f[0],f[4],f[5],f[6]}},{f[0],f[1],f[2],static_cast<std::uint8_t>(f[3])}};
        if (!f[0] || !f[2] || (f[3]!=0 && (f[3]!=32 || f[4]!=64)) ||
            (f[4]!=16 && f[4]!=32 && f[4]!=64) || !f[5] || f[5]>kRealtimePatternChannelCapacity)
            return false;
        return true;
    }
    if (SnapshotFields(line,length,"BTTARGET1 CELL 1 ",f,5)) {
        message.publication={PublicationKind::Cell,{f[0],f[1],f[2],f[3],f[4]}};
        return true;
    }
    if (SnapshotFields(line,length,"BTTARGET1 COMMIT 1 ",f,4)) {
        message.publication={PublicationKind::Commit,{f[0],f[1],f[2]}};
        message.target.context=f[3];
        return true;
    }
    return false;
}

// Foreground only. Neither staging nor the accepted mirror is allocated here.
// The audio FIFO is the sole authority for changing the accepted lease.
class UsbPatternTargetState {
public:
    struct Receipt {
        UsbPatternTarget target;
        PatternRequest phase=PatternRequest::Start;
        PatternPlayerStatus result=PatternPlayerStatus::Success;
        std::uint32_t replacement_id=0;

        const char* WirePhase() const noexcept {
            if (phase==PatternRequest::TargetCanceled) return replacement_id ? "REPLACED" : "CANCELED";
            if (phase==PatternRequest::TransitionCommitted) return "DONE";
            if (result==PatternPlayerStatus::Success) return "ACCEPTED";
            return result==PatternPlayerStatus::StalePreparation ? "STALE" : "REJECTED";
        }
    };
    enum class Query { Unknown, ReceiptOnly, Committed };
    UsbPatternTarget incoming{}, accepted{};
    std::uint32_t active_context=0, active_pattern=0, outgoing_edit=0;
    bool contextual_only=false;
    Receipt latest{};
    Receipt committed{};
    Receipt recent[4]{};
    std::uint8_t recent_next=0;
    VariableRatePatternTransition occurrence{0,0,0};
    std::uint32_t committed_outgoing_edit=0, committed_context=0;

    bool Staging(const PatternPublication& publication) const noexcept {
        return incoming.request && incoming.request==publication.Identity() && publication.Busy();
    }
    bool ReservesStorage() const noexcept { return accepted.request!=0; }
    bool StorageReserved(const PatternPublication& publication) const noexcept {
        return ReservesStorage() || Staging(publication);
    }
    bool ContextMatches(std::uint32_t expected,std::uint32_t authoritative) const noexcept {
        return expected==active_context && expected==authoritative;
    }
    bool MatchesCheckpoint(const PatternBringUpStatus& status,std::uint32_t context,
                           std::uint32_t pattern,std::uint32_t edit) const noexcept {
        return contextual_only && status.transport==PatternTransportState::Stopped &&
            ContextMatches(context,status.pattern_context) && pattern && pattern==active_pattern &&
            !accepted.request && !status.pending_target_id && !status.pending_preview_id && status.working_id==edit;
    }
    bool AllowsLegacyPreview(std::uint32_t authoritative) const noexcept {
        return !contextual_only && ContextMatches(active_context,authoritative);
    }
    void DiscardIncoming(PatternPlayerStatus result) noexcept {
        if (incoming.request) Record({incoming,PatternRequest::Target,result});
        incoming={};
    }
    const Receipt* Find(std::uint32_t request) const noexcept {
        if (!request) return nullptr;
        if (latest.target.request==request) return &latest;
        for (std::size_t offset=0;offset<std::size(recent);++offset) {
            const auto index=(recent_next+std::size(recent)-1-offset)%std::size(recent);
            if (recent[index].target.request==request) return &recent[index];
        }
        return committed.target.request==request ? &committed : nullptr;
    }
    Query QueryReceipt(std::uint32_t request,Receipt& receipt) const noexcept {
        if (!request) return Query::Unknown;
        if (accepted.request==request) {
            receipt={accepted,PatternRequest::Target,PatternPlayerStatus::Success};
            return Query::ReceiptOnly;
        }
        if (committed.target.request==request) {
            receipt=committed;
            return Query::Committed;
        }
        if (const auto* found=Find(request)) {
            receipt=*found;
            return Query::ReceiptOnly;
        }
        return Query::Unknown;
    }
    void Baseline(std::uint32_t context) noexcept {
        active_context=context; active_pattern=0; contextual_only=false; outgoing_edit=0;
    }
    bool Complete(const PatternAppliedRequest& ack, PatternPublication& publication,
        RealtimePattern& storage, PatternPreviewReadback& working) noexcept {
        if (ack.request==PatternRequest::PreviewOutgoing) {
            if (ack.context!=active_context || working.pending_id!=ack.publication_id) return false;
            outgoing_edit=ack.publication_id;
            working.Superseded(ack.publication_id);
            return true;
        }
        if (ack.request==PatternRequest::Target) {
            if (!Staging(publication) || !publication.Submitted() || incoming.request!=ack.publication_id ||
                (ack.result==PatternPlayerStatus::Success && incoming.context!=ack.context)) return false;
            Record({incoming,ack.request,ack.result});
            if (ack.result==PatternPlayerStatus::Success) {
                storage=*publication.Frozen();
                accepted=incoming;
            }
            publication.Finish();
            incoming={};
            return true;
        }
        if ((ack.request!=PatternRequest::TargetCanceled && ack.request!=PatternRequest::TransitionCommitted) ||
            !accepted.request || ack.publication_id!=accepted.request || ack.context!=accepted.context)
            return false;
        Record({accepted,ack.request,ack.result,ack.replacement_id});
        if (ack.request==PatternRequest::TransitionCommitted) {
            working.working=storage;
            working.working_id=working.pending_id=0;
            active_context=ack.context+1;
            active_pattern=accepted.pattern;
            contextual_only=true;
            committed=latest;
            occurrence=ack.transition;
            committed_context=active_context;
            committed_outgoing_edit=outgoing_edit;
            outgoing_edit=0;
        }
        accepted={};
        return true;
    }
private:
    void Record(Receipt receipt) noexcept {
        latest=receipt;
        recent[recent_next]=receipt;
        recent_next=(recent_next+1)%std::size(recent);
    }
};
}
