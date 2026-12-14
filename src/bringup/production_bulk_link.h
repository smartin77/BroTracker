#pragma once
#include "bulk/bulk.h"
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
        virtual void Reply(const char*)=0;
    };
private:
    Bulk::Buffers& buffers_;Routing& route_;
    Bulk::Pump pump_;
    Bulk::Endpoint* download_;
    Bulk::Endpoint* upload_;
    Bulk::Endpoint* active_=nullptr;
    uint32_t generation_=0,entry_at_=0;
    uint16_t ready_size_=0,ready_at_=0,command_size_=0;
    bool connected_=false,command_=false,stop_=false,reject_=false;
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
            reset=true;pump_.Reset(true,*this);ready_size_=ready_at_=command_size_=0;command_=stop_=reject_=false;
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
        if(command_){command_=false;if(route_.CommandRoom())route_.Command({text_,command_size_});else reject_=true;}
        if(reject_&&route_.CommandRoom()){reject_=false;route_.Reply("BTTEST1 ERROR command-busy\n");}
    }
    // Only borrowed command pointer, stable until Service dispatches it after Tick.
    const uint8_t* text_=nullptr;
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
    void Stop()override{stop_=true;}
    void Text(Bulk::Bytes b)override{text_=b.data;command_size_=b.size;command_=true;}
    void Finished(Bulk::Outcome result)override{if(active_)active_->Finished(result);}
    void Abandoned()override{command_=false;stop_=false;if(active_)active_->Abandoned();}
};
}
