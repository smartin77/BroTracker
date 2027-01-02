#include "btt_bulk_transport.h"
#include "host_logging.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <random>
using namespace BroTracker::Bulk;
namespace {
Id Fresh(){std::random_device r;Id id;for(auto& b:id)b=uint8_t(r());return id;}
std::string Hex(const Id& id){const char* h="0123456789abcdef";std::string s;for(auto b:id){s+=h[b>>4];s+=h[b&15];}return s;}
bool Parse(const char* s,Id& id){static constexpr char digits[]="0123456789abcdef";if(!s||std::strlen(s)!=32)return false;for(unsigned i=0;i<32;++i){const char* p=std::strchr(digits,s[i]);if(!p)return false;id[i/2]=uint8_t((i%2?id[i/2]<<4:0)|(p-digits));}return id!=Id{};}
class Ram final:public btt::Reader {
    std::vector<uint8_t> bytes_;
public:
    explicit Ram(std::vector<uint8_t> b):bytes_(std::move(b)){}
    uint32_t size()const override{return uint32_t(bytes_.size());}
    const void* identity()const override{return this;}
    unsigned read(uint32_t at,void* p,unsigned n)const override{if(at>bytes_.size()||n>bytes_.size()-at)return 0;std::memcpy(p,bytes_.data()+at,n);return n;}
};
}
BttBulkTransport::BttBulkTransport(std::unique_ptr<SerialTransport> p, FrameReceiver receiver, void* context)
    : native_(std::move(p)), driver_(*native_), receiver_(receiver), receiver_context_(context) {}
