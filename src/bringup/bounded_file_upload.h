#pragma once
#include "bulk/bulk.h"
#include "../../tools/btt/code_placement.h"

namespace BroTracker::Bulk {
// A caller supplies an exclusive backend handle and a leased readback block.
// The pump supplies transport CRC, offsets and receive slots. Backend.Close
// must fence an uncertain handle itself and refuse further reuse.
template<class Backend,class Validator>
class FileUpload {
public:
    enum class Failure:uint8_t { None, Io, Integrity, Type, Reference, Uncertain };

    FileUpload(Backend& backend,Validator& validator):backend_(backend),validator_(validator){}

    BTT_FLASHMEM("file_upload_create") bool Open(const char* path,uint32_t length,uint32_t crc) {
        if(phase_!=Phase::Idle || !length)return false;
        length_=length;
        crc_=crc;
        position_=0;
        failure_=Failure::None;
        if(!backend_.Create(path)) {
            Fail(Failure::Io);
            return false;
        }
        phase_=Phase::Write;
        return true;
    }

    BTT_FLASHMEM("file_upload_write") int Write(uint32_t at,const uint8_t* bytes,unsigned n) {
        if(phase_!=Phase::Write || at!=position_ || !n || n>kPayload || n>length_-at ||
           !backend_.Write(at,bytes,n)) {
            Fail(Failure::Io);
            return -1;
        }
        position_+=n;
        return int(n);
    }

    BTT_FLASHMEM("file_upload_verify") Outcome Verify(const char* path,uint32_t length,uint32_t crc) {
        switch(phase_) {
        case Phase::Write:
            if(length!=length_ || crc!=crc_ || position_!=length_)return Fail(Failure::Integrity);
            if(!backend_.Sync())return Fail(Failure::Io);
            phase_=Phase::CloseWriter;
            return Outcome::Pending;
        case Phase::CloseWriter:
            if(!backend_.Close())return Uncertain();
            phase_=Phase::Reopen;
            return Outcome::Pending;
        case Phase::Reopen: {
            uint32_t stored=0;
            if(!backend_.Reopen(path,stored))return Fail(Failure::Io);
            if(stored!=length_)return Fail(Failure::Integrity);
            position_=0;
            rolling_=0xffffffffu;
            phase_=Phase::Read;
            return Outcome::Pending;
        }
        case Phase::Read: {
            auto* block=validator_.Block();
            const auto left=length_-position_;
            const unsigned n=left>kPayload?kPayload:left;
            if(!block || !backend_.Read(position_,block,n))return Fail(Failure::Io);
            rolling_=Crc(rolling_,block,n);
            if(!validator_.Feed(position_,block,n))return Fail(Failure::Type);
            position_+=n;
            if(position_==length_) {
                if((rolling_^0xffffffffu)!=crc_)return Fail(Failure::Integrity);
                phase_=Phase::Type;
            }
            return Outcome::Pending;
        }
        case Phase::Type: {
            const auto status=validator_.Step(backend_);
            if(status==Outcome::Pending)return status;
            if(status==Outcome::Failed)return Fail(validator_.IoFailure()?Failure::Io:
                validator_.ReferenceFailure()?Failure::Reference:Failure::Type);
            phase_=Phase::CloseReader;
            return Outcome::Pending;
        }
        case Phase::CloseReader:
            validator_.Release();
            if(!backend_.Close())return Uncertain();
            phase_=Phase::Verified;
            return Outcome::Ok;
        case Phase::Verified: return Outcome::Ok;
        case Phase::Idle:
        case Phase::Failed: return Outcome::Failed;
        }
        return Outcome::Failed;
    }

    bool Verified() const noexcept {return phase_==Phase::Verified;}
    Failure Error() const noexcept {return failure_;}

    BTT_FLASHMEM("file_upload_release") bool Release() {
        if(failure_==Failure::Uncertain)return false;
        validator_.Release();
        if(!backend_.Close()) {
            Uncertain();
            return false;
        }
        phase_=Phase::Idle;
        return true;
    }

private:
    enum class Phase:uint8_t { Idle, Write, CloseWriter, Reopen, Read, Type, CloseReader, Verified, Failed };

    Outcome Uncertain() {
        validator_.Release();
        failure_=Failure::Uncertain;
        phase_=Phase::Failed;
        return Outcome::Failed;
    }
    Outcome Fail(Failure failure) {
        if(Release()) {
            failure_=failure;
            phase_=Phase::Failed;
        }
        return Outcome::Failed;
    }

    Backend& backend_;
    Validator& validator_;
    uint32_t length_=0, crc_=0, position_=0, rolling_=0;
    Phase phase_=Phase::Idle;
    Failure failure_=Failure::None;
};
}
