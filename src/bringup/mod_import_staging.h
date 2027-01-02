#pragma once
#include "bounded_file_upload.h"
#include "mod_import_asset_validation.h"
#include "mod_import_wire.h"

namespace BroTracker::ModImport {
template<class Storage,class Scratch>
class Staging final : public Bulk::Endpoint {
    using O=Bulk::Outcome;
    using F=Bulk::Fault;
    using Validator=AssetValidation<Scratch>;
    using Upload=Bulk::FileUpload<Storage,Validator>;
    using Failure=typename Upload::Failure;
public:
    Staging(Storage& storage,Scratch& scratch):storage_(storage),validator_(scratch,reservation_),
        upload_(storage,validator_){}

    Reservation& Owner() noexcept {return reservation_;}
    bool Busy() const noexcept {return reservation_.Active() || storage_.Fenced();}
    bool Granted(uint64_t connection) const noexcept {return connection && grant_==connection;}

    // The device or harness sets this from its actual capability reply.
    // The publication grant is bound to the confirmed connection.
    void Grant(uint64_t connection,uint32_t features) noexcept {
        grant_=(features&(ModSource::kDownload|kPublication))==(ModSource::kDownload|kPublication)
            ?connection:0;
    }

    BTT_FLASHMEM("import_command") Status Dispatch(const Command& command,uint64_t epoch,
        const Bulk::Id& media,Error admission,uint32_t now) {
        auto error=Error::Ok;
        if(Granted(epoch)) {
            const auto fence=reservation_.Fence(epoch,media,now);
            // Ready has no active file or setup handles. Retire on the
            // observed fence before replying, even between foreground polls.
            if(fence!=Error::Ok && (fence==Error::Timeout || reservation_.Ready()))Abort(fence);
        }
        if(!epoch || grant_!=epoch)error=Error::Unsupported;
        else switch(command.operation) {
        case kBegin:
            if(command.mode)error=Error::Unsupported;
            else if(admission!=Error::Ok)error=admission;
            else if(command.media!=media || media==Bulk::Id{})error=Error::Media;
            else {
                error=reservation_.Begin(command.id,media,command.name,epoch,now);
                if(error==Error::Ok)storage_.BindMedia(media);
            }
            break;
        case kDeclare:
            error=reservation_.Declare(command.id,epoch,media,command.declaration,now);
            if(error==Error::Ok) {
                storage_.BeginStage(reservation_.Name(),reservation_.Id());
                staging_=true;
            }
            break;
        case kAbort:
            error=reservation_.Match(command.id,epoch,media);
            if(error==Error::Ok) {
                if(reservation_.CurrentFile()!=Reservation::File::None) {
                    cancel_requested_=true;
                } else Abort(Error::Ok);
            }
            break;
        case kStatus: break;
        default: error=Error::Unsupported;break;
        }
        auto status=reservation_.Inspect(command.id,media);
        if(error!=Error::Ok)status.error=error;
        return status;
    }

    bool CancelRequested() const noexcept {return cancel_requested_;}
    void CancelSent() noexcept {cancel_requested_=false;}

    BTT_FLASHMEM("import_service") void Service(uint64_t epoch,const Bulk::Id& media,uint32_t now,
                                                bool transfer_active) {
        const auto error=reservation_.Fence(epoch,media,now);
        if(error!=Error::Ok) {
            Abort(error);
            if(transfer_active)cancel_requested_=true;
            return;
        }
        if(cancel_requested_ && !transfer_active) {
            Abort(Error::Ok);
            return;
        }
        if(staging_) {
            uint8_t flags=0;
            Error result=Error::Ok;
            if(!storage_.StageStep(flags,result)) {
                reservation_.StagingPresence(flags);
                return;
            }
            staging_=false;
            reservation_.Staged(result,flags,now);
        }
    }

