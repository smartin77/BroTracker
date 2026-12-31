#pragma once

#include "variable_rate_sample_commands.h"
#include "core/audio/pcm16_gain_mixer.h"
#include <limits>
#include <array>
#include "core/tempo.h"

namespace BroTracker
{
    // Initial processing capacities, not permanent pattern or instrument limits.
    constexpr std::size_t kVariableRatePatternFrameCapacity = 128;
    constexpr std::size_t kVariableRatePatternTickBudget = 512;

    struct VariableRateConsumedPatternPosition
    {
        bool valid = false;
        std::uint64_t absolute_tick = 0;
        std::uint64_t pattern_row = 0;
        std::uint64_t loop_index = 0;
    };

    struct VariableRatePatternTransition
    {
        std::uint64_t absolute_tick = UINT64_MAX;
        std::uint64_t sample_position = 0;
        std::uint8_t entry_row = 0;
    };

    struct VariableRatePatternCoordination
    {
        bool target_canceled_by_edit = false;
        bool edit_retained_on_outgoing = false;
    };

    enum class VariableRatePatternPlayerStatus
    {
        Success, NotConfigured, InvalidTempo, InvalidSampleRate,
        InvalidDimensions, InvalidNote, InvalidBindingCount, ReservedInstrument,
        DuplicateInstrument, InvalidReferenceNote, InvalidSample,
        SampleRateMismatch, RangeOverflow, InvalidDestination, InvalidFrameCount,
        MissingInstrument, UnknownInstrument,
        ArithmeticExhausted, TickBudgetExceeded, CommandCapacityExceeded,
        ComponentError, InvalidTransportState, InvalidNoteOffTiming, InvalidGain, StalePreparation
    };
    enum class VariableRatePatternTransportState { Stopped, Playing, Paused };

    // Single-owner Sample/Synth, looping-pattern audio consumer. Reuses logical
    // scheduling positions; no wall/CPU clock, USB authority, physical clock
    // selection, synchronization, tempo correction or MIDI scheduling policy.
    // Trigger preparation maps the reference note, fine tuning and source rate.
    // Interpolation changes pitch and duration together. Tempo matching belongs
    // to a separate operation.
    // Pattern/binding metadata is copied. Caller keeps all bound PCM immutable,
    // with valid actual extents/lifetimes until successful reconfiguration or
    // destruction releases the bindings (Stop still retains configuration).
    // Destination must hold frame_count writable frames and be disjoint from
    // ALL bound PCM, this object and request metadata. Configure inputs must
    // not overlap this object; metadata remains valid/unchanged during each call.
    // No pointer inspection establishes allocation extents or non-overlap.
    // No heap allocation, exceptions, I/O, callbacks or concurrent mutation.
    class VariableRatePatternPlayer
    {
    public:
#ifdef BROTRACKER_DIAGNOSTIC_SYNTH_LEFT
        const std::int16_t* DiagnosticRight() const noexcept { return right_scratch_; }
#endif
        const VariableRateSampleVoice* SampleVoice(unsigned channel) const noexcept { return renderer_.GetVoice(channel); }
        // Successful render export, consumed once by the platform output adapter.
        VariableRateVoiceCommandBatch TakeMidiCommands() noexcept { auto b=midi_commands_; midi_commands_.count=0; return b; }
        bool TakeMidiReset() noexcept { const bool reset=midi_reset_; midi_reset_=false; return reset; }
        unsigned TakeMidiCancelMask() noexcept {const auto mask=midi_cancel_mask_;midi_cancel_mask_=0;return mask;}
        // Validate every active cell and timing enum (including non-OFF cells),
        // dimensions, tempo/rate and active sample
        // bindings before committing. Inactive cells are never consumed. Binding
        // validation reuses the preparer (including byte-size/rate checks).
        // Instrument selection/pitch resolution remains a render-time operation:
        // syntactically valid patterns may contain unknown/missing bindings.
        // Failure preserves prior configuration AND playback. Success copies fixed
        // metadata, stops voices, clears logical state and starts position at zero.
        [[nodiscard]] VariableRatePatternPlayerStatus Configure(std::uint32_t tempo_hundredths,
            std::uint32_t sample_rate_hz, const RealtimePattern& pattern,
            const VariableRateSampleBindings& bindings) noexcept
        {
            if (tempo_hundredths == 0) return VariableRatePatternPlayerStatus::InvalidTempo;
            if (sample_rate_hz == 0) return VariableRatePatternPlayerStatus::InvalidSampleRate;
            const auto pattern_status = ValidatePattern(pattern);
            if (pattern_status != VariableRatePatternPlayerStatus::Success) return pattern_status;
            VariableRateSampleCommandPreparer preparer;
            const auto status = preparer.Configure(sample_rate_hz, bindings);
            if (status != VariableSampleCommandStatus::Success) return SampleStatus(status);
            return ConfigureAdmitted(tempo_hundredths, sample_rate_hz, pattern, bindings);
        }

        // Audio commit for the frozen projection and bindings admitted by the
        // stopped-tune loader. The caller supplies the same validated rate.
        VariableRatePatternPlayerStatus ConfigureAdmitted(std::uint32_t tempo_hundredths,
            std::uint32_t sample_rate_hz, const RealtimePattern& pattern,
            const VariableRateSampleBindings& bindings) noexcept {
            MusicalTickCursor cursor;
            (void)cursor.Configure(tempo_hundredths, sample_rate_hz);
            auto renderer=renderer_;
            (void)renderer.Configure(sample_rate_hz);
            tempo_hundredths_ = tempo_hundredths; pending_tempo_=0;
            sample_rate_hz_ = sample_rate_hz;
            pending_ = {};
            ResetTransition();
            coordination_ = {};
            preview_slot_ = kNoSlot;
            ActivePattern() = pattern;
            cursor_ = cursor;
            preparer_.UseValidatedBindings(sample_rate_hz, bindings);
            preparer_.Reset();
            renderer_ = renderer;
            midi_reset_=true; midi_commands_.count=0; midi_cancel_mask_=0;sounding_instrument_.fill(kNoInstrumentUpdate);
            gains_ = {}; // Successful configuration restores exact unity.
            mute_mask_=mute_releases_=mute_history_=0;
            ++validation_revision_;
            configured_ = true;
            transport_ = VariableRatePatternTransportState::Stopped;
            next_sample_ = 0;
            position_ = {};
            return VariableRatePatternPlayerStatus::Success;
        }

