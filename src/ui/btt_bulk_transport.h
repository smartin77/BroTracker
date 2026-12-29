#pragma once
#include "serial_transport.h"
#include "btt_working_tune.h"
#include "bulk/bulk.h"
#include "bringup/btt_commit_protocol.h"
#include "bringup/sample_waveform_protocol.h"
#include "../../tools/btt/foundation.h"
#include "../../tools/bulk_usb/host_transport.h"
#include <string>
#include <vector>

// Host-only decorator: exactly one native serial owner, legacy until explicit
// capability-gated entry; all subsequent command/reply traffic is framed TEXT.
class BttBulkTransport final:public SerialTransport,private BroTracker::Bulk::Endpoint,
    private BroTracker::Bulk::Transport,private BroTracker::Bulk::Clock {
public:
    enum class Result {Idle,Pending,Ready,Verified,Released,Failed,Saved,Unconfirmed};
    explicit BttBulkTransport(std::unique_ptr<SerialTransport>);
    bool Open(FILE*,const char*)override;
    OpenState RequestOpen(FILE*,const char*) override;
    OpenState OpenProgress() override;
    void ResetOpenedLink();
    void Close()override;
    bool Healthy()override;
    int Read(char*,unsigned)override;
    int Write(const char*,unsigned)override;
    bool AccessDenied()const override{return native_->AccessDenied();}
    // Transport loss and a failed download are independent outcomes.
    const char* Error()const override{return lost_?error_.c_str():native_->Error();}
    // Existing credit-independent STOP lane; does not replace an owned TEXT write.
    bool PriorityStop(){return Framed() && pump_.Stop();}
    void Poll(uint32_t now);
    bool Download(const char* boot,uint64_t generation,uint32_t now);
    // Explicit backend-only upload. Naming/commit is separately capability gated;
    // neither path adopts a document or advances a host saved revision.
    void AllowVerifiedUpload(bool allowed){upload_cap_=allowed;}
    bool Upload(BroTracker::BttWorkingSnapshot snapshot,const char* boot,uint32_t now);
    void ReleaseUpload();
    // Capability-gated direct snapshot destination; descriptor bytes are owned.
    bool UploadDirect(BroTracker::BttWorkingSnapshot,const char* boot,uint32_t now,
                      std::vector<uint8_t> destination,const BroTracker::BttTargetFacts& base={},std::vector<uint8_t> pattern={});
    void AllowDirect(bool allowed){direct_cap_=allowed;}
    bool Direct()const{return direct_upload_;}
    void AllowNamedCommit(bool allowed){commit_cap_=allowed;}
    bool NamedCommitSupported()const{return commit_cap_;}
    // Conservative host barrier: binary COMMIT has been queued, never replayed.
    bool CommitSubmitted()const{return commit_sent_;}
    bool CommitUpload(uint32_t,const char*,const BroTracker::BttTargetFacts&,uint32_t now);
    const BroTracker::BttCommitFacts& CommitResult()const{return commit_;}
    bool UploadActive()const{return uploading_ && (opening_ || pump_.Active() || commit_.state==BroTracker::BttCommitState::Pending);}
    Result UploadResult()const{return uploading_?result_:upload_result_;}
    uint64_t UploadRevision()const{return upload_revision_;}
    uint32_t UploadLength()const{return upload_length_;}
    uint32_t UploadRawCrc()const{return upload_raw_;}
    uint32_t UploadBttCrc()const{return upload_btt_;}
    BroTracker::Bulk::Id UploadOperation()const{return pump_.Operation();}
    bool Negotiate(const char* boot,uint32_t now);
    void CancelDownload();
    Result DownloadResult()const{return result_;}
    const char* DownloadError()const{return error_.c_str();}
    std::unique_ptr<const btt::Document> TakeVerifiedCandidate();
    bool Framed()const{return pump_.LinkMode()==BroTracker::Bulk::Mode::Framed;}
    bool TransferAdmissionIdle()const{return !pump_.Active() && !opening_ && !text_pending_;}
    const BroTracker::Bulk::Id& LinkIdentity()const{return pump_.LinkIdentity();}
    uint32_t VerifiedRawCrc()const{return raw_crc_;}
private:
    FILE* trace_log_=nullptr;
    std::unique_ptr<SerialTransport> native_;
    BroTracker::BulkDiagnostic::HostDriver driver_;
    BroTracker::Bulk::Buffers buffers_;
    std::array<uint8_t, BroTracker::kWaveformLineCapacity> text_{};
    BroTracker::Bulk::Pump pump_{BroTracker::Bulk::Role::Host,buffers_,text_};
    BroTracker::Bulk::Id nonce_{},boot_{};
    std::string received_,legacy_,entry_,expected_ready_,error_;
    unsigned read_at_=0,entry_at_=0,text_pending_=0;
    const char* text_frozen_=nullptr;
    uint32_t now_=0,started_=0,offset_=0,total_=0,btt_crc_=0,raw_crc_=0;
    uint64_t generation_=0;
    bool direct_cap_=false,direct_upload_=false,direct_commit_=false;
    std::vector<uint8_t> direct_path_,direct_pattern_;
    BroTracker::BttTargetFacts direct_base_;
    uint32_t direct_started_=0;
    bool lost_=false,opening_=false,upload_cap_=false,uploading_=false,cancel_queued_=false;
    Result upload_result_=Result::Idle;
    BroTracker::BttWorkingSnapshot upload_snapshot_;
    BroTracker::BttCommitFacts commit_;
    std::string commit_path_,binding_;
    unsigned binding_at_=0;
    uint32_t commit_started_=0;
    bool commit_cap_=false,commit_sent_=false,commit_ack_=false,commit_report_saved_=false;
    void ConfirmCommit();
    uint64_t upload_revision_=0;
    uint32_t upload_length_=0,upload_raw_=0,upload_btt_=0;
    Result result_=Result::Idle;
    std::vector<uint8_t> bytes_;
    std::unique_ptr<const btt::Document> candidate_;
    void Fail(const char*);
    void Append(const char*,unsigned);
    int Read(uint8_t* p,unsigned n)override{return driver_.Read(p,n);}
    int Write(const uint8_t* p,unsigned n)override{return driver_.Write(p,n);}
    uint32_t Micros()override;
    bool Open(const BroTracker::Bulk::Descriptor&,bool)override;
    BroTracker::Bulk::Descriptor Describe()const override;
    bool Accepted(const BroTracker::Bulk::Descriptor&)override;
    int Source(uint32_t,uint8_t*,unsigned)override;
    int Sink(uint32_t,const uint8_t*,unsigned)override;
    BroTracker::Bulk::Outcome Verify(uint32_t,uint32_t)override;
    BroTracker::Bulk::Outcome Commit()override{return BroTracker::Bulk::Outcome::Failed;}
    BroTracker::Bulk::Outcome Cancel()override;
    void Stop()override{}
    void Text(BroTracker::Bulk::Bytes)override;
    void Finished(BroTracker::Bulk::Outcome)override;
    void Abandoned()override;
};
