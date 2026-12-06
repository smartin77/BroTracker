#pragma once
#include "instrument_identity.h"
#include "core/playback/variable_rate_sample_commands.h"
namespace BroTracker {
// Rebuild slot facts after installing an authoritative definition/binding pair.
// A prepared Sample stays available even if its tracker channel is muted/stopped.
inline void RefreshInstrumentAvailability(const InstrumentDefinitions& definitions,
    const VariableRateSampleBindings& bindings,InstrumentAvailability* availability) noexcept {
    if(!availability)return;
    for(unsigned slot=0;slot<99;++slot) {
        availability[slot]=InstrumentAvailability::Undefined;
        const auto* d=definitions.At(slot);if(!d)continue;
        availability[slot]=d->type==InstrumentType::Sample?InstrumentAvailability::NotPrepared:InstrumentAvailability::Ready;
        for(unsigned i=0;i<bindings.count;++i)
            if(bindings.bindings[i].instrument==slot)availability[slot]=InstrumentAvailability::Ready;
    }
}
// Caller excludes audio. Updating the trigger binding never replaces its PCM
// or releases a voice. An unavailable Sample still retains editable metadata.
template<class Install>
unsigned EditSampleTuning(InstrumentDefinitions& definitions,VariableRateSampleBindings& bindings,
    unsigned slot,SampleTuning tuning,Install install) noexcept {
    const auto* definition=definitions.At(slot);
    if(!definition || definition->type!=InstrumentType::Sample || !tuning.Valid())return 4;
    for(unsigned i=0;i<bindings.count;++i) {
        auto& binding=bindings.bindings[i];
        if(binding.instrument!=slot)continue;
        if(!install(slot,tuning))return 5;
        binding.reference_note=tuning.root;
        binding.fine_tune_cents=tuning.cents;
        break;
    }
    (void)definitions.SetSampleTuning(slot,tuning);
    return 0;
}

// Boot-only derivation. Prepared PCM remains owned by the existing asset loader.
// Missing resources deliberately produce no binding; definitions remain authoritative.
inline VariableRateSampleBindings RestoreInstrumentBindings(const InstrumentDefinitions& definitions,
    const VariableRateSampleBindings& assets) noexcept {
    VariableRateSampleBindings restored{};
    for(unsigned id=0;id<definitions.Count();++id) {
        const auto* d=definitions.At(id);
        VariableRateSampleBinding binding;bool ready=d->type!=InstrumentType::Sample;binding.type=d->type;binding.midi_channel=d->midi_channel;
        if(d->type==InstrumentType::Sample)for(unsigned j=0;j<assets.count;++j) {
            const auto& asset=assets.bindings[j];const auto* source=DevelopmentInstrumentDefinition(asset.instrument);
            if(asset.type==InstrumentType::Sample && source && source->resource && !std::strcmp(source->resource,d->resource)) {
                binding=asset;binding.reference_note=d->tuning.root;binding.fine_tune_cents=d->tuning.cents;ready=true;break;
            }
        }
        binding.instrument=id;if(ready)restored.bindings[restored.count++]=binding;
    }
    return restored;
}
// Restoring a structurally valid session never deletes failed Sample definitions.
template<class Prepare> VariableRateSampleBindings PrepareSessionBindings(const InstrumentDefinitions& definitions,Prepare prepare) {
    VariableRateSampleBindings result;
    for(unsigned id=0;id<definitions.Count();++id) {
        const auto* d=definitions.At(id);VariableRateSampleBinding binding;
        binding.instrument=id;binding.type=d->type;binding.midi_channel=d->midi_channel;
        if(d->type==InstrumentType::Sample) {
            if constexpr(std::is_invocable_v<Prepare&,unsigned,const char*,Pcm16MixedSampleView&>) {
                if(prepare(id,d->resource,binding.sample)!=InstrumentAvailability::Ready)continue;
            } else {
                Pcm16MonoView mono;
                if(prepare(id,d->resource,mono)!=InstrumentAvailability::Ready)continue;
                binding.sample=mono;
            }
            binding.reference_note=d->tuning.root;binding.fine_tune_cents=d->tuning.cents;binding.sample_level_percent=80;
        }
        result.bindings[result.count++]=binding;
    }
    return result;
}
// Main owner, with audio excluded by the caller. One append, no allocation/I/O.
// The stopped foreground prepares new WAVs before supplying a binding here.
// The no-prepared overload retains legacy asset-alias compatibility.
template<class AppendBinding>
unsigned CommitInstrumentDefinition(InstrumentDefinitions& definitions,VariableRateSampleBindings& bindings,
    const InstrumentDefineRequest& request,bool ready,AppendBinding append,const VariableRateSampleBinding* prepared=nullptr) noexcept {
    if(request.expected!=definitions.Count() || definitions.Count()>=99)return 2;
    if(!ready)return 3;
    const char* resource=nullptr;bool playable=request.type!=1;VariableRateSampleBinding binding;
    binding.instrument=request.expected;binding.type=request.type==1?InstrumentType::Sample:request.type==2?InstrumentType::MIDI:InstrumentType::Synth;
    if(request.type==2)binding.midi_channel=kNewMidiInstrumentChannel;
    if(request.type==1)for(unsigned i=0;i<definitions.Count();++i) {
        const auto* definition=definitions.At(i);
        if(definition->resource && !std::strcmp(definition->resource,request.resource)) {
            resource=definition->resource;
            for(unsigned j=0;j<bindings.count;++j)if(bindings.bindings[j].instrument==i && bindings.bindings[j].type==InstrumentType::Sample) {binding=bindings.bindings[j];binding.instrument=request.expected;playable=true;}
        }
    }
    if(request.type==1 && prepared) {
        if(prepared->type!=InstrumentType::Sample || !prepared->sample.data || !prepared->sample.frame_count)return 4;
        binding=*prepared;binding.instrument=request.expected;resource=request.resource;playable=true;
    }
    if(resource && !ResourcePaths().CanAcquire(resource))return 9;
    if(request.type==1){binding.reference_note=kSampleRootDefault;binding.fine_tune_cents=0;}
    if(!definitions.CanAppend(request.expected,request.type,resource))return 4;
    if(playable && (bindings.count>=kVariableRateSampleBindingCapacity || !append(binding)))return 5;
    if(playable)bindings.bindings[bindings.count++]=binding;
    (void)definitions.Append(request.expected,request.type,resource);return 0;
}
}