        unsigned MuteMask() const noexcept { return mute_mask_; }
        // Foreground staging preflight, without constructing a second player or
        // touching voices. Validate both the first pass and loop continuation.
        static VariableRatePatternPlayerStatus ValidateTune(const RealtimePattern& pattern,
            const VariableRateSampleBindings& bindings) noexcept {
            const auto valid=ValidatePattern(pattern);
            if(valid!=VariableRatePatternPlayerStatus::Success)return valid;
            VariableRateSampleCommandPreparer preparer;
            const auto configured=preparer.Configure(44100,bindings);
            if(configured!=VariableSampleCommandStatus::Success)return SampleStatus(configured);
            return ApplyLogicalRows(pattern,preparer,2 * PlaybackRows(pattern));
        }
        // Audio owner at block boundary, before pattern generation. No output I/O.
        [[nodiscard]] VariableRatePatternPlayerStatus SetMuteMask(unsigned mask) noexcept {
            if(mask>255) return VariableRatePatternPlayerStatus::InvalidGain;
            if(!configured_) return VariableRatePatternPlayerStatus::NotConfigured;
            // Replay compatibility was projected using the previous mute
            // state. Leave later mute changes to the existing render rules.
            if (mask != mute_mask_) {
                ++validation_revision_;
                cancel_on_preview_replay_ = false;
            }
            const auto entered=mask & ~mute_mask_;
            mute_releases_|=entered; mute_history_|=entered;
            for(unsigned c=0;c<8;++c) if(entered & (1u<<c)) {
                pending_.entries[c].active=false; preparer_.ReleaseChannel(c);
            }
            mute_mask_=mask; return VariableRatePatternPlayerStatus::Success;
        }
        std::uint32_t GetTempo() const noexcept { return tempo_hundredths_; }
        void TakeChannelPeaks(std::uint16_t* output) noexcept {renderer_.TakePeaks(output);}
        bool HasPendingTempo() const noexcept { return pending_tempo_!=0; }
        [[nodiscard]] VariableRatePatternPlayerStatus RequestTempo(std::uint32_t value) noexcept {
            if(!configured_) return VariableRatePatternPlayerStatus::NotConfigured;
            if(!ValidInteractiveTempo(value)) return VariableRatePatternPlayerStatus::InvalidTempo;
            if(value==tempo_hundredths_) {pending_tempo_=0; return VariableRatePatternPlayerStatus::Success;}
            if(IsRunning()) pending_tempo_=value;
            else {
                tempo_hundredths_=value; pending_tempo_=0;
                if(transport_==VariableRatePatternTransportState::Stopped) (void)cursor_.Configure(value,sample_rate_hz_);
            }
            return VariableRatePatternPlayerStatus::Success;
        }
        void CancelTempo() noexcept { pending_tempo_=0; }

        // Single-owner audio contribution only, not tracker mute. Validate all
        // eight Q16 gains before committing. Valid updates take effect on the next
        // Render without altering voices, transport, position, deferred Stops or
        // staged previews. May be set before Configure; successful Configure resets
        // unity, failed Configure preserves them. Other transport/replacement calls
        // retain gains. Abrupt changes may click; smoothing is separate future work.
        [[nodiscard]] VariableRatePatternPlayerStatus SetChannelGains(const Pcm16ChannelGains& gains) noexcept {
            for (const auto gain : gains.channels)
                if (gain > kPcm16UnityGain) return VariableRatePatternPlayerStatus::InvalidGain;
            gains_ = gains;
            return VariableRatePatternPlayerStatus::Success;
        }
        Pcm16ChannelGains GetChannelGains() const noexcept { return gains_; }

        // Stopped-only metadata replacement, not live editing or publication.
        // Retains validated sample bindings, tempo and output rate. Caller-owned
        // immutable PCM/lifetime guarantees from Configure continue to apply.
        // Input must remain immutable during the call and not overlap this object.
        // Preflight two complete logical passes from cleared channel state: the
        // first establishes selections; the second checks loop continuation.
        // Instrument-only updates remain selections (no sample lookup until a note).
        // Bound: two passes over the stored Pattern, with fixed storage.
        // No rendering or cursor advancement. Existing block/tick/command limits
        // and arithmetic exhaustion remain Render-time checks, not acceptance guarantees.
        // Rejection preserves ALL state. Success copies even inactive metadata,
        // remains Stopped at zero, and clears voices, continuation and pending Stops.
        [[nodiscard]] VariableRatePatternPlayerStatus ReplacePattern(const RealtimePattern& pattern) noexcept
        {
            if (!configured_) return VariableRatePatternPlayerStatus::NotConfigured;
            if (transport_ != VariableRatePatternTransportState::Stopped) return VariableRatePatternPlayerStatus::InvalidTransportState;
            return PrepareAndAccept(PreparationKind::Publication, pattern);
        }

        // Paused-only replacement; dimensions, tempo/rate/bindings are retained.
        // Validate continuation, then rebuild NEW-pattern state immediately
        // before the reported local row. Use the activation's inherited state
        // and only the logical passes reached by playback. Prepared audio commands
        // are discarded: no rendering, cursor movement or deferred scheduling here.
        // Success remains Paused/silent, preserving position and next sample;
        // failure preserves ALL state. PCM ownership is unchanged from Configure.
        [[nodiscard]] VariableRatePatternPlayerStatus ReplacePausedPattern(const RealtimePattern& pattern) noexcept {
            if (!configured_) return VariableRatePatternPlayerStatus::NotConfigured;
            if (transport_ != VariableRatePatternTransportState::Paused) return VariableRatePatternPlayerStatus::InvalidTransportState;
            if (HasPendingPatternTransition()) return VariableRatePatternPlayerStatus::InvalidTransportState;
            return PrepareAndAccept(PreparationKind::Publication, pattern);
        }

        // Volatile working-pattern update, separate from publication. Caller keeps
        // input immutable/disjoint during this call. Same active dimensions only.
        // Validate two full passes and any nonzero entry suffix before acceptance.
        // Stopped/Paused use their existing replacement semantics. Playing stages
        // one fixed candidate; newer accepted candidates replace it. Apply at the
        // next unconsumed row-start tick (including tick zero), never mid-row.
        // Reconstruct NEW logical state before the mapped local row, from the
        // activation's inherited state and reached rows. Do not synthesize past audio.
        // Old due end-of-row Stops execute BEFORE new row commands; cancel any
        // remaining old deferred work at application. Sounding voices otherwise
        // continue, including deletion of a note (deletion is not implicit OFF).
        // Pause retains staged work for Continue's replay boundary; Stop/Start
        // adopt it immediately while clearing playback. Configure/publication
        // supersede it. No baseline/persistence is owned by this player.
        // Validation and reconstruction each visit at most an entry suffix
        // plus two full passes. Reconstruction runs at most once per Render.
        [[nodiscard]] VariableRatePatternPlayerStatus ReplaceWorkingPattern(const RealtimePattern& pattern) noexcept {
            if (!configured_) return VariableRatePatternPlayerStatus::NotConfigured;
            if (HasPendingPatternTransition()) return VariableRatePatternPlayerStatus::InvalidTransportState;
            return PrepareAndAccept(PreparationKind::Working, pattern);
        }
        bool AppendInstrumentBinding(const VariableRateSampleBinding& binding) noexcept {
            ++validation_revision_;
            return configured_ && transport_==VariableRatePatternTransportState::Stopped && !HasPendingWorkingPattern() && !pending_tempo_ && preparer_.AppendBinding(binding);
        }
        bool ReplaceInstrumentBinding(const VariableRateSampleBinding& binding) noexcept {
            ++validation_revision_;
            return configured_ && transport_==VariableRatePatternTransportState::Stopped && !HasPendingWorkingPattern() && !pending_tempo_ && preparer_.ReplaceBinding(binding);
        }
        // Foreground caller excludes the audio owner. No I/O, transport reset,
        // or PCM replacement: only existing MIDI/Synth slots qualify.
        bool ReplaceLiveInstrumentType(const VariableRateSampleBinding& binding) noexcept {
            ++validation_revision_;
            if(!configured_ || HasPendingPatternTransition() || (binding.type!=InstrumentType::MIDI && binding.type!=InstrumentType::Synth))return false;
            const auto old=preparer_.BindingType(binding.instrument);
            if(old!=InstrumentType::MIDI && old!=InstrumentType::Synth)return false;
            if(!preparer_.ReplaceBinding(binding))return false;
            if(old!=binding.type)for(unsigned c=0;c<8;++c)if(sounding_instrument_[c]==binding.instrument) {
                mute_releases_|=1u<<c;midi_cancel_mask_|=1u<<c;
            }
            return true;
        }
        bool ReplaceLiveInstrumentBinding(const VariableRateSampleBinding& binding)noexcept {
            ++validation_revision_;
            if(!configured_ || HasPendingPatternTransition() || !preparer_.ReplaceBinding(binding))return false;
            ReleaseInstrumentVoices(binding.instrument);return true;
        }
        bool SetSampleTuning(unsigned id, SampleTuning tuning) noexcept {
            ++validation_revision_;
            return configured_ && !HasPendingPatternTransition() && preparer_.SetSampleTuning(id,tuning);
        }
        bool RemoveLiveInstrumentBinding(unsigned id)noexcept {
            ++validation_revision_;
            if(!configured_ || HasPendingPatternTransition() || id>=99)return false;
            preparer_.RemoveBinding(id);ReleaseInstrumentVoices(id);return true;
        }
        bool ReplaceSampleBinding(const VariableRateSampleBinding& binding) noexcept {
            ++validation_revision_;
            return configured_ && transport_==VariableRatePatternTransportState::Stopped && !HasPendingWorkingPattern() && !pending_tempo_ && preparer_.ReplaceSampleBinding(binding);
        }
        bool HasPendingWorkingPattern() const noexcept { return preview_slot_ != kNoSlot; }

