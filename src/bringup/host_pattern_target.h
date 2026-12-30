#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <optional>
#include <string>
#include <string_view>
#include "host_pattern_publication.h"
#include "device_facts.h"
#include "pattern_target_block.h"

namespace BroTracker {
enum class TargetPhase {
    None, Sending, Receiving, Submitted, Accepted, Rejected, Stale, Replaced,
    Canceled, Committed, Done, Unknown, Busy, Malformed, Identity, Timeout, NotOpen, Outgoing
};

struct TargetFeedback {
    TargetPhase phase{};
    std::uint32_t request=0, context=0, pattern=0, replacement=0;
};

struct TargetOccurrence {
    TargetFeedback target;
    std::uint32_t context=0, entry=0, outgoing_edit=0;
    std::uint64_t tick=0, sample=0;
};

struct PatternActivation {
    std::array<char,33> boot{};
    std::uint32_t context=0;
};
struct TargetContext {
    std::uint32_t context=0, pattern=0, published=0, working=0, pending_edit=0;
    std::uint32_t pending=0, pending_pattern=0, entry=0, next=0, protected_preview=0;
};

// One foreground consumer, serviced by BTX's existing serial writer.
class HostPatternTarget {
public:
    bool supported=false;
    const TargetContext* State() const { return ready_ ? &state_ : nullptr; }
    std::optional<PatternActivation> Activation() const {
        if(!Settled()) return std::nullopt;
        PatternActivation activation;
        std::memcpy(activation.boot.data(),boot_.c_str(),boot_.size()+1);
        activation.context=state_.context;
        return activation;
    }
    bool Matches(const PatternActivation& activation) const {
        return Settled() && activation.context==state_.context &&
            std::string_view(activation.boot.data(),activation.boot.size()-1)==boot_;
    }
    const TargetOccurrence& Occurrence() const { return occurrence_; }
    const TargetFeedback& Outgoing() const { return outgoing_; }
    const TargetFeedback& Latest() const { return latest_; }
    const TargetFeedback& Request() const { return request_; }
    const TargetFeedback& QueryResult() const { return query_result_; }
    std::uint32_t HighWater() const { return high_water_; }
    bool Sending() const { return transfer_.Phase()==HostPublicationPhase::Sending; }
    bool Settled() const { return ready_ && settled_; }
    bool Busy() const { return transfer_.Blocking(); }
    const RealtimePattern& Frozen() const { return transfer_.Frozen(); }
    unsigned Entry() const { return entry_; }
    void BinaryCommitQueued() { transfer_.BinaryCommitQueued(); }
    void BinaryTick(uint32_t now) {
        if (Busy() && now - started_ >= kHostPublicationTimeoutMs) {
            transfer_ = {};
            request_.phase = TargetPhase::Unknown;
            Refresh();
            if (!query_) Query(request_.request);
        }
        if (query_sent_ && query_ && now - query_at_ >= kHostPublicationTimeoutMs) {
            query_result_ = {TargetPhase::Unknown, query_};
            query_ = 0;
        }
    }
    std::uint32_t BinaryQuery() const { return query_sent_ ? 0 : query_; }
    void BinaryQuerySent(uint32_t now) { query_sent_ = true; query_at_ = now; }
    bool BinaryRefreshRequested() const { return refresh_; }
    void BinaryRefreshed() { refresh_ = false; }
    void Disconnect() {
        supported=block_supported_=ready_=opened_=settled_=refresh_=false;
        query_=0;
        if(Busy() || request_.phase==TargetPhase::Accepted)
            request_.phase=TargetPhase::Unknown;
        transfer_={};
        state_={}; occurrence_={}; outgoing_={}; latest_={}; query_result_={};
    }
    void Refresh() { refresh_=true; }
    bool Query(std::uint32_t id) {
        if(!ready_ || !id || query_) return false;
        query_=id; query_sent_=false; query_result_={};
        return true;
    }
    bool Begin(std::uint32_t id,std::uint32_t pattern,unsigned entry,const RealtimePattern& draft,std::uint32_t now) {
        if(!Settled() || !state_.next || id<state_.next || id<=high_water_ || !pattern || Busy() ||
            (draft.active_rows!=16 && draft.active_rows!=32 && draft.active_rows!=64) ||
            (entry!=0 && (entry!=32 || draft.active_rows!=64))) return false;
        DevicePatternSnapshot baseline{};
        baseline.version=2;
        if(!transfer_.Begin(id,baseline,draft,now)) return false;
        request_={TargetPhase::Sending,id,state_.context,pattern};
        entry_=entry; high_water_=id; started_=now;
        return true;
    }
    void BeforeWrite() { transfer_.BeforeWrite(); }
    void LineComplete() {
        for(unsigned i=0;i<lines_in_write_;++i) transfer_.LineComplete();
        lines_in_write_=1;
    }
    void StopRequested() {
        transfer_.StopRequested();
        if(transfer_.Phase()==HostPublicationPhase::Rejected) {
            transfer_={}; request_.phase=TargetPhase::Unknown; Refresh();
        }
    }
    std::size_t Command(const char* boot,char* line,std::size_t capacity,std::uint32_t now,bool framed=false) {
        if(!supported || !boot || std::strlen(boot)!=32) return 0;
        if(boot_!=boot) {
            boot_=boot; high_water_=0;
            // Keep the old boot's outcome unknown until a caller submits a new target.
            request_.request=0;
            ready_=opened_=false; query_=0;
            state_={}; occurrence_={}; outgoing_={}; latest_={}; transfer_={};
        }
        if(Busy() && now-started_>=kHostPublicationTimeoutMs) {
            transfer_={}; request_.phase=TargetPhase::Unknown; Refresh();
            if(!query_) Query(request_.request);
        }
        if(query_sent_ && query_ && now-query_at_>=kHostPublicationTimeoutMs) {
            query_result_={TargetPhase::Unknown,query_}; query_=0;
        }
        if(Sending() && settled_) {
            lines_in_write_=1;
            if(framed && block_supported_ && transfer_.NextLineIndex() && !transfer_.CommitLine())
                return FormatBlock(line,capacity);
            return FormatLine(line,capacity);
        }
        int size=0;
        if(!opened_) {
            if(open_attempted_ && now-poll_at_<250) return 0;
            open_attempted_=true; poll_at_=now;
            size=std::snprintf(line,capacity,"BTTARGET1 OPEN 1 %s\n",boot);
        } else if((!ready_ || refresh_) && now-poll_at_>=250) {
            poll_at_=now; refresh_=false;
            size=std::snprintf(line,capacity,"BTTARGET1 GET 1\n");
        } else if(query_ && !query_sent_) {
            query_sent_=true; query_at_=now;
            size=std::snprintf(line,capacity,"BTTARGET1 GET 1 %" PRIu32 "\n",query_);
        }
        return Size(size,capacity);
    }
    void ResetConnection() { Disconnect(); open_attempted_=false; }

