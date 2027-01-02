#include "bulk.h"
#include "../bringup/mod_source_protocol.h"
#include "../bringup/mod_import_protocol.h"
#include "cobs.h"
#include "bringup/btt_export_protocol.h"
#include <algorithm>
#include <cstring>
#ifndef BROTRACKER_BULK_FLASH
#define BROTRACKER_BULK_FLASH
#endif

namespace BroTracker::Bulk {
namespace {
BROTRACKER_BULK_FLASH bool Zero(const Id& id) {for(auto b:id)if(b)return false;return true;}
BROTRACKER_BULK_FLASH uint32_t Le(const uint8_t* p,unsigned n) {uint32_t v=0;for(unsigned i=0;i<n;++i)v|=uint32_t(p[i])<<(8*i);return v;}
BROTRACKER_BULK_FLASH void Put(uint8_t* p,uint64_t v,unsigned n) {for(unsigned i=0;i<n;++i)p[i]=uint8_t(v>>(8*i));}
BROTRACKER_BULK_FLASH uint8_t Raw(const void* p,unsigned i) {return static_cast<const uint8_t*>(p)[i];}
BROTRACKER_BULK_FLASH uint8_t HeaderByte(const Header& h,unsigned i) {
    if(i==0)return h.version;
    if(i==1)return uint8_t(h.kind);
    if(i<4)return uint8_t(h.flags>>(8*(i-2)));
    if(i<20)return h.link[i-4];
    if(i<36)return h.operation[i-20];
    if(i<40)return uint8_t(h.offset>>(8*(i-36)));
    if(i<44)return uint8_t(h.value>>(8*(i-40)));
    if(i<46)return uint8_t(h.length>>(8*(i-44)));
    return uint8_t(h.reserved>>(8*(i-46)));
}
BROTRACKER_BULK_FLASH uint8_t DescriptorByte(const void* p,unsigned i) {
    const auto& d=*static_cast<const Descriptor*>(p);
    uint64_t v=0;unsigned start=0;
    if(i<2)v=d.object;
    else if(i<4)return 0;
    else if(i<12){v=d.revision;start=4;}
    else if(i<16){v=d.total;start=12;}
    else if(i<20){v=d.raw_crc;start=16;}
    else if(i<24){v=d.btt_crc;start=20;}
    else if(i<28){v=d.base_present;start=24;}
    else if(i<32){v=d.base_length;start=28;}
    else if(i<36){v=d.base_crc;start=32;}
    else if(i<38){v=d.path.size;start=36;}
    else if(i<40)return 0;
    else return d.path.data[i-40];
    return uint8_t(v>>(8*(i-start)));
}
BROTRACKER_BULK_FLASH bool DescriptorValid(const Descriptor& d,bool download_request) {
    if(d.object==ModSource::kObject)return ModSource::DescriptorValid(d,download_request);
    if(d.object==ModImport::kAssetObject)return !download_request && ModImport::AssetDescriptorValid(d);
    // Capability-gated direct BTT sink. Binary envelope metadata fits the same
    // 512-byte OPEN frame; legacy UTF-8 path validation remains unchanged.
    if(d.object==3) {
        if(download_request || !d.revision || d.total<24 || d.total>1048576 || d.base_present>1 ||
           !d.path.data || d.path.size<6 || d.path.size>329)return false;
        const auto selector=d.path.data[0];
        const bool no_base=!d.base_present && !d.base_length && !d.base_crc;
        if(selector=='S')return d.path.size==325u && no_base;
        if(selector=='C')return d.path.size==329u && no_base;
        return
            ((d.path.data[0]=='T' && d.path.size<=251) || (d.path.data[0]=='P' && d.path.size<=261 && !d.base_present && !d.base_length && !d.base_crc)) &&
            d.path.data[d.path.size-1]==0 &&
            !std::memchr(d.path.data+5,0,d.path.size-6);
    }
    if(d.object!=1 && d.object!=2)return false;
    if(d.path.size>245 || (d.path.size && !d.path.data) || d.base_present>1)return false;
    if(d.object==2 && d.path.size)return false;
    if(d.object==1 && !d.path.size)return false;
    // Checked filesystem aliases and destination semantics belong to the adapter.
    unsigned continuation=0;uint32_t value=0,minimum=0;
    for(unsigned i=0;i<d.path.size;++i) {
        const auto b=d.path.data[i];
        if(continuation) {
            if((b&0xc0)!=0x80)return false;
            value=(value<<6)|(b&63);
            if(!--continuation && (value<minimum || value>0x10ffff || (value>=0xd800 && value<=0xdfff)))return false;
        } else if(b<128) {if(b<32 || b==127)return false;}
        else if(b>=0xc2 && b<=0xdf){continuation=1;value=b&31;minimum=128;}
        else if(b>=0xe0 && b<=0xef){continuation=2;value=b&15;minimum=2048;}
        else if(b>=0xf0 && b<=0xf4){continuation=3;value=b&7;minimum=65536;}
        else return false;
    }
    if(continuation)return false;
    const uint32_t limit=d.object==1?1048576u:1052800u;
    return download_request?d.total==0: d.total && d.total<=limit;
}
constexpr uint8_t kEnd=1,kDiscard=2,kBoundary=4,kCancel=8,kCancelSent=16,kHeldFrame=32,kAdapterStepped=64;
constexpr uint8_t kCancelOutstanding=1,kCommitBarrier=2;
}
BROTRACKER_BULK_FLASH uint32_t Crc(uint32_t seed,const uint8_t* p,unsigned n) noexcept {return BttExportCrc(seed,p,n);}
BROTRACKER_BULK_FLASH Payload Payload::Span(Bytes b) {return {b.data,Raw,b.size};}
BROTRACKER_BULK_FLASH Payload DescribePayload(const Descriptor& d) noexcept {return {&d,DescriptorByte,uint16_t(40+d.path.size)};}
BROTRACKER_BULK_FLASH Header ReadHeader(const uint8_t* p) noexcept {
    Header h;h.version=p[0];h.kind=Kind(p[1]);h.flags=uint16_t(Le(p+2,2));
    std::copy_n(p+4,16,h.link.begin());std::copy_n(p+20,16,h.operation.begin());
    h.offset=Le(p+36,4);h.value=Le(p+40,4);h.length=uint16_t(Le(p+44,2));h.reserved=uint16_t(Le(p+46,2));return h;
}
BROTRACKER_BULK_FLASH unsigned Encode(const Header& original,Payload p,uint8_t* out,unsigned capacity) noexcept {
    if(p.size>512 || (p.size && (!p.context || !p.byte)) || !out || capacity<2)return 0;
    Header h=original;h.length=p.size;
    if(h.version!=1 || uint8_t(h.kind)<1 || uint8_t(h.kind)>18 || h.reserved || h.flags>1)return 0;
    Cobs::Writer writer(out,capacity);uint32_t crc=0xffffffffu;
    for(unsigned i=0;i<48u+p.size;++i) {
        const uint8_t b=i<48?HeaderByte(h,i):p.byte(p.context,i-48);
        crc=Crc(crc,&b,1);if(!writer.Put(b))return 0;
    }
    crc^=0xffffffffu;
    for(unsigned i=0;i<4;++i)if(!writer.Put(uint8_t(crc>>(8*i))))return 0;
    return writer.Finish();
}
BROTRACKER_BULK_FLASH void Decoder::Reset() noexcept {*this=Decoder{};}
BROTRACKER_BULK_FLASH Decoder::Event Decoder::Feed(uint8_t b,uint8_t* raw) noexcept {
    if(!b) {
        if(!started && !dropping){Reset();return Event::Empty;}
        bool valid=!dropping && !remaining && used>=52;
        if(valid) {
            const auto h=ReadHeader(raw);
            valid=h.version==1 && uint8_t(h.kind)>=1 && uint8_t(h.kind)<=18 && h.flags<=1 && !h.reserved &&
                h.length<=512 && used==52+h.length && (crc^0xffffffffu)==Le(raw+used-4,4);
        }
        Reset();return valid?Event::Frame:Event::Invalid;
    }
    if(++encoded>567){dropping=1;return Event::More;}
    if(dropping)return Event::More;
    const auto append=[&](uint8_t value) {
        if(used>=564){dropping=1;return;}
        raw[used]=value;
        if(used<48 || used<48+Le(raw+44,2))crc=Crc(crc,&value,1);
        ++used;
    };
    Cobs::FeedNonzero(b,remaining,zero,started,append);
    return Event::More;
}
BROTRACKER_BULK_FLASH bool ParseDescriptor(Bytes bytes,Descriptor& d) noexcept {
    if(bytes.size<40 || !bytes.data)return false;
    const auto* p=bytes.data;const auto n=Le(p+36,2);
    const auto object=uint16_t(Le(p,2));
    const auto max_selector=object==3?329u:object==ModSource::kObject?ModSource::kMaxSelectorBytes:
        object==ModImport::kAssetObject?ModImport::kSelectorBytes:245u;
    if(n>max_selector || bytes.size!=40+n || Le(p+2,2) || Le(p+38,2))return false;
    Descriptor candidate;candidate.object=object;
    candidate.revision=uint64_t(Le(p+4,4))|(uint64_t(Le(p+8,4))<<32);
    candidate.total=Le(p+12,4);candidate.raw_crc=Le(p+16,4);candidate.btt_crc=Le(p+20,4);
    candidate.base_present=Le(p+24,4);candidate.base_length=Le(p+28,4);candidate.base_crc=Le(p+32,4);
    candidate.path={p+40,uint16_t(n)};d=candidate;return true;
}
BROTRACKER_BULK_FLASH Pump::Pump(Role role,Buffers& buffers,TextStorage& text) noexcept:Pump(role,buffers,text.bytes){}
bool Pump::BindBinary(const Id& boot,uint16_t quantum) noexcept {
    if(text_ || mode_!=Mode::Legacy || Zero(boot) || !quantum || quantum>kPayload)return false;
    link_=boot;quantum_=quantum;mode_=Mode::Framed;return true;
}
BROTRACKER_BULK_FLASH bool Pump::Sender()const noexcept {return (role_==Role::Host)==(direction_==1);}
inline unsigned Pump::DataQuantum() const noexcept {
#ifdef BROTRACKER_BULK_LEGACY_ONLY
    return kPayload;
#else
    return quantum_;
#endif
}
BROTRACKER_BULK_FLASH void Pump::Progress(uint32_t now) noexcept {at_=progress_=now;}
BROTRACKER_BULK_FLASH bool Pump::Queue(Kind kind,const Id& id,uint16_t direction,uint32_t offset,uint32_t value,Bytes body) {
    if(control_count_==2 || body.size>80)return false;
    const auto index=(control_head_+control_count_)%2;auto& c=controls_[index];c=Control{};
    c.header.kind=kind;c.header.link=link_;c.header.operation=id;c.header.flags=direction;
    c.header.offset=offset;c.header.value=value;c.header.length=body.size;
    if(body.size)std::copy_n(body.data,body.size,c.body.begin());
    // Locally requested priority commands overtake an unstarted ordinary result.
    if(control_count_ && (kind==Kind::Stop || kind==Kind::Cancel))std::swap(controls_[control_head_],c);
    ++control_count_;return true;
}
BROTRACKER_BULK_FLASH bool Pump::Status(Kind kind,const Id& id,uint16_t direction,uint32_t value) {
    if(!Queue(kind,id,direction,0,value))return false;
    auto& c=controls_[(control_head_+control_count_-1)%2];c.header.length=32;
    Put(c.body.data(),accepted_,4);Put(c.body.data()+4,staged_,4);Put(c.body.data()+8,total_,4);
    Put(c.body.data()+12,raw_,4);Put(c.body.data()+16,phase_==Phase::Retained?32:0,4);
    Put(c.body.data()+20,object_,2);
    Put(c.body.data()+24,revision_,8);
    // No RX path is retained; simulated status reports an empty optional path.
    return true;
}
BROTRACKER_BULK_FLASH void Pump::Fail(Fault f,uint32_t now) {
    if(Active()) {
        phase_=Phase::Retained;
        failure_=f;
    }
    Status(Kind::Error,id_,direction_,uint32_t(f));at_=now;
}
BROTRACKER_BULK_FLASH bool Pump::BeginEntry(const Id& nonce,uint32_t now) noexcept {
    if(role_!=Role::Host || mode_!=Mode::Legacy || Zero(nonce) || nonce==link_)return false;
    link_=nonce;mode_=Mode::AwaitReady;at_=now;return true;
}
BROTRACKER_BULK_FLASH bool Pump::Ready(const Id& nonce,const Id& boot,uint32_t now,bool drained) {
    if(mode_!=Mode::AwaitReady || nonce!=link_ || Zero(boot) || !drained || uint32_t(now-at_)>=2000)return false;
    boot_=boot;mode_=Mode::AwaitOk;at_=now;return Queue(Kind::LinkAck,{},0);
}
BROTRACKER_BULK_FLASH bool Pump::Enter(const Id& nonce,const Id& boot,uint32_t now,bool settled,bool drained) noexcept {
    if(role_!=Role::Device || mode_!=Mode::Legacy || Zero(nonce) || nonce==link_ || Zero(boot) || !settled || !drained)return false;
    link_=nonce;boot_=boot;mode_=Mode::AwaitAck;at_=now;return true;
}
BROTRACKER_BULK_FLASH void Pump::Disconnect(Endpoint& endpoint) {
    if(Active())endpoint.Abandoned();
    mode_=Mode::Lost;phase_=Phase::Idle;
    decoder_.Reset();tx_size_=tx_at_=control_count_=count_=partial_=text_used_=0;flags_=recovery_=0;
    text_resume_=0;text_pause_=0;
    id_={};sent_=accepted_=staged_=grant_=peer_accepted_=peer_staged_=peer_grant_=0;
}
BROTRACKER_BULK_FLASH bool Pump::Reset(bool observed,Endpoint& endpoint) {
    if(!observed)return false;
    Disconnect(endpoint);mode_=Mode::Legacy;id_={};return true;
}
BROTRACKER_BULK_FLASH bool Pump::Open(const Id& id,Direction direction,const Descriptor& requested,Endpoint& endpoint,uint32_t now) {
    if(role_!=Role::Host || mode_!=Mode::Framed || Active() || control_count_ || tx_size_ || Zero(id) ||
       uint16_t(direction)>1 ||
       (requested.object==ModSource::kObject && direction!=Direction::Download) ||
       (requested.object==ModImport::kAssetObject && text_) ||
       !DescriptorValid(requested,direction==Direction::Download))return false;
    if(!endpoint.Open(requested,direction==Direction::Upload))return false;
    id_=id;direction_=uint16_t(direction);object_=requested.object;revision_=requested.revision;
    total_=requested.total;raw_=requested.raw_crc;
    sent_=accepted_=staged_=grant_=peer_accepted_=peer_staged_=peer_grant_=0;
    rolling_=0xffffffffu;partial_=count_=head_=0;flags_&=kDiscard|kBoundary;
    recovery_=0;failure_={};phase_=Phase::Opening;Progress(now);window_at_=keepalive_=now;window_staged_=0;
    return Queue(Kind::Open,id_,direction_);
}
BROTRACKER_BULK_FLASH bool Pump::Stop() {
    if(mode_!=Mode::Framed || !text_)return false;
    if(!Queue(Kind::Stop,{},0))return false;
    flags_|=kBoundary;return true;
}
BROTRACKER_BULK_FLASH bool Pump::Cancel() {
    if(mode_!=Mode::Framed || !Active() || (recovery_&kCommitBarrier) || phase_==Phase::Committing || phase_==Phase::AwaitResult)return false;
    if(!Queue(Kind::Cancel,id_,direction_))return false;
    flags_|=kCancelSent;if(text_)flags_|=kBoundary;return true;
}
BROTRACKER_BULK_FLASH bool Pump::Commit() {
    if(role_!=Role::Host || mode_!=Mode::Framed || phase_!=Phase::Verified || !Sender() ||
       (flags_&(kCancel|kCancelSent)) || (recovery_&kCancelOutstanding))return false;
    if(!Queue(Kind::Commit,id_,direction_))return false;
    recovery_|=kCommitBarrier;phase_=Phase::AwaitResult;return true;
}
BROTRACKER_BULK_FLASH bool Pump::TextFragment(Bytes bytes) {
    if(!text_ || mode_!=Mode::Framed || tx_size_ || control_count_ || (flags_&kBoundary) || bytes.size>512)return false;
    Header h;h.kind=Kind::Text;h.link=link_;
    tx_size_=uint16_t(Encode(h,Payload::Span(bytes),buffers_->tx.data(),576));tx_at_=0;tx_kind_=Kind::Text;
    return tx_size_!=0;
}
BROTRACKER_BULK_FLASH void Pump::DropText() noexcept {text_used_=0;flags_|=kDiscard;}
BROTRACKER_BULK_FLASH void Pump::Text(Bytes bytes,Endpoint& endpoint,unsigned base) {
#if defined(BROTRACKER_BTX_BINARY_ONLY) || defined(BROTRACKER_BTT_STOPPED_LOAD)
    (void)bytes;(void)endpoint;(void)base;
#else
    text_resume_=0;
    for(unsigned i=0;i<bytes.size;++i) {
        const auto b=bytes.data[i];
        if(flags_&kDiscard){if(b=='\n')flags_&=uint8_t(~kDiscard);continue;}
        if(b=='\n') {
            if(text_used_ && text_[text_used_-1]=='\r')--text_used_;
            text_[text_used_]=0;
            if(std::strcmp(reinterpret_cast<const char*>(text_),"BTTEST1 STOP"))endpoint.Text({text_,text_used_});
            text_used_=0;
            if(endpoint.DeferredText()){text_pause_=1;if(i+1<bytes.size)text_resume_=uint16_t(base+i+2);return;}
        } else if(!b || text_used_==text_capacity_-1)DropText();
        else text_[text_used_++]=b;
    }
#endif
}
BROTRACKER_BULK_FLASH void Pump::Dispatch(const Header& h,Bytes body,Endpoint& endpoint,uint32_t now) {
    if(h.link!=link_)return; // Stale link cannot disturb a current operation.
    if(mode_==Mode::AwaitAck) {
        if(h.kind==Kind::LinkAck && Zero(h.operation) && !h.flags && !h.offset && !h.value && !body.size)
            Queue(Kind::LinkOk,{},0);
        return;
    }
    if(mode_==Mode::AwaitOk) {
        if(h.kind==Kind::LinkOk && Zero(h.operation) && !h.flags && !h.offset && !h.value && !body.size){mode_=Mode::Framed;at_=now;}
        return;
    }
    if(mode_!=Mode::Framed)return;
    if(h.kind==Kind::Stop) {
        if(Zero(h.operation) && !h.flags && !h.offset && !h.value && !body.size){DropText();endpoint.Stop();}
        return;
    }
    if(h.kind==Kind::Text) {
        if(text_ && Zero(h.operation) && !h.flags && !h.offset && !h.value)Text(body,endpoint);
        return;
    }
    if(h.kind==Kind::Open) {
        Descriptor requested;
        if(role_!=Role::Device || Zero(h.operation) || h.offset || h.value || !ParseDescriptor(body,requested) ||
           (requested.object==ModSource::kObject && h.flags) ||
           (requested.object==ModImport::kAssetObject && text_) ||
           !DescriptorValid(requested,h.flags==0))return;
        if(Active() || tx_size_ || control_count_) {
            // Only response storage changes. No adapter call, active rebind,
            // credit, DATA slot, TX suffix or progress-deadline mutation.
            if(Status(Kind::Status,h.operation,h.flags,9)) {
                auto& c=controls_[(control_head_+control_count_-1)%2];
                c.body.fill(0);Put(c.body.data()+8,requested.total,4);Put(c.body.data()+12,requested.raw_crc,4);
                Put(c.body.data()+20,requested.object,2);Put(c.body.data()+24,requested.revision,8);
            } else flags_|=kHeldFrame; // Retain this request in the RX workspace.
            return;
        }
        // A reply must have bounded space before an adapter acquires resources.
        if(control_count_ || tx_size_)return;
        if(flags_&kAdapterStepped){flags_|=kHeldFrame;return;}
        flags_|=kAdapterStepped;
        if(!endpoint.Open(requested,h.flags==0)) {Status(Kind::Error,h.operation,h.flags,uint32_t(endpoint.OpenFailure()));return;}
        const auto actual=endpoint.Describe();
        if(!DescriptorValid(actual,false) || actual.object!=requested.object ||
           (h.flags && (actual.total!=requested.total || actual.raw_crc!=requested.raw_crc || actual.revision!=requested.revision))) {
            endpoint.Abandoned();Status(Kind::Error,h.operation,h.flags,uint32_t(Fault::Bounds));return;
        }
        id_=h.operation;direction_=h.flags;object_=actual.object;revision_=actual.revision;
        total_=actual.total;raw_=actual.raw_crc;
        sent_=accepted_=staged_=peer_accepted_=peer_staged_=peer_grant_=0;
        grant_=Sender()?0:std::min<uint32_t>(total_,4u*DataQuantum());rolling_=0xffffffffu;partial_=head_=count_=0;
        flags_&=kDiscard|kBoundary|kAdapterStepped;recovery_=0;failure_={};phase_=Sender()?Phase::Sending:Phase::Receiving;
        Progress(now);window_at_=keepalive_=now;window_staged_=0;
        Queue(Kind::Accept,id_,direction_,0,grant_);return;
    }
    if(h.kind==Kind::Query) {
        if(h.offset || h.value || body.size)return;
        if(Zero(h.operation)) {
            if(Active() && !Status(Kind::Status,id_,direction_,phase_==Phase::Retained?7:3))return;
            Queue(Kind::Status,{},0,0,0); // Discovery terminator; no durable store here.
        } else Status(Kind::Status,h.operation,h.flags,Active() && h.operation==id_?3:8);
        return;
    }
    if(!Active() || h.operation!=id_ || h.flags!=direction_)return;
    if(h.kind==Kind::Cancel) {
        if(h.offset || h.value || body.size)return;
        DropText();
        if((recovery_&kCommitBarrier) || phase_==Phase::Committing || phase_==Phase::AwaitResult){Status(Kind::Status,id_,direction_,4);return;}
        flags_|=kCancel;CancelStep(endpoint,now);return;
    }
    if(h.kind==Kind::Cancelled) {
        if(h.offset || h.value || body.size || !(flags_&kCancelSent) ||
           !(recovery_&kCancelOutstanding) || (recovery_&kCommitBarrier) ||
           phase_==Phase::Committing || phase_==Phase::AwaitResult)return;
        recovery_&=uint8_t(~kCancelOutstanding);flags_&=uint8_t(~kCancelSent);
        phase_=Phase::Idle;count_=partial_=0;endpoint.Finished(Outcome::Failed);return;
    }
    if(h.kind==Kind::Accept) {
        Descriptor actual;
        if(role_!=Role::Host || phase_!=Phase::Opening || h.offset || !ParseDescriptor(body,actual) ||
           !DescriptorValid(actual,false) || actual.object!=object_ ||
           (Sender() && (actual.total!=total_ || actual.raw_crc!=raw_ || actual.revision!=revision_)) ||
           h.value!=(Sender()?std::min<uint32_t>(actual.total,4u*DataQuantum()):0u)) {Fail(Fault::Protocol,now);return;}
        if(flags_&kAdapterStepped){flags_|=kHeldFrame;return;}
        flags_|=kAdapterStepped;
        if(!endpoint.Accepted(actual)){Fail(Fault::Conflict,now);return;}
        total_=actual.total;raw_=actual.raw_crc;revision_=actual.revision;peer_grant_=h.value;
        phase_=Sender()?Phase::Sending:Phase::Receiving;grant_=Sender()?0:std::min<uint32_t>(total_,4u*DataQuantum());
        if(!Sender()){uint8_t staged[4]{};Queue(Kind::Window,id_,direction_,0,grant_,{staged,4});}
        Progress(now);return;
    }
    if(h.kind==Kind::Data) {
        if(flags_&(kCancel|kCancelSent))return; // Already in-flight bytes cannot revive cancellation.
        if(Sender() || phase_!=Phase::Receiving || (flags_&kEnd) || h.value || h.offset!=accepted_ ||
           h.offset>=total_ || body.size!=std::min<uint32_t>(DataQuantum(),total_-accepted_) || accepted_>grant_ ||
           body.size>grant_-accepted_ || count_==4) {Fail(Fault::Bounds,now);return;}
        std::copy_n(body.data,body.size,buffers_->slots[(head_+count_)%4].begin());
        ++count_;accepted_+=body.size;rolling_=Crc(rolling_,body.data,body.size);Progress(now);return;
    }
    if(h.kind==Kind::Window) {
        if(!Sender() || body.size!=4) {Fail(Fault::Protocol,now);return;}
        const auto staged=Le(body.data,4);
        if(h.offset>sent_ || staged>h.offset || h.value<h.offset || h.value>total_ || h.value-staged>4u*DataQuantum()) {Fail(Fault::Bounds,now);return;}
        if(phase_==Phase::Verified || phase_==Phase::AwaitResult)return;
        if(phase_!=Phase::Sending && phase_!=Phase::AwaitVerified){Fail(Fault::Protocol,now);return;}
        if(h.offset<=peer_accepted_ && staged<=peer_staged_ && h.value<=peer_grant_)return;
        if(h.offset<peer_accepted_ || staged<peer_staged_ || h.value<peer_grant_){Fail(Fault::Bounds,now);return;}
        peer_accepted_=h.offset;peer_staged_=staged;peer_grant_=h.value;Progress(now);return;
    }
    if(h.kind==Kind::End || h.kind==Kind::Verified) {
        if(h.offset || h.value || body.size!=8 || Le(body.data,4)!=total_ || Le(body.data+4,4)!=(rolling_^0xffffffffu)) {Fail(Fault::Crc,now);return;}
        if(h.kind==Kind::End) {
            if(Sender() || phase_!=Phase::Receiving || accepted_!=total_ || (flags_&kEnd) ||
               (direction_ && Le(body.data+4,4)!=raw_)){Fail(Fault::Protocol,now);return;}
            raw_=Le(body.data+4,4);flags_|=kEnd;Progress(now);
        } else {
            if(!Sender() || phase_!=Phase::AwaitVerified){Fail(Fault::Protocol,now);return;}
            phase_=direction_?Phase::Verified:Phase::Idle;Progress(now);
            if(!direction_)endpoint.Finished(Outcome::Ok);
        }
        return;
    }
    if(h.kind==Kind::Commit) {
        if(h.offset || h.value || body.size || role_!=Role::Device || direction_!=1 || Sender() || phase_!=Phase::Verified ||
           (flags_&(kCancel|kCancelSent)) || (recovery_&kCancelOutstanding)) {
            Status(Kind::Status,id_,direction_,phase_==Phase::Committing?4:7);return;
        }
        // A VERIFIED-only receiver never crosses the commit barrier. Keep CANCEL legal.
        if(!endpoint.CommitSupported()){Status(Kind::Error,id_,direction_,uint32_t(Fault::Unsupported));return;}
        recovery_|=kCommitBarrier;phase_=Phase::Committing;Progress(now);return;
    }
    if(h.kind==Kind::Status || h.kind==Kind::Error || h.kind==Kind::Result) {
        if(h.offset || body.size<32 || body.size!=32+Le(body.data+22,2) || Le(body.data+22,2)>245 ||
           (h.kind!=Kind::Result && Le(body.data+16,4)>63) || Le(body.data+20,2)>ModImport::kAssetObject ||
           Le(body.data+4,4)>Le(body.data,4) || Le(body.data,4)>Le(body.data+8,4))return;
        if((h.kind==Kind::Status && h.value>9) || (h.kind==Kind::Error && (h.value<1 || h.value>9)))return;
        // A refused import OPEN has no device transfer to cancel.
        if((object_==ModSource::kObject || object_==ModImport::kAssetObject) && phase_==Phase::Opening &&
           (h.kind==Kind::Error || (h.kind==Kind::Status && h.value==9))) {
            phase_=Phase::Idle;
            endpoint.Finished(Outcome::Failed);
            return;
        }
        if(h.kind==Kind::Status)return; // Busy/QUERY cannot fail or rebind active work.
        if(h.kind==Kind::Error){recovery_|=kPeerError;phase_=Phase::Retained;return;}
        if(h.value!=5 || phase_!=Phase::AwaitResult || Le(body.data+8,4)!=total_ || Le(body.data+12,4)!=raw_ ||
           Le(body.data,4)!=total_ || Le(body.data+4,4)!=total_ || Le(body.data+20,2)!=object_ ||
           (uint64_t(Le(body.data+24,4))|(uint64_t(Le(body.data+28,4))<<32))!=revision_)return;
        if(Le(body.data+16,4)&~kSuccessfulResultArtifactMask){phase_=Phase::Retained;return;}
        phase_=Phase::Idle;Progress(now);endpoint.Finished(Outcome::Ok);return;
    }
    if(h.kind==Kind::Keepalive) {
        if(body.size || h.offset>total_ || h.value<1 || h.value>9)return;
        at_=now;return; // Not progress_; cannot extend the stall deadline.
    }
    Fail(Fault::Protocol,now);
}
BROTRACKER_BULK_FLASH void Pump::CancelStep(Endpoint& endpoint,uint32_t now) {
    if(control_count_==2 || (flags_&kAdapterStepped))return;
    flags_|=kAdapterStepped;
    const auto result=endpoint.Cancel();
    if(result==Outcome::Pending)return;
    flags_&=uint8_t(~kCancel);
    if(result==Outcome::Failed){Fail(Fault::Io,now);return;}
    Queue(Kind::Cancelled,id_,direction_);phase_=Phase::Idle;count_=partial_=0;
}
BROTRACKER_BULK_FLASH void Pump::Backend(Endpoint& endpoint,uint32_t now) {
    if(flags_&kCancel){CancelStep(endpoint,now);return;}
    if((flags_&kCancelSent) || (flags_&kAdapterStepped))return;
    // Control/frame-boundary work wins before starting another source/sink step.
    if(control_count_ || (flags_&kBoundary))return;
    if(phase_==Phase::Receiving && count_) {
        const auto start=staged_-partial_;const auto length=std::min<uint32_t>(DataQuantum(),total_-start);
        flags_|=kAdapterStepped;
        const auto n=endpoint.Sink(staged_,buffers_->slots[head_].data()+partial_,length-partial_);
        if(n<0 || unsigned(n)>length-partial_){Fail(Fault::Io,now);return;}
        if(n) {staged_+=unsigned(n);partial_+=uint16_t(n);Progress(now);}
        if(partial_==length){partial_=0;--count_;head_=(head_+1)%4;grant_=std::min<uint32_t>(total_,staged_+4u*DataQuantum());}
    } else if(phase_==Phase::Sending && !tx_size_ && sent_<total_ && sent_<peer_grant_) {
        const auto target=std::min<uint32_t>(DataQuantum(),total_-sent_);
        if(target>peer_grant_-sent_)return;
        if(partial_==target)return; // Filled on an earlier over-budget source turn; Build owns it now.
        flags_|=kAdapterStepped;
        const auto n=endpoint.Source(sent_+partial_,buffers_->slots[0].data()+partial_,target-partial_);
        if(n<0 || unsigned(n)>target-partial_){Fail(Fault::Io,now);return;}
        if(n){rolling_=Crc(rolling_,buffers_->slots[0].data()+partial_,unsigned(n));partial_+=uint16_t(n);Progress(now);}
    }
    if(phase_==Phase::Receiving && (flags_&kEnd) && staged_==total_ && !count_){phase_=Phase::Verifying;Progress(now);}
    if(flags_&kAdapterStepped)return; // Yield after the final Sink; verification gets a fresh Tick.
    if(phase_==Phase::Verifying && control_count_<2) {
        flags_|=kAdapterStepped;
        const auto result=endpoint.Verify(total_,raw_);
        if(result==Outcome::Pending)return;
        if(result==Outcome::Failed){Fail(Fault::Crc,now);return;}
        uint8_t end[8];Put(end,total_,4);Put(end+4,raw_,4);
        Queue(Kind::Verified,id_,direction_,0,0,{end,8});phase_=Phase::Verified;Progress(now);
    } else if(phase_==Phase::Committing && control_count_<2) {
        flags_|=kAdapterStepped;
        const auto result=endpoint.Commit();
        if(result==Outcome::Pending)return;
        if(result==Outcome::Failed){Fail(Fault::Io,now);return;}
        Status(Kind::Result,id_,direction_,5);phase_=Phase::AwaitResult;Progress(now);
    }
}
BROTRACKER_BULK_FLASH void Pump::Build(Endpoint& endpoint,uint32_t now,Framing* framing) {
    if(tx_size_)return;
    if(framing) {
        const auto size=framing->Priority(buffers_->tx.data(),576);
        if(size){tx_kind_=Kind::Stop;tx_size_=uint16_t(size);tx_at_=0;return;}
    }
    const auto encode=[&](const Header& header,Payload payload) {
        return framing?framing->EncodeFrame(header,payload,buffers_->tx.data(),576):
            Encode(header,payload,buffers_->tx.data(),576);
    };
    Header h;h.link=link_;h.operation=id_;h.flags=direction_;
    if(control_count_) {
        const auto& c=controls_[control_head_];h=c.header;tx_kind_=h.kind;
        if(h.kind==Kind::Open || h.kind==Kind::Accept) {
            const auto descriptor=endpoint.Describe();
            tx_size_=uint16_t(encode(h,DescribePayload(descriptor)));
        } else if(h.kind==Kind::LinkAck) {
            buffers_->tx[0]=0;
            tx_size_=uint16_t(1+Encode(h,Payload{},buffers_->tx.data()+1,575));
        } else tx_size_=uint16_t(encode(h,Payload::Span({c.body.data(),h.length})));
        --control_count_;control_head_=(control_head_+1)%2;
    } else if(mode_!=Mode::Framed)return;
    else if(flags_&kBoundary) {
        static constexpr uint8_t lf='\n';h.kind=Kind::Text;h.operation={};h.flags=0;
        tx_size_=uint16_t(encode(h,Payload::Span({&lf,1})));tx_kind_=Kind::Text;flags_&=uint8_t(~kBoundary);
    } else if(flags_&kCancelSent)return;
    else if(!Sender() && phase_==Phase::Receiving &&
              (accepted_>peer_accepted_ || staged_>window_staged_) &&
              (staged_-window_staged_>=1024 || uint32_t(now-window_at_)>=2 || accepted_==total_)) {
        uint8_t stage[4];Put(stage,staged_,4);h.kind=Kind::Window;h.offset=accepted_;h.value=grant_;
        tx_size_=uint16_t(encode(h,Payload::Span({stage,4})));tx_kind_=Kind::Window;
        peer_accepted_=accepted_;window_staged_=staged_;window_at_=now;
    } else if(phase_==Phase::Sending && partial_==std::min<uint32_t>(DataQuantum(),total_-sent_) && sent_<total_ && sent_+partial_<=peer_grant_) {
        h.kind=Kind::Data;h.offset=sent_;tx_data_=partial_;
        tx_size_=uint16_t(encode(h,Payload::Span({buffers_->slots[0].data(),partial_})));tx_kind_=Kind::Data;
    } else if(phase_==Phase::Sending && sent_==total_) {
        uint8_t end[8];Put(end,total_,4);Put(end+4,rolling_^0xffffffffu,4);h.kind=Kind::End;
        tx_size_=uint16_t(encode(h,Payload::Span({end,8})));tx_kind_=Kind::End;
    } else if((phase_==Phase::Verifying || phase_==Phase::Committing || (flags_&kCancel)) && uint32_t(now-keepalive_)>=1000) {
        h.kind=Kind::Keepalive;h.offset=staged_;h.value=phase_==Phase::Verifying?2:phase_==Phase::Committing?4:1;
        tx_size_=uint16_t(encode(h,Payload{}));tx_kind_=Kind::Keepalive;keepalive_=at_=now;
    }
    tx_at_=0;
}
BROTRACKER_BULK_FLASH void Pump::Transmitted(Endpoint& endpoint,uint32_t now) {
    if(tx_kind_==Kind::LinkOk){mode_=Mode::Framed;at_=now;}
    if(tx_kind_==Kind::Data){sent_+=tx_data_;partial_=tx_data_=0;Progress(now);}
    if(tx_kind_==Kind::End && phase_==Phase::Sending){phase_=Phase::AwaitVerified;Progress(now);}
    if(tx_kind_==Kind::Commit && phase_==Phase::AwaitResult)Progress(now);
    if(tx_kind_==Kind::Cancel && (flags_&kCancelSent) && !(recovery_&kCommitBarrier))recovery_|=kCancelOutstanding;
    if(tx_kind_==Kind::Verified && direction_==0){phase_=Phase::Idle;endpoint.Finished(Outcome::Ok);}
    if(tx_kind_==Kind::Result && phase_==Phase::AwaitResult){phase_=Phase::Idle;endpoint.Finished(Outcome::Ok);}
    tx_size_=tx_at_=0;
}
BROTRACKER_BULK_FLASH void Pump::Tick(Transport& transport,Endpoint& endpoint,Clock& clock,uint32_t now,Budget budget,Framing* framing) {
#ifdef BROTRACKER_BULK_LEGACY_ONLY
    framing=nullptr;
#endif
    if(bool(framing)==bool(text_) || mode_==Mode::Legacy || mode_==Mode::Lost)return;
    budget.wire=std::min<unsigned>(budget.wire,1024u);budget.micros=std::min<uint32_t>(budget.micros,100u);
    flags_&=uint8_t(~(kAdapterStepped|kWriteProgress));
    if(mode_!=Mode::Framed && uint32_t(now-at_)>=2000){Disconnect(endpoint);return;}
    if(Active() && phase_!=Phase::Retained &&
       (uint32_t(now-at_)>=15000 || uint32_t(now-progress_)>=60000))Fail(Fault::Timeout,now);
    const auto start=clock.Micros();unsigned used=0;bool drained=false;
    const auto room=[&](unsigned wire,uint32_t micros){return used<wire && uint32_t(clock.Micros()-start)<micros;};
    // Reserve TX service for a pending binary STOP or its partial result.
    // A continuously readable link could otherwise exhaust each RX turn.
    const bool priority=framing && (framing->PriorityPending() || (tx_size_ && tx_kind_==Kind::Stop));
    const auto rx_wire=priority?budget.wire-budget.wire/2:budget.wire;
    const auto rx_micros=priority?budget.micros-budget.micros/2:budget.micros;
    const auto dispatch=[&]() {
        if(framing) {
            Header header;Bytes body;
            if(framing->Received(header,body))Dispatch(header,body,endpoint,now);
        } else {
            const auto header=ReadHeader(buffers_->rx.data());
            Dispatch(header,{buffers_->rx.data()+48,header.length},endpoint,now);
        }
    };
    if((flags_&kHeldFrame) && control_count_<2) {
        flags_&=uint8_t(~kHeldFrame);dispatch();
    }
    text_pause_=0;
    if(text_resume_){const auto h=ReadHeader(buffers_->rx.data());unsigned at=text_resume_-1;Text({buffers_->rx.data()+48+at,uint16_t(h.length-at)},endpoint,at);}
    while(!text_pause_ && !(flags_&kHeldFrame) && (!framing || !framing->InputPaused()) &&
          room(rx_wire,rx_micros)) {
        uint8_t byte;const auto n=transport.Read(&byte,1);
        if(n<0 || n>1){Disconnect(endpoint);return;}
        if(!n){drained=true;break;}++used;
        const auto event=framing?framing->Feed(byte,buffers_->rx.data()):decoder_.Feed(byte,buffers_->rx.data());
        if(event==Decoder::Event::Frame)dispatch(); else if(event==Decoder::Event::Invalid && mode_==Mode::Framed){DropText();Fail(Fault::Protocol,now);}
    }
    if(!room(budget.wire,budget.micros))return;
    if(drained || (framing && framing->InputPaused()))Backend(endpoint,now); // One shared adapter work-step budget, including dispatch-time admission/cancel.
    if(!room(budget.wire,budget.micros))return;
    Build(endpoint,now,framing);
    if(tx_size_ && room(budget.wire,budget.micros)) {
        const auto count=std::min<unsigned>(tx_size_-tx_at_,budget.wire-used);
        const auto n=transport.Write(buffers_->tx.data()+tx_at_,count);
        if(n<0 || unsigned(n)>count){Disconnect(endpoint);return;}
        if(n){flags_|=kWriteProgress;tx_at_+=uint16_t(n);if(tx_at_==tx_size_)Transmitted(endpoint,now);}
    }
}
}