        enum class PreparationKind { Working, Target, Publication, StoppedTarget };
        struct ValidationSnapshot {
            const VariableRatePatternPlayer* owner;
            std::uint64_t revision, first_row, origin;
            VariableRateConsumedPatternPosition position;
            ChannelPlaybackState logical, inherited;
            std::uint32_t rate;
            unsigned mute, mute_history;
            std::uint8_t rows, channels, entry, target_entry;
            VariableRatePatternTransportState transport;
            bool configured, preview, target;
        };
        struct PreparedPattern {
            const VariableRatePatternPlayer* owner = nullptr;
            const RealtimePattern* pattern = nullptr;
            std::uint64_t revision = 0, first_row = 0, consumed_row = UINT64_MAX;
            ChannelPlaybackState paused_logical;
            VariableRatePatternPlayerStatus result = VariableRatePatternPlayerStatus::NotConfigured;
            PreparationKind kind = PreparationKind::Working;
            std::uint8_t entry = 0;
            bool projects_boundary = false, cancel_target = false, cancel_on_replay = false;
        };

        // Owner exclusion is needed only for this small value snapshot.
        ValidationSnapshot CaptureValidation() const noexcept {
            return {this, validation_revision_, NextPlaybackRow(), origin_row_, position_,
                preparer_.GetLogicalState(), inherited_, sample_rate_hz_, mute_mask_, mute_history_,
                PlaybackRows(ActivePattern()), ActivePattern().active_channels, entry_row_, transition_entry_,
                transport_, configured_, HasPendingWorkingPattern(), HasPendingPatternTransition()};
        }

        // All patterns and the binding mirror belong to the caller. They must
        // represent the revisions captured together with the scalar snapshot.
#ifdef __IMXRT1062__
        // This projection only runs in the foreground. Keep it out of ITCM.
        __attribute__((section(".flashmem.pattern_prepare"), noinline))
#endif
        static PreparedPattern Prepare(const ValidationSnapshot& state, PreparationKind kind,
            const RealtimePattern& candidate, const VariableRateSampleBindings& bindings,
            const RealtimePattern* active, const RealtimePattern* pending,
            const RealtimePattern* target, std::uint8_t entry = 0) noexcept {
            VariableRateSampleCommandPreparer preparer;
            preparer.UseValidatedBindings(state.rate, bindings);
            preparer.SetLogicalState(state.logical);
            return PrepareCandidate(state, kind, candidate, preparer, active, pending, target, entry);
        }

        // Audio owner only. A stale result releases no existing role and never
        // stops playback. A matching candidate uses one Pattern copy at most.
        VariableRatePatternPlayerStatus AcceptPrepared(const PreparedPattern& prepared) noexcept {
            if (prepared.owner != this || prepared.revision != validation_revision_ ||
                (prepared.projects_boundary && (prepared.first_row != NextPlaybackRow() ||
                    prepared.consumed_row != ConsumedRow(position_))))
                return VariableRatePatternPlayerStatus::StalePreparation;
            if (prepared.result != VariableRatePatternPlayerStatus::Success) return prepared.result;
            const auto& pattern = *prepared.pattern;
            if (prepared.kind == PreparationKind::StoppedTarget) {
                if (transport_ != VariableRatePatternTransportState::Stopped)
                    return VariableRatePatternPlayerStatus::StalePreparation;
                ActivePattern() = pattern;
                ++validation_revision_;
            } else if (prepared.kind == PreparationKind::Target) {
                ++validation_revision_;
                if (!HasPendingPatternTransition()) target_slot_ = FreePatternSlot();
                patterns_[target_slot_] = pattern;
#ifndef BROTRACKER_FIXED_PATTERN_PLAYBACK
                transition_entry_ = prepared.entry;
#endif
            } else if (transport_ == VariableRatePatternTransportState::Stopped) {
                preview_slot_ = kNoSlot;
                ActivePattern() = pattern;
                Stop();
            } else if (transport_ == VariableRatePatternTransportState::Paused) {
                CommitPausedEdit(pattern, prepared.paused_logical);
            } else StageWorkingEdit(pattern);
            if (prepared.cancel_target) {
                target_slot_ = kNoSlot;
                coordination_.target_canceled_by_edit = true;
            }
            cancel_on_preview_replay_ = prepared.cancel_on_replay;
            return VariableRatePatternPlayerStatus::Success;
        }

        // Single-owner convenience entry points use the same preparation.
        [[nodiscard]] VariableRatePatternPlayerStatus PrepareWorkingPattern(const RealtimePattern& pattern) noexcept {
            return PrepareAndAccept(PreparationKind::Working, pattern);
        }
        [[nodiscard]] VariableRatePatternPlayerStatus RequestPatternTransition(
            const RealtimePattern& pattern, std::uint8_t entry_row) noexcept {
            return PrepareAndAccept(PreparationKind::Target, pattern, entry_row);
        }
        bool HasPendingPatternTransition() const noexcept { return target_slot_ != kNoSlot; }

        // Coalesced internal notices. The submitter owns the accepted edit
        // payload and can keep it for the outgoing Pattern on a coincident wrap.
        VariableRatePatternCoordination TakePatternCoordination() noexcept
        {
            const auto result = coordination_;
            coordination_ = {};
            return result;
        }

        // Take after a successful Render. The latest committed occurrence remains
        // available across renders and Pause, until taken or transport reset.
        bool TakePatternTransition(VariableRatePatternTransition& occurrence) noexcept
        {
            if (transition_.absolute_tick == UINT64_MAX) return false;
            occurrence = transition_;
            transition_ = {};
            return true;
        }