    bool Response(std::string_view line) {
        if(line=="BTTARGET1 CAP 1") { supported=true; return true; }
        if(line=="BTTARGET1 BLOCKCAP 1") { block_supported_=true; return true; }
        if(!supported || !open_attempted_ || !Take(line,"BTTARGET1 ")) return false;
        if(line=="SETTLING 1") { opened_=true; settled_=false; Refresh(); return true; }
        if(line=="ERROR 1 handoff-error") {
            LoseState();
            return true;
        }
        if(Take(line,"STATE 1 ")) {
            TargetContext state;
            if(!Fields(line,state.context,state.pattern,state.published,state.working,state.pending_edit,
                state.pending,state.pending_pattern,state.entry,state.next,state.protected_preview)) return false;
            return AcceptState(state);
        }
        if(Take(line,"COMMITTED 1 ")) {
            TargetOccurrence value;
            value.target.phase=TargetPhase::Committed;
            if(!Fields(line,value.target.request,value.target.context,value.target.pattern,value.context,
                value.entry,value.tick,value.sample,value.outgoing_edit)) return false;
            return AcceptOccurrence(value);
        }
        const auto split=line.find(' ');
        if(split==line.npos) return false;
        const auto verb=line.substr(0,split);
        line.remove_prefix(split+1);
        if(!Take(line,"1 ")) return false;
        for(const auto& type:phases_) {
            if(verb!=type.verb) continue;
            TargetFeedback feedback{type.phase};
            if(!Number(line,feedback.request) || !Number(line,feedback.context) ||
                !Number(line,feedback.pattern) ||
                (type.phase==TargetPhase::Replaced && !Number(line,feedback.replacement)) ||
                !line.empty()) return false;
            return AcceptFeedback(feedback);
        }
        return false;
    }

    bool BindBinary(const char* boot) {
        if (!boot || !ValidDeviceBoot(boot)) return false;
        if (boot_ != boot) {
            Disconnect();
            high_water_ = 0;
            request_ = {};
            boot_ = boot;
        }
        supported = true;
        return true;
    }

