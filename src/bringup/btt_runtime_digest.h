#pragma once
#include "pattern_snapshot.h"
#include "resource_path.h"

#if defined(__IMXRT1062__)
#define BTT_DIGEST_LITERAL __attribute__((section(".progmem.btt_digest")))
#define BTT_DIGEST_PREFIX(name) __attribute__((section(".progmem.btt_digest." name)))
#define BTT_DIGEST_COLD __attribute__((section(".flashmem.btt_digest"), noinline))
#else
#define BTT_DIGEST_LITERAL
#define BTT_DIGEST_PREFIX(name)
#define BTT_DIGEST_COLD
#endif

namespace BroTracker {
inline constexpr char kBttDigestLoadPrefix[] BTT_DIGEST_PREFIX("load")="BTBTT1 LOAD2 ";
inline constexpr char kBttDigestQueryPrefix[] BTT_DIGEST_PREFIX("query")="BTBTT1 DIGEST ";
inline constexpr char kBttDigestCapability[]="BTBTT1 DIGESTCAP 1";
inline constexpr char kBttBootQueryPrefix[] BTT_DIGEST_PREFIX("boot")="BTBTT1 BOOTCHECK ";
inline constexpr char kBttBootCapability[]="BTBTT1 BOOTCAP 1";
inline constexpr char kBttCurrentQueryPrefix[] BTT_DIGEST_PREFIX("current")="BTBTT1 CURRENTCHECK ";
inline constexpr char kBttCurrentCapability[]="BTBTT1 CURRENTCAP 1";

struct BttLoadIdentity {
    uint32_t high=0, low=0;
    explicit operator bool() const noexcept { return high || low; }
    bool operator==(const BttLoadIdentity& other) const noexcept {
        return high==other.high && low==other.low;
    }
};

BTT_DIGEST_COLD inline bool ParseBttDigestLoad(std::string_view line,BttLoadIdentity& identity,
                               std::string_view& path) noexcept {
    constexpr std::string_view prefix=kBttDigestLoadPrefix;
    if(line.substr(0,prefix.size())!=prefix)return false;
    const auto middle=line.find(' ',prefix.size()+2);
    if(middle==line.npos)return false;
    const auto end=line.find(' ',middle+1);
    uint32_t fields[3]{};
    if(end==line.npos || !SnapshotFields(line.data(),end,kBttDigestLoadPrefix,fields,3) ||
       fields[0]!=1 || !(fields[1] || fields[2]) || !ValidSamplePath(line.substr(end+1)))return false;
    identity={fields[1],fields[2]};
    path=line.substr(end+1);
    return true;
}

// RBD1, rows:u8, channels:u8, BPM hundredths:u32le, row-major
// note/slot/OFF timing:u8 triples, slot count:u8, then in slot order:
// stable ID:u32le, type:u8 (1 Sample, 2 MIDI, 3 Sine), bound:u8,
// MIDI channel:u8, Sample root/fine/level:u8, path length:u8, path bytes.
// Inapplicable fields are zero. Paths are exact root-relative runtime paths.
// FNV-1a32 is a baseline consistency check, with CDC frame CRC protecting transport.
class BttRuntimeDigest {
    uint32_t hash_=2166136261u;
    void Byte(unsigned n) noexcept { hash_=SnapshotHashByte(hash_,static_cast<uint8_t>(n)); }
    void Word(uint32_t n) noexcept { for(unsigned i=0;i<4;++i)Byte(n>>(8*i)); }
public:
    BttRuntimeDigest(unsigned rows,unsigned channels,uint32_t bpm) noexcept {
        Byte(82);Byte(66);Byte(68);Byte(49); // RBD1
        Byte(rows);Byte(channels);Word(bpm);
    }
    void Cell(unsigned note,unsigned slot,unsigned timing) noexcept { Byte(note);Byte(slot);Byte(timing); }
    void SlotCount(unsigned count) noexcept { Byte(count); }
    void Slot(uint32_t stable,unsigned type,bool bound,unsigned midi,unsigned root,
              unsigned fine,unsigned level,std::string_view path) noexcept {
        Word(stable);Byte(type);Byte(bound);Byte(midi);Byte(root);Byte(fine);Byte(level);
        Byte(path.size());for(unsigned char c:path)Byte(c);
    }
    uint32_t Value() const noexcept { return hash_; }
};
}