        // Always restart at tick/sample zero, including repeated Start.
        [[nodiscard]] VariableRatePatternPlayerStatus Start() noexcept
        {
            if (!configured_) return VariableRatePatternPlayerStatus::NotConfigured;
            Stop();
            transport_ = VariableRatePatternTransportState::Playing;
            return VariableRatePatternPlayerStatus::Success;
        }
        // Idempotent, also valid before configuration. Retain pattern/bindings.
        void Stop() noexcept
        {
            ++validation_revision_;
            midi_reset_=true; midi_commands_.count=0; midi_cancel_mask_=0;sounding_instrument_.fill(kNoInstrumentUpdate);
            if (HasPendingWorkingPattern()) active_slot_ = preview_slot_;
            ResetTransition();
            preview_slot_ = kNoSlot;
            pending_ = {};
            renderer_.Reset();
            const auto selected=preparer_.GetLogicalState();
            preparer_.Reset();
            preparer_.PreserveLogicalChannels(selected,mute_mask_);
            mute_releases_=0; mute_history_ &= mute_mask_;
            pending_tempo_=0;
            if (configured_) (void)cursor_.Configure(tempo_hundredths_,sample_rate_hz_);
            transport_ = VariableRatePatternTransportState::Stopped;
            next_sample_ = 0;
            position_ = {};
        }
        bool IsRunning() const noexcept { return transport_ == VariableRatePatternTransportState::Playing; }
        VariableRatePatternTransportState GetTransportState() const noexcept {
            return transport_;
        }
        // Silence voices, retain logical note/instrument continuation and consumed
        // position. No timeline advancement while paused; audio owner only.
        [[nodiscard]] VariableRatePatternPlayerStatus Pause() noexcept {
            if (!configured_) return VariableRatePatternPlayerStatus::NotConfigured;
            if (transport_ == VariableRatePatternTransportState::Paused) return VariableRatePatternPlayerStatus::Success;
            if (transport_ != VariableRatePatternTransportState::Playing) return VariableRatePatternPlayerStatus::InvalidTransportState;
            if(pending_tempo_) { tempo_hundredths_=pending_tempo_; pending_tempo_=0; }
            pending_ = {};
            midi_reset_=true; midi_commands_.count=0; midi_cancel_mask_=0;sounding_instrument_.fill(kNoInstrumentUpdate);
            ++validation_revision_;
            renderer_.Reset(); transport_ = VariableRatePatternTransportState::Paused;
            return VariableRatePatternPlayerStatus::Success;
        }
        // Replay the reported absolute row from its start, retaining its loop.
        // Before any consumed tick, replay row zero. Bounded cursor positioning
        // consumes that row-start exactly once on Render, without catch-up work.
        // Retain logical continuation; errors preserve ALL player state.
        [[nodiscard]] VariableRatePatternPlayerStatus Continue() noexcept {
            if (!configured_) return VariableRatePatternPlayerStatus::NotConfigured;
            if (transport_ != VariableRatePatternTransportState::Paused) return VariableRatePatternPlayerStatus::InvalidTransportState;
            std::uint64_t tick = 0;
            if (position_.valid) {
                const auto row = position_.absolute_tick / kTicksPerRow;
                // Division first guarantees this product cannot exceed the input.
                tick = row * kTicksPerRow;
            }
            auto cursor = cursor_;
            std::uint64_t sample = 0;
            const auto status = cursor.ResetAtTick(tick, sample);
            if (status != TickCursorStatus::Success) return VariableRatePatternPlayerStatus::RangeOverflow;
            if(cursor.GetTempo()!=tempo_hundredths_) (void)cursor.BeginSegment(tempo_hundredths_,sample_rate_hz_,tick,sample);
            ++validation_revision_;
            cursor_ = cursor; next_sample_ = sample;
            transport_ = VariableRatePatternTransportState::Playing;
            return VariableRatePatternPlayerStatus::Success;
        }
        std::uint64_t GetNextSamplePosition() const noexcept { return next_sample_; }
        // Latest tick consumed in a successfully rendered half-open audio span,
        // including empty rows/non-row-start ticks. Not the next block position,
        // a physical output timestamp or a host-extrapolated position. Zero-frame
        // and rejected renders preserve it; tick-free blocks retain it. Configure,
        // Start and Stop clear validity until a tick is successfully consumed.
        VariableRateConsumedPatternPosition GetPlaybackPosition() const noexcept { return position_; }
        std::uint32_t GetActiveRows() const noexcept { return configured_ ? PlaybackRows(ActivePattern()) : 0; }
        std::uint32_t GetActiveChannels() const noexcept { return configured_ ? ActivePattern().active_channels : 0; }

