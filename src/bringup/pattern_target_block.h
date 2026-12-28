#pragma once

#include "pattern_publication.h"
#include <string_view>

namespace BroTracker {
inline constexpr char kTargetBlockPrefix[]="BTTARGET1 BLOCK 1 ";
inline constexpr unsigned kTargetBlockCells=64;
static_assert(sizeof(kTargetBlockPrefix)+3*11+6*kTargetBlockCells+1<=512);

struct TargetCellBlock {
    std::uint32_t request=0, context=0, first=0;
    std::string_view cells;
};

inline bool ParseTargetCellBlock(std::string_view line,TargetCellBlock& block) noexcept {
    const auto end=line.rfind(' ');
    if(end==line.npos) return false;
    std::uint32_t fields[3]{};
    if(!SnapshotFields(line.data(),end,kTargetBlockPrefix,fields,3)) return false;
    block={fields[0],fields[1],fields[2],line.substr(end+1)};
    return true;
}

inline unsigned TargetHexDigit(char ch) noexcept {
    if(ch>='0' && ch<='9') return unsigned(ch-'0');
    if(ch>='a' && ch<='f') return unsigned(ch-'a'+10);
    return 256;
}

inline PublicationStatus AcceptTargetCellBlock(PatternPublication& publication,
        const TargetCellBlock& block,std::uint32_t now) noexcept {
    if(publication.Submitted()) return PublicationStatus::Busy;
    if(!block.request || block.request!=publication.Identity()) return PublicationStatus::Identity;
    const auto size=block.cells.size();
    if(!size || size%6 || size>6*kTargetBlockCells || block.first>=kSparsePreviewCellCapacity ||
       size/6>kSparsePreviewCellCapacity-block.first) {
        publication.Cancel();
        return PublicationStatus::Malformed;
    }
    for(unsigned offset=0;offset<size;offset+=6) {
        PublicationMessage message{PublicationKind::Cell,{block.request,block.first+offset/6}};
        for(unsigned field=0;field<3;++field) {
            const auto high=TargetHexDigit(block.cells[offset+2*field]);
            const auto low=TargetHexDigit(block.cells[offset+2*field+1]);
            message.fields[field+2]=high*16+low;
        }
        const auto result=publication.Accept(message,now);
        if(result!=PublicationStatus::Receiving) return result;
    }
    return PublicationStatus::Receiving;
}
}
