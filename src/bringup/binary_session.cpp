#include "binary_session.h"

#include <algorithm>

namespace BroTracker::BinarySession {
namespace {
uint32_t Read(const uint8_t* src, unsigned width=4) noexcept {
    uint32_t value=0;
    for(unsigned i=0;i<width;++i)value|=uint32_t(src[i])<<(8*i);
    return value;
}
void Write(uint8_t* dst,uint64_t value,unsigned width=4) noexcept {
    for(unsigned i=0;i<width;++i)dst[i]=uint8_t(value>>(8*i));
}
unsigned Fields(Operation op) noexcept {
    switch(op) {
    case Operation::State: case Operation::Restart: case Operation::RecoveryInfo: return 0;
    case Operation::Claim: case Operation::RecoveryStatus: return 1;
    case Operation::RecoveryApply: case Operation::CheckCurrent: case Operation::CheckBoot: return 2;
    case Operation::Release: return 3;
    }
    return 4;
}

Bulk::Id ScopeId(uint64_t epoch) noexcept {
    if(!epoch)return {};
    Bulk::Id scope{0x42,0x54,0x58,0x01};
    Write(scope.data()+4,epoch,8);
    return scope;
}

bool Current(const StateView& state,const RestartProof& proof,const Storage& storage) noexcept {
    return proof.Matches(state.playback,state.targets,state.generation,state.saved,
                         state.session.lineage_persisted) && storage.CheckpointBacking(proof.crc);
}

void WriteCheckpoint(uint8_t* p,const Checkpoint& cp) noexcept {
    Write(p,cp.active.activation);Write(p+4,cp.active.pattern);Write(p+8,cp.active.revision);
    Write(p+12,cp.sequence);Write(p+16,cp.published);Write(p+20,cp.generation);
    Write(p+24,cp.bytes);Write(p+28,cp.raw);Write(p+32,cp.crc);
    Write(p+36,cp.tempo,2);p[38]=cp.mute;
}
bool WriteLineage(uint8_t* p,const WorkingSession& session) noexcept {
    std::fill_n(p,16,0);
    if(!ValidSessionLineage(session.lineage))return false;
    const auto nibble=[](char c){return uint8_t(c<='9'?c-'0':c-'a'+10);};
    for(unsigned i=0;i<16;++i)p[i]=uint8_t(nibble(session.lineage[2*i])*16+nibble(session.lineage[2*i+1]));
    return session.lineage_persisted;
}
}

Bulk::Id Scope(const BinaryUsb::Host& host) noexcept {return ScopeId(host.ReadyEpoch());}
Bulk::Id Scope(const BinaryUsb::Device& device) noexcept {return ScopeId(device.ReadyEpoch());}

bool WriteCommand(const BinaryUsb::Host& host,Packet& packet,RequestId id,Command cmd) noexcept {
    const auto count=Fields(cmd.operation);
    if(count>3)return false;
    auto* p=packet.Init(BinaryUsb::Message::SessionCommand,id,1+4*count);
    p[0]=uint8_t(cmd.operation);
    const uint32_t fields[]{cmd.first,cmd.second,cmd.third};
    for(unsigned i=0;i<count;++i)Write(p+1+i*4,fields[i]);
    return host.StampSession(packet.frame);
}

bool ReadReply(const BinaryUsb::Host& host,const Frame& frame,Operation expected,Reply& out) noexcept {
    if(!host.MatchSession(frame))return false;
    const auto* p=frame.body.data;
    if(p[0]!=uint8_t(expected) || p[1]>uint8_t(Status::Diverged))return false;
    const auto status=Status(p[1]);const unsigned size=frame.body.size-2;
    if(status==Status::Completed) {
        switch(expected) {
        case Operation::State: case Operation::Restart:
            if(size!=56 || p[57]>1 || (expected==Operation::Restart && !p[57]))return false;
            break;
        case Operation::RecoveryInfo:
            if(size<24 || size>279 || std::memchr(p+26,0,size-24))return false;
            break;
        case Operation::CheckCurrent: case Operation::CheckBoot:
            if(size!=20)return false;
            break;
        default: if(size)return false; break;
        }
    } else if(size)return false;
    out={expected,status,{p+2,uint16_t(size)}};return true;
}

bool ReadCheckpoint(const Reply& reply,Checkpoint& cp) noexcept {
    if(reply.status!=Status::Completed ||
       (reply.operation!=Operation::State && reply.operation!=Operation::Restart))return false;
    if(!reply.detail.data || reply.detail.size!=56)return false;
    const auto* p=reply.detail.data;
    cp={{Read(p),Read(p+4),Read(p+8)},Read(p+12),Read(p+16),Read(p+20),
        Read(p+24),Read(p+28),Read(p+32),uint16_t(Read(p+36,2)),p[38]};
    return reply.operation==Operation::State || (cp.sequence && cp.active.pattern && cp.generation && cp.bytes);
}

bool ReadLineage(const Reply& reply,Bulk::Id& id,bool& persisted) noexcept {
    if((reply.operation!=Operation::State && reply.operation!=Operation::Restart) ||
       reply.status!=Status::Completed ||
       !reply.detail.data || reply.detail.size!=56)return false;
    std::copy_n(reply.detail.data+39,id.size(),id.begin());
    persisted=bool(reply.detail.data[55]);return true;
}

bool ReadOffer(const Reply& reply,Offer& out) noexcept {
    if(reply.operation!=Operation::RecoveryInfo || reply.status!=Status::Completed ||
       !reply.detail.data || reply.detail.size<24 || reply.detail.size>279)return false;
    const auto* p=reply.detail.data;
    const auto length=unsigned(reply.detail.size)-24;
    const std::string_view path(reinterpret_cast<const char*>(p+24),length);
    if(!path.empty() && !ValidSamplePath(path))return false;
    out={Read(p),Read(p+4),Read(p+8),Read(p+12),Read(p+16),Read(p+20),path};
    return out.pattern && out.ordinal && out.bytes;
}

bool ReadIntegrity(const Reply& reply,uint32_t (&fields)[5]) noexcept {
    if(reply.status!=Status::Completed ||
       (reply.operation!=Operation::CheckCurrent && reply.operation!=Operation::CheckBoot))return false;
    if(!reply.detail.data || reply.detail.size!=20)return false;
    for(unsigned i=0;i<5;++i)fields[i]=Read(reply.detail.data+i*4);
    return true;
}

bool CanReadCheckpoint(const StateView& state,const RestartProof& proof,const Storage& storage,
                       const Bulk::Id& scope) noexcept {
    return state.settled && proof.Reading(scope) && Current(state,proof,storage);
}

bool Answer(BinaryUsb::Device& device,const Frame& frame,Packet& packet,const StateView& state,
            RestartProof& proof,RecoveryOffer& recovery,Storage& storage) noexcept {
    if (frame.message!=BinaryUsb::Message::SessionCommand || !frame.body.data || frame.body.size<1) return false;
    const auto* request=frame.body.data;
    const auto operation=Operation(request[0]);
    const unsigned count=Fields(operation);
    if(count>3 || frame.body.size!=1+4*count)return false;
    const auto admitted=device.AdmitSession(frame);
    if(admitted==BinaryUsb::Result::Ignored || admitted==BinaryUsb::Result::Stale)return false;
    uint32_t args[3]{};
    for(unsigned i=0;i<count;++i)args[i]=Read(request+1+4*i);
    const auto epoch=frame.epoch;
    const auto id=frame.request;
    const auto scope=Scope(device);
    const auto result=[&](Status status,unsigned size=0) {
        auto* p=packet.Init(BinaryUsb::Message::SessionReply,id,2+size);
        packet.frame.epoch=epoch;
        p[0]=uint8_t(operation);p[1]=uint8_t(status);
        return p+2;
    };
    if(admitted==BinaryUsb::Result::Busy) {
        result(Status::Busy);return device.StampSession(packet.frame);
    }

    const auto& live=state.playback;
    switch(operation) {
    case Operation::State: {
        const auto verified=Current(state,proof,storage);
        auto* p=result(Status::Completed,56);
        WriteCheckpoint(p,{{live.pattern_context,state.targets.active_pattern,live.working_id},
            verified?proof.Sequence():0,live.published_id,state.generation,verified?proof.bytes:0,
            verified?proof.raw:0,verified?proof.crc:0,uint16_t(live.tempo),uint8_t(live.mute_mask)});
        p[55]=WriteLineage(p+39,state.session);
        break;
    }
    case Operation::Restart:
        if (state.settled && Current(state,proof,storage) &&
            ValidSessionLineage(state.session.lineage) && proof.Open(scope)) {
            auto* p=result(Status::Completed,56);
            WriteCheckpoint(p,{{proof.context,proof.pattern,proof.edit},proof.Sequence(),proof.published,
                proof.generation,proof.bytes,proof.raw,proof.crc,proof.tempo,proof.mute});
            p[55]=WriteLineage(p+39,state.session);
        } else result(Status::Rejected);
        break;
    case Operation::Release:
        result(proof.ReleaseChecked(scope,args[0],args[1],args[2],state.settled && Current(state,proof,storage))
            ? Status::Completed : Status::Rejected);
        break;
    case Operation::Claim:
        result(state.settled && Current(state,proof,storage) && proof.Claim(scope,args[0])
            ? Status::Completed : Status::Rejected);
        break;
    case Operation::RecoveryInfo:
    case Operation::RecoveryApply: {
        const auto ready=RecoveryReady(live,state.targets,state.protected_context,state.settled,false) &&
            !(proof.Released() && Current(state,proof,storage));
        if(!ready){result(Status::Rejected);break;}
        if(operation==Operation::RecoveryApply) {
            if(recovery.Apply(storage,proof,scope,live,args[0],args[1])) {
                storage.CorrelateRecovery(epoch,id);
                result(Status::Pending);
            } else result(Status::Rejected);
            break;
        }
        CompleteSessionInfo info;
        uint32_t stamp=0;unsigned ordinal=0;
        recovery={};
        if(!storage.InspectCanonical(info,stamp,ordinal)){result(Status::Rejected);break;}
        const auto size=unsigned(std::strlen(info.destination));
        auto* p=result(Status::Completed,24+size);
        Write(p,live.pattern_context);Write(p+4,stamp);Write(p+8,info.pattern);Write(p+12,ordinal);
        Write(p+16,info.bytes);Write(p+20,info.crc);
        std::memcpy(p+24,info.destination,size);
        recovery={scope,live.pattern_context,live.working_id,stamp,info.pattern};
        break;
    }
    case Operation::RecoveryStatus:
        result(args[0]?storage.RecoveryStatus(epoch,args[0]):Status::OutcomeUnknown);
        break;
    case Operation::CheckCurrent:
    case Operation::CheckBoot: {
        uint32_t digest=0;
        const auto status=state.settled && args[0] && args[1]?
            storage.Integrity(operation==Operation::CheckBoot,args[0],args[1],digest):Status::Rejected;
        if(status!=Status::Completed){result(status);break;}
        auto* p=result(status,20);
        for(const auto word:{digest,live.published_id,live.working_id,live.published_tempo,live.tempo}) {
            Write(p,word);p+=4;
        }
        break;
    }
    }
    const auto valid=device.StampSession(packet.frame);
    device.FinishSession(epoch,id);
    return valid;
}

}