        // Zero frames always succeeds as a no-op (nullptr allowed). Positive
        // spans require configuration, <=128 frames and a destination. Stopped
        // rendering writes silence and never advances logical playback.
        // Running blocks are consecutive [next_sample, next_sample+frame_count).
        // Use tentative cursor/preparer/renderer copies and internal scratch:
        // ALL errors preserve running/position, channel/voice state, deferred Stops and caller
        // output. Scratch need not be preserved. Success commits all state/output.
        // At most 512 emitted ticks plus one completion probe; excess work and
        // >16 prepared commands explicitly reject the WHOLE block, never truncate.
        // Event order, coincident ticks, half-open boundaries, loop continuation
        // and 0.01 BPM precision come from the existing components.
        // Bound: 513 cursor pulls (each <=64 conversion iterations), <=512*8*16
        // binding comparisons, <=16 audio commands, 8*128 channel frames + mixing
        // and output copying, plus <=513*64 pending-entry checks and <=512*8
        // absolute OFF-boundary conversions. A preview adds bounded logical row reconstruction
        // once per block. A transition switches metadata slots in constant time. Fixed stereo mixer and 128-frame output spans.
        // Callers MUST handle rejection; no firmware underrun policy or measured
        // Teensy processing budget is established. A smaller retry may succeed;
        // unresolved bindings require reconfiguration or Stop.
        [[nodiscard]] VariableRatePatternPlayerStatus Render(std::int16_t* destination,
            std::uint64_t frame_count) noexcept {
#ifdef BROTRACKER_DIAGNOSTIC_SYNTH_LEFT
            return RenderBlock(destination,nullptr,frame_count,true);
#else
            return RenderBlock(destination,nullptr,frame_count,false);
#endif
        }
        [[nodiscard]] VariableRatePatternPlayerStatus RenderStereo(std::int16_t* left,std::int16_t* right,
            std::uint64_t frame_count,bool diagnostic=false) noexcept {
            if(frame_count && (!right || right==left)) return VariableRatePatternPlayerStatus::InvalidDestination;
            return RenderBlock(left,right,frame_count,diagnostic);
        }
    private:
        VariableRatePatternPlayerStatus RenderBlock(std::int16_t* destination,std::int16_t* right,
            std::uint64_t frame_count,bool diagnostic) noexcept
        {
            if (frame_count == 0) return VariableRatePatternPlayerStatus::Success;
            if (!configured_) return VariableRatePatternPlayerStatus::NotConfigured;
            if (frame_count > kVariableRatePatternFrameCapacity) return VariableRatePatternPlayerStatus::InvalidFrameCount;
            if (destination == nullptr) return VariableRatePatternPlayerStatus::InvalidDestination;
            const auto count = static_cast<std::size_t>(frame_count);
            if (transport_ != VariableRatePatternTransportState::Playing)
            {
                for (std::size_t i = 0; i < count; ++i) destination[i] = 0;
                if(right) std::fill_n(right,count,0);
                if(diagnostic) std::fill_n(right_scratch_,count,0);
                return VariableRatePatternPlayerStatus::Success;
            }
            auto cursor = cursor_;
            auto tempo=tempo_hundredths_, next_tempo=pending_tempo_;
            auto preparer = preparer_;
            auto renderer = renderer_;
            auto position = position_;
            auto pending = pending_;
            auto sounding=sounding_instrument_;
            auto slot = active_slot_;
            auto origin_row = origin_row_;
#ifdef BROTRACKER_FIXED_PATTERN_PLAYBACK
            constexpr auto entry_row = entry_row_;
#else
            auto entry_row = entry_row_;
#endif
            VariableRatePatternTransition occurrence;
            ChannelPlaybackState inherited;
            auto preview_slot = preview_slot_;
            auto target_slot = target_slot_;
            auto coordination = coordination_;
            if (frame_count > std::numeric_limits<std::uint64_t>::max() - next_sample_)
                return VariableRatePatternPlayerStatus::RangeOverflow;
            const auto begin = cursor.BeginBlock(next_sample_, frame_count);
            if (begin == TickCursorStatus::RangeOverflow) return VariableRatePatternPlayerStatus::RangeOverflow;
            if (begin == TickCursorStatus::ArithmeticExhausted) return VariableRatePatternPlayerStatus::ArithmeticExhausted;
            if (begin != TickCursorStatus::Success) return VariableRatePatternPlayerStatus::ComponentError;
            VariableRateMixedVoiceCommandBatch commands{};
            for(unsigned c=0;c<8;++c) if(mute_releases_ & (1u<<c))
                {commands.commands[commands.count++]={c,0,VariableRateVoiceAction::Release,{}};sounding[c]=kNoInstrumentUpdate;}
            // At most eight pending entries. Emit by absolute sample, then channel;
            // consume before row commands at a tie. No backlog scan or allocation.
            const auto flush = [&](std::uint64_t limit, bool inclusive) {
                for (std::size_t n = 0; n < kRealtimePatternChannelCapacity; ++n) {
                    std::size_t selected = kRealtimePatternChannelCapacity;
                    for (std::size_t c = 0; c < kRealtimePatternChannelCapacity; ++c)
                        if (pending.entries[c].active &&
                            (pending.entries[c].sample < limit || (inclusive && pending.entries[c].sample == limit)) &&
                            (selected == kRealtimePatternChannelCapacity ||
                             pending.entries[c].sample < pending.entries[selected].sample)) selected = c;
                    if (selected == kRealtimePatternChannelCapacity) break;
                    if (pending.entries[selected].sample < next_sample_) return VariableRatePatternPlayerStatus::ComponentError;
                    if (commands.count == kVariableRateVoiceCommandCapacity) return VariableRatePatternPlayerStatus::CommandCapacityExceeded;
                    commands.commands[commands.count++] = {static_cast<std::uint8_t>(selected),
                        pending.entries[selected].sample - next_sample_, VariableRateVoiceAction::Stop, {}};
                    pending.entries[selected].active = false;
                    sounding[selected]=kNoInstrumentUpdate;
                }
                return VariableRatePatternPlayerStatus::Success;
            };
            for (std::size_t emitted = 0; ; ++emitted)
            {
                MusicalTick tick;
                const auto status = cursor.Pull(tick);
                if (status == TickCursorStatus::BlockComplete) break;
                if (status == TickCursorStatus::ArithmeticExhausted) return VariableRatePatternPlayerStatus::ArithmeticExhausted;
                if (status != TickCursorStatus::Tick) return VariableRatePatternPlayerStatus::ComponentError;
                if (emitted == kVariableRatePatternTickBudget) return VariableRatePatternPlayerStatus::TickBudgetExceeded;
                const auto flushed = flush(tick.sample_position, true);
                if (flushed != VariableRatePatternPlayerStatus::Success) return flushed;
                if (tick.tick_index % kTicksPerRow != 0) {
                    position.valid = true;
                    position.absolute_tick = tick.tick_index;
                    continue;
                }
                if(next_tempo) {
                    if(cursor.SetTempoAtTick(tick.tick_index,next_tempo)!=TickCursorStatus::Success)
                        return VariableRatePatternPlayerStatus::ComponentError;
                    tempo=next_tempo; next_tempo=0;
                    for(auto& stop:pending.entries) if(stop.active &&
                        cursor.SampleAtTick(stop.tick,stop.sample)!=TickCursorStatus::Success)
                        return VariableRatePatternPlayerStatus::RangeOverflow;
                }
                auto local = MapPosition(tick.tick_index, PlaybackRows(patterns_[slot]), origin_row, entry_row);
                const bool activate = target_slot != kNoSlot && AtTransitionBoundary(local, position);
                if (preview_slot != kNoSlot) {
                    if (activate) {
                        // This row belongs to the target. Preserve the accepted
                        // outgoing edit without applying its logical history.
                        coordination.edit_retained_on_outgoing = true;
                    } else {
                        const auto reconstruction = RebuildWorkingContinuation(patterns_[preview_slot], preparer,
                            local.pattern_row, local.loop_index);
                        if (reconstruction != VariableRatePatternPlayerStatus::Success) return reconstruction;
                        slot = preview_slot;
                        pending = {}; // Due old Stops already precede new row triggers.
                        if (target_slot != kNoSlot && cancel_on_preview_replay_ &&
                            position.valid && local.absolute_row == position.absolute_tick / kTicksPerRow) {
                            target_slot = kNoSlot;
                            coordination.target_canceled_by_edit = true;
                        }
                    }
                    preview_slot = kNoSlot;
                }
                if (activate) {
                    slot = target_slot;
                    target_slot = kNoSlot;
                    origin_row = local.absolute_row;
#ifndef BROTRACKER_FIXED_PATTERN_PLAYBACK
                    entry_row = transition_entry_;
#endif
                    local.pattern_row = entry_row;
                    local.loop_index = 0;
                    occurrence = {tick.tick_index, tick.sample_position, entry_row};
                    inherited = preparer.GetLogicalState();
                }
                position = {true, tick.tick_index, local.pattern_row, local.loop_index};
                RowEventBatch rows{};
                if (GenerateRowEvents(tick, patterns_[slot], local, rows) != RowEventStatus::Success)
                    return VariableRatePatternPlayerStatus::ComponentError;
                SuppressRows(rows,mute_mask_);
                for (std::size_t i = 0; i < rows.count; ++i) {
                    const auto& event = rows.events[i];
                    if (event.note != NOTE_OFF || event.note_off_timing != NoteOffTiming::EndOfPosition) continue;
                    const auto absolute_row = event.tick_index / kTicksPerRow;
                    if (absolute_row >= UINT64_MAX / kTicksPerRow) return VariableRatePatternPlayerStatus::RangeOverflow;
                    std::uint64_t sample = 0;
                    if (cursor.SampleAtTick((absolute_row + 1) * kTicksPerRow, sample) != TickCursorStatus::Success) return VariableRatePatternPlayerStatus::RangeOverflow;
                    // A channel cannot have two row-end Stops outstanding: flush
                    // its previous boundary before consuming this row.
                    if (pending.entries[event.channel].active) return VariableRatePatternPlayerStatus::ComponentError;
                    pending.entries[event.channel] = {true, sample, (absolute_row+1)*kTicksPerRow};
                }
                VariableRateMixedVoiceCommandBatch prepared{};
                const auto preparation = preparer.Prepare(rows, prepared);
                if (preparation != VariableSampleCommandStatus::Success) return SampleStatus(preparation);
                if (prepared.count > kVariableRateVoiceCommandCapacity - commands.count)
                    return VariableRatePatternPlayerStatus::CommandCapacityExceeded;
                for (std::size_t i = 0; i < prepared.count; ++i) {
                    commands.commands[commands.count++] = prepared.commands[i];
                    const auto& command=prepared.commands[i];LogicalChannelState logical;
                    (void)preparer.GetChannel(command.channel,logical);
                    sounding[command.channel]=command.action==VariableRateVoiceAction::Stop?kNoInstrumentUpdate:logical.instrument;
                }
            }
            const auto flushed = flush(next_sample_ + frame_count, false);
            if (flushed != VariableRatePatternPlayerStatus::Success) return flushed;
            if (position.valid && position.absolute_tick % kTicksPerRow != 0) {
                const auto local = MapPosition(position.absolute_tick, PlaybackRows(patterns_[slot]), origin_row, entry_row);
                position.pattern_row = local.pattern_row;
                position.loop_index = local.loop_index;
            }
            if(!right) {
                for(unsigned c=0;c<kRealtimePatternChannelCapacity;++c)
                    if(renderer.HasDistinctRight(c)) return VariableRatePatternPlayerStatus::InvalidSample;
                for(std::size_t i=0;i<commands.count;++i)
                    if(commands.commands[i].sample.IsStereo()) return VariableRatePatternPlayerStatus::InvalidSample;
            }
            if(renderer.RenderStereo(left_scratch_,right_scratch_,frame_count,commands,gains_,mix_scratch_,diagnostic)
                !=VariableRateBlockStatus::Success) return VariableRatePatternPlayerStatus::ComponentError;
            if (slot != active_slot_ || preview_slot != preview_slot_ || target_slot != target_slot_)
                ++validation_revision_;
            active_slot_ = slot;
            origin_row_ = origin_row;
#ifndef BROTRACKER_FIXED_PATTERN_PLAYBACK
            entry_row_ = entry_row;
#endif
            if (occurrence.absolute_tick != UINT64_MAX) {
                transition_ = occurrence;
                inherited_ = inherited;
            }
            preview_slot_ = preview_slot;
            target_slot_ = target_slot;
            coordination_ = coordination;
            pending_ = pending;
            cursor_ = cursor;
            tempo_hundredths_=tempo; pending_tempo_=next_tempo;
            preparer_ = preparer;
            renderer_ = renderer;
            sounding_instrument_=sounding;
            midi_commands_.count=commands.count;
            for(std::size_t i=0;i<commands.count;++i) {
                const auto& c=commands.commands[i];
                auto& target=midi_commands_.commands[i];
                target={c.channel,c.sample_offset,c.action,c.sample.Mono(),c.step_q32_32,c.synth_note,c.sample_level_percent,c.midi_channel};
#ifdef BROTRACKER_DIAGNOSTIC_SYNTH_LEFT
                target.instrument=c.instrument;
#endif
            }
            midi_cancel_mask_|=mute_releases_; mute_releases_=0;
            position_ = position;
            // BeginBlock checked the absolute block end for uint64_t overflow.
            next_sample_ += frame_count;
            for (std::size_t i = 0; i < count; ++i) destination[i] = left_scratch_[i];
            if(right) std::copy_n(right_scratch_,count,right);
            return VariableRatePatternPlayerStatus::Success;
        }
    private:
        void ReleaseInstrumentVoices(unsigned id)noexcept {
            for(unsigned c=0;c<8;++c)if(sounding_instrument_[c]==id){mute_releases_|=1u<<c;midi_cancel_mask_|=1u<<c;}
        }
        static void SuppressRows(RowEventBatch& rows,unsigned mask) noexcept {
            unsigned n=0;
            for(unsigned i=0;i<rows.count;++i) if(!(mask & (1u<<rows.events[i].channel))) rows.events[n++]=rows.events[i];
            rows.count=n;
        }
        static VariableRatePatternPlayerStatus ApplyLogicalRows(const RealtimePattern& pattern,
            VariableRateSampleCommandPreparer& preparer, std::uint64_t row_count,unsigned mask=0,bool metadata_only=false,
            std::uint64_t first_row=0) noexcept {
            for (std::uint64_t row=first_row; row<row_count; ++row) {
                RowEventBatch events{};
                const MusicalTick tick{row * kTicksPerRow, 0, 0};
                const auto position = MapPosition(tick.tick_index, PlaybackRows(pattern), 0, 0);
                if (GenerateRowEvents(tick, pattern, position, events) != RowEventStatus::Success)
                    return VariableRatePatternPlayerStatus::ComponentError;
                SuppressRows(events,mask);
                VariableRateMixedVoiceCommandBatch ignored{};
                const auto result = preparer.Prepare(events,ignored,metadata_only);
                if (result != VariableSampleCommandStatus::Success) return SampleStatus(result);
            }
            return VariableRatePatternPlayerStatus::Success;
        }

