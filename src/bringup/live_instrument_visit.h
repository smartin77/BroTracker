#pragma once
#include "instrument_commit.h"
#include <algorithm>
namespace BroTracker {
// Fixed RAM snapshot. The platform pins original streaming sources while Active.
// Requests use the existing bounded definition transaction for prepared bindings.
class LiveInstrumentVisit {
public:
    using ProcessIdentity=std::array<std::uint32_t,4>;
    bool Begin(std::uint32_t id,const InstrumentDefinitions& definitions,const VariableRateSampleBindings& bindings,
               const ProcessIdentity& process={}) {
        if(!id || (Active() && process!=process_))return false;
        if(id_ && id_!=id) {
            if(std::any_of(edited_.begin(),edited_.end(),[](bool edited){return edited;}))return false;
            End(id_,process);
        }
        if(!id_){original_definitions_=definitions;original_bindings_=bindings;id_=id;process_=process;cancelled_=0;edited_.fill(false);binding_replaced_.fill(false);}
        return true;
    }
    bool OwnedBy(const ProcessIdentity& process)const{return Active() && process_==process;}
    bool Edited(unsigned slot)const{return slot<edited_.size() && edited_[slot];}
    bool PersistedParametersChanged(const InstrumentDefinitions& definitions)const {
        if(!Active())return false;
        for(unsigned i=0;i<definitions.Count();++i) {
            const auto* previous=original_definitions_.At(i);
            const auto* current=definitions.At(i);
            if(previous && (previous->midi_channel!=current->midi_channel || previous->tuning!=current->tuning))return true;
        }
        return false;
    }
    const InstrumentDefinitions& OriginalDefinitions()const{return original_definitions_;}
    bool Active()const{return id_!=0;}
    std::uint32_t Identity()const{return id_;}
    const VariableRateSampleBindings& OriginalBindings()const{return original_bindings_;}
    void Cancel(std::uint32_t request){cancelled_=std::max(cancelled_,request);}
    void MarkEdited(unsigned slot,bool binding_replaced=true){
        if(Active() && slot<edited_.size()){
            edited_[slot]=true;
            binding_replaced_[slot]|=binding_replaced;
        }
    }
    bool TuningOnly(unsigned slot)const{
        const auto* original=original_definitions_.At(slot);
        return original && original->type==InstrumentType::Sample && !binding_replaced_[slot];
    }
    bool Cancelled(std::uint32_t request)const{return request && request<=cancelled_;}
    // Only an untouched or fully restored visit can retire without losing rollback.
    bool RetireUnedited() {
        if(!Active() || std::any_of(edited_.begin(),edited_.end(),[](bool edited){return edited;}))return false;
        return End(id_,process_);
    }
    bool End(std::uint32_t id,const ProcessIdentity& process={}){
        if(id!=id_ || !OwnedBy(process))return false;
        id_=0;process_={};original_definitions_.Reset(false);original_bindings_={};return true;
    }
    template<class Install> unsigned Restore(unsigned slot,InstrumentDefinitions& definitions,VariableRateSampleBindings& bindings,Install install) {
        const auto* d=original_definitions_.At(slot);if(!Active() || !d || !definitions.At(slot))return 2;
        const VariableRateSampleBinding* original=nullptr;
        for(unsigned i=0;i<original_bindings_.count;++i)if(original_bindings_.bindings[i].instrument==slot)original=&original_bindings_.bindings[i];
        if(!install(slot,original))return 5;
        unsigned index=0;while(index<bindings.count && bindings.bindings[index].instrument!=slot)++index;
        if(original){if(index==bindings.count)++bindings.count;bindings.bindings[index]=*original;}
        else if(index<bindings.count){for(unsigned i=index+1;i<bindings.count;++i)bindings.bindings[i-1]=bindings.bindings[i];--bindings.count;}
        (void)definitions.Replace(slot,InstrumentTypeCode(d->type),d->resource,d->midi_channel,d->tuning);
        edited_[slot]=binding_replaced_[slot]=false;return 0;
    }
    // The dispatcher must authenticate the requesting connection and settle
    // any asynchronous preparation before entering explicit recovery.
    template<class Install>
    unsigned RecoverAbandoned(std::uint32_t id,const ProcessIdentity& requester,
                              InstrumentDefinitions& definitions,VariableRateSampleBindings& bindings,Install install) {
        if(!Active() || id!=id_ || requester==ProcessIdentity{} || process_==ProcessIdentity{} ||
           OwnedBy(requester))return 2;
        for(unsigned slot=0;slot<edited_.size();++slot) {
            if(!edited_[slot])continue;
            const auto result=Restore(slot,definitions,bindings,install);
            if(result)return result;
        }
        return End(id,process_)?0:2;
    }
private:
    InstrumentDefinitions original_definitions_{false};VariableRateSampleBindings original_bindings_{};
    std::uint32_t id_=0,cancelled_=0;
    ProcessIdentity process_{};
    std::array<bool,99> edited_{};
    std::array<bool,99> binding_replaced_{};
};
}
