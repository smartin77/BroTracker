#pragma once
#include "diagnostic.h"
namespace BroTracker::BulkDiagnostic {
// Diagnostic-only legacy owner. No parser transition is inferred from binary.
struct Legacy {
    char line[224]{},reply[320]{};
    unsigned used=0,size=0,at=0;
    bool enter=false,discard=false;
    Id nonce{},boot{};
    void Clear(){used=size=at=0;enter=discard=false;reply[0]=0;}
    void Command(const char* board,const char* boot_text,bool high) {
        line[used]=0;reply[0]=0;
        if(!std::strcmp(line,"BTTEST1 HELLO")) {
            std::snprintf(reply,sizeof(reply),"BTDIAG1 ID 1 %s %s GENERATED-NO-SD %s\nBTTEST1 STATE IDLE\n%s",board,boot_text[0]?boot_text:"unavailable",high?"HIGH":"FULL",boot_text[0]?"BTBULK1 CAP 1 512 4\n":"");
        } else if(!std::strcmp(line,"BTTEST1 STOP"))std::strcpy(reply,"BTTEST1 STATE IDLE\n");
        else if(!std::strncmp(line,"BTBULK1 ENTER 1 ",16)&&ParseId(line+16,nonce)&&ParseId(boot_text,boot)) {
            char hex[33];Hex(nonce,hex);
            std::snprintf(reply,sizeof(reply),"BTBULK1 READY 1 %s %s 512 4\n",hex,boot_text);enter=true;
        }
        size=unsigned(std::strlen(reply));at=used=0;
    }
    void Service(Transport& io,Pump& pump,Endpoint& endpoint,const char* board,const char* boot_text,bool high,uint32_t now) {
        if(size) {
            int n=io.Write(reinterpret_cast<const uint8_t*>(reply)+at,size-at);
            if(n<0){pump.Disconnect(endpoint);Clear();return;}
            if(unsigned(n)>size-at){pump.Disconnect(endpoint);Clear();return;}
            at+=unsigned(n);
            if(at==size){at=size=0;reply[0]=0;if(enter){enter=false;pump.Enter(nonce,boot,now,true,true);}}
            return;
        }
        for(unsigned count=0;count<64;++count) {
            uint8_t c;int n=io.Read(&c,1);
            if(n<0){pump.Disconnect(endpoint);return;}if(!n)return;
            if(c=='\n') {if(discard){discard=false;used=0;}else Command(board,boot_text,high);return;}
            if(discard||c=='\r')continue;
            if(!c||used+1>=sizeof(line)){used=0;discard=true;continue;}
            line[used++]=char(c);
        }
    }
};
}