    bool AcceptState(const TargetContext& state) {
        if(state.protected_preview>1 || (state.entry!=0 && state.entry!=32) ||
            (state.pending==0)!=(state.pending_pattern==0) ||
            (ready_ && state.context<state_.context)) return false;
        if(Sending() && state.context!=request_.context) {
            transfer_={}; request_.phase=TargetPhase::Unknown;
        }
        const bool opening=!ready_;
        state_=state; ready_=opened_=settled_=true;
        if(opening && request_.phase==TargetPhase::Unknown && request_.request && !query_)
            Query(request_.request);
        return true;
    }

    bool AcceptOccurrence(const TargetOccurrence& value) {
        if(!value.target.request ||
            !value.target.pattern || !value.context || value.context-1!=value.target.context ||
            (value.entry!=0 && value.entry!=32) ||
            (value.target.request==request_.request && request_.pattern &&
                (value.target.context!=request_.context || value.target.pattern!=request_.pattern || value.entry!=entry_)) ||
            (ready_ && value.target.request==state_.pending &&
                (value.target.context!=state_.context || value.target.pattern!=state_.pending_pattern || value.entry!=state_.entry)))
            return false;
        if(ready_ && state_.context==value.target.context) {
            if(state_.pending && state_.pending!=value.target.request) Refresh();
            if(Sending() && request_.context!=value.context) {
                transfer_={}; request_.phase=TargetPhase::Unknown;
            }
            settled_=false;
            state_.context=value.context; state_.pattern=value.target.pattern;
            state_.working=state_.pending_edit=state_.pending=state_.pending_pattern=state_.entry=0;
            state_.protected_preview=1;
            Refresh();
        }
        if(value.context>=occurrence_.context) occurrence_=value;
        Record(value.target);
        return true;
    }

