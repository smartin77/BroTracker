#pragma once
#include "mod_import_protocol.h"
#include "core/audio/wav_buffer_loader.h"

namespace BroTracker::ModImport {
using ReportUtf8 = Utf8Text;

BTT_FLASHMEM("import_wave_header") inline bool CheckWaveHeader(const uint8_t* bytes,unsigned n,uint32_t length) noexcept {
    if(n<44 || !LengthValid(1,length) || std::memcmp(bytes,"RIFF",4) ||
       Read32(bytes+4)!=length-8 || std::memcmp(bytes+8,"WAVEfmt ",8) ||
       Read32(bytes+16)!=16 || std::memcmp(bytes+36,"data",4) || Read32(bytes+40)!=length-44)return false;
    WavMetadata metadata;
    using WavBufferDetail::U16;
    metadata.format_known=metadata.data_known=true;
    metadata.format=U16(bytes+20);
    metadata.channels=U16(bytes+22);
    metadata.sample_rate=Read32(bytes+24);
    metadata.byte_rate=Read32(bytes+28);
    metadata.block_align=U16(bytes+32);
    metadata.bits=U16(bytes+34);
    metadata.data_bytes=length-44;
    return metadata.bits==8 && metadata.sample_rate==8363 &&
        WavBufferDetail::ValidateWavData(metadata,false,false,true,false)==WavBufferStatus::Success;
}
}