        static VariableRatePatternPlayerStatus ValidatePattern(const RealtimePattern& pattern) noexcept
        {
            if (!SupportedRuntimePatternRows(pattern.active_rows) ||
                pattern.active_channels == 0 || pattern.active_channels > kRealtimePatternChannelCapacity)
                return VariableRatePatternPlayerStatus::InvalidDimensions;
            for (std::size_t row = 0; row < pattern.active_rows; ++row)
                for (std::size_t channel = 0; channel < pattern.active_channels; ++channel)
                {
                    const Note note = pattern.cells[row][channel].note;
                    if (!ValidNoteOffTiming(pattern.note_off_timing[row][channel]))
                        return VariableRatePatternPlayerStatus::InvalidNoteOffTiming;
                    if (!IsPatternNote(note))
                        return VariableRatePatternPlayerStatus::InvalidNote;
                }
            return VariableRatePatternPlayerStatus::Success;
        }
        static VariableRatePatternPlayerStatus SampleStatus(VariableSampleCommandStatus status) noexcept
        {
            switch (status)
            {
            case VariableSampleCommandStatus::InvalidSampleRate: return VariableRatePatternPlayerStatus::InvalidSampleRate;
            case VariableSampleCommandStatus::InvalidBindingCount: return VariableRatePatternPlayerStatus::InvalidBindingCount;
            case VariableSampleCommandStatus::ReservedInstrument: return VariableRatePatternPlayerStatus::ReservedInstrument;
            case VariableSampleCommandStatus::DuplicateInstrument: return VariableRatePatternPlayerStatus::DuplicateInstrument;
            case VariableSampleCommandStatus::InvalidReferenceNote: return VariableRatePatternPlayerStatus::InvalidReferenceNote;
            case VariableSampleCommandStatus::InvalidGain: return VariableRatePatternPlayerStatus::InvalidGain;
            case VariableSampleCommandStatus::InvalidSample: return VariableRatePatternPlayerStatus::InvalidSample;
            case VariableSampleCommandStatus::SampleRateMismatch: return VariableRatePatternPlayerStatus::SampleRateMismatch;
            case VariableSampleCommandStatus::RangeOverflow: return VariableRatePatternPlayerStatus::RangeOverflow;
            case VariableSampleCommandStatus::MissingInstrument: return VariableRatePatternPlayerStatus::MissingInstrument;
            case VariableSampleCommandStatus::UnknownInstrument: return VariableRatePatternPlayerStatus::UnknownInstrument;
            case VariableSampleCommandStatus::InvalidNoteOffTiming: return VariableRatePatternPlayerStatus::InvalidNoteOffTiming;
            default: return VariableRatePatternPlayerStatus::ComponentError;
            }
        }
        // Test-only access to otherwise impractical uint64_t exhaustion boundaries.
        friend struct VariableRatePatternPlayerTestAccess;
        struct DeferredStop { bool active = false; std::uint64_t sample = 0, tick = 0; };
        struct PendingStops { DeferredStop entries[kRealtimePatternChannelCapacity]{}; } pending_;
        std::uint32_t tempo_hundredths_ = 0, sample_rate_hz_ = 0, pending_tempo_=0;
        unsigned mute_mask_=0,mute_releases_=0,mute_history_=0;
        Pcm16ChannelGains gains_;
        static constexpr std::uint8_t kNoSlot = UINT8_MAX;
        static constexpr std::uint8_t PlaybackRows(const RealtimePattern& pattern) noexcept {
#ifdef BROTRACKER_FIXED_PATTERN_PLAYBACK
            (void)pattern;
            return kFixedPatternRows;
#else
            return pattern.active_rows;
#endif
        }

