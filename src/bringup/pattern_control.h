#pragma once

#include "core/playback/native_rate_pattern_player.h"
#include "core/playback/variable_rate_pattern_player.h"
#include "pattern_performance.h"
#include "core/audio/master_volume.h"
#include <type_traits>
#include <utility>

namespace BroTracker
{
    template<class P,class=void> struct SupportsStereoRender : std::false_type {};
    template<class P> struct SupportsStereoRender<P,std::void_t<decltype(
        std::declval<P&>().RenderStereo(nullptr,nullptr,0))>> : std::true_type {};

    template<class T,class=void> struct SupportsChannelMute : std::false_type {};
    template<class T> struct SupportsChannelMute<T,std::void_t<decltype(std::declval<T&>().SetMuteMask(0u))>> : std::true_type {};
    template<class P, class=void> struct SupportsPreparedPattern : std::false_type {};
    template<class P> struct SupportsPreparedPattern<P,std::void_t<typename P::PreparedPattern>> : std::true_type {};
    constexpr std::size_t kPatternRequestCapacity = 8;
    enum class PatternRequest { Start, Stop, Pause, Continue, Replace, Preview, PreviewApplied, PreviewSuperseded, Gains, Tempo, MasterVolume, Target, TargetCanceled, TransitionCommitted, PreviewOutgoing };
    enum class PatternRequestStatus { Accepted, Full, InvalidRequest, InvalidGain, Identity, InvalidTempo, StalePreparation };
    enum class PatternFault { None, Configuration, Render, Allocation };
    struct PatternAppliedRequest
    {
        PatternRequest request = PatternRequest::Stop;
        PatternPlayerStatus result = PatternPlayerStatus::Success;
        std::uint32_t publication_id = 0;
        std::uint32_t tempo = 0;
        std::uint32_t context = 0;
        std::uint32_t replacement_id = 0;
        VariableRatePatternTransition transition;
    };
    struct PatternBringUpStatus
    {
        // One audio-owner publication: applied transport, consumed position and
        // dimensions belong together. Copy only under platform interrupt exclusion.
        PatternPerformance performance;
        Pcm16ChannelGains gains;
        unsigned volume_percent=100;std::uint32_t volume_current=65536,applied_volume_id=0,next_volume_id=1;
        unsigned mute_mask=0; std::uint32_t applied_mute_id=0,next_mute_id=1;
        std::uint32_t applied_gain_id = 0, next_gain_id = 1;
        std::uint32_t tempo=0,published_tempo=0,settled_tempo_id=0,applied_tempo_id=0,pending_tempo_id=0,next_tempo_id=1;
        bool running = false, boot_configured = false;
        PatternTransportState transport = PatternTransportState::Stopped;
        std::uint64_t next_sample = 0;
        ConsumedPatternPosition position;
        std::uint32_t active_rows = 0, active_channels = 0;
        PatternFault fault = PatternFault::None;
        PatternFault last_fault = PatternFault::None;
        PatternPlayerStatus player_error = PatternPlayerStatus::Success;
        std::uint32_t failures = 0;
        std::uint32_t allocation_failures = 0;
        std::uint32_t published_id = 0, working_id = 0, pending_preview_id = 0;
        std::uint32_t pattern_context = 0, pending_target_id = 0;
    };

