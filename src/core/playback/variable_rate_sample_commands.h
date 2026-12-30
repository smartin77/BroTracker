#pragma once
#include "core/sample_tuning.h"

#include "channel_state.h"
#include "core/instrument_type.h"
#include "core/audio/variable_rate_voice_block_renderer.h"
#include "core/audio/note_playback_step.h"

namespace BroTracker
{
    // Fixed capacity for all 99 numbered instrument instances.
    constexpr std::size_t kVariableRateSampleBindingCapacity = 99;
    struct VariableRateSampleBinding
    {
        std::uint8_t instrument = kNoInstrumentUpdate;
        Note reference_note = 0;
        Pcm16MixedSampleView sample;
        InstrumentType type = InstrumentType::Sample;
        // Optional binding attenuation; ordinary instruments remain exact unity.
        std::uint8_t sample_level_percent = 100;
        std::uint8_t midi_channel = 0; // Zero uses the existing output default.
        std::uint8_t fine_tune_cents = 0;
    };
    struct VariableRateSampleBindings
    {
        std::size_t count = 0;
        VariableRateSampleBinding bindings[kVariableRateSampleBindingCapacity]{};
    };
    enum class VariableSampleCommandStatus
    {
        Success, NotConfigured, InvalidSampleRate, InvalidBindingCount,
        ReservedInstrument, DuplicateInstrument, InvalidReferenceNote,
        InvalidSample, SampleRateMismatch, RangeOverflow, InvalidEventCount,
        InvalidChannel, InvalidNote, UnorderedOffsets, MissingInstrument,
        UnknownInstrument, InvalidNoteOffTiming, InvalidGain
    };

    // Bounded Sample/Synth command adapter with MIDI note commands for a separate output adapter.
    // Existing identity/binding table; not an instrument/plugin ABI. Single
    // owner, ordered consumption: apply each supplied row command exactly once.
    // Fixed storage, no allocation, rendering, I/O, callbacks or exceptions.
    // Equal-tempered transposition uses explicit reference notes, never BPM/duration.
    // No source-rate conversion, tuning correction, tempo matching or defaults.
    // No clock, timeline, physical synchronization or MIDI timing ownership.
    // Caller keeps PCM immutable and its actual memory extents/lifetime valid
    // while configured AND while any renderer retains emitted views, even after
    // this adapter resets/reconfigures/is destroyed. Caller coordinates renderer
    // release/replacement separately; Configure/Reset do not stop that renderer.
    // Input/output metadata must not overlap this object and must remain valid
    // for the call. No PCM ownership/copying or pointer extent inference.
    class VariableRateSampleCommandPreparer
    {
    public:
        // Validate count and every active binding before mutation (inactive slots
        // are not consumed). IDs 0..254 are unique;
        // Sample reference notes are 24..127. Streamed PCM can use a supported
        // native source rate independently of the output rate.
        // Synth has no PCM/reference-note dependency; MIDI has no local PCM.
        // Zero bindings is valid (NOTE_OFF still works). Success copies metadata
        // and clears logical state; failure preserves bindings, rate and state.
        // Validation reuses VariableRateSampleVoice::Trigger at unity, without reading sample data.
        // At most 99 sample validations and 4851 duplicate comparisons.
        [[nodiscard]] VariableSampleCommandStatus Configure(std::uint32_t sample_rate_hz,
            const VariableRateSampleBindings& bindings) noexcept
        {
            if (sample_rate_hz == 0) return VariableSampleCommandStatus::InvalidSampleRate;
            if (bindings.count > kVariableRateSampleBindingCapacity)
                return VariableSampleCommandStatus::InvalidBindingCount;
            VariableRateSampleVoice probe;
            (void)probe.Configure(sample_rate_hz);
            for (std::size_t i = 0; i < bindings.count; ++i)
            {
                const auto& binding = bindings.bindings[i];
                if (binding.instrument == kNoInstrumentUpdate)
                    return VariableSampleCommandStatus::ReservedInstrument;
                if (binding.type == InstrumentType::Sample && !SampleTuning{binding.reference_note,binding.fine_tune_cents}.Valid())
                    return VariableSampleCommandStatus::InvalidReferenceNote;
                for (std::size_t j = 0; j < i; ++j)
                    if (bindings.bindings[j].instrument == binding.instrument)
                        return VariableSampleCommandStatus::DuplicateInstrument;
                if(binding.type == InstrumentType::MIDI) continue; // No PCM binding.
                if(binding.type == InstrumentType::Synth) {
                    if(sample_rate_hz<32000 || sample_rate_hz>192000) return VariableSampleCommandStatus::InvalidSampleRate;
                    continue;
                }
                if(binding.type != InstrumentType::Sample) return VariableSampleCommandStatus::InvalidSample;
                if(binding.sample_level_percent>100) return VariableSampleCommandStatus::InvalidGain;
                const auto status = binding.sample.Trigger(probe,kSourceFrameStepUnity);
                if (status == VariableVoiceStatus::InvalidSample) return VariableSampleCommandStatus::InvalidSample;
                if (status == VariableVoiceStatus::SampleRateMismatch) return VariableSampleCommandStatus::SampleRateMismatch;
                if (status == VariableVoiceStatus::RangeOverflow) return VariableSampleCommandStatus::RangeOverflow;
            }
            bindings_ = bindings;
            sample_rate_hz_ = sample_rate_hz;
            state_.Reset();
            return VariableSampleCommandStatus::Success;
        }