        static PatternPosition MapPosition(std::uint64_t tick, std::uint32_t length,
            std::uint64_t origin_row, std::uint8_t entry_row) noexcept
        {
            const auto absolute_row = tick / kTicksPerRow;
#ifdef BROTRACKER_FIXED_PATTERN_PLAYBACK
            (void)length;
            (void)entry_row;
            const auto local_row = absolute_row - origin_row;
            return {absolute_row, static_cast<std::uint32_t>(tick % kTicksPerRow),
                local_row % kFixedPatternRows, local_row / kFixedPatternRows};
#else
            const auto local_row = absolute_row - origin_row + entry_row;
            return {absolute_row, static_cast<std::uint32_t>(tick % kTicksPerRow),
                local_row % length, local_row / length};
#endif
        }
        static bool AtTransitionBoundary(const PatternPosition& local,
            const VariableRateConsumedPatternPosition& position) noexcept
        {
            return local.pattern_row == 0 && local.loop_index != 0 &&
                (!position.valid || local.absolute_row > position.absolute_tick / kTicksPerRow);
        }
        std::uint64_t NextPlaybackRow() const noexcept
        {
            if (transport_ == VariableRatePatternTransportState::Paused)
                return position_.absolute_tick / kTicksPerRow;
            const auto tick = cursor_.GetNextTick();
            return tick / kTicksPerRow + (tick % kTicksPerRow != 0);
        }
        static std::uint64_t ConsumedRow(const VariableRateConsumedPatternPosition& position) noexcept {
            return position.valid ? position.absolute_tick / kTicksPerRow : UINT64_MAX;
        }
        VariableRatePatternPlayerStatus PrepareAndAccept(PreparationKind kind,
            const RealtimePattern& candidate, std::uint8_t entry=0) noexcept {
            return AcceptPrepared(PrepareCandidate(CaptureValidation(), kind, candidate, preparer_,
                &ActivePattern(), HasPendingWorkingPattern() ? &patterns_[preview_slot_] : nullptr,
                HasPendingPatternTransition() ? &patterns_[target_slot_] : nullptr, entry));
        }

#ifdef __IMXRT1062__
        __attribute__((section(".flashmem.pattern_candidate"), noinline))
#endif
        static PreparedPattern PrepareCandidate(const ValidationSnapshot& s, PreparationKind kind,
            const RealtimePattern& candidate, const VariableRateSampleCommandPreparer& preparer,
            const RealtimePattern* active, const RealtimePattern* pending,
            const RealtimePattern* target, std::uint8_t entry) noexcept {
            using Status = VariableRatePatternPlayerStatus;
            using Transport = VariableRatePatternTransportState;
            PreparedPattern result;
            result.owner = s.owner;
            result.pattern = &candidate;
            result.revision = s.revision;
            result.first_row = s.first_row;
            result.consumed_row = ConsumedRow(s.position);
            result.projects_boundary = s.target || kind == PreparationKind::Target;
            result.kind = kind;
            result.entry = entry;
            if (!s.configured) return result;
            result.result = Status::InvalidTransportState;
            if ((kind == PreparationKind::StoppedTarget && (s.transport != Transport::Stopped || s.preview || s.target)) ||
                (kind == PreparationKind::Target && s.transport == Transport::Stopped) ||
                (kind == PreparationKind::Publication && (s.transport == Transport::Playing || s.target)))
                return result;

            result.result = Status::InvalidDimensions;
            if (kind == PreparationKind::StoppedTarget &&
                (entry != 0 || candidate.active_rows != kFixedPatternRows)) return result;
            if (kind == PreparationKind::Target) {
#ifdef BROTRACKER_FIXED_PATTERN_PLAYBACK
                if (entry != 0) return result;
#else
                if (candidate.active_rows != 16 && candidate.active_rows != 32 && candidate.active_rows != 64)
                    return result;
                if (entry != 0 && (entry != 32 || candidate.active_rows != 64)) return result;
#endif
            } else if ((kind == PreparationKind::Working || s.transport == Transport::Paused) &&
                (candidate.active_rows != s.rows || candidate.active_channels != s.channels)) return result;
            result.result = ValidatePattern(candidate);
            if (result.result != Status::Success) return result;

            result.result = Status::StalePreparation;
            if (!active || (pending != nullptr) != s.preview || (target != nullptr) != s.target) return result;
            auto tentative = preparer;
            if (kind == PreparationKind::Target) {
                const auto& outgoing = pending ? *pending : *active;
                result.result = ValidateTransitionContinuation(s, candidate, entry, outgoing,
                    tentative, s.first_row, s.preview);
                if (result.result == Status::Success && pending)
                    result.cancel_on_replay = IncompatiblePreviewReplay(s, candidate, entry, outgoing, *active, preparer);
                return result;
            }
            if (s.transport == Transport::Stopped) {
                tentative.Reset();
                result.result = ApplyLogicalRows(candidate, tentative, 2 * PlaybackRows(candidate),
                    0, kind == PreparationKind::Working);
                return result;
            }
            result.result = ValidateWorkingContinuation(candidate, s.inherited, s.entry, tentative);
            if (result.result != Status::Success) return result;
            tentative.SetLogicalState(s.logical);
            const bool paused = s.transport == Transport::Paused;
            if (paused) {
                result.result = RebuildWorking(candidate, tentative, s.position.pattern_row,
                    s.position.loop_index, s.inherited, s.entry, s.mute | s.mute_history);
                if (result.result != Status::Success) return result;
                result.paused_logical = tentative.GetLogicalState();
            }
            if (target) {
                const auto projection = ValidateTransitionContinuation(s, *target, s.target_entry,
                    candidate, tentative, s.first_row, !paused);
                const auto& previous = pending ? *pending : *active;
                result.cancel_target = projection != Status::Success &&
                    ValidateTransitionContinuation(s, *target, s.target_entry, previous,
                        preparer, s.first_row, s.preview) == Status::Success;
                result.cancel_on_replay = !result.cancel_target && !paused &&
                    IncompatiblePreviewReplay(s, *target, s.target_entry, candidate, *active, preparer);
            }
            return result;
        }

#ifdef __IMXRT1062__
        __attribute__((section(".flashmem.pattern_transition_projection"), noinline))
#endif
        static VariableRatePatternPlayerStatus ValidateTransitionContinuation(const ValidationSnapshot& s,
            const RealtimePattern& target, std::uint8_t entry, const RealtimePattern& outgoing,
            VariableRateSampleCommandPreparer tentative, std::uint64_t first_row, bool preview) noexcept {
            if (first_row > UINT64_MAX / kTicksPerRow) return VariableRatePatternPlayerStatus::RangeOverflow;
            const auto local = MapPosition(first_row * kTicksPerRow, PlaybackRows(outgoing), s.origin, s.entry);
            if (!AtTransitionBoundary(local, s.position)) {
                if (preview) {
                    const auto status = RebuildWorking(outgoing, tentative, local.pattern_row,
                        local.loop_index, s.inherited, s.entry, s.mute | s.mute_history);
                    if (status != VariableRatePatternPlayerStatus::Success) return status;
                }
                const auto status = ApplyLogicalRows(outgoing, tentative, PlaybackRows(outgoing),
                    s.mute, false, local.pattern_row);
                if (status != VariableRatePatternPlayerStatus::Success) return status;
            }
            return ApplyLogicalRows(target, tentative, ContinuationRows(target, entry), s.mute, false, entry);
        }
#ifdef __IMXRT1062__
        __attribute__((section(".flashmem.pattern_replay_projection"), noinline))
#endif
        static bool IncompatiblePreviewReplay(const ValidationSnapshot& s, const RealtimePattern& target,
            std::uint8_t entry, const RealtimePattern& outgoing, const RealtimePattern& active,
            const VariableRateSampleCommandPreparer& preparer) noexcept {
            const auto replay_row = s.position.absolute_tick / kTicksPerRow;
            return s.position.valid && replay_row < s.first_row &&
                ValidateTransitionContinuation(s, target, entry, outgoing, preparer, replay_row, true)
                    != VariableRatePatternPlayerStatus::Success &&
                ValidateTransitionContinuation(s, target, entry, active, preparer, replay_row, false)
                    == VariableRatePatternPlayerStatus::Success;
        }
        static constexpr unsigned ContinuationRows(const RealtimePattern& pattern, unsigned entry) noexcept {
#ifdef BROTRACKER_FIXED_PATTERN_PLAYBACK
            (void)entry;
            return 2 * PlaybackRows(pattern);
#else
            return (entry ? 3 : 2) * PlaybackRows(pattern);
#endif
        }
        static VariableRatePatternPlayerStatus ValidateWorkingContinuation(const RealtimePattern& pattern,
            const ChannelPlaybackState& inherited, std::uint8_t entry,
            VariableRateSampleCommandPreparer& tentative) noexcept {
            tentative.SetLogicalState(inherited);
            return ApplyLogicalRows(pattern, tentative, ContinuationRows(pattern, entry), 0, false, entry);
        }
        static VariableRatePatternPlayerStatus RebuildWorking(const RealtimePattern& pattern,
            VariableRateSampleCommandPreparer& rebuilt, std::uint64_t row, std::uint64_t loop,
            const ChannelPlaybackState& inherited, std::uint8_t entry, unsigned preserve) noexcept {
            const auto current = rebuilt.GetLogicalState();
            rebuilt.SetLogicalState(inherited);
#ifdef BROTRACKER_FIXED_PATTERN_PLAYBACK
            const auto complete = loop != 0;
#else
            const auto complete = entry ? std::min<std::uint64_t>(loop, 2) : (loop != 0 ? 1 : 0);
#endif
            const auto status = ApplyLogicalRows(pattern, rebuilt, complete * PlaybackRows(pattern) + row,
                preserve, false, entry);
            rebuilt.PreserveLogicalChannels(current, preserve);
            return status;
        }
        VariableRatePatternPlayerStatus RebuildWorkingContinuation(const RealtimePattern& pattern,
            VariableRateSampleCommandPreparer& rebuilt, std::uint64_t row, std::uint64_t loop) const noexcept {
            return RebuildWorking(pattern, rebuilt, row, loop, inherited_, entry_row_, mute_mask_ | mute_history_);
        }
        void ResetTransition() noexcept
        {
            target_slot_ = kNoSlot;
            cancel_on_preview_replay_ = false;
            transition_ = {};
            origin_row_ = 0;
#ifndef BROTRACKER_FIXED_PATTERN_PLAYBACK
            entry_row_ = 0;
#endif
            inherited_.Reset();
        }
        const RealtimePattern& ActivePattern() const noexcept { return patterns_[active_slot_]; }
        RealtimePattern& ActivePattern() noexcept { return patterns_[active_slot_]; }
        std::uint8_t FreePatternSlot() const noexcept
        {
            for (std::uint8_t slot = 0; slot < 3; ++slot)
                if (slot != active_slot_ && slot != preview_slot_ && slot != target_slot_) return slot;
            return kNoSlot; // Callers acquire only when their role has no slot.
        }
        void StageWorkingEdit(const RealtimePattern& pattern) noexcept
        {
            ++validation_revision_;
            if (!HasPendingWorkingPattern()) preview_slot_ = FreePatternSlot();
            patterns_[preview_slot_] = pattern;
        }
        void CommitPausedEdit(const RealtimePattern& pattern,
            const ChannelPlaybackState& rebuilt) noexcept
        {
            ++validation_revision_;
            preview_slot_ = kNoSlot;
            ActivePattern() = pattern;
            preparer_.SetLogicalState(rebuilt);
            renderer_.Reset();
            pending_ = {};
        }

