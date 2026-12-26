#pragma once
#include "bulk/bulk.h"
#include "midi_note_delay_protocol.h"
#include "instrument_identity.h"
#include "wav_audition_protocol.h"
#include <cstring>
#include <cstdio>
namespace BroTracker {
// Actual production serial owner, also compiled by focused native tests.
// Bounded BTT download/private upload endpoints, sharing the same pump. Named
// commit is independently gated by an explicit verified-candidate binding.
class ProductionBulkLink final:public Bulk::Endpoint {
public:
    struct Routing {
        virtual ~Routing()=default;
        virtual bool CommandRoom()const=0;
        virtual void Command(Bulk::Bytes)=0;
        virtual void Stop()=0;
        virtual void CancelAudition(uint32_t)=0;
        virtual void Reply(const char*)=0;
        // False means no bounded reply ownership: poison the link, never drop a command silently.
        virtual bool Reject(Bulk::Bytes line,const char* reason) {
            char reply[128];ProductionBulkLink::Rejection(line,reason,reply,sizeof(reply));Reply(reply);return true;
        }
        virtual void Trace(const char*,Bulk::Bytes) {}

    };
private:
    Bulk::Buffers& buffers_;Routing& route_;
    Bulk::Pump pump_;
    Bulk::Endpoint* download_;
    Bulk::Endpoint* upload_;
    Bulk::Endpoint* active_=nullptr;
    uint32_t generation_=0,entry_at_=0,audition_cancel_=0;
    uint16_t ready_size_=0,ready_at_=0,command_size_=0;
    bool connected_=false,command_=false,stop_=false,deferred_=false,rejection_failed_=false;
    std::array<uint8_t,640> command_bytes_{}; // One owned logical command, independent of codec scratch.

