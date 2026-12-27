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

    enum class VariableRatePatternPlayerStatus
    {
        Success, NotConfigured, InvalidTempo, InvalidSampleRate,
        InvalidDimensions, InvalidNote, InvalidBindingCount, ReservedInstrument,
        DuplicateInstrument, InvalidReferenceNote, InvalidSample,
        SampleRateMismatch, RangeOverflow, InvalidDestination, InvalidFrameCount,
        MissingInstrument, UnknownInstrument,
        ArithmeticExhausted, TickBudgetExceeded, CommandCapacityExceeded,
        ComponentError, InvalidTransportState, InvalidNoteOffTiming, InvalidGain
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
            MusicalTickCursor cursor;
            (void)cursor.Configure(tempo_hundredths, sample_rate_hz);
            VariableRateSampleCommandPreparer preparer;
            const auto status = preparer.Configure(sample_rate_hz, bindings);
            if (status != VariableSampleCommandStatus::Success) return SampleStatus(status);
            auto renderer=renderer_;
            (void)renderer.Configure(sample_rate_hz);
            tempo_hundredths_ = tempo_hundredths; pending_tempo_=0;
            sample_rate_hz_ = sample_rate_hz;
            pending_ = {};
            ResetTransition();
            preview_pending_ = false;
            ActivePattern() = pattern;
            cursor_ = cursor;
            preparer_ = preparer;
            renderer_ = renderer;
            midi_reset_=true; midi_commands_.count=0; midi_cancel_mask_=0;sounding_instrument_.fill(kNoInstrumentUpdate);
            gains_ = {}; // Successful configuration restores exact unity.
            mute_mask_=mute_releases_=mute_history_=0;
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
            return ApplyLogicalRows(pattern,preparer,2*pattern.active_rows);
        }
        // Audio owner at block boundary, before pattern generation. No output I/O.
        [[nodiscard]] VariableRatePatternPlayerStatus SetMuteMask(unsigned mask) noexcept {
            if(mask>255) return VariableRatePatternPlayerStatus::InvalidGain;
            if(!configured_) return VariableRatePatternPlayerStatus::NotConfigured;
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
            const auto validation = ValidatePattern(pattern);
            if (validation != VariableRatePatternPlayerStatus::Success) return validation;
            auto tentative = preparer_;
            tentative.Reset();
            const auto compatibility = ApplyLogicalRows(pattern, tentative, 2 * pattern.active_rows);
            if (compatibility != VariableRatePatternPlayerStatus::Success) return compatibility;
            preview_pending_ = false;
            ActivePattern() = pattern;
            Stop();
            return VariableRatePatternPlayerStatus::Success;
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
            if (pattern.active_rows != ActivePattern().active_rows || pattern.active_channels != ActivePattern().active_channels)
                return VariableRatePatternPlayerStatus::InvalidDimensions;
            const auto validation = ValidatePattern(pattern);
            if (validation != VariableRatePatternPlayerStatus::Success) return validation;
            const auto compatibility = ValidateWorkingContinuation(pattern);
            if (compatibility != VariableRatePatternPlayerStatus::Success) return compatibility;
            auto tentative = preparer_;
            const auto reconstruction = RebuildWorkingContinuation(pattern, tentative,
                position_.pattern_row, position_.loop_index);
            if (reconstruction != VariableRatePatternPlayerStatus::Success) return reconstruction;
            preview_pending_ = false;
            ActivePattern() = pattern;
            preparer_ = tentative;
            renderer_.Reset();
            pending_ = {};
            return VariableRatePatternPlayerStatus::Success;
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
            if (pattern.active_rows != ActivePattern().active_rows || pattern.active_channels != ActivePattern().active_channels)
                return VariableRatePatternPlayerStatus::InvalidDimensions;
            if (transport_ == VariableRatePatternTransportState::Stopped) {
                // Working editor metadata may retain unavailable IDs. Validate
                // syntax/pitch normally, but do not require every ID to be playable
                // merely to inspect/save a stopped draft. Live render stays strict.
                const auto validation=ValidatePattern(pattern);
                if(validation!=VariableRatePatternPlayerStatus::Success)return validation;
                auto tentative=preparer_;tentative.Reset();
                const auto compatibility=ApplyLogicalRows(pattern,tentative,2*pattern.active_rows,0,true);
                if(compatibility!=VariableRatePatternPlayerStatus::Success)return compatibility;
                preview_pending_=false;ActivePattern()=pattern;Stop();return VariableRatePatternPlayerStatus::Success;
            }
            if (transport_ == VariableRatePatternTransportState::Paused) return ReplacePausedPattern(pattern);
            const auto validation = ValidatePattern(pattern);
            if (validation != VariableRatePatternPlayerStatus::Success) return validation;
            const auto compatibility = ValidateWorkingContinuation(pattern);
            if (compatibility != VariableRatePatternPlayerStatus::Success) return compatibility;
            StagingPattern() = pattern;
            preview_pending_ = true;
            return VariableRatePatternPlayerStatus::Success;
        }
        bool AppendInstrumentBinding(const VariableRateSampleBinding& binding) noexcept {
            return configured_ && transport_==VariableRatePatternTransportState::Stopped && !preview_pending_ && !pending_tempo_ && preparer_.AppendBinding(binding);
        }
        bool ReplaceInstrumentBinding(const VariableRateSampleBinding& binding) noexcept {
            return configured_ && transport_==VariableRatePatternTransportState::Stopped && !preview_pending_ && !pending_tempo_ && preparer_.ReplaceBinding(binding);
        }
        // Foreground caller excludes the audio owner. No I/O, transport reset,
        // or PCM replacement: only existing MIDI/Synth slots qualify.
        bool ReplaceLiveInstrumentType(const VariableRateSampleBinding& binding) noexcept {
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
            if(!configured_ || HasPendingPatternTransition() || !preparer_.ReplaceBinding(binding))return false;
            ReleaseInstrumentVoices(binding.instrument);return true;
        }
        bool SetSampleTuning(unsigned id, SampleTuning tuning) noexcept {
            return configured_ && !HasPendingPatternTransition() && preparer_.SetSampleTuning(id,tuning);
        }
        bool RemoveLiveInstrumentBinding(unsigned id)noexcept {
            if(!configured_ || HasPendingPatternTransition() || id>=99)return false;
            preparer_.RemoveBinding(id);ReleaseInstrumentVoices(id);return true;
        }
        bool ReplaceSampleBinding(const VariableRateSampleBinding& binding) noexcept {
            return configured_ && transport_==VariableRatePatternTransportState::Stopped && !preview_pending_ && !pending_tempo_ && preparer_.ReplaceSampleBinding(binding);
        }
        bool HasPendingWorkingPattern() const noexcept { return preview_pending_; }

        // Single-owner foreground preparation. The inactive slot owns a metadata
        // copy on success, and existing bindings retain ownership of all PCM.
        [[nodiscard]] VariableRatePatternPlayerStatus RequestPatternTransition(
            const RealtimePattern& pattern, std::uint8_t entry_row) noexcept
        {
            if (!configured_) return VariableRatePatternPlayerStatus::NotConfigured;
            if (transport_ == VariableRatePatternTransportState::Stopped || preview_pending_)
                return VariableRatePatternPlayerStatus::InvalidTransportState;
            if (pattern.active_rows != 16 && pattern.active_rows != 32 && pattern.active_rows != 64)
                return VariableRatePatternPlayerStatus::InvalidDimensions;
            if (entry_row != 0 && (entry_row != 32 || pattern.active_rows != 64))
                return VariableRatePatternPlayerStatus::InvalidDimensions;
            const auto validation = ValidatePattern(pattern);
            if (validation != VariableRatePatternPlayerStatus::Success) return validation;

            // Project selections at the actual boundary using only the remainder
            // of the current pass. A paused replay reapplies the same selections.
            auto tentative = preparer_;
            const auto next_row = position_.valid ? position_.pattern_row + 1 : 0;
            auto status = ApplyLogicalRows(ActivePattern(), tentative, ActivePattern().active_rows,
                mute_mask_, false, next_row);
            if (status != VariableRatePatternPlayerStatus::Success) return status;
            status = ApplyLogicalRows(pattern, tentative, pattern.active_rows, mute_mask_, false, entry_row);
            if (status != VariableRatePatternPlayerStatus::Success) return status;
            status = ApplyLogicalRows(pattern, tentative, pattern.active_rows, mute_mask_);
            if (status != VariableRatePatternPlayerStatus::Success) return status;
            if (entry_row != 0) {
                // A skipped prefix can set a selection near the end of a
                // channel's events. Check the next loop's early inherited notes
                // with that selection. Another full pass ends with the same IDs.
                status = ApplyLogicalRows(pattern, tentative, pattern.active_rows, mute_mask_);
                if (status != VariableRatePatternPlayerStatus::Success) return status;
            }

            StagingPattern() = pattern;
            transition_entry_ = entry_row;
            return VariableRatePatternPlayerStatus::Success;
        }
        bool HasPendingPatternTransition() const noexcept { return transition_entry_ != kNoTransition; }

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
            midi_reset_=true; midi_commands_.count=0; midi_cancel_mask_=0;sounding_instrument_.fill(kNoInstrumentUpdate);
            if (preview_pending_) active_slot_ ^= 1;
            ResetTransition();
            preview_pending_ = false;
            pending_ = {};
            renderer_.Reset();
            auto selected=preparer_; preparer_.Reset(); preparer_.PreserveChannels(selected,mute_mask_);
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
        std::uint32_t GetActiveRows() const noexcept { return configured_ ? ActivePattern().active_rows : 0; }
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
            auto entry_row = entry_row_;
            VariableRatePatternTransition occurrence;
            ChannelPlaybackState inherited;
            bool preview_pending = preview_pending_;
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
                auto local = MapPosition(tick.tick_index, patterns_[slot].active_rows, origin_row, entry_row);
                if (preview_pending) {
                    auto rebuilt = preparer;
                    const auto reconstruction = RebuildWorkingContinuation(patterns_[slot ^ 1], rebuilt,
                        local.pattern_row, local.loop_index);
                    if (reconstruction != VariableRatePatternPlayerStatus::Success) return reconstruction;
                    slot ^= 1;
                    preparer = rebuilt;
                    pending = {}; // Due old Stops already precede new row triggers.
                    preview_pending = false;
                }
                if (HasPendingPatternTransition() && occurrence.absolute_tick == UINT64_MAX &&
                    local.pattern_row == 0 && local.loop_index != 0 &&
                    (!position.valid || local.absolute_row > position.absolute_tick / kTicksPerRow)) {
                    slot ^= 1;
                    origin_row = local.absolute_row;
                    entry_row = transition_entry_;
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
                const auto local = MapPosition(position.absolute_tick, patterns_[slot].active_rows, origin_row, entry_row);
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
            active_slot_ = slot;
            origin_row_ = origin_row;
            entry_row_ = entry_row;
            if (occurrence.absolute_tick != UINT64_MAX) {
                transition_entry_ = kNoTransition;
                transition_ = occurrence;
                inherited_ = inherited;
            }
            preview_pending_ = preview_pending;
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
                if (GenerateRowEvents(tick,pattern,events) != RowEventStatus::Success)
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
            if (pattern.active_rows == 0 || pattern.active_rows > kRealtimePatternRowCapacity ||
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
        static constexpr std::uint8_t kNoTransition = UINT8_MAX;
        static PatternPosition MapPosition(std::uint64_t tick, std::uint32_t length,
            std::uint64_t origin_row, std::uint8_t entry_row) noexcept
        {
            const auto absolute_row = tick / kTicksPerRow;
            const auto local_row = absolute_row - origin_row + entry_row;
            return {absolute_row, static_cast<std::uint32_t>(tick % kTicksPerRow),
                local_row % length, local_row / length};
        }
        VariableRatePatternPlayerStatus ValidateWorkingContinuation(const RealtimePattern& pattern) const noexcept
        {
            auto tentative = preparer_;
            tentative.SetLogicalState(inherited_);
            if (entry_row_ == 0)
                return ApplyLogicalRows(pattern, tentative, 2 * pattern.active_rows);
            return ApplyLogicalRows(pattern, tentative, 3 * pattern.active_rows, 0, false, entry_row_);
        }
        VariableRatePatternPlayerStatus RebuildWorkingContinuation(const RealtimePattern& pattern,
            VariableRateSampleCommandPreparer& rebuilt, std::uint64_t row, std::uint64_t loop) const noexcept
        {
            const auto preserve = mute_mask_ | mute_history_;
            const auto current = rebuilt.GetLogicalState();
            rebuilt.SetLogicalState(inherited_);
            // Before the first wrap, only the entry suffix has played. After
            // the first complete loop, one full pass captures repeated selections.
            const auto complete = entry_row_ ? std::min<std::uint64_t>(loop, 2) : (loop != 0 ? 1 : 0);
            const auto status = ApplyLogicalRows(pattern, rebuilt, complete * pattern.active_rows + row,
                preserve, false, entry_row_);
            rebuilt.PreserveLogicalChannels(current, preserve);
            return status;
        }
        void ResetTransition() noexcept
        {
            transition_entry_ = kNoTransition;
            transition_ = {};
            origin_row_ = 0;
            entry_row_ = 0;
            inherited_.Reset();
        }
        const RealtimePattern& ActivePattern() const noexcept { return patterns_[active_slot_]; }
        RealtimePattern& ActivePattern() noexcept { return patterns_[active_slot_]; }
        RealtimePattern& StagingPattern() noexcept { return patterns_[active_slot_ ^ 1]; }

        RealtimePattern patterns_[2];
        std::uint64_t origin_row_ = 0; // Absolute row at the latest activation.
        VariableRatePatternTransition transition_;
        ChannelPlaybackState inherited_;
        std::uint8_t active_slot_ = 0, entry_row_ = 0, transition_entry_ = kNoTransition;
        bool preview_pending_ = false;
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
