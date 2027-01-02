#pragma once
#include "workflow.h"
#include "bringup/mod_import_wire.h"
#include "ui/mod_download.h"
#include <functional>

namespace mod_import {
// Drives staging on an already-confirmed binary connection. The caller pumps
// the normal link, supplies fresh transfer IDs, and sends the shared packet.
class StagingClient final : public BroTracker::Bulk::Endpoint {
public:
    using Id=BroTracker::Bulk::Id;
    using State=BroTracker::ModImport::State;
    // ReadyObserved describes the latest checked STATUS on the original
    // connection. Any future mutation must still be admitted by the device.
    enum class Phase { Idle, Begin, Source, Declare, Reserve, Upload, Confirm, ReadyObserved, Aborting, Aborted, Failed };
    using NextId=std::function<Id()>;

    explicit StagingClient(NextId);
    ~StagingClient();
    bool Begin(const Id& import_id,const Id& media,std::string destination,std::string sd_source,
               std::filesystem::path temp_root,const BroTracker::BinaryUsb::Host&);
    bool Receive(BroTracker::BinaryUsb::Host&,const BroTracker::BinaryUsb::Frame&);
    void Poll(BroTracker::BinaryUsb::Host&,BroTracker::BinaryBtt::Link&,BroTracker::BinaryPattern::Packet&,uint32_t now);
    void RequestCancel() noexcept {cancel_=true;}
    void RequestStatus() noexcept {inspect_=true;}
    Phase Progress() const noexcept {return phase_;}
    bool CompletedStaging() const noexcept {return completed_staging_;}
    // Latest wire observation, including historical STATUS on a reconnect.
    const BroTracker::ModImport::Status& Status() const noexcept {return status_;}
    const BroTracker::ModImport::Manifest& Declared() const noexcept {return manifest_;}
    const BroTracker::ModDownload::Verified& SourceFacts() const noexcept {return source_.Candidate();}
    const Id& ImportId() const noexcept {return id_;}
    const Id& MediaId() const noexcept {return media_;}
    const std::string& Destination() const noexcept {return destination_;}
    const std::string& Error() const noexcept {return error_;}

    bool Open(const BroTracker::Bulk::Descriptor&,bool sender) override;
    BroTracker::Bulk::Descriptor Describe() const override;
    bool Accepted(const BroTracker::Bulk::Descriptor&) override;
    int Source(uint32_t,uint8_t*,unsigned) override;
    int Sink(uint32_t,const uint8_t*,unsigned) override;
    BroTracker::Bulk::Outcome Verify(uint32_t,uint32_t) override;
    BroTracker::Bulk::Outcome Commit() override {return BroTracker::Bulk::Outcome::Failed;}
    BroTracker::Bulk::Outcome Cancel() override;
    void Stop() override {}
    void Text(BroTracker::Bulk::Bytes) override {}
    void Finished(BroTracker::Bulk::Outcome) override;
    void Abandoned() override;

private:
    bool Send(BroTracker::BinaryUsb::Host&,BroTracker::BinaryPattern::Packet&,uint8_t,uint32_t);
    bool Prepare();
    bool MatchesReady() const;
    void Fail(const char*);
    int ReadAsset(unsigned,uint32_t,uint8_t*,unsigned) const;
    void CleanupSource();

    NextId next_id_;
    BroTracker::ModDownload source_;
    PreparedImport prepared_;
    BroTracker::ModImport::Manifest manifest_;
    BroTracker::ModImport::Status status_;
    Id id_{},media_{};
    BroTracker::BinaryUsb::BootId boot_{};
    uint64_t epoch_=0, request_epoch_=0;
    BroTracker::BinaryUsb::RequestId request_=0;
    uint32_t request_at_=0, status_at_=0, ready_at_=0;
    uint64_t expected_=0;
    std::string destination_,sd_source_,error_;
    std::filesystem::path temp_root_;
    uint8_t declaration_[BroTracker::ModImport::kManifestBytes]{}, selector_[BroTracker::ModImport::kSelectorBytes]{};
    unsigned index_=0;
    uint8_t operation_=0;
    Phase phase_=Phase::Idle;
    bool source_opened_=false, asset_opened_=false, cancel_=false, cancel_sent_=false, inspect_=false;
    bool completed_staging_=false;
};
}