        std::uint64_t validation_revision_ = 0;
        RealtimePattern patterns_[3];
        std::uint64_t origin_row_ = 0; // Absolute row at the latest activation.
        VariableRatePatternTransition transition_;
        ChannelPlaybackState inherited_;
        std::uint8_t active_slot_ = 0, preview_slot_ = kNoSlot, target_slot_ = kNoSlot;
#ifdef BROTRACKER_FIXED_PATTERN_PLAYBACK
        static constexpr std::uint8_t entry_row_ = 0, transition_entry_ = 0;
#else
        std::uint8_t entry_row_ = 0, transition_entry_ = 0;
#endif
        bool cancel_on_preview_replay_ = false;
        VariableRatePatternCoordination coordination_;
        MusicalTickCursor cursor_;
        VariableRateSampleCommandPreparer preparer_;
        VariableRateVoiceBlockRenderer renderer_;
        VariableRateVoiceCommandBatch midi_commands_{};
        bool midi_reset_=true;
        unsigned midi_cancel_mask_=0;
        std::array<std::uint8_t,8> sounding_instrument_{{255,255,255,255,255,255,255,255}};
        bool configured_ = false;
        VariableRatePatternTransportState transport_ = VariableRatePatternTransportState::Stopped;
        std::uint64_t next_sample_ = 0;
        VariableRateConsumedPatternPosition position_;
        VariableRateStereoMixScratch mix_scratch_;
        std::int16_t left_scratch_[kVariableRatePatternFrameCapacity]{};
        std::int16_t right_scratch_[kVariableRatePatternFrameCapacity]{};
    };
}