    static bool Id(const char* s,Bulk::Id& id) {
        if(std::strlen(s)!=32)return false;
        for(unsigned i=0;i<16;++i){unsigned v=0;for(unsigned j=0;j<2;++j){char c=s[i*2+j];if(c<'0'||(c>'9'&&c<'a')||c>'f')return false;v=v*16+(c<='9'?c-'0':c-'a'+10);}id[i]=uint8_t(v);}
        for(auto b:id){if(b)return true;}
        return false;
    }
public:
    ProductionBulkLink(Bulk::Buffers& b,Bulk::TextStorage& t,Routing& r,Bulk::Endpoint* download=nullptr,Bulk::Endpoint* upload=nullptr):buffers_(b),route_(r),pump_(Bulk::Role::Device,b,t),download_(download),upload_(upload){}
    static bool Capable(const char* boot){Bulk::Id id;return Id(boot,id);}
    bool Legacy()const{return pump_.LinkMode()==Bulk::Mode::Legacy&&!ready_size_;}
    bool Framed()const{return pump_.LinkMode()==Bulk::Mode::Framed;}
    bool Transition()const{return ready_size_||pump_.LinkMode()==Bulk::Mode::AwaitAck;}
    Bulk::Mode Mode()const{return pump_.LinkMode();}
    const Bulk::Pump& State()const{return pump_;}
    bool Observe(bool live,uint32_t generation) {
        bool reset=false;
        if(generation!=generation_||(!live&&connected_)){
            reset=true;pump_.Reset(true,*this);ready_size_=ready_at_=command_size_=0;audition_cancel_=0;command_=stop_=deferred_=rejection_failed_=false;
        }
        connected_=live;generation_=generation;return reset;
    }
    bool Entry(const char* line,const char* boot,bool settled,bool drained,uint32_t now) {
        if(std::strncmp(line,"BTBULK1",7))return false;
        Bulk::Id nonce{},identity{};
        if(!Legacy()||std::strncmp(line,"BTBULK1 ENTER 1 ",16)||!Id(line+16,nonce)) {route_.Reply("BTBULK1 ERROR 1 malformed\n");return true;}
        if(!Id(boot,identity)){route_.Reply("BTBULK1 ERROR 1 identity-unavailable\n");return true;}
        if(!settled||!drained){route_.Reply("BTBULK1 ERROR 1 busy\n");return true;}
        std::memcpy(buffers_.rx.data(),nonce.data(),16);std::memcpy(buffers_.rx.data()+16,identity.data(),16);
        ready_size_=uint16_t(std::snprintf(reinterpret_cast<char*>(buffers_.tx.data()),buffers_.tx.size(),"BTBULK1 READY 1 %s %s 512 4\n",line+16,boot));ready_at_=0;
        entry_at_=now;return true;
    }
    // Consumer-facing ownership count: only validated accepted bytes may advance
    // FIFO/report cursors. Fatal or impossible completion poisons this link.
    unsigned Output(Bulk::Transport& io,const uint8_t* p,unsigned n) {
        if(Legacy()){
            const int accepted=io.Write(p,n);
            if(accepted<0 || unsigned(accepted)>n){pump_.Disconnect(*this);return 0;}
            return unsigned(accepted);
        }
        if(!Framed())return 0;
        n=n>512?512:n;
        return pump_.TextFragment({p,uint16_t(n)})?n:0;
    }
    void Service(Bulk::Transport& io,Bulk::Clock& clock,uint32_t now) {
        if(ready_size_){
            if(uint32_t(now-entry_at_)>=2000){pump_.Disconnect(*this);ready_size_=0;return;}
            int n=io.Write(buffers_.tx.data()+ready_at_,ready_size_-ready_at_);
            if(n<0||unsigned(n)>unsigned(ready_size_-ready_at_)){pump_.Disconnect(*this);ready_size_=0;return;}
            ready_at_+=uint16_t(n);
            if(ready_at_==ready_size_){
                Bulk::Id nonce,boot;std::memcpy(nonce.data(),buffers_.rx.data(),16);std::memcpy(boot.data(),buffers_.rx.data()+16,16);
                ready_size_=ready_at_=0;
                if(!pump_.Enter(nonce,boot,now,true,true))pump_.Disconnect(*this);
            }
            return;
        }
        if(Legacy())return;
        pump_.Tick(io,*this,clock,now,{1024,100});
        if(stop_){stop_=false;route_.Stop();} // Real command submission outside codec budget.
        if(pump_.LinkMode()==Bulk::Mode::Lost){command_=false;return;}
        if(rejection_failed_){pump_.Disconnect(*this);command_=false;return;}
        if(audition_cancel_) {
            route_.CancelAudition(audition_cancel_);
            audition_cancel_=0;
        }
        if(command_) {
            const Bulk::Bytes pending{command_bytes_.data(),command_size_};
            if(route_.CommandRoom()) {route_.Trace("dispatch",pending);command_=deferred_=false;route_.Command(pending);}
            else if(!deferred_){deferred_=true;route_.Trace("deferred",pending);}
        }
    }
    static unsigned Rejection(Bulk::Bytes line,const char* reason,char* out,unsigned capacity) {
        const std::string_view text(reinterpret_cast<const char*>(line.data),line.size);
        if(const auto size=FormatLiveInstrumentRejection(text,out,capacity))return size;
        MidiDelayRequest request;
        if(ParseMidiDelayRequest(text.data(),text.size(),request) && !request.set)
            return std::snprintf(out,capacity,"BTMIDIDELAY1 ERROR 1 %lu 3\n",(unsigned long)request.id);
        uint32_t audition_id;char path[kSamplePathMaximum+1];
        if(ParseWavAuditionPlay(text,audition_id,path))
            return std::snprintf(out,capacity,"BTWAV1 RESULT 1 %lu 3\n",(unsigned long)audition_id);
        if(text=="BTTEST1 STATUS")return std::snprintf(out,capacity,"BTTEST1 STATUSREJECTED 1 %s\n",reason);
        for(const auto verb:{"START","CONTINUE","PAUSE"}) {
            const auto prefix=std::string_view("BTTEST1 ");
            if(text.substr(0,prefix.size())==prefix && text.substr(prefix.size())==verb)
                return std::snprintf(out,capacity,"BTTEST1 REJECTED 1 %s %s\n",verb,reason);
        }
        return std::snprintf(out,capacity,"BTTEST1 ERROR command-%s\n",reason);
    }
    bool Open(const Bulk::Descriptor& d,bool sender)override {
        auto* endpoint=sender?download_:upload_;
        if(!endpoint){active_=nullptr;return false;}
        active_=endpoint;return endpoint->Open(d,sender);
    }
    Bulk::Fault OpenFailure()const override{return active_?active_->OpenFailure():Bulk::Fault::Unsupported;}
    bool DeferredText()const override{return true;}
    Bulk::Descriptor Describe()const override{return active_?active_->Describe():Bulk::Descriptor{};}
    bool Accepted(const Bulk::Descriptor&)override{return false;}
    int Source(uint32_t at,uint8_t* p,unsigned n)override{return active_?active_->Source(at,p,n):-1;}
    int Sink(uint32_t at,const uint8_t* p,unsigned n)override{return active_?active_->Sink(at,p,n):-1;}
    Bulk::Outcome Verify(uint32_t total,uint32_t crc)override{return active_?active_->Verify(total,crc):Bulk::Outcome::Failed;}
    bool CommitSupported()const override{return active_ && active_->CommitSupported();}
    Bulk::Outcome Commit()override{return active_?active_->Commit():Bulk::Outcome::Failed;}
    Bulk::Outcome Cancel()override{return active_?active_->Cancel():Bulk::Outcome::Failed;}
    void Stop()override{
        stop_=true;
        const std::string_view pending(reinterpret_cast<const char*>(command_bytes_.data()),command_size_);
        if(command_ && (pending=="BTTEST1 START" || pending=="BTTEST1 CONTINUE" || pending=="BTTEST1 PAUSE")) {
            const Bulk::Bytes line{command_bytes_.data(),command_size_};route_.Trace("cancelled-before-dispatch",line);
            rejection_failed_|=!route_.Reject(line,"cancelled-by-stop");command_=deferred_=false;
        }
    }
    void Text(Bulk::Bytes b)override{
        if(!b.size)return; // STOP LF boundary is framing, not an empty application request.
        if(b.size>=command_bytes_.size()){route_.Trace("rejected-oversized",b);rejection_failed_|=!route_.Reject(b,"oversized");return;}
        uint32_t cancel_id;
        const std::string_view text(reinterpret_cast<const char*>(b.data),b.size);
        if(ParseWavAuditionCancel(text,cancel_id)) {
            // Reserve only the cancellation ID. An earlier deferred PLAY
            // covered by it must never start when the reply lane frees up.
            if(cancel_id>audition_cancel_)audition_cancel_=cancel_id;
            uint32_t play_id;char path[kSamplePathMaximum+1];
            const std::string_view pending(reinterpret_cast<const char*>(command_bytes_.data()),command_size_);
            if(command_ && ParseWavAuditionPlay(pending,play_id,path) && play_id<=cancel_id) {
                route_.Trace("cancelled-before-dispatch",{command_bytes_.data(),command_size_});
                command_=deferred_=false;
            }
            return;
        }
        if(command_){route_.Trace("rejected-full",b);rejection_failed_|=!route_.Reject(b,"busy");return;}
        std::memcpy(command_bytes_.data(),b.data,b.size);command_bytes_[b.size]=0;command_size_=b.size;command_=true;deferred_=false;
        route_.Trace("admitted",{command_bytes_.data(),command_size_});
    }
    void Finished(Bulk::Outcome result)override{if(active_)active_->Finished(result);}
    void Abandoned()override{command_=false;stop_=false;audition_cancel_=0;if(active_)active_->Abandoned();}
};
}
