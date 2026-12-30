#include "btt_working_tune.h"
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace BroTracker {
bool BttWorkingTune::TransitionPattern(uint32_t id,const uint32_t* slots,unsigned count,RealtimePattern& out) const {
    btt::Pattern pattern;
    if(ReadPattern(id,pattern)!=btt::Result::Ok ||
       (pattern.rows!=32 && pattern.rows!=64) || !pattern.channels ||
       pattern.channels>kRealtimePatternChannelCapacity) return false;
    out={};
    out.active_rows=pattern.rows;
    out.active_channels=pattern.channels;
    for(unsigned row=0;row<pattern.rows;++row) for(unsigned channel=0;channel<pattern.channels;++channel) {
        const auto cell=pattern.At(row*pattern.channels+channel);
        for(unsigned lane=0;lane<cell.fx.size();++lane)
            if(cell.fx[lane] || cell.values[lane]) return false;
        unsigned slot=kNoInstrumentUpdate;
        if(cell.instrument) {
            const auto* found=std::find(slots,slots+count,cell.instrument);
            if(found==slots+count) return false;
            slot=static_cast<unsigned>(found-slots);
        }
        out.cells[row][channel]={cell.note,static_cast<std::uint8_t>(slot)};
        out.note_off_timing[row][channel]=static_cast<NoteOffTiming>(cell.timing);
    }
    return ValidStoredPattern(out,Bpm());
}

namespace {
constexpr uint32_t kMaxBytes=1048576;
uint32_t Le(const uint8_t* p,unsigned n) {
    uint32_t value=0;for(unsigned i=0;i<n;++i)value|=uint32_t(p[i])<<(8*i);return value;
}
class RamReader final:public btt::Reader {
    const std::vector<uint8_t> bytes_;
public:
    explicit RamReader(std::vector<uint8_t> bytes):bytes_(std::move(bytes)){}
    uint32_t size() const override {return uint32_t(bytes_.size());}
    const void* identity() const override {return this;}
    unsigned read(uint32_t at,void* out,unsigned n) const override {
        if(at>bytes_.size() || n>bytes_.size()-at)return 0;
        if(n)std::memcpy(out,bytes_.data()+at,n);
        return n;
    }
    const std::vector<uint8_t>& Bytes() const {return bytes_;}
};
class RamWriter final:public btt::Writer {
    uint32_t limit_;
public:
    std::vector<uint8_t> bytes;
    bool capacity_failed=false;
    explicit RamWriter(uint32_t limit):limit_(std::min(limit,kMaxBytes)){}
    const void* identity() const override {return this;}
    bool resize(uint32_t n) override {
        if(n>limit_){capacity_failed=true;return false;}
        bytes.resize(n);return true;
    }
    unsigned write(uint32_t at,const void* p,unsigned n) override {
        if(at>limit_ || n>limit_-at){capacity_failed=true;return 0;}
        if(at+n>bytes.size())bytes.resize(at+n);
        if(n)std::memcpy(bytes.data()+at,p,n);
        return n;
    }
};
// The shared validator has already checked TLV bounds, duplicates and encodings.
// These host accessors do not define another validation/schema implementation.
bool Field(const std::vector<uint8_t>& bytes,unsigned tag,size_t& at,size_t& length) {
    for(size_t p=0;p+8<=bytes.size();) {
        const auto n=Le(bytes.data()+p+4,4);
        if(n>bytes.size()-p-8)return false;
        if(Le(bytes.data()+p,2)==tag){at=p+8;length=n;return true;}
        p+=8+n;
    }
    return false;
}
btt::Result Section(const btt::Document& d,const char* type,uint32_t id,std::vector<uint8_t>& out) {
    if(!d.accepted || !d.backing)return btt::Result::Backing;
    if(!type || std::strlen(type)!=4)return btt::Result::Invalid;
    const auto* e=btt::Find(d,type,id);if(!e)return btt::Result::Invalid;
    std::vector<uint8_t> bytes(e->length);
    for(uint32_t at=0;at<e->length;) {
        const auto n=std::min<uint32_t>(512,e->length-at);
        if(d.backing->read(e->offset+at,bytes.data()+at,n)!=n)return btt::Result::Io;
        at+=n;
    }
    out=std::move(bytes);return btt::Result::Ok;
}
}
struct BttWorkingTune::State {
    btt::Document document;
    btt::Document instrument_document;
    BttTuneSettings settings;
    std::vector<uint32_t> patterns,instruments,order;
    struct Edited {uint32_t id; btt::Pattern pattern; uint64_t revision;};
    std::vector<Edited> edits;
};
BttWorkingTune::BttWorkingTune()=default;
BttWorkingTune::~BttWorkingTune()=default;

btt::Result BttWorkingTune::AdoptCandidate(const btt::ReaderOwner& source, std::optional<uint32_t> expected_raw_crc) {
    if(!source)return btt::Result::Backing;
    if(source->size()<32)return btt::Result::Invalid;
    if(source->size()>kMaxBytes || revision_==UINT64_MAX)return btt::Result::Capacity;
    try {
        std::vector<uint8_t> bytes(source->size());
        for(uint32_t at=0;at<bytes.size();) {
            const auto n=std::min<uint32_t>(512,uint32_t(bytes.size()-at));
            if(source->read(at,bytes.data()+at,n)!=n)return btt::Result::Io;
            at+=n;
        }
        auto candidate=std::make_unique<State>();btt::Workspace work;
        uint32_t raw_crc=0;
        auto result=btt::Validate(std::make_shared<RamReader>(std::move(bytes)),candidate->document,work,
            {},expected_raw_crc?&raw_crc:nullptr);
        if(result!=btt::Result::Ok)return result;
        if(expected_raw_crc && raw_crc!=*expected_raw_crc)return btt::Result::Invalid;
        const auto& d=candidate->document;
        auto& settings=candidate->settings;
        settings.bpm=d.bpm;settings.channels=d.channels;settings.next_instrument=d.next_instrument;
        settings.next_pattern=d.next_pattern;settings.status=d.status;
        std::vector<uint8_t> section;size_t at=0,n=0;
        if(Section(d,"TUNE",0,section)!=btt::Result::Ok || !Field(section,1,at,n) || n!=16)return btt::Result::Invalid;
        std::copy_n(section.data()+at,16,settings.identity.begin());
        if(!Field(section,2,at,n))return btt::Result::Invalid;
        settings.name.assign(reinterpret_cast<const char*>(section.data()+at),n);
        if(Section(d,"ORDR",0,section)!=btt::Result::Ok || !Field(section,1,at,n))return btt::Result::Invalid;
        candidate->order.reserve(n/4);
        for(size_t i=0;i<n;i+=4)candidate->order.push_back(Le(section.data()+at+i,4));
        for(unsigned i=0;i<d.count;++i) {
            const auto& e=d.entries[i];
            if(!std::memcmp(e.type,"PATT",4))candidate->patterns.push_back(e.id);
            if(!std::memcmp(e.type,"INST",4))candidate->instruments.push_back(e.id);
        }
        state_.swap(candidate);++revision_;snapshot_revision_=0;
        return btt::Result::Ok;
    } catch(const std::bad_alloc&) {return btt::Result::Capacity;}
      catch(const std::length_error&) {return btt::Result::Capacity;}
}
bool BttWorkingTune::SameTuneIdentity(const btt::Document& document) const {
    if(!state_) return false;
    try {
        std::vector<uint8_t> bytes;
        size_t offset=0,size=0;
        return Section(document,"TUNE",0,bytes)==btt::Result::Ok &&
            Field(bytes,1,offset,size) && size==state_->settings.identity.size() &&
            std::equal(state_->settings.identity.begin(),state_->settings.identity.end(),bytes.begin()+offset);
    } catch(const std::bad_alloc&) {
        return false;
    }
}
uint32_t BttWorkingTune::Bpm() const noexcept {return state_?state_->settings.bpm:0;}
btt::Result BttWorkingTune::Settings(BttTuneSettings& out) const {
    if(!state_)return btt::Result::Backing;
    out=state_->settings;return btt::Result::Ok;
}
std::vector<uint32_t> BttWorkingTune::PatternIds() const {return PatternList();}
const std::vector<uint32_t>& BttWorkingTune::PatternList() const noexcept {
    static const std::vector<uint32_t> empty;
    return state_?state_->patterns:empty;
}
std::vector<uint32_t> BttWorkingTune::InstrumentIds() const {return state_?state_->instruments:std::vector<uint32_t>{};}
std::vector<uint32_t> BttWorkingTune::Order() const {return state_?state_->order:std::vector<uint32_t>{};}
uint64_t BttWorkingTune::PatternRevision(uint32_t id) const noexcept {
    if(state_) for(const auto& edit:state_->edits) if(edit.id==id) return edit.revision;
    return 0; // Original definition in this adopted document.
}
btt::Result BttWorkingTune::ReadPattern(uint32_t id,btt::Pattern& out) const {
    if(!state_)return btt::Result::Backing;
    for(const auto& edit:state_->edits)if(edit.id==id){out=edit.pattern;return btt::Result::Ok;}
    btt::Pattern candidate;btt::Workspace work;
    const auto result=btt::Materialize(state_->document,id,candidate,work);
    if(result==btt::Result::Ok)out=candidate;
    return result;
}
btt::Result BttWorkingTune::ReadInstrument(uint32_t id,btt::SavedInstrument& out) const {
    if(!state_)return btt::Result::Backing;
    const auto& document=state_->instrument_document.accepted?state_->instrument_document:state_->document;
    btt::Workspace work;return btt::InspectInstrument(document,id,out,work);
}
const btt::Document* BttWorkingTune::InstrumentDocument() const noexcept {
    if (!state_) return nullptr;
    return state_->instrument_document.accepted ? &state_->instrument_document : &state_->document;
}
btt::Result BttWorkingTune::PrepareSampleEdit(uint32_t id,std::string_view path,PreparedSampleEdit& output,
                                             const PreparedSampleEdit* staged) const {
    if(!state_)return btt::Result::Backing;
    if(revision_==UINT64_MAX)return btt::Result::Capacity;
    try {
        const auto& confirmed=state_->instrument_document.accepted?state_->instrument_document:state_->document;
        if (staged && (!staged->base_ || staged->base_->identity()!=confirmed.backing->identity()))
            return btt::Result::Backing;
        const auto& document=staged?staged->document_:confirmed;
        btt::Workspace work;
        RamWriter writer(kMaxBytes);
        const btt::SampleResourceEdit edit{id,path};
        auto result=btt::Rewrite(document,writer,work,0,0,nullptr,&edit);
        if(result!=btt::Result::Ok)return writer.capacity_failed?btt::Result::Capacity:result;
        PreparedSampleEdit candidate;
        result=btt::Validate(std::make_shared<RamReader>(std::move(writer.bytes)),candidate.document_,work);
        if(result!=btt::Result::Ok)return result;
        candidate.base_=confirmed.backing;
        output=std::move(candidate);
        return btt::Result::Ok;
    } catch(const std::bad_alloc&) {return btt::Result::Capacity;}
      catch(const std::length_error&) {return btt::Result::Capacity;}
}
btt::Result BttWorkingTune::CommitSampleEdit(PreparedSampleEdit&& candidate) noexcept {
    if(!state_ || !candidate.document_.accepted || !candidate.document_.backing)return btt::Result::Backing;
    const auto& document=state_->instrument_document.accepted?state_->instrument_document:state_->document;
    if(candidate.base_->identity()!=document.backing->identity())return btt::Result::Backing;
    if(revision_==UINT64_MAX)return btt::Result::Capacity;
    state_->instrument_document=std::move(candidate.document_);
    candidate.base_.reset();
    ++revision_;
    return btt::Result::Ok;
}
btt::Result BttWorkingTune::OriginalSection(const char* type,uint32_t id,std::vector<uint8_t>& out) const {
    if(!state_)return btt::Result::Backing;
    try {return Section(state_->document,type,id,out);}
    catch(const std::bad_alloc&) {return btt::Result::Capacity;}
}
btt::Result BttWorkingTune::EditCell(uint32_t id,unsigned row,unsigned channel,uint8_t note,uint32_t instrument,uint8_t timing) {
    if(!state_)return btt::Result::Backing;
    if(!((note>=24 && note<=127)||note>=254) || timing>1)return btt::Result::Invalid;
    btt::Pattern pattern;auto result=ReadPattern(id,pattern);if(result!=btt::Result::Ok)return result;
    if(row>=pattern.rows || channel>=pattern.channels)return btt::Result::Invalid;
    const auto at=row*pattern.channels+channel;auto cell=pattern.At(at);
    if(instrument && instrument!=cell.instrument && !btt::Find(state_->document,"INST",instrument))return btt::Result::Invalid;
    if(cell.note==note && cell.instrument==instrument && cell.timing==timing)return btt::Result::Ok;
    if(revision_==UINT64_MAX)return btt::Result::Capacity;
    cell.note=note;cell.instrument=instrument;cell.timing=timing;pattern.Put(at,cell);
    for(auto& edit:state_->edits)if(edit.id==id){edit.pattern=pattern;edit.revision=++revision_;return btt::Result::Ok;}
    try {state_->edits.push_back({id,pattern,revision_+1});++revision_;return btt::Result::Ok;}
    catch(const std::bad_alloc&) {return btt::Result::Capacity;}
}
btt::Result BttWorkingTune::EditBpm(uint32_t bpm) {
    if(!state_)return btt::Result::Backing;
    if(bpm<3200 || bpm>30000)return btt::Result::Invalid;
    if(state_->settings.bpm==bpm)return btt::Result::Ok;
    if(revision_==UINT64_MAX)return btt::Result::Capacity;
    state_->settings.bpm=bpm;++revision_;return btt::Result::Ok;
}
btt::Result BttWorkingTune::ImportPattern(uint32_t id,const RealtimePattern& source,const uint32_t* slots,unsigned count) {
    if(!state_)return btt::Result::Backing;
    if(!slots || count>99 || !ValidStoredPattern(source,state_->settings.bpm) ||
       !btt::Find(state_->document,"PATT",id))return btt::Result::Invalid;
    if(revision_==UINT64_MAX)return btt::Result::Capacity;
    if(source.active_channels!=state_->settings.channels)return btt::Result::Unsupported;
    if(state_->document.major==btt::kNativeVersion && source.active_rows!=btt::kNativeRows)
        return btt::Result::Unsupported;
    btt::Pattern pattern;pattern.rows=source.active_rows;pattern.channels=source.active_channels;pattern.ready=true;
    for(unsigned r=0;r<pattern.rows;++r)for(unsigned c=0;c<pattern.channels;++c) {
        const auto v=source.cells[r][c];uint32_t stable=0;
        if(v.instrument!=kNoInstrumentUpdate) {
            if(v.instrument>=count || !(stable=slots[v.instrument]) || !btt::Find(state_->document,"INST",stable))return btt::Result::Invalid;
        }
        btt::Cell cell{};cell.note=v.note;cell.instrument=stable;cell.timing=uint8_t(source.note_off_timing[r][c]);
        pattern.Put(r*pattern.channels+c,cell);
    }
    try {
        for(auto& edit:state_->edits)if(edit.id==id){edit.pattern=pattern;edit.revision=++revision_;return btt::Result::Ok;}
        state_->edits.push_back({id,pattern,revision_+1});++revision_;return btt::Result::Ok;
    }catch(const std::bad_alloc&){return btt::Result::Capacity;}
}
btt::Result BttWorkingTune::Snapshot(BttWorkingSnapshot& out,uint32_t max_bytes) {
    if(!state_)return btt::Result::Backing;
    try {
        btt::Document current=state_->instrument_document.accepted?state_->instrument_document:state_->document;
        btt::Workspace work;
        // One full rewrite per edited definition; repeated order entries never
        // create extra definitions. Validate each intermediate before reuse.
        const size_t passes=std::max<size_t>(1,state_->edits.size());
        for(size_t i=0;i<passes;++i) {
            RamWriter writer(max_bytes);
            const auto* edit=state_->edits.empty()?nullptr:&state_->edits[i];
            auto result=btt::Rewrite(current,writer,work,state_->settings.bpm,
                                     edit?edit->id:0,edit?&edit->pattern:nullptr,nullptr,
                                     !state_->instrument_document.accepted);
            if(result!=btt::Result::Ok)return writer.capacity_failed?btt::Result::Capacity:result;
            btt::Document checked;
            result=btt::Validate(std::make_shared<RamReader>(std::move(writer.bytes)),checked,work);
            if(result!=btt::Result::Ok)return result;
            current=std::move(checked);
        }
        BttWorkingSnapshot snapshot;snapshot.document_=std::move(current);snapshot.revision_=revision_;
        out=std::move(snapshot);snapshot_revision_=revision_;return btt::Result::Ok;
    } catch(const std::bad_alloc&) {return btt::Result::Capacity;}
      catch(const std::length_error&) {return btt::Result::Capacity;}
}
BttWorkingTune::MemoryUsage BttWorkingTune::Memory() const noexcept {
    MemoryUsage usage;usage.object_bytes=sizeof(*this);
    if(!state_)return usage;
    usage.object_bytes+=sizeof(State)+sizeof(RamReader);
    const auto& bytes=static_cast<const RamReader&>(*state_->document.backing).Bytes();
    usage.source_bytes=bytes.size();usage.source_capacity=bytes.capacity();
    usage.edit_count=state_->edits.size();usage.edit_capacity_bytes=state_->edits.capacity()*sizeof(State::Edited);
    usage.metadata_capacity_bytes=(state_->patterns.capacity()+state_->instruments.capacity()+state_->order.capacity())*sizeof(uint32_t)+state_->settings.name.capacity()+1;
    return usage;
}
}