        // Explicit reset retains configuration/bindings. No reset at loop/row zero.
        void Reset() noexcept { state_.Reset(); }
        // Foreground projection from the already admitted binding mirror.
        void UseValidatedBindings(std::uint32_t rate, const VariableRateSampleBindings& bindings) noexcept {
            sample_rate_hz_ = rate;
            bindings_ = bindings;
        }
        ChannelPlaybackState GetLogicalState() const noexcept { return state_; }
        void SetLogicalState(const ChannelPlaybackState& state) noexcept { state_ = state; }
        void PreserveLogicalChannels(const ChannelPlaybackState& state, unsigned mask) noexcept { state_.PreserveChannels(state,mask); }
        void PreserveChannels(const VariableRateSampleCommandPreparer& other,unsigned mask) noexcept { state_.PreserveChannels(other.state_,mask); }
        void ReleaseChannel(unsigned channel) noexcept { state_.ReleaseChannel(channel); }
        // Read-only snapshot; invalid channel leaves output unchanged.
        [[nodiscard]] ChannelStateStatus GetChannel(std::uint32_t channel,
            LogicalChannelState& output) const noexcept { return state_.GetChannel(channel, output); }

        // Transactional: tentative logical state and fixed output commit together.
        // Failure preserves ALL channels and the entire caller output batch;
        // success replaces output, including an empty batch. Instrument-only IDs
        // remain raw selections; lookup is required only for explicit normal notes.
        // Same-event instrument updates take effect before resolving the note.
        // Explicit repeated notes retrigger. NOTE_OFF emits Stop without lookup,
        // for Arrival. EndOfPosition updates logical state but emits no immediate
        // command; the pattern player owns the deferred absolute-boundary Stop. Empty fields continue state and never imply new triggers.
        // Preserve channel, uint64_t offset and input order (including ties).
        bool AppendBinding(const VariableRateSampleBinding& binding) noexcept {
            if(bindings_.count>=kVariableRateSampleBindingCapacity || binding.instrument>=99)return false;
            if(binding.type==InstrumentType::Sample && !SampleTuning{binding.reference_note,binding.fine_tune_cents}.Valid())return false;
            for(std::size_t i=0;i<bindings_.count;++i)if(bindings_.bindings[i].instrument==binding.instrument)return false;
            if(binding.type!=InstrumentType::MIDI && binding.type!=InstrumentType::Synth && binding.type!=InstrumentType::Sample)return false;
            bindings_.bindings[bindings_.count++]=binding;return true;
        }
        bool ReplaceBinding(const VariableRateSampleBinding& binding) noexcept {
            if(binding.instrument>=99)return false;
            VariableRateSampleBindings candidate;candidate.count=1;candidate.bindings[0]=binding;
            VariableRateSampleCommandPreparer validator;
            if(validator.Configure(sample_rate_hz_,candidate)!=VariableSampleCommandStatus::Success)return false;
            for(std::size_t i=0;i<bindings_.count;++i)if(bindings_.bindings[i].instrument==binding.instrument) {bindings_.bindings[i]=binding;return true;}
            return AppendBinding(binding);
        }
        InstrumentType BindingType(unsigned id)const noexcept {
            for(std::size_t i=0;i<bindings_.count;++i)if(bindings_.bindings[i].instrument==id)return bindings_.bindings[i].type;
            return static_cast<InstrumentType>(0);
        }
        void RemoveBinding(unsigned id)noexcept {
            for(std::size_t i=0;i<bindings_.count;++i)if(bindings_.bindings[i].instrument==id) {
                for(auto j=i+1;j<bindings_.count;++j)bindings_.bindings[j-1]=bindings_.bindings[j];--bindings_.count;return;
            }
        }
        bool ReplaceSampleBinding(const VariableRateSampleBinding& binding) noexcept {
            if(binding.type!=InstrumentType::Sample)return false;
            for(std::size_t i=0;i<bindings_.count;++i)if(bindings_.bindings[i].instrument==binding.instrument && bindings_.bindings[i].type!=InstrumentType::Sample)return false;
            return ReplaceBinding(binding);
        }
        bool SetSampleTuning(unsigned id, SampleTuning tuning) noexcept {
            if(!tuning.Valid())return false;
            for(std::size_t i=0;i<bindings_.count;++i) {
                auto& binding=bindings_.bindings[i];
                if(binding.instrument!=id)continue;
                if(binding.type!=InstrumentType::Sample)return false;
                binding.reference_note=tuning.root;
                binding.fine_tune_cents=tuning.cents;
                return true;
            }
            return false;
        }
        // Reject decreasing offsets; renderer validates block bounds/ownership.
        // Work bounded by eight events, eight channel-state entries and 8*99 lookups.
        // No silent truncation; no measured Teensy execution budget is claimed.
        template<class Sample>
        [[nodiscard]] VariableSampleCommandStatus Prepare(const RowEventBatch& events,
            BasicVariableRateVoiceCommandBatch<Sample>& output,bool metadata_only=false) noexcept
        {
            static_assert(kVariableRateVoiceCommandCapacity >= kRealtimePatternChannelCapacity,
                "Every row event must fit the prepared command batch");
            if (sample_rate_hz_ == 0) return VariableSampleCommandStatus::NotConfigured;
            if (events.count > kRealtimePatternChannelCapacity)
                return VariableSampleCommandStatus::InvalidEventCount;
            auto tentative = state_;
            BasicVariableRateVoiceCommandBatch<Sample> result{};
            for (std::size_t i = 0; i < events.count; ++i)
            {
                const auto& event = events.events[i];
                if (i != 0 && event.sample_offset < events.events[i - 1].sample_offset)
                    return VariableSampleCommandStatus::UnorderedOffsets;
                RowEventApplication applied;
                const auto status = tentative.Apply(event, applied);
                if (status == ChannelStateStatus::InvalidChannel) return VariableSampleCommandStatus::InvalidChannel;
                if (status == ChannelStateStatus::InvalidNote) return VariableSampleCommandStatus::InvalidNote;
                if (status == ChannelStateStatus::InvalidNoteOffTiming) return VariableSampleCommandStatus::InvalidNoteOffTiming;
                if (event.note == NOTE_EMPTY || (event.note == NOTE_OFF &&
                    event.note_off_timing == NoteOffTiming::EndOfPosition)) continue;
                BasicVariableRateVoiceCommand<Sample> command{event.channel, event.sample_offset, VariableRateVoiceAction::Stop, {}};
                if (event.note != NOTE_OFF)
                {
                    if (applied.after.instrument == kNoInstrumentUpdate) {
                        // A note may have no assigned/inherited instrument. Keep its
                        // Pattern data intact and stop this voice without fallback.
                        result.commands[result.count++] = command;
                        continue;
                    }
                    const VariableRateSampleBinding* selected = nullptr;
                    for (std::size_t j = 0; j < bindings_.count; ++j)
                        if (bindings_.bindings[j].instrument == applied.after.instrument)
                        {
                            selected = &bindings_.bindings[j];
                            break;
                        }
                    if (selected == nullptr) {
                        // A valid numbered undefined slot stops its voice; never fall back.
                        // Stopped metadata also retains legacy invalid bytes for repair.
                        if (metadata_only || applied.after.instrument < 99) {
                            result.commands[result.count++] = command;
                            continue;
                        }
                        return VariableSampleCommandStatus::UnknownInstrument;
                    }
                    if(selected->type == InstrumentType::MIDI) {
                        command.action=VariableRateVoiceAction::TriggerMidi; command.synth_note=event.note;
                        command.midi_channel=selected->midi_channel;
                        result.commands[result.count++]=command; continue;
                    }
                    if(selected->type == InstrumentType::Synth) {
                        command.action=VariableRateVoiceAction::TriggerSynth; command.synth_note=event.note;
                        result.commands[result.count++]=command; continue;
                    }
                    const auto mapped = NoteToPlaybackStep(event.note, selected->reference_note,
                        command.step_q32_32);
                    if (mapped == NotePlaybackStepStatus::InvalidTargetNote)
                        return VariableSampleCommandStatus::InvalidNote;
                    if (mapped == NotePlaybackStepStatus::InvalidReferenceNote)
                        return VariableSampleCommandStatus::InvalidReferenceNote;
                    command.step_q32_32=ApplySampleFineTune(command.step_q32_32,selected->fine_tune_cents);
                    if(!ComposeStreamingStep(command.step_q32_32,selected->sample.sample_rate_hz,
                        sample_rate_hz_,command.step_q32_32))
                        return VariableSampleCommandStatus::SampleRateMismatch;
                    command.action = VariableRateVoiceAction::Trigger;
                    if constexpr(std::is_same_v<Sample,Pcm16MonoView>) {
                        if(selected->sample.IsStereo()) return VariableSampleCommandStatus::InvalidSample;
                        command.sample=selected->sample.Mono();
                    } else command.sample=selected->sample;
                    command.sample_level_percent = selected->sample_level_percent;
#ifdef BROTRACKER_DIAGNOSTIC_SYNTH_LEFT
                    command.instrument = selected->instrument;
#endif
                }
                result.commands[result.count++] = command;
            }
            state_ = tentative;
            output = result;
            return VariableSampleCommandStatus::Success;
        }
    private:
        VariableRateSampleBindings bindings_{};
        ChannelPlaybackState state_;
        std::uint32_t sample_rate_hz_ = 0;
    };
}