bool BttBulkTransport::Open(FILE* log,const char* device){
    return RequestOpen(log,device)==OpenState::Opened;
}
SerialTransport::OpenState BttBulkTransport::RequestOpen(FILE* log,const char* device){
    trace_log_=log;
    const auto state=native_->RequestOpen(log,device);
    if(state==OpenState::Opened)ResetOpenedLink();
    return state;
}
SerialTransport::OpenState BttBulkTransport::OpenProgress() {
    const auto state=native_->OpenProgress();
    if(state==OpenState::Opened)ResetOpenedLink();
    return state;
}
void BttBulkTransport::ResetOpenedLink(){
    mod_.Disconnected();
    direct_cap_=direct_upload_=direct_commit_=false;direct_path_.clear();direct_pattern_.clear();
    commit_cap_=commit_sent_=commit_ack_=commit_report_saved_=false;commit_={};binding_.clear();commit_path_.clear();binding_at_=0;
    lost_=opening_=uploading_=upload_cap_=cancel_queued_=false;upload_snapshot_={};upload_result_=Result::Idle;result_=Result::Idle;error_.clear();
#ifndef BROTRACKER_BTX_BINARY_ONLY
    pump_.Reset(true,*this);
#endif
    driver_.at=driver_.size=driver_.pending=0;driver_.frozen=nullptr;
    received_.clear();legacy_.clear();entry_.clear();read_at_=entry_at_=text_pending_=0;text_frozen_=nullptr;
    candidate_.reset();bytes_.clear();
    binary_open_pending_ = UsesBinaryUsb();
    if (binary_open_pending_) native_->BinaryMode(true);
}
void BttBulkTransport::Close() {
    native_->Close();
    binary_open_pending_ = false;
    if (UsesBinaryUsb()) binary_link_.Disconnect(*this);
#ifndef BROTRACKER_BTX_BINARY_ONLY
    else pump_.Disconnect(*this);
#endif
}
bool BttBulkTransport::Healthy(){return !lost_ && native_->Healthy();}
uint32_t BttBulkTransport::Micros(){return uint32_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
void BttBulkTransport::Fail(const char* why){if(BroTracker::HostDebugLogging())BroTracker::HostLogf(trace_log_,BroTracker::HostLogLevel::Debug,"Trace bulk","failure reason=%s commit_submitted=%u",why,unsigned(commit_sent_));error_=why;result_=Result::Failed;opening_=false;candidate_.reset();std::vector<uint8_t>{}.swap(bytes_);}
void BttBulkTransport::Append(const char* p,unsigned n){
    try {if(read_at_){received_.erase(0,read_at_);read_at_=0;}if(received_.size()+n>65536){lost_=true;Fail("Framed reply queue exhausted");return;}received_.append(p,n);}
    catch(const std::bad_alloc&){lost_=true;Fail("Host reply allocation failed");}
}
void BttBulkTransport::Poll(uint32_t now){
#ifdef BROTRACKER_BTX_BINARY_ONLY
    now_=now;
    PollBinary(now);
#else
    now_=now;
    if (UsesBinaryUsb()) { PollBinary(now); return; }
    if(direct_upload_ && uploading_ && uint32_t(now-direct_started_)>=60000) {
        upload_result_=Result::Unconfirmed;return; // Preserve ownership; reconnect/reconcile, never replay.
    }
    auto mode=pump_.LinkMode();
    if(mode==Mode::AwaitReady){
        if(now-started_>=3000){lost_=true;Fail("Binary READY timeout; reconnect required");return;}
        if(entry_at_<entry_.size()){
            int n=native_->Write(entry_.data()+entry_at_,unsigned(entry_.size()-entry_at_));
            if(n<0){lost_=true;Fail("Binary ENTER write failed");return;}entry_at_+=unsigned(n);
            if(n && BroTracker::HostDebugLogging())BroTracker::HostLogf(trace_log_,BroTracker::HostLogLevel::Debug,"Trace bulk","ENTER adapter accepted=%d offset=%u total=%u",n,entry_at_,unsigned(entry_.size()));
        }
        return;
    }
    if(mode==Mode::AwaitOk || mode==Mode::Framed){
        pump_.Tick(*this,*this,*this,now);
        using S=BroTracker::BttCommitState;
        if(commit_.state==S::Binding && binding_at_<binding_.size()) {
            const auto n=std::min<unsigned>(512,binding_.size()-binding_at_);
            if(pump_.TextFragment({reinterpret_cast<const uint8_t*>(binding_.data()+binding_at_),uint16_t(n)})){binding_at_+=n;if(BroTracker::HostDebugLogging())BroTracker::HostLogf(trace_log_,BroTracker::HostLogLevel::Debug,"Trace bulk","BIND queued-framed id=%u offset=%u total=%u",commit_.id,binding_at_,unsigned(binding_.size()));}
        }
        if(commit_.state==S::Bound && !pump_.PendingBytes() && pump_.Commit()){commit_sent_=true;commit_.state=S::Pending;if(BroTracker::HostDebugLogging())BroTracker::HostLogf(trace_log_,BroTracker::HostLogLevel::Debug,"Trace bulk","COMMIT queued-framed id=%u operation=%s target=%s",commit_.id,Hex(commit_.operation).c_str(),commit_path_.c_str());}
        if((commit_.state==S::Binding || commit_.state==S::Bound || commit_.state==S::Pending) && uint32_t(now-commit_started_)>=15000)commit_.state=S::Unconfirmed;
        if(pump_.LinkMode()==Mode::Lost){lost_=true;Fail("Binary link lost; reconnect required");return;}
        if(opening_ && Framed() && !pump_.PendingBytes()){
            opening_=false;auto d=Describe();
            try {const bool admitted=pump_.Open(Fresh(),uploading_?Direction::Upload:Direction::Download,d,*this,now);if(BroTracker::HostDebugLogging())BroTracker::HostLogf(trace_log_,BroTracker::HostLogLevel::Debug,"Trace bulk","OPEN queued=%u direction=%s operation=%s revision=%llu length=%u raw=%08x btt=%08x",unsigned(admitted),uploading_?"upload":"download",Hex(Transfer().Operation()).c_str(),(unsigned long long)d.revision,d.total,d.raw_crc,d.btt_crc);if(!admitted)Fail("Current BTT download could not open");}
            catch(const std::exception&){Fail("Host operation identity allocation failed");}
        }
        if(uploading_ && result_==Result::Pending && pump_.OperationPhase()==Phase::Verified){result_=upload_result_=Result::Verified;if(BroTracker::HostDebugLogging())BroTracker::HostLogf(trace_log_,BroTracker::HostLogLevel::Debug,"Trace bulk","VERIFIED operation=%s revision=%llu length=%u raw=%08x btt=%08x",Hex(Transfer().Operation()).c_str(),(unsigned long long)upload_revision_,upload_length_,upload_raw_,upload_btt_);}
        if(direct_upload_ && result_==Result::Verified && !direct_commit_ && pump_.Commit())direct_commit_=true;
        if(pump_.OperationPhase()==Phase::Retained){
            // A failed binary RESULT can precede its correlated COMMITTED TEXT.
            // Retained describes device ownership, not a lost connection/result.
            // Keep the original deadline while that report is still in flight;
            // never replay COMMIT or cancel post-barrier recovery evidence.
            if(commit_sent_)return;
            if(result_==Result::Pending || result_==Result::Verified)Fail("BTT transfer failed; prior host work retained");
            if(!cancel_queued_)cancel_queued_=CancelTransfer();
        }
    }
#endif
}
void BttBulkTransport::PollBinary(uint32_t now) {
    if (lost_) return;
    if (binary_open_pending_) {
        binary_open_pending_ = false;
        try {
            const auto random = Fresh();
            uint64_t nonce = 0;
            for (unsigned i = 0; i < sizeof(nonce); ++i) nonce = (nonce << 8) | random[i];
            if (!nonce || !binary_link_.StartHost(nonce, now)) {
                lost_ = true;
                Fail("Binary USB handshake could not start");
                return;
            }
        } catch (const std::exception&) {
            lost_ = true;
            Fail("Binary USB attempt identity unavailable");
            return;
        }
    }
    binary_link_.Tick(*this, *this, *this, now);
    if (binary_host_.phase() == BroTracker::BinaryUsb::Phase::Closed ||
        binary_host_.phase() == BroTracker::BinaryUsb::Phase::Incompatible) {
        lost_ = true;
        Fail("Binary USB handshake or connection lost");
        return;
    }
    if (!binary_link_.Ready()) return;
    mod_.Poll(binary_host_,binary_link_,binary_packet_,now);
    if(mod_.Active())return;
    if (direct_upload_ && uploading_ && uint32_t(now - direct_started_) >= 60000) {
        // Keep pumping CDC for STOP and any conclusive, late transfer result.
        // An expired transfer may not submit a new commit.
        result_ = upload_result_ = Result::Unconfirmed;
        return;
    }
    if (opening_ && Transfer().WireIdle()) {
        opening_ = false;
        try {
            if (!binary_link_.Open(Fresh(), uploading_ ? Direction::Upload : Direction::Download,
                                   Describe(), *this, now))
                Fail("Binary BTT transfer could not open");
        } catch (const std::exception&) {
            Fail("Host operation identity allocation failed");
        }
    }
    if (uploading_ && result_ == Result::Pending && Transfer().OperationPhase() == Phase::Verified)
        result_ = upload_result_ = Result::Verified;
    if (direct_upload_ && result_ == Result::Verified && !direct_commit_ && binary_link_.Commit())
        direct_commit_ = true;
    if (Transfer().OperationPhase() == Phase::Retained && !direct_commit_) {
        if (result_ == Result::Pending || result_ == Result::Verified)
            Fail("BTT transfer failed; prior host work retained");
        if (!cancel_queued_) cancel_queued_ = binary_link_.Cancel();
    }
}

int BttBulkTransport::Read(char* p,unsigned n){
#ifdef BROTRACKER_BTX_BINARY_ONLY
    (void)p;(void)n;
    return lost_?-1:0;
#else
    Poll(now_);if(lost_)return -1;
    if (UsesBinaryUsb()) return 0;
    if(pump_.LinkMode()==Mode::Legacy)return native_->Read(p,n);
    if(pump_.LinkMode()==Mode::AwaitReady){
        for(unsigned i=0;i<512 && read_at_==received_.size();++i){
            char c;int r=native_->Read(&c,1);if(r<0){lost_=true;Fail("READY read failed");return -1;}if(!r)break;
            if(c=='\n'){
                if(!legacy_.empty()&&legacy_.back()=='\r')legacy_.pop_back();
                if(legacy_.rfind("BTBULK1 READY ",0)==0){
                    if(legacy_!=expected_ready_ || entry_at_!=entry_.size() || !pump_.Ready(nonce_,boot_,now_,true)){
                        lost_=true;Fail("Binary READY identity mismatch; no legacy fallback");return -1;
                    }
                    native_->BinaryMode(true);legacy_.clear();break;
                }
                Append(legacy_.data(),unsigned(legacy_.size()));Append("\n",1);legacy_.clear();
            }else {if(legacy_.size()>=1024){lost_=true;Fail("Invalid READY framing");return -1;}legacy_+=c;}
        }
    }
    const auto count=std::min(n,unsigned(received_.size()-read_at_));if(count)std::memcpy(p,received_.data()+read_at_,count);read_at_+=count;
    if(read_at_==received_.size()){received_.clear();read_at_=0;}return int(count);
#endif
}
int BttBulkTransport::Write(const char* p,unsigned n){
#ifdef BROTRACKER_BTX_BINARY_ONLY
    (void)p;(void)n;
    return -1;
#else
    Poll(now_);if(lost_ || UsesBinaryUsb())return -1;
    if(pump_.LinkMode()==Mode::Legacy)return native_->Write(p,n);
    if(!Framed())return 0;
    if(text_pending_){
        if(p!=text_frozen_||n<text_pending_){lost_=true;Fail("TEXT write ownership changed");return -1;}
        if(pump_.PendingBytes())return 0;
        const auto count=text_pending_;text_pending_=0;text_frozen_=nullptr;return int(count);
    }
    // The reviewed framed protocol deliberately ignores textual STOP. Its
    // priority control owns its bounded queue storage after admission.
    constexpr char stop[]="BTTEST1 STOP\n";
    if(n==sizeof(stop)-1 && !std::memcmp(p,stop,sizeof(stop)-1))return pump_.Stop()?int(n):0;
    const auto count=std::min(n,512u);if(!count)return 0;
    if(!pump_.TextFragment({reinterpret_cast<const uint8_t*>(p),uint16_t(count)}))return 0;
    text_pending_=count;text_frozen_=p;return 0;
#endif
}
bool BttBulkTransport::Download(const char* boot,uint64_t generation,uint32_t now){
    if(result_==Result::Pending||Transfer().Active()||text_pending_||!generation||!Parse(boot,boot_))return false;
    // A prior successful named COMMIT must not consume this download's Finished.
    commit_={};commit_sent_=commit_ack_=commit_report_saved_=false;binding_.clear();binding_at_=0;
    uploading_=cancel_queued_=false;
    error_.clear();candidate_.reset();bytes_.clear();generation_=generation;offset_=total_=btt_crc_=0;result_=Result::Pending;opening_=true;started_=now;
    if (UsesBinaryUsb()) {
        if (Negotiate(boot, now)) return true;
        Fail("Binary USB boot identity mismatch");
        return false;
    }
#ifndef BROTRACKER_BTX_BINARY_ONLY
    try {
        if(pump_.LinkMode()==Mode::Legacy){nonce_=Fresh();if(!pump_.BeginEntry(nonce_,now)){Fail("Binary entry refused");return false;}
            entry_="BTBULK1 ENTER 1 "+Hex(nonce_)+"\n";entry_at_=0;
            expected_ready_="BTBULK1 READY 1 "+Hex(nonce_)+" "+Hex(boot_)+" 512 4";
        }else if(!Framed()){Fail("Binary link unconfirmed");return false;}
    }catch(const std::exception&){Fail("Host transfer allocation/identity failure");return false;}
    return true;
#else
    return false;
#endif
}
bool BttBulkTransport::Negotiate(const char* boot,uint32_t now){
#ifdef BROTRACKER_BTX_BINARY_ONLY
    (void)now;
    Id expected{};
    return Framed() && Parse(boot,expected) && expected==binary_host_.Boot();
#else
    if (UsesBinaryUsb()) {
        Id expected{};
        return Framed() && Parse(boot, expected) && expected == binary_host_.Boot();
    }
    if(Framed())return true;
    if(pump_.LinkMode()==Mode::AwaitReady || pump_.LinkMode()==Mode::AwaitOk)return !lost_;
    if(pump_.LinkMode()!=Mode::Legacy || !Parse(boot,boot_))return false;
    try {nonce_=Fresh();if(!pump_.BeginEntry(nonce_,now))return false;
        started_=now;entry_="BTBULK1 ENTER 1 "+Hex(nonce_)+"\n";entry_at_=0;
        expected_ready_="BTBULK1 READY 1 "+Hex(nonce_)+" "+Hex(boot_)+" 512 4";return true;
    }catch(const std::exception&){lost_=true;Fail("Host link identity allocation failed");return false;}
#endif
}
bool BttBulkTransport::ProbeModDownload(uint32_t now) {
    return UsesBinaryUsb() && TransferAdmissionIdle() && mod_.Probe(binary_host_,binary_packet_,now);
}
bool BttBulkTransport::DownloadMod(std::string_view path,const std::filesystem::path& root,uint32_t now) {
    if(!UsesBinaryUsb() || !TransferAdmissionIdle())return false;
    try {return mod_.Begin(binary_host_,binary_link_,Fresh(),path,root,now,*this);}
    catch(const std::exception&){return false;}
}
bool BttBulkTransport::Open(const Descriptor& d,bool sender){
    if(mod_.Active())return mod_.Open(d,sender);
    return sender?uploading_ && d.object==(direct_upload_?3:1):!uploading_ && d.object==1;
}
Descriptor BttBulkTransport::Describe()const {
    if(mod_.Active())return mod_.Describe();
    Descriptor d;
    if(uploading_) {
        static constexpr uint8_t path[]="candidate";d.path={path,9};
        if(direct_upload_) {
            d.object=3;d.path={direct_path_.data(),uint16_t(direct_path_.size())};
            if(direct_path_[0]=='T'){d.base_present=direct_base_.status==BroTracker::BttTargetStatus::Valid;
                d.base_length=direct_base_.length;d.base_crc=direct_base_.raw_crc;}
        }
        d.revision=upload_revision_;d.total=upload_length_;d.raw_crc=upload_raw_;d.btt_crc=upload_btt_;
    } else {static constexpr uint8_t path[]="current";d.path={path,7};}
    return d;
}
bool BttBulkTransport::Accepted(const Descriptor& d){
    if(mod_.Active())return mod_.Accepted(d);
    if(uploading_ && direct_upload_) {
        const auto expected=Describe();
        return BroTracker::SameDirectDescriptor(expected,d);
    }
    if(uploading_)return d.object==1 && d.revision==upload_revision_ && d.total==upload_length_ &&
        d.raw_crc==upload_raw_ && d.btt_crc==upload_btt_ && !d.base_present && !d.base_length && !d.base_crc &&
        d.path.size==9 && !std::memcmp(d.path.data,"candidate",9);
    if(d.object!=1 || d.revision!=generation_ || d.total<32 || d.total>1048576 || d.raw_crc ||
       d.base_present || d.base_length || d.base_crc || d.path.size!=7 || std::memcmp(d.path.data,"current",7))return false;
    try {bytes_.resize(d.total);}catch(const std::exception&){Fail("Host BTT allocation failed");return false;}
    total_=d.total;btt_crc_=d.btt_crc;return true;
}
int BttBulkTransport::Sink(uint32_t at,const uint8_t* p,unsigned n){
    if(mod_.Active())return mod_.Sink(at,p,n);
    if(at!=offset_ || at>bytes_.size() || n>bytes_.size()-at || n>512)return -1;
    std::memcpy(bytes_.data()+at,p,n);offset_+=n;return int(n);
}
Outcome BttBulkTransport::Verify(uint32_t total,uint32_t raw){
    if(mod_.Active())return mod_.Verify(total,raw);
    if(total!=total_||offset_!=total_||total_!=bytes_.size()||(Crc(0xffffffffu,bytes_.data(),total_)^0xffffffffu)!=raw)return Outcome::Failed;
    try {
        auto backing=std::make_shared<Ram>(std::move(bytes_));
        auto candidate=std::make_unique<btt::Document>();
        btt::Workspace work;
        if(btt::Validate(std::move(backing),*candidate,work)!=btt::Result::Ok ||
           candidate->whole_crc!=btt_crc_ || candidate->saved_bytes!=total_)return Outcome::Failed;
        candidate_=std::move(candidate);raw_crc_=raw;return Outcome::Ok;
    }catch(const std::exception&){Fail("Host BTT validation allocation failed");return Outcome::Failed;}
}
Outcome BttBulkTransport::Cancel(){
    if(mod_.Active())return mod_.Cancel();
    candidate_.reset();std::vector<uint8_t>{}.swap(bytes_);return Outcome::Ok;
}
void BttBulkTransport::Text(Bytes b){
#ifdef BROTRACKER_BTX_BINARY_ONLY
    (void)b;
#else
    std::string_view line(reinterpret_cast<const char*>(b.data),b.size);BroTracker::BttCommitFacts f;char path[256];bool bound=false;
    if(BroTracker::ParseBttCommit(line,f,path,sizeof(path),bound) && f.id==commit_.id && f.operation==commit_.operation &&
       f.length==commit_.length && f.raw==commit_.raw && f.btt==commit_.btt && commit_path_==path) {
        using S=BroTracker::BttCommitState;
        if(bound && commit_.state==S::Binding){commit_.state=f.state==S::Bound?S::Bound:S::Rejected;}
        if(!bound && commit_sent_ && (commit_.state==S::Pending || commit_.state==S::Unconfirmed)) {
            commit_.state=f.state;commit_.outcome=f.outcome;commit_.artifacts=f.artifacts;
            if(f.state==S::Saved){commit_report_saved_=true;commit_.state=S::Pending;}
            ConfirmCommit();
        }
    }
    Append(reinterpret_cast<const char*>(b.data),b.size);Append("\n",1);
#endif
}
void BttBulkTransport::ConfirmCommit(){
    if(commit_ack_ && commit_report_saved_ && commit_.state==BroTracker::BttCommitState::Pending && commit_.outcome==1 && !(commit_.artifacts&~8u)) {
        commit_.state=BroTracker::BttCommitState::Saved;upload_result_=Result::Saved;upload_snapshot_={};uploading_=false;result_=Result::Idle;
    }
}
void BttBulkTransport::Finished(Outcome result){
    if(mod_.Active()){mod_.Finished(result);return;}
    if(BroTracker::HostDebugLogging())BroTracker::HostLogf(trace_log_,BroTracker::HostLogLevel::Debug,"Trace bulk","RESULT operation=%s outcome=%u commit_id=%u commit_submitted=%u",Hex(Transfer().Operation()).c_str(),unsigned(result),commit_.id,unsigned(commit_sent_));
    if(direct_upload_ && uploading_) {
        upload_result_=result==Outcome::Ok && direct_commit_?Result::Saved:Result::Failed;
        result_=Result::Idle;uploading_=false;upload_snapshot_={};return;
    }
    if(commit_sent_){commit_ack_=result==Outcome::Ok;ConfirmCommit();return;}
    if(uploading_){upload_result_=result_==Result::Failed?Result::Failed:Result::Released;upload_snapshot_={};uploading_=false;result_=Result::Idle;return;}
if(result==Outcome::Ok && candidate_)result_=Result::Ready;else Fail("BTT download cancelled/rejected; prior host work retained");}
void BttBulkTransport::Abandoned(){
    if(mod_.Active()){mod_.Abandoned();return;}
    if(BroTracker::HostDebugLogging())BroTracker::HostLogf(trace_log_,BroTracker::HostLogLevel::Debug,"Trace bulk","abandoned operation=%s commit_id=%u commit_submitted=%u",Hex(Transfer().Operation()).c_str(),commit_.id,unsigned(commit_sent_));
    if(commit_sent_ && commit_.state==BroTracker::BttCommitState::Pending)commit_.state=BroTracker::BttCommitState::Unconfirmed;
    if(uploading_){upload_result_=Result::Failed;upload_snapshot_={};uploading_=false;}
    if(result_==Result::Pending || result_==Result::Verified)Fail("BTT transfer disconnected; prior host work retained");
}
void BttBulkTransport::CancelDownload(){if(result_!=Result::Pending)return;Fail("BTT LOAD cancelled; prior host work retained");if(Transfer().Active())CancelTransfer();else {lost_=true;native_->Close();}}
std::unique_ptr<const btt::Document> BttBulkTransport::TakeVerifiedCandidate(){if(result_!=Result::Ready)return {};result_=Result::Idle;return std::move(candidate_);}

bool BttBulkTransport::Upload(BroTracker::BttWorkingSnapshot snapshot,const char* boot,uint32_t now) {
    if(!upload_cap_ || !snapshot || !snapshot.Revision() || Transfer().Active() || opening_ || text_pending_ || !Parse(boot,boot_))return false;
    const auto& d=snapshot.Document();
    if(!d.backing || d.saved_bytes<32 || d.saved_bytes>1048576 || d.backing->size()!=d.saved_bytes)return false;
    uint8_t block[512];uint32_t crc=0xffffffffu;
    for(uint32_t at=0;at<d.saved_bytes;) {
        const auto n=std::min<uint32_t>(sizeof(block),d.saved_bytes-at);
        if(d.backing->read(at,block,n)!=n)return false;
        crc=Crc(crc,block,n);at+=n;
    }
    if(!Negotiate(boot,now))return false;
    upload_revision_=snapshot.Revision();upload_length_=d.saved_bytes;upload_btt_=d.whole_crc;upload_raw_=crc^0xffffffffu;
    commit_={};commit_sent_=commit_ack_=commit_report_saved_=false;binding_.clear();binding_at_=0;
    direct_upload_=direct_commit_=false;direct_path_.clear();direct_pattern_.clear();
    upload_snapshot_=std::move(snapshot);uploading_=true;cancel_queued_=false;
    error_.clear();result_=upload_result_=Result::Pending;opening_=true;return true;
}
int BttBulkTransport::Source(uint32_t at,uint8_t* out,unsigned n) {
    if(!direct_pattern_.empty()) {
        if(!uploading_ || !n || n>512 || at>direct_pattern_.size() || n>direct_pattern_.size()-at)return -1;
        std::memcpy(out,direct_pattern_.data()+at,n);return int(n);
    }
    const auto& d=upload_snapshot_.Document();
    if(!uploading_ || !d.backing || !n || n>512 || at>upload_length_ || n>upload_length_-at)return -1;
    const auto count=d.backing->read(at,out,n);return count==n?int(n):-1;
}
void BttBulkTransport::ReleaseUpload() {
    BroTracker::DevTraceRequest trace(trace_log_,"ReleaseUpload");trace.Detail("active=%u commit_submitted=%u",unsigned(uploading_),unsigned(commit_sent_));
    if(!uploading_)return;
    if(commit_sent_ || (direct_upload_ && direct_commit_))return; // Irreversible scoped operation: never fake a cancelled write.
    binding_.clear();binding_at_=0;commit_.state=BroTracker::BttCommitState::Idle;
    if(Transfer().Active()){if(!cancel_queued_)cancel_queued_=CancelTransfer();}
    else {opening_=false;upload_snapshot_={};uploading_=false;upload_result_=Result::Released;result_=Result::Idle;}
}
bool BttBulkTransport::CommitUpload(uint32_t id,const char* path,const BroTracker::BttTargetFacts& base,uint32_t now) {
#ifdef BROTRACKER_BTX_BINARY_ONLY
    (void)id;(void)path;(void)base;(void)now;
    return false;
#else
    using S=BroTracker::BttTargetStatus;
    if(UsesBinaryUsb() || !commit_cap_ || !id || !path || !BroTracker::ValidBttTarget(path) || !uploading_ ||
       UploadResult()!=Result::Verified || commit_.state!=BroTracker::BttCommitState::Idle || text_pending_ ||
       (base.status!=S::Absent && base.status!=S::Valid))return false;
    if(base.status==S::Absent?(base.length || base.raw_crc || base.btt_crc):(base.length<32 || base.length>1048576))return false;
    BroTracker::BttCommitFacts f;f.id=id;f.operation=Transfer().Operation();f.length=upload_length_;f.raw=upload_raw_;f.btt=upload_btt_;
    f.present=base.status==S::Valid;f.base_length=base.length;f.base_raw=base.raw_crc;f.base_btt=base.btt_crc;
    char command[640];const auto n=BroTracker::FormatBttBind(f,path,command,sizeof(command));if(!n)return false;
    if(BroTracker::HostDebugLogging())BroTracker::HostLogf(trace_log_,BroTracker::HostLogLevel::Debug,"Trace bulk","BIND prepared %.*s",int(n),command);
    try {std::string next_path(path),next_binding(command,n);commit_path_=std::move(next_path);binding_=std::move(next_binding);}
    catch(const std::bad_alloc&){return false;}
    commit_=f;commit_.state=BroTracker::BttCommitState::Binding;binding_at_=0;commit_started_=now;return true;
#endif
}

bool BttBulkTransport::UploadDirect(BroTracker::BttWorkingSnapshot snapshot,const char* boot,uint32_t now,
    std::vector<uint8_t> destination,const BroTracker::BttTargetFacts& base,std::vector<uint8_t> pattern) {
    if(!direct_cap_ || destination.size()<6 || destination.size()>329)return false;
    if(snapshot) {
        const bool old=upload_cap_;upload_cap_=true;
        const bool ok=Upload(std::move(snapshot),boot,now);upload_cap_=old;
        if(!ok)return false;
    } else {
        if(!UsesBinaryUsb() || destination[0]!='P' || pattern.empty() || pattern.size()>1048576 ||
           Transfer().Active() || opening_ || uploading_ || text_pending_ ||
           upload_revision_==UINT64_MAX || !Negotiate(boot,now))return false;
        ++upload_revision_;
        commit_={};commit_sent_=commit_ack_=commit_report_saved_=false;binding_.clear();binding_at_=0;
        direct_commit_=false;uploading_=true;cancel_queued_=false;
        error_.clear();result_=upload_result_=Result::Pending;opening_=true;
    }
    if(!pattern.empty()) {
        direct_pattern_=std::move(pattern);upload_length_=uint32_t(direct_pattern_.size());upload_btt_=0;
        upload_raw_=Crc(0xffffffffu,direct_pattern_.data(),upload_length_)^0xffffffffu;upload_snapshot_={};
    }
    direct_started_=now;direct_upload_=true;direct_path_=std::move(destination);direct_base_=base;return true;
}