namespace BroTracker {
// Caller has prepared the candidate in foreground and excludes audio for this
// bounded transaction. Rejection leaves definition, old binding and count intact.
template<class Install> unsigned RelinkSampleDefinition(InstrumentDefinitions& definitions,VariableRateSampleBindings& bindings,
    const InstrumentDefineRequest& request,const VariableRateSampleBinding& prepared,bool ready,Install install) noexcept {
    const auto* definition=definitions.At(request.expected);
    if(!definition || definition->type!=InstrumentType::Sample || request.type!=1)return 2;
    if(!ready)return 3;
    if(!InstrumentDefinitions::ValidResource(request.resource) || prepared.type!=InstrumentType::Sample || !prepared.sample.data || !prepared.sample.frame_count)return 4;
    auto candidate=prepared;candidate.instrument=request.expected;
    candidate.reference_note=definition->tuning.root;candidate.fine_tune_cents=definition->tuning.cents;
    unsigned index=0;while(index<bindings.count && bindings.bindings[index].instrument!=request.expected)++index;
    if(index<bindings.count) {
        if(bindings.bindings[index].type!=InstrumentType::Sample)return 4;
        candidate.reference_note=bindings.bindings[index].reference_note;
        candidate.fine_tune_cents=bindings.bindings[index].fine_tune_cents;
        candidate.sample_level_percent=bindings.bindings[index].sample_level_percent;
    } else if(bindings.count>=kVariableRateSampleBindingCapacity)return 5;
    if(!ResourcePaths().CanAcquire(request.resource))return 9;
    if(!install(candidate))return 5;
    (void)definitions.ReplaceSample(request.expected,request.resource);
    (void)definitions.SetSampleTuning(request.expected,{candidate.reference_note,candidate.fine_tune_cents});
    if(index==bindings.count)++bindings.count;
    bindings.bindings[index]=candidate;return 0;
}
}

namespace BroTracker {
// Stopped transaction: candidate WAV is prepared before entry, and player
// validation/installation must succeed before the same definition slot changes.
template<class Install> unsigned ReplaceInstrumentDefinition(InstrumentDefinitions& definitions,VariableRateSampleBindings& bindings,
    const InstrumentDefineRequest& request,const VariableRateSampleBinding& prepared,bool ready,Install install) noexcept {
    const auto* previous=definitions.At(request.expected);if(!previous)return 2;
    if(!ready)return 3;
    const auto* resource=request.type==1?request.resource:nullptr;
    if(resource && !ResourcePaths().CanAcquire(resource))return 9;
    if(!definitions.CanReplace(request.expected,request.type,resource))return 4;
    VariableRateSampleBinding candidate;candidate.instrument=request.expected;
    candidate.type=request.type==1?InstrumentType::Sample:request.type==2?InstrumentType::MIDI:InstrumentType::Synth;
    if(request.type==1) {
        if(prepared.type!=InstrumentType::Sample || !prepared.sample.data || !prepared.sample.frame_count)return 4;
        candidate=prepared;candidate.instrument=request.expected;
        candidate.reference_note=kSampleRootDefault;candidate.fine_tune_cents=0;
        if(previous->type==InstrumentType::Sample) {
            candidate.reference_note=previous->tuning.root;candidate.fine_tune_cents=previous->tuning.cents;
        }
    }
    unsigned index=0;while(index<bindings.count && bindings.bindings[index].instrument!=request.expected)++index;
    if(index==bindings.count && bindings.count>=kVariableRateSampleBindingCapacity)return 5;
    if(request.type==1 && index<bindings.count && bindings.bindings[index].type==InstrumentType::Sample) {
        candidate.reference_note=bindings.bindings[index].reference_note;candidate.fine_tune_cents=bindings.bindings[index].fine_tune_cents;candidate.sample_level_percent=bindings.bindings[index].sample_level_percent;
    }
    if(request.type==2) {
        if(request.midi_channel>16 || (request.midi_channel && previous->type!=InstrumentType::MIDI))return 4;
        candidate.midi_channel=request.midi_channel?request.midi_channel:
            previous->type==InstrumentType::MIDI?previous->midi_channel:kNewMidiInstrumentChannel;
    }
    if(!install(candidate))return 5;
    const auto tuning=request.type==1?SampleTuning{candidate.reference_note,candidate.fine_tune_cents}:kDefaultSampleTuning;
    (void)definitions.Replace(request.expected,request.type,resource,candidate.midi_channel,tuning);
    if(index==bindings.count)++bindings.count;bindings.bindings[index]=candidate;return 0;
}
}