    // Portable bring-up policy, not the final transport/protocol. No locks inside:
    // platform MUST exclude the audio owner during every main-loop Submit,
    // TakeApplied and Snapshot call, using a real critical section with compiler
    // memory barriers. Audio methods run in the single audio owner only. No
    // volatile-based synchronization, callbacks, allocation, I/O or clock policy.
    // Fixed request AND acknowledgement FIFOs preserve accepted order. If the
    // acknowledgement FIFO is full, leave requests pending rather than losing
    // acknowledgements. Full request FIFO explicitly rejects without overwriting.
    template<class Player, class Bindings, bool RequirePrepared = false>
    class BasicPatternBringUpControl
    {
    public:
        [[nodiscard]] PatternRequestStatus SubmitMute(unsigned mask,std::uint32_t id) noexcept {
            if(!SupportsChannelMute<Player>::value || mask>255 || !id || id<=highest_mute_id_) return PatternRequestStatus::InvalidRequest;
            pending_mute_mask_=mask; pending_mute_id_=highest_mute_id_=id;
            return PatternRequestStatus::Accepted;
        }
        void OutputFailure() noexcept { Fail(PatternFault::Render,PatternPlayerStatus::ComponentError); Publish(); }
        Player& OutputPlayer() noexcept { return player_; } // Platform audio owner only.
        // Audio owner only; main loop snapshots this under the existing exclusion.
        void RecordPerformance(std::uint32_t begin, std::uint32_t end, bool initialization,
            std::uint32_t budget) noexcept { RecordPatternCycles(status_.performance,begin,end,initialization,budget); }
        [[nodiscard]] PatternRequestStatus Submit(PatternRequest request) noexcept
        {
            if (request != PatternRequest::Start && request != PatternRequest::Stop &&
                request != PatternRequest::Pause && request != PatternRequest::Continue)
                return PatternRequestStatus::InvalidRequest;
            return EnqueueTransport(request,0);
        }
        // A boot-scoped acknowledgement ID survives USB reconnect and cannot
        // be mistaken for an earlier local or binary STOP.
        [[nodiscard]] PatternRequestStatus SubmitStop(std::uint32_t& application_id) noexcept {
            if(highest_stop_id_==UINT32_MAX)return PatternRequestStatus::Identity;
            const auto next=highest_stop_id_+1;
            const auto result=EnqueueTransport(PatternRequest::Stop,next);
            if(result==PatternRequestStatus::Accepted)application_id=highest_stop_id_=next;
            return result;
        }
    private:
        PatternRequestStatus EnqueueTransport(PatternRequest request,std::uint32_t id) noexcept {
            if (request_count_ == kPatternRequestCapacity) return PatternRequestStatus::Full;
            if(request==PatternRequest::Stop) tempo_cancel_through_=highest_tempo_id_;
            requests_[(request_head_ + request_count_) % kPatternRequestCapacity] = {request, nullptr, id};
            ++request_count_;
            return PatternRequestStatus::Accepted;
        }
    public:
        // Main-loop critical section. Storage must stay frozen until TakeApplied
        // returns this ID. One outstanding replacement; FIFO order with transport.
        [[nodiscard]] PatternRequestStatus SubmitPattern(const RealtimePattern& pattern,
            std::uint32_t id, std::uint32_t tempo=0) noexcept {
            if constexpr (RequirePrepared) return PatternRequestStatus::InvalidRequest;
            return EnqueueReplacement(pattern,id,tempo);
        }
    private:
        PatternRequestStatus EnqueueReplacement(const RealtimePattern& pattern,
            std::uint32_t id, std::uint32_t tempo) noexcept {
            if(tempo && !ValidInteractiveTempo(tempo)) return PatternRequestStatus::InvalidTempo;
            if (!id) return PatternRequestStatus::InvalidRequest;
            if (publication_pending_ || request_count_ == kPatternRequestCapacity) return PatternRequestStatus::Full;
            requests_[(request_head_ + request_count_) % kPatternRequestCapacity] = {PatternRequest::Replace, &pattern, id};
            requests_[(request_head_ + request_count_) % kPatternRequestCapacity].tempo=tempo;
            ++request_count_; publication_pending_ = true;
            return PatternRequestStatus::Accepted;
        }
    public:
        // Frozen bindings share the pattern's ACK lifetime. Only an already
        // stopped, settled owner may enqueue a complete tune configuration.
        [[nodiscard]] PatternRequestStatus SubmitStoppedTune(const RealtimePattern& pattern,
            const Bindings& bindings,std::uint32_t id,std::uint32_t tempo,bool reset_mute=false,
            bool admitted=false) noexcept {
            if(!StorageReady() || (RequirePrepared && !admitted))return PatternRequestStatus::InvalidRequest;
            const auto result=EnqueueReplacement(pattern,id,tempo);
            if(result==PatternRequestStatus::Accepted) {
                auto& entry=requests_[(request_head_+request_count_-1)%kPatternRequestCapacity];
                entry.bindings=&bindings;entry.reset_mute=reset_mute;entry.admitted=admitted;
            }
            return result;
        }
        // Same frozen ownership as publication, but replacement may stage while Playing.
        [[nodiscard]] PatternRequestStatus SubmitPreview(const RealtimePattern& pattern,
            std::uint32_t id) noexcept {
            if constexpr (RequirePrepared) return PatternRequestStatus::InvalidRequest;
            if (!id) return PatternRequestStatus::InvalidRequest;
            if (publication_pending_ || request_count_ == kPatternRequestCapacity) return PatternRequestStatus::Full;
            requests_[(request_head_ + request_count_) % kPatternRequestCapacity] = {PatternRequest::Preview, &pattern, id};
            ++request_count_; publication_pending_ = true;
            return PatternRequestStatus::Accepted;
        }
        struct PreparationSource {
            VariableRatePatternPlayer::ValidationSnapshot playback;
            std::uint32_t published, working, pending, target, context;
        };
        // Foreground under owner exclusion. Match these IDs to the caller's
        // immutable sources before preparing outside the critical section.
        PreparationSource CapturePreparation() const noexcept {
            return {player_.CaptureValidation(), status_.published_id, status_.working_id,
                status_.pending_preview_id, status_.pending_target_id, status_.pattern_context};
        }
        bool PreparationBusy() const noexcept { return publication_pending_; }
        // Keep the plan and candidate frozen through the request acknowledgement.
        // Transition submitters retain accepted payloads by context/ID through
        // their terminal notice, including supersession and STOP cancellation.
        PatternRequestStatus SubmitPrepared(const VariableRatePatternPlayer::PreparedPattern& plan,
            std::uint32_t id, std::uint32_t tempo = 0) noexcept {
            if constexpr (!SupportsPreparedPattern<Player>::value) return PatternRequestStatus::InvalidRequest;
            using Kind = VariableRatePatternPlayer::PreparationKind;
            if (!id || !plan.pattern) return PatternRequestStatus::InvalidRequest;
            if (tempo && !ValidInteractiveTempo(tempo)) return PatternRequestStatus::InvalidTempo;
            if (publication_pending_ || request_count_ == kPatternRequestCapacity) return PatternRequestStatus::Full;
            const auto request = (plan.kind == Kind::Target || plan.kind == Kind::StoppedTarget) ? PatternRequest::Target :
                plan.kind == Kind::Working ? PatternRequest::Preview : PatternRequest::Replace;
            if (request == PatternRequest::Target && id <= highest_target_id_) return PatternRequestStatus::Identity;
            auto& entry = requests_[(request_head_ + request_count_) % kPatternRequestCapacity];
            entry = {request, plan.pattern, id};
            entry.plan = &plan;
            entry.tempo = tempo;
            ++request_count_;
            publication_pending_ = true;
            if (request == PatternRequest::Target) highest_target_id_ = id;
            return PatternRequestStatus::Accepted;
        }
        [[nodiscard]] PatternRequestStatus SubmitVolume(unsigned percent,std::uint32_t id) noexcept {
            if(percent>100)return PatternRequestStatus::InvalidGain;
            if(!id || id<=highest_volume_id_)return PatternRequestStatus::Identity;
            if(request_count_==kPatternRequestCapacity)return PatternRequestStatus::Full;
            auto& entry=requests_[(request_head_+request_count_)%kPatternRequestCapacity];
            entry={};entry.request=PatternRequest::MasterVolume;entry.id=id;entry.tempo=percent;
            ++request_count_;highest_volume_id_=id;return PatternRequestStatus::Accepted;
        }
        // Copy complete metadata into the FIFO under the platform critical section.
        // Accepted identities strictly increase for this boot; queue rejection does
        // not consume an ID. No HELLO/disconnect resets or automatic replay.
        [[nodiscard]] PatternRequestStatus SubmitGains(const Pcm16ChannelGains& gains,
            std::uint32_t id) noexcept {
            for(const auto gain:gains.channels)
                if(gain>kPcm16UnityGain) return PatternRequestStatus::InvalidGain;
            if(!id || id<=highest_gain_id_) return PatternRequestStatus::Identity;
            if(request_count_==kPatternRequestCapacity) return PatternRequestStatus::Full;
            requests_[(request_head_+request_count_)%kPatternRequestCapacity]={PatternRequest::Gains,nullptr,id,gains};
            ++request_count_; highest_gain_id_=id; return PatternRequestStatus::Accepted;
        }
        [[nodiscard]] PatternRequestStatus SubmitTempo(std::uint32_t value,std::uint32_t id) noexcept {
            if(!ValidInteractiveTempo(value)) return PatternRequestStatus::InvalidTempo;
            if(!id || id<=highest_tempo_id_) return PatternRequestStatus::Identity;
            if(request_count_==kPatternRequestCapacity) return PatternRequestStatus::Full;
            auto& entry=requests_[(request_head_+request_count_)%kPatternRequestCapacity];
            entry={}; entry.request=PatternRequest::Tempo; entry.id=id; entry.tempo=value;
            ++request_count_; highest_tempo_id_=id; return PatternRequestStatus::Accepted;
        }
        bool TakeApplied(PatternAppliedRequest& output) noexcept
        {
            if (applied_count_ == 0) {
                if (!notification_count_) return false;
                output = notifications_[0];
                for (std::size_t i = 1; i < notification_count_; ++i) notifications_[i-1] = notifications_[i];
                --notification_count_;
                return true;
            }
            output = applied_[applied_head_];
            applied_head_ = (applied_head_ + 1) % kPatternRequestCapacity;
            --applied_count_;
            if (output.request == PatternRequest::Replace || output.request == PatternRequest::Preview ||
                output.request == PatternRequest::Target) publication_pending_ = false;
            return true;
        }
        bool TakeAppliedStop(std::uint32_t id, PatternAppliedRequest& output) noexcept
        {
            for (std::size_t offset = 0; offset < applied_count_; ++offset) {
                const auto& event = applied_[(applied_head_ + offset) % kPatternRequestCapacity];
                if (event.request != PatternRequest::Stop || event.publication_id != id) continue;
                output = event;
                for (auto next = offset + 1; next < applied_count_; ++next)
                    applied_[(applied_head_ + next - 1) % kPatternRequestCapacity] =
                        applied_[(applied_head_ + next) % kPatternRequestCapacity];
                --applied_count_;
                return true;
            }
            return false;
        }
        PatternBringUpStatus Snapshot() const noexcept {
            auto result=status_;
            result.next_mute_id=highest_mute_id_==UINT32_MAX?0:highest_mute_id_+1;
            result.next_tempo_id=highest_tempo_id_==UINT32_MAX?0:highest_tempo_id_+1;
            if(highest_tempo_id_>result.settled_tempo_id) result.pending_tempo_id=highest_tempo_id_;
            result.next_volume_id=highest_volume_id_==UINT32_MAX?0:highest_volume_id_+1;
            result.next_gain_id=highest_gain_id_==UINT32_MAX ? 0 : highest_gain_id_+1;
            return result;
        }
        // Main context under the same interrupt exclusion as Snapshot.
        bool ForegroundControlPending() const noexcept {
            return request_count_ || applied_count_ || notification_count_ || pending_mute_id_;
        }
        // Main context under the same interrupt exclusion as Snapshot. A stopped
        // status alone is insufficient while queued requests/ACKs can still mutate
        // the baseline. External MIDI/SD readiness is checked by the platform.
        bool StorageReady(bool allow_paused=false) const noexcept {
            return status_.tempo && (status_.transport==PatternTransportState::Stopped || (allow_paused && status_.transport==PatternTransportState::Paused)) &&
                status_.fault==PatternFault::None && !request_count_ && !applied_count_ &&
                !notification_count_ && !publication_pending_ && !pending_mute_id_ &&
                (!status_.pending_preview_id || (allow_paused && status_.transport==PatternTransportState::Paused)) &&
                !status_.pending_target_id && !status_.pending_tempo_id;
        }

