#pragma once
#include "mod_import_asset_checks.h"
#include "mod_import_reservation.h"
#include "../../tools/btt/foundation.h"
#include <cstdio>

namespace BroTracker::ModImport {
template<class Scratch>
class AssetValidation {
public:
    AssetValidation(Scratch& scratch,const Reservation& reservation):scratch_(scratch),reservation_(reservation){}

    BTT_FLASHMEM("import_asset_validate_begin") bool Begin(unsigned entry,uint32_t length) {
        if(!scratch_.Acquire(entry==0))return false;
        held_=true;
        entry_=uint8_t(entry);
        length_=length;
        crc_=0xffffffffu;
        report_={};
        instrument_mask_=0;
        started_=false;
        reference_failure_=false;
        io_failure_=false;
        return true;
    }

    uint8_t* Block() {return scratch_.Work().block.data();}

    BTT_FLASHMEM("import_asset_validate_feed") bool Feed(uint32_t at,const uint8_t* block,unsigned n) {
        if(entry_==kReport)return report_.Feed(block,n);
        if(entry_!=0)return at || CheckWaveHeader(block,n,length_);
        if(!at) {
            if(n<32)return false;
            crc_=Bulk::Crc(crc_,block,20);
            block+=24;
            n-=24;
        }
        crc_=Bulk::Crc(crc_,block,n);
        return true;
    }

    template<class Backend>
    BTT_FLASHMEM("import_asset_validate_step") Bulk::Outcome Step(Backend& backend) {
        using O=Bulk::Outcome;
        if(entry_==kReport)return report_.Complete()?O::Ok:O::Failed;
        if(entry_!=0)return O::Ok;
        auto& doc=scratch_.Candidate();
        auto& work=scratch_.Work();
        if(!started_) {
            const auto checked=crc_^0xffffffffu;
            if(checked!=reservation_.Declared().btt_crc)return O::Failed;
            validation_.Begin(backend.Pin(),doc,{256,32,99,1024,256},false,&checked);
            started_=true;
        }
        if(!validation_.Done()) {
            validation_.Step(doc,work);
            if(validation_.Done() && validation_.Status()!=btt::Result::Ok) {
                io_failure_=validation_.Status()==btt::Result::Io || validation_.Status()==btt::Result::Backing;
                return O::Failed;
            }
            if(validation_.CheckedInstrument())return CheckReference(doc,work);
            return O::Pending;
        }
        if(doc.major!=btt::kNativeVersion || doc.minor || doc.channels!=8 ||
           doc.status.unsupported_values || doc.status.unresolved_patterns || doc.status.unresolved_instruments)
            return O::Failed;
        return instrument_mask_==(uint32_t(reservation_.ExpectedMask())&~1u)
            ?O::Ok:Reference();
    }

    bool ReferenceFailure() const noexcept {return reference_failure_;}
    bool IoFailure() const noexcept {return io_failure_;}

    void Release() {
        if(!held_)return;
        if(entry_==0)scratch_.Candidate().backing.reset();
        scratch_.Release();
        held_=false;
    }

private:
    BTT_FLASHMEM("import_asset_reference") Bulk::Outcome CheckReference(const btt::Document& doc,btt::Workspace& work) {
        using O=Bulk::Outcome;
        const auto id=validation_.CheckedInstrument();
        if(id>=kReport || !reservation_.Declared().entries[id].length)return Reference();
        btt::SavedInstrument instrument;
        if(validation_.ReadCheckedInstrument(doc,work,instrument)!=btt::Result::Ok) {
            io_failure_=true;
            return O::Failed;
        }
        char path[sizeof("BroTracker//sample31.wav")+kNameBytes];
        const auto name=reservation_.Name();
        const unsigned n=std::snprintf(path,sizeof(path),"BroTracker/%.*s/sample%lu.wav",
            int(name.size()),name.data(),static_cast<unsigned long>(id));
        if(instrument.type!=1 || !instrument.resource_present || instrument.resource_encoding!=6 ||
           instrument.resource_length!=n+1)return Reference();
        auto* stored=work.block.data();
        if(doc.backing->read(instrument.resource_offset,stored,n+1)!=n+1) {
            io_failure_=true;
            return O::Failed;
        }
        if(stored[0] || std::memcmp(stored+1,path,n))return Reference();
        instrument_mask_|=uint32_t{1}<<id;
        return O::Pending;
    }

    Bulk::Outcome Reference() {
        reference_failure_=true;
        return Bulk::Outcome::Failed;
    }

    Scratch& scratch_;
    const Reservation& reservation_;
    btt::Validation validation_;
    ReportUtf8 report_;
    uint32_t length_=0, crc_=0, instrument_mask_=0;
    uint8_t entry_=0;
    bool held_=false, started_=false, reference_failure_=false, io_failure_=false;
};
}
