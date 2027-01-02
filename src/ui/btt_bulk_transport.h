#pragma once
#include "serial_transport.h"
#include "btt_working_tune.h"
#include "mod_download.h"
#include "bulk/binary_btt.h"
#include "bringup/binary_pattern.h"
#include "bringup/btt_commit_protocol.h"
#include "bringup/sample_waveform_protocol.h"
#include "../../tools/btt/foundation.h"
#include "../../tools/bulk_usb/host_transport.h"
#include <string>
#include <vector>

// Host-only decorator. Production owns one binary connection and one native
// CDC transport. Native fixtures can still exercise the retired text path.
class BttBulkTransport final:public SerialTransport,private BroTracker::Bulk::Endpoint,
    private BroTracker::Bulk::Transport,private BroTracker::Bulk::Clock,
    private BroTracker::BinaryBtt::Link::Application {
public:
    enum class Result {Idle,Pending,Ready,Verified,Released,Failed,Saved,Unconfirmed};
    using FrameReceiver = void (*)(void*, const BroTracker::BinaryUsb::Frame&);
    explicit BttBulkTransport(std::unique_ptr<SerialTransport>, FrameReceiver = nullptr, void* = nullptr);
    bool UsesBinaryUsb() const {
#ifdef BROTRACKER_BTX_BINARY_ONLY
        return true;
#else
        return receiver_ != nullptr;
#endif
    }
    BroTracker::BinaryUsb::Host& BinaryHost() { return binary_host_; }
    const BroTracker::BinaryUsb::Host& BinaryHost() const { return binary_host_; }
    BroTracker::BinaryBtt::Link& BinaryLink() { return binary_link_; }
    BroTracker::BinaryPattern::Packet& BinaryPacket() { return binary_packet_; }
    bool BinaryTxIdle() const { return binary_packet_.frame.message == BroTracker::BinaryUsb::Message::Invalid; }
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
    bool PriorityStop(){
#ifdef BROTRACKER_BTX_BINARY_ONLY
        return false;
#else
        return Framed() && pump_.Stop();
#endif
    }
    void Poll(uint32_t now);
    bool ProbeModDownload(uint32_t now);
    bool DownloadMod(std::string_view sd_path,const std::filesystem::path& private_root,uint32_t now);
    bool CancelModDownload(){return mod_.RequestCancel(binary_link_);}
    const BroTracker::ModDownload& ModSourceDownload() const {return mod_;}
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
    bool UploadActive()const{return uploading_ && (opening_ || Transfer().Active() || commit_.state==BroTracker::BttCommitState::Pending);}
    Result UploadResult()const{return uploading_?result_:upload_result_;}
    uint64_t UploadRevision()const{return upload_revision_;}
    uint32_t UploadLength()const{return upload_length_;}
    uint32_t UploadRawCrc()const{return upload_raw_;}
    uint32_t UploadBttCrc()const{return upload_btt_;}
    BroTracker::Bulk::Id UploadOperation()const{return Transfer().Operation();}
    bool Negotiate(const char* boot,uint32_t now);
    void CancelDownload();
    Result DownloadResult()const{return result_;}
    const char* DownloadError()const{return error_.c_str();}
    std::unique_ptr<const btt::Document> TakeVerifiedCandidate();
    bool Framed()const{
#ifdef BROTRACKER_BTX_BINARY_ONLY
        return binary_link_.Ready();
#else
        return UsesBinaryUsb() ? binary_link_.Ready() : pump_.LinkMode()==BroTracker::Bulk::Mode::Framed;
#endif
    }
    bool TransferAdmissionIdle()const{return !Transfer().Active() && !opening_ && !text_pending_ && BinaryTxIdle();}
    const BroTracker::Bulk::Id& LinkIdentity()const{return Transfer().LinkIdentity();}
    uint32_t VerifiedRawCrc()const{return raw_crc_;}
private:
    FILE* trace_log_=nullptr;
    std::unique_ptr<SerialTransport> native_;
    BroTracker::BulkDiagnostic::HostDriver driver_;
    BroTracker::Bulk::Buffers buffers_;
    std::array<uint8_t, BroTracker::kWaveformLineCapacity> text_{};
#ifndef BROTRACKER_BTX_BINARY_ONLY
    BroTracker::Bulk::Pump pump_{BroTracker::Bulk::Role::Host,buffers_,text_};
#endif
    BroTracker::BinaryUsb::Host binary_host_;
    BroTracker::BinaryBtt::Link binary_link_{binary_host_, buffers_, this};
    BroTracker::BinaryPattern::Packet binary_packet_{text_.data()};
    BroTracker::ModDownload mod_;
    bool binary_open_pending_ = false;
    FrameReceiver receiver_;
    void* receiver_context_;
    bool Receive(const BroTracker::BinaryUsb::Frame& frame) override {
        if(mod_.Receive(binary_host_,frame))return true;
        if(receiver_)receiver_(receiver_context_, frame);
        return true;
    }
    bool Next(BroTracker::BinaryUsb::Frame& frame) override { frame = binary_packet_.frame; return !BinaryTxIdle(); }
    void Queued(const BroTracker::BinaryUsb::Frame&) override { binary_packet_.frame = {}; }
    void Disconnected() override { binary_packet_.frame = {}; mod_.Disconnected(); }
    const BroTracker::Bulk::Pump& Transfer() const {
#ifdef BROTRACKER_BTX_BINARY_ONLY
        return binary_link_.Transfer();
#else
        return UsesBinaryUsb() ? binary_link_.Transfer() : pump_;
#endif
    }
    bool CancelTransfer() {
#ifdef BROTRACKER_BTX_BINARY_ONLY
        return binary_link_.Cancel();
#else
        return UsesBinaryUsb() ? binary_link_.Cancel() : pump_.Cancel();
#endif
    }
    void PollBinary(uint32_t now);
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