        // Audio owner only, called once before accepting the first audio block.
        // Never configures/restarts from HELLO, reconnect or the main loop.
        [[nodiscard]] PatternPlayerStatus InitializeAudio(std::uint32_t tempo_hundredths,
            std::uint32_t rate, const RealtimePattern& pattern,
            const Bindings& bindings,std::uint32_t published_tempo=0) noexcept
        {
            const auto result = player_.Configure(tempo_hundredths, rate, pattern, bindings);
            FinishAudioInitialization(rate, result, published_tempo);
            return result;
        }
        // Publish an already configured boot player on first audio activation.
        void FinishAudioInitialization(std::uint32_t rate, PatternPlayerStatus result,
            std::uint32_t published_tempo) noexcept {
            volume_.Configure(rate);
            if (result != PatternPlayerStatus::Success) Fail(PatternFault::Configuration, result);
            status_.boot_configured=result==PatternPlayerStatus::Success;
            if(status_.boot_configured) {status_.applied_gain_id=0; status_.published_tempo=published_tempo?published_tempo:player_.GetTempo();}
            Publish();
        }

        // Audio owner only. Apply at most eight requests at the block boundary,
        // then render once. Production prepared admission only checks the plan
        // and installs the candidate. Existing working-edit reconstruction
        // still runs at the actual playing application boundary.
        // Caller supplies <=128 frames and valid writable
        // output when storage_available. PCM lifetime/non-overlap follow the player.
        // Rejection zeros the entire available span, Stops and latches an error;
        // subsequent blocks stay silent, never retrying a frozen position. Explicit
        // successful START clears the latch; STOP alone retains error evidence.
        // Allocation failure stops/resets time (no rendering or advancement),
        // increments a saturating diagnostic counter, and transmits no block.
        // This is an explicit bring-up fail-stop policy, not a final underrun policy.
        template<class Mix=std::nullptr_t>
        void AudioBlock(std::int16_t* output, std::size_t count, bool storage_available,
            std::int16_t* right=nullptr,Mix mix=nullptr
        ) noexcept
        {
            // Separate latest slot applies before the transport/publication FIFO.
            if constexpr(SupportsChannelMute<Player>::value) if(pending_mute_id_) {
                const auto result=player_.SetMuteMask(pending_mute_mask_);
                if(result==PatternPlayerStatus::Success) { status_.mute_mask=pending_mute_mask_; status_.applied_mute_id=pending_mute_id_; }
                else Fail(PatternFault::Render,result);
                pending_mute_id_=0;
            }
            for (std::size_t budget = 0; budget < kPatternRequestCapacity &&
                request_count_ != 0 && !notification_count_ && applied_count_ < kPatternRequestCapacity; ++budget)
            {
                const auto entry = requests_[request_head_];
                const bool activate_stopped = entry.request == PatternRequest::Target &&
                    entry.plan->kind == VariableRatePatternPlayer::PreparationKind::StoppedTarget;
                const std::size_t needed = status_.pending_target_id ? 4 :
                    entry.request == PatternRequest::Preview || entry.request == PatternRequest::Replace
                    ? 3 : (activate_stopped || status_.pending_preview_id) ? 2 : 1;
                if (kPatternRequestCapacity - applied_count_ < needed) break;
                const auto request = entry.request;
                request_head_ = (request_head_ + 1) % kPatternRequestCapacity;
                --request_count_;
                PatternPlayerStatus result = PatternPlayerStatus::Success;
                if(request==PatternRequest::Tempo) {
                    if(entry.id<=tempo_cancel_through_) { player_.CancelTempo(); status_.pending_tempo_id=0; status_.settled_tempo_id=entry.id; }
                    else {
                        result=player_.RequestTempo(entry.tempo);
                        if(result==PatternPlayerStatus::Success) status_.pending_tempo_id=entry.id;
                        else status_.settled_tempo_id=entry.id;
                    }
                    CompleteTempo(); continue;
                }
                if(request==PatternRequest::MasterVolume) {
                    (void)volume_.Set(entry.tempo);status_.applied_volume_id=entry.id;
                }
                else if (request == PatternRequest::Gains) {
                    result=player_.SetChannelGains(entry.gains);
                    if(result==PatternPlayerStatus::Success) status_.applied_gain_id=entry.id;
                }
                else if (request == PatternRequest::Target) {
                    if constexpr (SupportsPreparedPattern<Player>::value) {
                        result = player_.AcceptPrepared(*entry.plan);
                        if (result == PatternPlayerStatus::Success) {
                            CancelTarget(entry.id);
                            status_.pending_target_id = entry.id;
                        }
                    }
                }
                else if (request == PatternRequest::Preview) {
                    if constexpr (RequirePrepared) result = player_.AcceptPrepared(*entry.plan);
                    else if constexpr (SupportsPreparedPattern<Player>::value)
                        result = entry.plan ? player_.AcceptPrepared(*entry.plan) : player_.ReplaceWorkingPattern(*entry.pattern);
                    else result = player_.ReplaceWorkingPattern(*entry.pattern);
                    if (result == PatternPlayerStatus::Success) {
                        SupersedePreview();
                        status_.pending_preview_id = entry.id;
                    }
                }
                else if (request == PatternRequest::Replace) {
                    if(entry.bindings) {
                        if(player_.GetTransportState()!=PatternTransportState::Stopped)
                            result=PatternPlayerStatus::InvalidTransportState;
                        else {
                            const auto gains=player_.GetChannelGains();
                            if constexpr (RequirePrepared)
                                result=player_.ConfigureAdmitted(entry.tempo,44100,*entry.pattern,*entry.bindings);
                            else if constexpr (SupportsPreparedPattern<Player>::value) {
                                result=entry.admitted ? player_.ConfigureAdmitted(entry.tempo,44100,*entry.pattern,*entry.bindings)
                                    : player_.Configure(entry.tempo,44100,*entry.pattern,*entry.bindings);
                            } else result=player_.Configure(entry.tempo,44100,*entry.pattern,*entry.bindings);
                            if(result==PatternPlayerStatus::Success) {
                                (void)player_.SetChannelGains(gains);
                                if constexpr(SupportsChannelMute<Player>::value) {
                                    // Commit the new document's default only after Configure succeeds.
                                    if(entry.reset_mute)status_.mute_mask=0;
                                    (void)player_.SetMuteMask(status_.mute_mask);
                                }
                            }
                        }
                    } else if constexpr (RequirePrepared) result = player_.AcceptPrepared(*entry.plan);
                    else if constexpr (SupportsPreparedPattern<Player>::value) {
                        if (entry.plan) result = player_.AcceptPrepared(*entry.plan);
                        else result = player_.GetTransportState() == PatternTransportState::Paused
                            ? player_.ReplacePausedPattern(*entry.pattern) : player_.ReplacePattern(*entry.pattern);
                    } else result = player_.GetTransportState() == PatternTransportState::Paused
                            ? player_.ReplacePausedPattern(*entry.pattern) : player_.ReplacePattern(*entry.pattern);
                    if (result == PatternPlayerStatus::Success) {
                        if(entry.tempo) (void)player_.RequestTempo(entry.tempo);
                        status_.published_tempo=player_.GetTempo();
                        SupersedePreview(); status_.published_id = entry.id; status_.working_id = 0; // Published revision, separate ID domain.
                    }
                }
                else if (request == PatternRequest::Start)
                {
                    if(status_.pending_tempo_id) { status_.settled_tempo_id=status_.pending_tempo_id; status_.pending_tempo_id=0; }
                    result = player_.Start();
                    if (result == PatternPlayerStatus::Success)
                    {
                        status_.fault = PatternFault::None;
                    }
                    else Fail(PatternFault::Configuration, result);
                }
                else if (request == PatternRequest::Stop) {
                    player_.Stop();
                    if(status_.pending_tempo_id) status_.settled_tempo_id=status_.pending_tempo_id;
                    status_.pending_tempo_id=0;
                }
                else if (status_.fault != PatternFault::None) result = PatternPlayerStatus::InvalidTransportState;
                else if (request == PatternRequest::Pause) result = player_.Pause();
                else result = player_.Continue();
                applied_[(applied_head_ + applied_count_) % kPatternRequestCapacity] =
                    {request,result,entry.id,player_.GetTempo(),status_.pattern_context,0,{}};
                ++applied_count_;
                if (activate_stopped && result == PatternPlayerStatus::Success) {
                    Notify(PatternRequest::TransitionCommitted, entry.id, {0, 0, 0});
                    status_.pending_target_id = status_.working_id = 0;
                    ++status_.pattern_context;
                }
                DrainPatternNotices();
                if (request == PatternRequest::Replace && result == PatternPlayerStatus::Success)
                    ++status_.pattern_context;
                CompletePreview();
            }
            if (!storage_available)
            {
                Increment(status_.allocation_failures);
                Fail(PatternFault::Allocation, PatternPlayerStatus::Success);
            }
            else if (status_.fault == PatternFault::None)
            {
                auto result=PatternPlayerStatus::InvalidDestination;
                if constexpr(SupportsStereoRender<Player>::value) {
                    result=right ? player_.RenderStereo(output,right,count) : player_.Render(output,count);
                } else if(!right) result=player_.Render(output,count);
                if (result != PatternPlayerStatus::Success)
                {
                    Fail(PatternFault::Render, result);
                    Zero(output, count);
                } else DrainPatternNotices();
            }
            else Zero(output, count);
            if(right && status_.fault!=PatternFault::None) Zero(right,count);
            if(storage_available && output) {
                if constexpr(!std::is_same_v<Mix,std::nullptr_t>) {
                    if(status_.fault==PatternFault::None)mix();
                }
                if(right) {
                    volume_.ProcessStereo(output,right,count);
                } else volume_.Process(output,count);
            }
            CompletePreview();
            CompleteTempo();
            Publish();
        }
    private:
#ifndef __IMXRT1062__
        friend struct PatternControlAckTestAccess;
#endif
        void CompleteTempo() noexcept {
            if(status_.pending_tempo_id && !player_.HasPendingTempo()) {
                status_.settled_tempo_id=status_.applied_tempo_id=status_.pending_tempo_id;
                status_.pending_tempo_id=0;
            }
        }
        // Boundary notices can arrive after the FIFO fills. A single target
        // can produce at most two render notices, plus a pending edit or target
        // disposition on a subsequent fail-stop. Drain in FIFO order.
        void Notify(PatternRequest kind, std::uint32_t id,
            VariableRatePatternTransition occurrence = {},std::uint32_t replacement_id=0) noexcept {
            const PatternAppliedRequest event{kind, PatternPlayerStatus::Success, id, 0,
                status_.pattern_context, replacement_id, occurrence};
            if (!notification_count_ && applied_count_ < kPatternRequestCapacity) {
                applied_[(applied_head_+applied_count_)%kPatternRequestCapacity] = event;
                ++applied_count_;
            } else notifications_[notification_count_++] = event;
        }
        void CancelTarget(std::uint32_t replacement_id=0) noexcept {
            if (status_.pending_target_id) Notify(PatternRequest::TargetCanceled,status_.pending_target_id,{},replacement_id);
            status_.pending_target_id = 0;
        }
        void DrainPatternNotices() noexcept {
            if constexpr (SupportsPreparedPattern<Player>::value) {
                const auto coordination = player_.TakePatternCoordination();
                VariableRatePatternTransition occurrence;
                if (player_.TakePatternTransition(occurrence)) {
                    if (coordination.edit_retained_on_outgoing && status_.pending_preview_id) {
                        Notify(PatternRequest::PreviewOutgoing, status_.pending_preview_id);
                        status_.pending_preview_id = 0;
                    } else CompletePreview();
                    Notify(PatternRequest::TransitionCommitted, status_.pending_target_id, occurrence);
                    status_.pending_target_id = 0;
                    status_.working_id = 0;
                    ++status_.pattern_context;
                } else if (coordination.target_canceled_by_edit || !player_.HasPendingPatternTransition())
                    CancelTarget();
            }
        }
        void SupersedePreview() noexcept {
            if (status_.pending_preview_id) Notify(PatternRequest::PreviewSuperseded,status_.pending_preview_id);
            status_.pending_preview_id=0;
        }
        void CompletePreview() noexcept {
            if (status_.pending_preview_id && !player_.HasPendingWorkingPattern()) {
                status_.working_id=status_.pending_preview_id;
                status_.pending_preview_id=0;
                Notify(PatternRequest::PreviewApplied,status_.working_id);
            }
        }
        static void Increment(std::uint32_t& value) noexcept { if (value != UINT32_MAX) ++value; }
        static void Zero(std::int16_t* output, std::size_t count) noexcept
        { for (std::size_t i = 0; i < count; ++i) output[i] = 0; }
        void Fail(PatternFault fault, PatternPlayerStatus error) noexcept
        {
            player_.Stop();
            DrainPatternNotices();
            CompletePreview();
            if(status_.pending_tempo_id) status_.settled_tempo_id=status_.pending_tempo_id;
            status_.pending_tempo_id=0;
            status_.fault = fault;
            status_.last_fault = fault;
            status_.player_error = error;
            Increment(status_.failures);
        }
        void Publish() noexcept
        {
            status_.volume_percent=volume_.Percent();status_.volume_current=volume_.Current();
            status_.tempo=player_.GetTempo();
            status_.gains = player_.GetChannelGains();
            status_.running = player_.IsRunning();
            status_.transport = player_.GetTransportState();
            status_.next_sample = player_.GetNextSamplePosition();
            status_.position = player_.GetPlaybackPosition();
            status_.active_rows = player_.GetActiveRows();
            status_.active_channels = player_.GetActiveChannels();
        }
        unsigned pending_mute_mask_=0;
        std::uint32_t pending_mute_id_=0,highest_mute_id_=0;
        MasterVolume volume_;std::uint32_t highest_volume_id_=0;
        Player player_;
        PatternBringUpStatus status_;
        struct RequestEntry { PatternRequest request = PatternRequest::Stop; const RealtimePattern* pattern = nullptr; std::uint32_t id = 0; Pcm16ChannelGains gains; std::uint32_t tempo=0; const Bindings* bindings=nullptr; bool reset_mute=false, admitted=false; const VariableRatePatternPlayer::PreparedPattern* plan=nullptr; };
        RequestEntry requests_[kPatternRequestCapacity]{};
        std::uint32_t highest_gain_id_ = 0, highest_tempo_id_=0, tempo_cancel_through_=0;
        std::uint32_t highest_stop_id_=0;
        std::uint32_t highest_target_id_ = 0;
        bool publication_pending_ = false;
        std::uint8_t notification_count_ = 0;
        PatternAppliedRequest notifications_[3];
        PatternAppliedRequest applied_[kPatternRequestCapacity]{};
        std::size_t request_head_ = 0, request_count_ = 0;
        std::size_t applied_head_ = 0, applied_count_ = 0;
    };
    // Existing default/API stays native-rate. Only the chosen specialization owns a player.
    using PatternBringUpControl = BasicPatternBringUpControl<NativeRatePatternPlayer, NativeRateSampleBindings>;
}
