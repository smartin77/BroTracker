#pragma once
// Isolated transport-neutral proposal implementation. No production dispatch,
// USB/SD APIs, heap allocation or durable-storage claims.
#include <array>
#include <cstddef>
#include <cstdint>

namespace BroTracker::Bulk {
constexpr unsigned kPayload=512, kWindow=2048, kDecoded=564, kWire=568;
// Successful simulated RESULT may have no artifacts or only the checked-result
// record (16). Candidate/previous/invalid/intent/uncertainty require recovery.
// Neither permitted shape establishes actual SD durability in this isolated API.
constexpr uint32_t kSuccessfulResultArtifactMask=16;
using Id=std::array<uint8_t,16>;
enum class Kind:uint8_t { LinkAck=1,LinkOk,Text,Open,Accept,Data,Window,End,
    Verified,Commit,Result,Query,Status,Cancel,Cancelled,Error,Keepalive,Stop };
enum class Mode:uint8_t { Legacy,AwaitReady,AwaitAck,AwaitOk,Framed,Lost };
enum class Phase:uint8_t { Idle,Opening,Receiving,Sending,AwaitVerified,
    Verifying,Verified,Committing,AwaitResult,Retained };
enum class Role:uint8_t { Host,Device };
enum class Direction:uint16_t { Download=0,Upload=1 };
enum class Outcome:uint8_t { Pending,Ok,Failed };
enum class Fault:uint32_t { Protocol=1,Bounds,Crc,Io,Capacity,Conflict,Unsupported,Timeout,Cancelled };
struct Bytes {const uint8_t* data=nullptr;uint16_t size=0;};
struct Header {
    uint8_t version=1;Kind kind=Kind::Text;uint16_t flags=0;
    Id link{},operation{};uint32_t offset=0,value=0;uint16_t length=0,reserved=0;
};
static_assert(sizeof(Header)==48,"Header is only metadata; wire encoding is explicit");
// Generator avoids an additional raw frame/payload serialization copy.
struct Payload {
    const void* context=nullptr;
    uint8_t (*byte)(const void*,unsigned)=nullptr;
    uint16_t size=0;
    static Payload Span(Bytes);
};
uint32_t Crc(uint32_t seed,const uint8_t*,unsigned) noexcept;
unsigned Encode(const Header&,Payload,uint8_t* encoded,unsigned capacity) noexcept;
Header ReadHeader(const uint8_t*) noexcept;
struct Decoder {
    enum class Event:uint8_t { More,Empty,Frame,Invalid };
    uint32_t crc=0xffffffffu;
    uint16_t used=0,encoded=0;
    uint8_t remaining=0,zero=0,dropping=0,started=0;
    void Reset() noexcept;
    Event Feed(uint8_t,uint8_t* decoded) noexcept;
};
static_assert(sizeof(Decoder)==12,"Decoder state inventory");
struct alignas(32) Buffers {
    std::array<std::array<uint8_t,512>,4> slots{};
    std::array<uint8_t,576> rx{},tx{};
};
static_assert(sizeof(Buffers)==3200,"Reviewed buffer cap");
// Borrow the existing normal-command assembler storage at future integration.
// This is an explicit extra caller dependency, not hidden inside the bulk cap.
struct TextStorage {std::array<uint8_t,640> bytes{};};
struct Descriptor {
    uint16_t object=1; // 1 native BTT, 2 diagnostic session, 3 direct BTT destination.
    uint64_t revision=0;
    uint32_t total=0,raw_crc=0,btt_crc=0,base_present=0,base_length=0,base_crc=0;
    Bytes path{}; // Adapter owns these bytes for the operation's lifetime.
};
bool ParseDescriptor(Bytes,Descriptor&) noexcept;
Payload DescribePayload(const Descriptor&) noexcept;
struct Transport {
    virtual ~Transport()=default;
    // Nonblocking: 0 stalls, negative is fatal, positive <= supplied capacity.
    virtual int Read(uint8_t*,unsigned)=0;
    virtual int Write(const uint8_t*,unsigned)=0;
};
struct Clock {virtual ~Clock()=default;virtual uint32_t Micros()=0;};
struct Endpoint {
    virtual ~Endpoint()=default;
    // Single foreground owner; callbacks must not re-enter the pump. All callbacks
    // must have bounded work. Synchronous SD adapters can exceed polling time;
    // callers must measure this separately. Tick permits one Open/Accepted/Source/Sink/
    // Verify/Commit/Cancel work step; Describe and notifications are not work steps.
    // Own descriptor/path/resources;
    // never retain pointers into the RX workspace. No implicit playback action.
    virtual bool Open(const Descriptor&,bool local_sender)=0;
    virtual Fault OpenFailure() const {return Fault::Conflict;}
    virtual bool DeferredText() const {return false;} // Caller consumes borrowed line after Tick.
    virtual Descriptor Describe() const=0;
    virtual bool Accepted(const Descriptor&)=0;
    virtual int Source(uint32_t offset,uint8_t*,unsigned)=0;
    virtual int Sink(uint32_t offset,const uint8_t*,unsigned)=0;
    virtual Outcome Verify(uint32_t total,uint32_t raw_crc)=0;
    virtual bool CommitSupported()const {return true;}
    virtual Outcome Commit()=0; // Simulation/adapter outcome, not SD durability.
    virtual Outcome Cancel()=0;
    virtual void Stop()=0;
    virtual void Text(Bytes)=0; // Complete line only; storage is borrowed.
    virtual void Finished(Outcome)=0;
    virtual void Abandoned()=0; // Retain uncertain recovery ownership externally.
};
// Callers may lower these limits; Tick clamps larger overrides to the proposal.
struct Budget {unsigned wire=1024;uint32_t micros=100;};
// Framing only. The pump retains ownership of TX suffixes, RX holding, credit
// and all backend transitions. A decoder retains its frame view until Feed.
struct Framing {
    virtual bool InputPaused() const noexcept { return false; }
    virtual unsigned EncodeFrame(const Header&,Payload,uint8_t*,unsigned)=0;
    virtual Decoder::Event Feed(uint8_t,uint8_t*)=0;
    virtual bool Received(Header&,Bytes&) const=0;
    virtual bool PriorityPending() const noexcept=0;
    virtual unsigned Priority(uint8_t*,unsigned)=0;
protected:
    ~Framing()=default;
};
class Pump {
    struct Control {Header header{};std::array<uint8_t,80> body{};};
    static_assert(sizeof(Control)==128,"Two reviewed 128-byte control slots");
    std::array<Control,2> controls_{};
    Buffers* buffers_;
    uint8_t* text_;
    uint16_t text_capacity_, quantum_=kPayload;
    Id link_{},boot_{},id_{};
    uint64_t revision_=0;
    Decoder decoder_{};
    uint32_t total_=0,raw_=0,rolling_=0xffffffffu,sent_=0,accepted_=0,staged_=0;
    uint32_t grant_=0,peer_accepted_=0,peer_staged_=0,peer_grant_=0;
    uint32_t at_=0,progress_=0,window_at_=0,window_staged_=0,keepalive_=0;
    uint16_t tx_size_=0,tx_at_=0,tx_data_=0,partial_=0,text_used_=0;
    uint8_t head_=0,count_=0,control_head_=0,control_count_=0;
    Role role_;Mode mode_=Mode::Legacy;Phase phase_=Phase::Idle;
    Kind tx_kind_=Kind::Text;uint16_t direction_=0,object_=0;
    // Flags: end received, TEXT discard, pending LF, source fill, cancellation.
    static constexpr uint8_t kWriteProgress = 128;
    uint8_t flags_=0;
    uint16_t text_resume_=0; // 1+offset in validated RX TEXT; no extra frame copy.
    uint8_t text_pause_=0;
    static constexpr uint8_t kPeerError=4;
    uint8_t recovery_=0; // Cancellation, commit barrier, and checked peer failure.
    Fault failure_{};
    bool Queue(Kind,const Id&,uint16_t,uint32_t=0,uint32_t=0,Bytes={});
    bool Status(Kind,const Id&,uint16_t,uint32_t);
    void Fail(Fault,uint32_t);
    void Dispatch(const Header&,Bytes,Endpoint&,uint32_t);
    void Text(Bytes,Endpoint&,unsigned base=0);
    void DropText() noexcept;
    void CancelStep(Endpoint&,uint32_t);
    void Backend(Endpoint&,uint32_t);
    void Build(Endpoint&,uint32_t,Framing*);
    void Transmitted(Endpoint&,uint32_t);
    bool Sender() const noexcept;
    unsigned DataQuantum() const noexcept;
    void Progress(uint32_t) noexcept;
public:
    Pump(Role,Buffers&,TextStorage&) noexcept;
    Pump(Role role,Buffers& buffers) noexcept:buffers_(&buffers),text_(nullptr),text_capacity_(0),role_(role){}
    bool BindBinary(const Id& boot,uint16_t quantum) noexcept;
    // The caller owns the receive workspace, including space for a trailing NUL.
    template<std::size_t N>
    Pump(Role role, Buffers& buffers, std::array<uint8_t, N>& text) noexcept
        : buffers_(&buffers), text_(text.data()), text_capacity_(N), role_(role) {
        static_assert(N > 1 && N <= UINT16_MAX);
    }
    Pump(const Pump&)=delete;
    Pump& operator=(const Pump&)=delete;
    // ASCII ENTER/READY parsing stays with the future legacy owner. These explicit
    // gates require its validated facts, not detection of text in binary bytes.
    bool BeginEntry(const Id& fresh_nonce,uint32_t now) noexcept;
    bool Ready(const Id& nonce,const Id& device_boot,uint32_t now,bool text_drained);
    bool Enter(const Id& nonce,const Id& boot,uint32_t now,bool stopped_settled,bool text_drained) noexcept;
    void Disconnect(Endpoint&);
    bool Reset(bool observed_reset,Endpoint&);
    bool Open(const Id&,Direction,const Descriptor&,Endpoint&,uint32_t now);
    // Successful priority requests automatically schedule the TEXT LF boundary;
    // caller must abandon its own remaining fragments of the old TEXT command.
    bool Stop();
    bool Cancel();
    bool Commit();
    bool TextFragment(Bytes); // No copied backlog; false means retry at boundary.
    void Tick(Transport&,Endpoint&,Clock&,uint32_t now,Budget={},Framing* = nullptr);
    Mode LinkMode()const noexcept{return mode_;}
    Phase OperationPhase()const noexcept{return phase_;}
    bool PeerError()const noexcept{return (recovery_&kPeerError)!=0;}
    Fault Failure()const noexcept{return failure_;}
    bool Active()const noexcept{return phase_!=Phase::Idle;}
    const Id& Operation()const noexcept{return id_;}
    const Id& LinkIdentity()const noexcept{return link_;}
    uint32_t Sent()const noexcept{return sent_;}
    uint32_t Accepted()const noexcept{return accepted_;}
    uint32_t Staged()const noexcept{return staged_;}
    uint32_t Grant()const noexcept{return grant_;}
    uint32_t PeerGrant()const noexcept{return peer_grant_;}
    uint32_t ProgressAt()const noexcept{return progress_;}
    unsigned Occupied()const noexcept{return count_;}
    unsigned PendingBytes()const noexcept{return tx_size_-tx_at_;}
    bool WireIdle()const noexcept{return !tx_size_ && !control_count_;}
    bool WriteProgress()const noexcept{return (flags_ & kWriteProgress) != 0;}
    bool ControlRoom()const noexcept{return control_count_ < 2;}
};
static_assert(sizeof(Pump)<=448,"Reviewed state plus control cap (host ABI only)");
}
