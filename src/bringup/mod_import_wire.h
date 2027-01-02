#pragma once
#include "mod_import_reservation.h"
#include "binary_pattern.h"

namespace BroTracker::ModImport {
struct Command {
    uint8_t operation=0, mode=0;
    Bulk::Id id{}, media{};
    std::string_view name;
    Bulk::Bytes declaration;
};

inline bool ParseCommand(const BinaryUsb::Frame& frame,Command& command) noexcept {
    const auto* p=frame.body.data;
    const auto size=frame.body.size;
    if(frame.message!=BinaryUsb::Message::StorageCommand || !p || size<23 || Read32(p+1) || p[5])return false;
    const auto name=p[6];
    switch(p[0]) {
    case kBegin: if(!name || name>kNameBytes || size!=40+name)return false;break;
    case kDeclare: if(name || size!=23+kManifestBytes)return false;break;
    case kAbort:
    case kStatus: if(name || size!=23)return false;break;
    default: return false;
    }
    Command next;
    next.operation=p[0];
    next.name={reinterpret_cast<const char*>(p+7),name};
    p+=7+name;
    std::memcpy(next.id.data(),p,next.id.size());
    if(next.id==Bulk::Id{})return false;
    if(next.operation==kBegin) {
        next.mode=p[16];
        std::memcpy(next.media.data(),p+17,next.media.size());
    }
    if(next.operation==kDeclare)next.declaration={p+16,kManifestBytes};
    command=next;
    return true;
}

inline bool WriteCommand(const BinaryUsb::Host& host,BinaryPattern::Packet& packet,
                         BinaryUsb::RequestId request,const Command& command) noexcept {
    if(command.id==Bulk::Id{} || command.name.size()>kNameBytes)return false;
    unsigned size=23;
    switch(command.operation) {
    case kBegin: size=40+command.name.size();break;
    case kDeclare:
        if(!command.declaration.data || command.declaration.size!=kManifestBytes)return false;
        size+=kManifestBytes;
        break;
    case kAbort:
    case kStatus: break;
    default: return false;
    }
    if(command.operation!=kBegin && !command.name.empty())return false;
    if(command.operation==kBegin && command.name.empty())return false;
    auto* p=packet.Init(BinaryUsb::Message::StorageCommand,request,size);
    std::memset(p,0,size);
    p[0]=command.operation;
    p[6]=uint8_t(command.name.size());
    p+=7;
    if(!command.name.empty())std::memcpy(p,command.name.data(),command.name.size());
    p+=command.name.size();
    std::memcpy(p,command.id.data(),command.id.size());
    if(command.operation==kBegin) {
        p[16]=command.mode;
        std::memcpy(p+17,command.media.data(),command.media.size());
    }
    if(command.operation==kDeclare)std::memcpy(p+16,command.declaration.data,kManifestBytes);
    return host.StampStorage(packet.frame);
}

inline void Put(uint8_t* p,uint64_t value,unsigned n) noexcept {
    for(unsigned i=0;i<n;++i)p[i]=uint8_t(value>>(8*i));
}

inline bool WriteReply(const BinaryUsb::Device& device,BinaryPattern::Packet& packet,BinaryUsb::RequestId request,
                       uint64_t epoch,const Command& command,const Status& status) noexcept {
    auto* p=packet.Init(BinaryUsb::Message::StorageReply,request,48);
    packet.frame.epoch=epoch;
    std::memset(p,0,48);
    p[0]=command.operation;
    p[1]=1;
    p[2]=uint8_t(status.state);
    p[3]=uint8_t(status.error);
    p[4]=status.flags;
    p[5]=status.entry;
    std::memcpy(p+8,command.id.data(),command.id.size());
    Put(p+24,status.completed,8);
    Put(p+32,status.expected,8);
    Put(p+40,status.declaration_crc,4);
    return device.StampStorage(packet.frame);
}

inline bool ReadReply(const BinaryUsb::Host& host,const BinaryUsb::Frame& frame,BinaryUsb::RequestId request,
                      const Command& command,Status& status) noexcept {
    if(frame.request!=request || frame.body.size!=48 || !host.MatchStorage(frame))return false;
    const auto* p=frame.body.data;
    if(!p || p[0]!=command.operation || p[1]!=1 || p[2]>uint8_t(State::ContentVerified) ||
       p[3]>uint8_t(Error::Media) || p[4]>31 || ((p[4]&4) && !(p[4]&2)) ||
       ((p[4]&16) && !(p[4]&8)) || (p[5]>=kEntries && p[5]!=255) ||
       p[6] || p[7] || std::memcmp(p+8,command.id.data(),command.id.size()) || Read32(p+44))return false;
    const uint64_t completed=Read32(p+24) | (uint64_t(Read32(p+28))<<32);
    const uint64_t expected=Read32(p+32) | (uint64_t(Read32(p+36))<<32);
    if((expected&~kEntryMask) || (completed&~expected) ||
       (expected && (expected&kRequiredMask)!=kRequiredMask) || (!expected && Read32(p+40)))return false;
    if(p[2]==uint8_t(State::Ready) && (!expected || completed!=expected))return false;
    status={State(p[2]),Error(p[3]),p[4],p[5],completed,expected,Read32(p+40)};
    return true;
}
}
