// Read-only, bounded evidence helper. No create, rename, remove or Save command.
#include <Arduino.h>
#include <SD.h>
#include <cstdio>
#include <cstring>
#include <algorithm>
bool ready=false;
FsFile retained;
char command[32];unsigned used=0;
bool Dump(const char* path) {
    if(!SD.sdfs.exists(path)){Serial.printf("ABSENT %s\n",path);return true;}
    if(retained.isOpen() || !retained.open(path,O_RDONLY))return false;
    const uint64_t bytes=retained.size();
    bool ok=!retained.isDirectory() && bytes<=1048576;
    if(ok)Serial.printf("FILE %s %lu\n",path,(unsigned long)bytes);
    uint8_t block[128];
    for(uint32_t at=0;ok && at<bytes;at+=sizeof(block)) {
        const auto n=std::min<uint32_t>(sizeof(block),bytes-at);
        ok=retained.read(block,n)==int(n) && !retained.getError();
        if(ok){Serial.printf("DATA %lu ",(unsigned long)at);for(unsigned i=0;i<n;++i)Serial.printf("%02x",block[i]);Serial.println();}
    }
    const bool closed=retained.close();if(ok && closed)Serial.println("END");return ok && closed;
}
bool Inventory() {
    cid_t cid;if(!ready || !SD.sdfs.card()->readCID(&cid))return false;
    char hex[33];const auto* bytes=reinterpret_cast<const uint8_t*>(&cid);
    for(unsigned i=0;i<16;++i)std::snprintf(hex+2*i,3,"%02x",bytes[i]);
    Serial.printf("MEDIA %s %lu %u\n",hex,(unsigned long)SD.sdfs.card()->sectorCount(),unsigned(SD.sdfs.fatType()));
    if(std::strcmp(hex,"6f0303534441424310aa001504018b00") || SD.sdfs.card()->sectorCount()!=61076480 || SD.sdfs.fatType()!=32)return false;
    for(const char* path:{"/BroTracker/current.btsession","/BroTracker/current.btsession.candidate",
        "/BroTracker/current.btsession.previous","/BroTracker/tune.btdraft",
        "/BTT-export-19ab5c0b68/ordinary.btt","/BTT-export-19ab5c0b68/ordinary.btt.candidate",
        "/BTT-export-19ab5c0b68/ordinary.btt.previous"})if(!Dump(path))return false;
    // Enumerate only the established domain-1 naming sequence, never a directory.
    for(unsigned slot=0;slot<3;++slot)for(unsigned generation=1;generation<=256;++generation) {
        char path[96];std::snprintf(path,sizeof(path),"/BroTracker/.btt-load/00000001-%u-%08x.btt",slot,generation);
        if(!Dump(path))return false;
    }
    return true;
}
void setup(){Serial.begin(115200);ready=SD.begin(BUILTIN_SDCARD);}
void loop(){while(Serial.available()) {
    const char c=Serial.read();if(c=='\r')continue;
    if(c=='\n') {command[used]=0;used=0;
        if(!std::strcmp(command,"INVENTORY") && Inventory())Serial.println("INVENTORIED");
        else Serial.println("ERROR identity-read-close-or-command");
    }else if(used<sizeof(command)-1)command[used++]=c;
}}
