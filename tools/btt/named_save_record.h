#pragma once
#include "code_placement.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace btt::named_record {
// Pure v1 codec. No IO, allocation, ownership authority or recovery decisions.
constexpr std::size_t kBytes=512,kTargetBytes=246,kSourceBytes=96;
namespace offset {
constexpr unsigned Magic=0,Version=4,Size=6,Sequence=8,Crc=16,State=20,Flags=21,
    Outcome=22,Transaction=24,Boot=40,Request=56,Revision=60,Length=68,Raw=72,
    Btt=76,BaseLength=80,BaseRaw=84,BaseBtt=88,Media=92,TargetLength=108,
    SourceLength=110,HeaderReserved=112,Target=128,Source=374,TailReserved=470;
}
enum class State:std::uint8_t {
    Intent=1,CandidateReady=2,PromoteArmed=3,CanonicalVerified=4,
    Finished=5,Cancelled=6,Failed=7,RecoveryRequired=8
};
enum class Outcome:std::uint16_t {
    None=0,Saved=1,BackupRetained=2,Invalid=3,Busy=4,Collision=5,Failed=6,
    PromotionFailed=7,RollbackFailed=8,CleanupRequired=9
};
constexpr std::uint8_t kBasePresent=1;
struct Record {
    std::uint64_t sequence=0;
    State state=State::Intent;
    std::uint8_t flags=0;
    Outcome outcome=Outcome::None;
    std::array<std::uint8_t,16> transaction{},boot{},media{};
    std::uint32_t request=0;
    std::uint64_t revision=0;
    std::uint32_t length=0,raw=0,btt=0,base_length=0,base_raw=0,base_btt=0;
    // NUL terminated, unused array bytes zero. Target is SD-relative; source
    // is an absolute direct-child .btt in the production private namespace.
    std::array<char,kTargetBytes> target{};
    std::array<char,kSourceBytes> source{};
};
// Exactly 512 bytes, not a capacity. Encode input/output must not alias.
// Invalid input leaves the encoded buffer unchanged. Every decode failure
// leaves output unchanged. CRCs may legitimately be zero; identities may not.
BTT_FLASHMEM("named_record_encode") bool Encode(const Record&,std::uint8_t*,std::size_t) noexcept;
BTT_FLASHMEM("named_record_decode") bool Decode(const std::uint8_t*,std::size_t,Record&) noexcept;
}
