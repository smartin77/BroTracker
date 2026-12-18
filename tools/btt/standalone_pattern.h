#pragma once
#include "foundation.h"
#include "bringup/pattern_file_store.h"
namespace btt {
// BTDP stores current slot indices, not stable BTT IDs or instrument resources.
// Refuse information the standalone format cannot carry instead of dropping it.
BTT_FLASHMEM("standalone_projection") inline BroTracker::PatternFileResult StandalonePattern(
    const Document& d,uint32_t id,const uint32_t* slots,unsigned count,
    Pattern& p,Workspace& work,BroTracker::RealtimePattern& out) {
    using namespace BroTracker;
    const auto* e=Find(d,"PATT",id);if(!d.accepted || !e || !d.backing)return PatternFileResult::Invalid;
    for(uint32_t at=e->offset;at<e->offset+e->length;) {
        uint8_t h[8];if(d.backing->read(at,h,8)!=8)return PatternFileResult::Io;
        const unsigned tag=unsigned(h[0])|(unsigned(h[1])<<8);
        if(tag<1 || tag>3)return PatternFileResult::Unsupported;
        const auto n=PatternFileU32(h+4);if(n>e->offset+e->length-at-8)return PatternFileResult::Invalid;
        at+=8+n;
    }
    if(Materialize(d,id,p,work)!=Result::Ok || p.rows>kRealtimePatternRowCapacity ||
       p.channels>kRealtimePatternChannelCapacity)return PatternFileResult::Unsupported;
    out={};out.active_rows=p.rows;out.active_channels=p.channels;
    for(unsigned r=0;r<p.rows;++r)for(unsigned c=0;c<p.channels;++c) {
        const auto v=p.At(r*p.channels+c);
        for(unsigned lane=0;lane<3;++lane)if(v.fx[lane] || v.values[lane])return PatternFileResult::Unsupported;
        unsigned slot=kNoInstrumentUpdate;
        if(v.instrument) {
            slot=0;while(slot<count && slots[slot]!=v.instrument)++slot;
            if(slot==count)return PatternFileResult::Unsupported;
        }
        out.cells[r][c]={v.note,uint8_t(slot)};out.note_off_timing[r][c]=NoteOffTiming(v.timing);
    }
    return ValidStoredPattern(out,d.bpm)?PatternFileResult::Ok:PatternFileResult::Unsupported;
}
}
