#pragma once
#include "btt_candidate.h"
#include "bringup/binary_storage.h"
#include "bulk/binary_btt.h"

namespace BroTracker {
class ModDownload final : public Bulk::Endpoint {
public:
    struct Verified {
        // The caller owns cleanup of the private directory after consuming the file.
        std::filesystem::path file;
        std::string source;
        BinaryUsb::BootId boot{};
        uint32_t size=0, raw_crc=0;
    };

    explicit ModDownload(std::shared_ptr<BttCandidateIo> io={});
    ~ModDownload();
    bool Probe(BinaryUsb::Host&,BinaryPattern::Packet&,uint32_t now);
    bool Receive(BinaryUsb::Host&,const BinaryUsb::Frame&);
    void Poll(BinaryUsb::Host&,BinaryBtt::Link&,BinaryPattern::Packet&,uint32_t now);
    bool Supported(const BinaryUsb::Host&) const;
    bool StagingSupported(const BinaryUsb::Host&) const;
    bool Begin(BinaryUsb::Host&,BinaryBtt::Link&,const Bulk::Id&,std::string_view sd_path,
               const std::filesystem::path& private_root,uint32_t now,Bulk::Endpoint& router,
               const Bulk::Id& import_id={});
    bool RequestCancel(BinaryBtt::Link&);
    void Disconnected();
    bool Active() const {return active_;}
    const Verified& Candidate() const {return candidate_;}
    const std::string& Error() const {return error_;}

    bool Open(const Bulk::Descriptor&,bool sender) override;
    Bulk::Descriptor Describe() const override;
    bool Accepted(const Bulk::Descriptor&) override;
    int Source(uint32_t,uint8_t*,unsigned) override {return -1;}
    int Sink(uint32_t,const uint8_t*,unsigned) override;
    Bulk::Outcome Verify(uint32_t,uint32_t) override;
    bool CommitSupported() const override {return false;}
    Bulk::Outcome Commit() override {return Bulk::Outcome::Failed;}
    Bulk::Outcome Cancel() override;
    void Stop() override {}
    void Text(Bulk::Bytes) override {}
    void Finished(Bulk::Outcome) override;
    void Abandoned() override;

private:
    bool Fail(const char*);
    void Discard();
    std::shared_ptr<BttCandidateIo> io_;
    Verified pending_,candidate_;
    std::filesystem::path directory_;
    std::string selector_,error_;
    FILE* file_=nullptr;
    BinaryUsb::RequestId probe_=0;
    BinaryUsb::ConnectionSessionId epoch_=0;
    uint32_t probe_at_=0,max_source_=0,features_=0,offset_=0,checked_=0,crc_=0xffffffffu,cancel_at_=0;
    bool active_=false,reading_=false,verified_=false,owns_file_=false,cancelling_=false,cancel_timed_=false;
};
}