    bool AcceptFeedback(const TargetFeedback& feedback) {
        if(!feedback.request) {
            if(feedback.phase==TargetPhase::NotOpen || feedback.phase==TargetPhase::Stale) {
                LoseState();
                opened_=false;
                return true;
            }
            return false;
        }
        if(feedback.phase==TargetPhase::Outgoing) {
            if(ready_ && feedback.context==state_.context && feedback.pattern==state_.pattern)
                outgoing_=feedback;
            return true;
        }
        Record(feedback);
        return true;
    }

private:
    struct PhaseName { std::string_view verb; TargetPhase phase; };
    static constexpr PhaseName phases_[]={
        {"RECEIVING",TargetPhase::Receiving},{"SUBMITTED",TargetPhase::Submitted},
        {"ACCEPTED",TargetPhase::Accepted},{"REJECTED",TargetPhase::Rejected},
        {"STALE",TargetPhase::Stale},{"REPLACED",TargetPhase::Replaced},
        {"CANCELED",TargetPhase::Canceled},{"DONE",TargetPhase::Done},
        {"UNKNOWN",TargetPhase::Unknown},{"BUSY",TargetPhase::Busy},
        {"MALFORMED",TargetPhase::Malformed},{"IDENTITY",TargetPhase::Identity},
        {"TIMEOUT",TargetPhase::Timeout},{"NOTOPEN",TargetPhase::NotOpen},
        {"OUTGOING",TargetPhase::Outgoing}
    };
    static bool Take(std::string_view& line,std::string_view prefix) {
        if(line.substr(0,prefix.size())!=prefix) return false;
        line.remove_prefix(prefix.size());
        return true;
    }
    template<class Integer>
    static bool Number(std::string_view& line,Integer& value) {
        if(line.empty()) return false;
        const auto end=line.data()+line.size();
        const auto result=std::from_chars(line.data(),end,value);
        if(result.ec!=std::errc{} || (result.ptr!=end && (*result.ptr!=' ' || result.ptr+1==end))) return false;
        line.remove_prefix(result.ptr-line.data()+(result.ptr!=end));
        return true;
    }
    template<class... Integers>
    static bool Fields(std::string_view line,Integers&... fields) {
        return (Number(line,fields) && ...) && line.empty();
    }
    static std::size_t Size(int length,std::size_t capacity) {
        return length>0 && static_cast<std::size_t>(length)<capacity ? static_cast<std::size_t>(length) : 0;
    }
    std::size_t FormatBlock(char* line,std::size_t capacity) {
        const auto& pattern=transfer_.Frozen();
        const unsigned first=transfer_.NextLineIndex()-1;
        const unsigned count=std::min(kTargetBlockCells,
            unsigned(pattern.active_rows)*pattern.active_channels-first);
        auto size=Size(std::snprintf(line,capacity,"%s%" PRIu32 " %" PRIu32 " %u ",
            kTargetBlockPrefix,request_.request,request_.context,first),capacity);
        if(!size || size+6*count+1>=capacity) return 0;
        constexpr char hex[]="0123456789abcdef";
        for(unsigned index=first;index<first+count;++index) {
            const auto row=index/pattern.active_channels, channel=index%pattern.active_channels;
            const auto cell=pattern.cells[row][channel];
            for(const auto value:{cell.note,cell.instrument,static_cast<std::uint8_t>(pattern.note_off_timing[row][channel])}) {
                line[size++]=hex[value>>4];
                line[size++]=hex[value&15];
            }
        }
        line[size++]='\n';
        line[size]=0;
        lines_in_write_=count;
        return size;
    }
    std::size_t FormatLine(char* line,std::size_t capacity) const {
        char publication[96];
        std::size_t length=0;
        if(!transfer_.FormatLine(publication,sizeof(publication),length)) return 0;
        publication[length-1]='\0';
        const auto& pattern=transfer_.Frozen();
        int size;
        if(!std::strncmp(publication+11,"BEGIN ",6))
            size=std::snprintf(line,capacity,"BTTARGET1 BEGIN 1 %" PRIu32 " %" PRIu32 " %" PRIu32 " %u %u %u %u\n",
                request_.request,request_.context,request_.pattern,entry_,unsigned(pattern.active_rows),
                unsigned(pattern.active_channels),unsigned(pattern.active_rows)*pattern.active_channels);
        else if(transfer_.CommitLine())
            size=std::snprintf(line,capacity,"BTTARGET1 %s %" PRIu32 "\n",publication+11,request_.context);
        else
            size=std::snprintf(line,capacity,"BTTARGET1 %s\n",publication+11);
        return Size(size,capacity);
    }
    void LoseState() {
        ready_=settled_=false;
        if(Busy() || request_.phase==TargetPhase::Accepted)
            request_.phase=TargetPhase::Unknown;
        transfer_={};
        Refresh();
    }
    void Record(TargetFeedback feedback) {
        const bool query=query_==feedback.request && query_sent_;
        if(feedback.pattern && feedback.request==request_.request && request_.pattern &&
            (feedback.context!=request_.context || feedback.pattern!=request_.pattern)) return;
        if(query) { query_result_=feedback; query_=0; }
        latest_=feedback;
        if(feedback.request==request_.request &&
            ((feedback.context==request_.context && feedback.pattern==request_.pattern) ||
                (query && feedback.phase==TargetPhase::Unknown) ||
                (!feedback.pattern && !feedback.context && feedback.phase==TargetPhase::Identity))) {
            const auto prior=request_.phase;
            if(prior==TargetPhase::Committed) return;
            if(!query) {
                if(feedback.phase==TargetPhase::Receiving && prior!=TargetPhase::Sending) return;
                if(feedback.phase==TargetPhase::Submitted &&
                    (prior!=TargetPhase::Receiving || transfer_.Phase()!=HostPublicationPhase::Waiting)) return;
                if(feedback.phase==TargetPhase::Accepted && prior!=TargetPhase::Submitted && prior!=TargetPhase::Unknown) return;
                if((prior==TargetPhase::Canceled || prior==TargetPhase::Replaced || prior==TargetPhase::Done) &&
                    feedback.phase!=TargetPhase::Committed) return;
            }
            if(feedback.phase==TargetPhase::Unknown) request_.phase=TargetPhase::Unknown;
            else if(feedback.phase==TargetPhase::Identity && !feedback.pattern) request_.phase=feedback.phase;
            else request_=feedback;
            if(feedback.phase!=TargetPhase::Receiving && feedback.phase!=TargetPhase::Submitted) transfer_={};
        }
        if(ready_ && feedback.context==state_.context) {
            if(feedback.phase==TargetPhase::Accepted && !query && feedback.request!=state_.pending) Refresh();
            if((feedback.phase==TargetPhase::Replaced || feedback.phase==TargetPhase::Canceled) &&
                state_.pending==feedback.request) {
                state_.pending=state_.pending_pattern=state_.entry=0;
                Refresh();
            }
        }
    }

    HostPatternPublication transfer_;
    TargetContext state_;
    TargetOccurrence occurrence_;
    TargetFeedback request_,latest_,outgoing_,query_result_;
    std::string boot_;
    std::uint32_t high_water_=0, started_=0, poll_at_=0, query_=0, query_at_=0;
    unsigned entry_=0, lines_in_write_=1;
    bool block_supported_=false;
    bool opened_=false, ready_=false, settled_=false, open_attempted_=false, refresh_=false, query_sent_=false;
};
}
