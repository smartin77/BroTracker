#pragma once
#include "foundation.h"
#include "bringup/btt_export_protocol.h"
namespace btt {
// Foreground only; caller reserves one TX line before legacy Command/Poll.
// Legacy NEXT reads <=64 bytes to the existing FIFO. Binary uses the same pin
// and metadata with <=512-byte reads directly into the caller's transfer slot.
// Each call needs a fresh monotonic sample after any preceding command; a cached
// pre-command timestamp can falsely look like unsigned timer wrap in Poll.
class Export {
    ReaderOwner source_;
    uint32_t high_=0,id_=0,generation_=0,length_=0,crc_=0,offset_=0,rolling_=0xffffffffu,at_=0;
    char nonce_[33]{};
    const void* binary_identity_=nullptr;
    const char* Error(char*,uint32_t,const char*,const char*) noexcept;
public:
    bool Active()const noexcept{return bool(source_);}
    void Disconnect() noexcept {source_.reset();binary_identity_=nullptr;}
    bool BinaryActive()const noexcept{return Active() && !id_;}
    uint32_t Generation()const noexcept{return generation_;}
    uint32_t Length()const noexcept{return length_;}
    uint32_t EmbeddedCrc()const noexcept{return crc_;}
    // Same immutable lease as legacy export; no second file or serialization bank.
    BTT_FLASHMEM("binary_acquire") bool AcquireBinary(ReaderOwner source,uint32_t generation,uint32_t crc) noexcept {
        if(Active() || !source || !generation || source->size()<32 || source->size()>BroTracker::kBttExportMax || !source->identity())return false;
        source_=std::move(source);id_=0;offset_=0;generation_=generation;length_=source_->size();crc_=crc;
        binary_identity_=source_->identity();return true;
    }
    BTT_FLASHMEM("binary_read") int ReadBinary(uint32_t at,uint8_t* out,unsigned n) noexcept {
        if(!BinaryActive() || !out || !n || n>512 || source_->identity()!=binary_identity_ || source_->size()!=length_ || at!=offset_ || at>=length_ || n>length_-at)return -1;
        const auto read=source_->read(at,out,n);
        if(!read || read>n)return -1;
        offset_+=read;return int(read);
    }
    void ReleaseBinary() noexcept {if(BinaryActive())Disconnect();}
    void NewConnection() noexcept {Disconnect();high_=0;}
    BTT_FLASHMEM("export_command") const char* Command(const BroTracker::BttExportRequest&,ReaderOwner,
        uint32_t generation,uint32_t crc,const char* boot,bool ready,uint32_t now,char* reply) noexcept;
    BTT_FLASHMEM("export_poll") bool Poll(uint32_t now,bool ready,char* reply) noexcept;
};
}