    BTT_FLASHMEM("import_asset_open") bool Open(const Bulk::Descriptor& d,bool sender) override {
        fault_=F::Unsupported;
        const auto epoch=storage_.Epoch();
        if(sender || !epoch || grant_!=epoch)return false;
        const auto media=storage_.Media();
        if(reservation_.Fence(epoch,media,storage_.Now())==Error::Timeout)Abort(Error::Timeout);
        fault_=F::Conflict;
        if(storage_.Fenced() || reservation_.CheckAsset(d,epoch,media)!=Error::Ok)return false;
        const auto index=AssetIndex(d.path);
        if(!validator_.Begin(index,d.total))return false;
        reservation_.OpenAsset(index);
        std::memcpy(selector_,d.path.data,sizeof(selector_));
        storage_.AssetPath(reservation_.Name(),index);
        if(upload_.Open(storage_.Path(),d.total,d.raw_crc))return true;
        FaultAsset();
        fault_=F::Io;
        return false;
    }

    F OpenFailure() const override {return fault_;}
    BTT_FLASHMEM("import_asset_descriptor_snapshot") Bulk::Descriptor Describe() const override {
        Bulk::Descriptor descriptor;
        descriptor.object=kAssetObject;
        descriptor.path={selector_,sizeof(selector_)};
        const auto index=AssetIndex(descriptor.path);
        if(index<kEntries) {
            const auto& manifest=reservation_.Declared();
            descriptor.total=manifest.entries[index].length;
            descriptor.raw_crc=manifest.entries[index].crc;
            if(!index)descriptor.btt_crc=manifest.btt_crc;
        }
        return descriptor;
    }
    bool Accepted(const Bulk::Descriptor&) override {return false;}
    int Source(uint32_t,uint8_t*,unsigned) override {return -1;}
    BTT_FLASHMEM("import_asset_sink") int Sink(uint32_t at,const uint8_t* bytes,unsigned n) override {
        const int written=upload_.Write(at,bytes,n);
        if(written<0)FaultAsset();
        return written;
    }
    BTT_FLASHMEM("import_asset_verify") O Verify(uint32_t length,uint32_t crc) override {
        const auto result=upload_.Verify(storage_.Path(),length,crc);
        if(result==O::Failed)FaultAsset();
        return result;
    }
    bool CommitSupported() const override {return upload_.Verified();}
    BTT_FLASHMEM("import_asset_complete") O Commit() override {
        if(!upload_.Verified() || storage_.Epoch()!=grant_ || storage_.Media()!=reservation_.Media()) {
            Abort(Error::Media);
            return O::Failed;
        }
        return O::Ok;
    }
    O Cancel() override {
        Abort(Error::Ok);
        return storage_.Fenced()?O::Failed:O::Ok;
    }
    void Stop() override {}
    void Text(Bulk::Bytes) override {}
    void Finished(O result) override {
        if(result==O::Ok && upload_.Verified() && upload_.Release())
            reservation_.AssetFinished(storage_.Now());
        else Abort(Error::Ok);
    }
    void Abandoned() override {Abort(Error::Scope);}

    BTT_FLASHMEM("import_transaction_abort") void Abort(Error error) {
        if(staging_) {
            storage_.CancelStage();
            staging_=false;
        }
        if(reservation_.CurrentFile()==Reservation::File::Asset && !upload_.Release())error=Error::Uncertain;
        reservation_.Abort(error);
        cancel_requested_=false;
    }

    BTT_FLASHMEM("import_transfer_fault") void TransferFault(F fault) {
        if(reservation_.CurrentFile()!=Reservation::File::Asset)return;
        if(!upload_.Release())reservation_.Fail(Error::Uncertain);
        else reservation_.Fail(fault==F::Crc || fault==F::Bounds || fault==F::Protocol?Error::Integrity:
                               fault==F::Timeout?Error::Timeout:Error::Io);
    }

private:
    void FaultAsset() {
        Error error=Error::Io;
        switch(upload_.Error()) {
        case Failure::None:
        case Failure::Io: break;
        case Failure::Integrity: error=Error::Integrity;break;
        case Failure::Type: error=Error::Type;break;
        case Failure::Reference: error=Error::Reference;break;
        case Failure::Uncertain: error=Error::Uncertain;break;
        }
        if(error==Error::Io && storage_.CreateCollision())error=Error::Collision;
        upload_.Release();
        reservation_.Fail(error);
    }

    Storage& storage_;
    Reservation reservation_;
    Validator validator_;
    Upload upload_;
    uint64_t grant_=0;
    uint8_t selector_[kSelectorBytes]{};
    F fault_=F::Unsupported;
    bool staging_=false, cancel_requested_=false;
};
}
