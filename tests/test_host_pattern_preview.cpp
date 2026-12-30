#include "bringup/diagnostic_channel_gains.h"
#include "test_framework.h"
#include "bringup/pattern_file_store.h"
#include "ui/host_logging.h"
#include "bringup/host_pattern_preview.h"
#include "bringup/pattern_preview.h"
#include "bringup/pattern_target_usb.h"
#include "bringup/pattern_control.h"
#include "ui/bringup_serial.h"
#include "ui/bringup_controls.h"
#include <algorithm>
#include <new>
#include <cstring>
#include <string>
#include <vector>
using namespace BroTracker;
namespace {
DevicePatternSnapshot PreviewBaseline() {
    DevicePatternSnapshot s{}; s.version=2; s.transfer_id=1; s.tempo_hundredths=12753;
    s.pattern.active_rows=2; s.pattern.active_channels=1;
    s.pattern.cells[0][0]={60,7}; s.pattern.cells[1][0]={NOTE_OFF,255}; return s;
}
bool Reply(HostPatternPreview& p,const std::string& line,unsigned now=0) { return p.Response(line.data(),line.size(),now); }
void Discover(HostPatternPreview& p,unsigned next=1,unsigned working=0,unsigned pending=0) {
    p.SetBaseline(PreviewBaseline());
    p.DiscoveryRequested(); CHECK(Reply(p,"BTPREVIEW1 CAP 1"));
    CHECK(Reply(p,"BTPREVIEW1 NEXT 1 "+std::to_string(next)));
    CHECK(Reply(p,"BTPREVIEW1 STATE 1 0 "+std::to_string(working)+" "+std::to_string(pending)));
}
void Read(HostPatternPreview& p,const RealtimePattern& pattern,unsigned id,unsigned selector,unsigned revision) {
    char line[96]; std::size_t n=0; CHECK(p.BeginRead(id,0,line,sizeof(line),n));
    CHECK_EQ(std::string(line,n),"BTPREVIEW1 GET 1 "+std::to_string(id)+" "+std::to_string(selector)+"\n");
    CHECK(Reply(p,"BTPREVIEW1 READ 1 "+std::to_string(id)+" "+std::to_string(selector)+" 0 "+std::to_string(revision)));
    PatternSnapshotSender sender(pattern,12753); CHECK(sender.SetWorkingNamespace(true)); CHECK(sender.Begin(id,0,2));
    while(sender.HasData()) { const auto* data=sender.Data(n); CHECK(Reply(p,std::string(data,n-1))); sender.Consume(n); }
}
void Sent(HostPatternPreview& p,unsigned id) {
    char line[96]; std::size_t n=0; CHECK(p.FormatLine(line,sizeof(line),n));
    CHECK(Reply(p,"BTPREVIEW1 RECEIVING 1 "+std::to_string(id)));
    for(unsigned i=0;p.Sending() && i<130;++i) { CHECK(p.FormatLine(line,sizeof(line),n)); p.BeforeWrite(); p.LineComplete(); }
    CHECK(!p.Sending()); CHECK(Reply(p,"BTPREVIEW1 SUBMITTED 1 "+std::to_string(id)));
}
}
TEST_CASE(HostPreviewDebounceCoalescingStrictPhasesAndRejection) {
    HostPatternPreview p; const auto baseline=PreviewBaseline(); Discover(p); Read(p,baseline.pattern,1,0,0);
    CHECK_EQ(p.Phase(),HostPreviewPhase::Synchronized); p.RecoveredInstalled();
    auto draft=baseline.pattern; draft.cells[1][0]={60,7}; p.Observe(draft,10);
    CHECK(!p.TryBegin(baseline,84)); CHECK(p.TryBegin(baseline,85));
    CHECK(!Reply(p,"BTPREVIEW1 APPLIED 1 1")); CHECK(!Reply(p,"BTPREVIEW1 SUBMITTED 2 1"));
    CHECK(!Reply(p,"BTPREVIEW1 RECEIVING 1 4294967296"));
    draft.cells[0][0]={NOTE_EMPTY,7}; p.Observe(draft,90);
    Sent(p,1); CHECK(Reply(p,"BTPREVIEW1 ACCEPTED 1 1")); CHECK(!Reply(p,"BTPREVIEW1 ACCEPTED 1 1"));
    Discover(p,2,0,1); CHECK(p.TryBegin(baseline,165)); Sent(p,2);
    CHECK(Reply(p,"BTPREVIEW1 SUPERSEDED 1 1")); CHECK(!Reply(p,"BTPREVIEW1 SUPERSEDED 1 1"));
    CHECK(Reply(p,"BTPREVIEW1 ACCEPTED 1 2")); CHECK(Reply(p,"BTPREVIEW1 APPLIED 1 2"));
    Discover(p,3,2); Read(p,draft,2,0,2); CHECK_EQ(p.Phase(),HostPreviewPhase::Synchronized);
    draft.cells[0][0]={61,7}; p.Observe(draft,200); CHECK(p.TryBegin(baseline,275)); Sent(p,3);
    CHECK(Reply(p,"BTPREVIEW1 REJECTED 1 3 unsupported-pitch")); CHECK_EQ(p.Phase(),HostPreviewPhase::Rejected);
    Discover(p,4,2); CHECK(!p.TryBegin(baseline,1000)); // No automatic retry of the same rejected draft.
    CHECK(std::strstr(p.Status(),"unsupported-pitch"));
}
TEST_CASE(HostPreviewHeldEditsTimeoutReconnectAndVerifiedPendingRecovery) {
    HostPatternPreview p; const auto baseline=PreviewBaseline(); Discover(p); Read(p,baseline.pattern,1,0,0);
    auto draft=baseline.pattern;
    for(unsigned time=0;time<250;time+=25) { draft.cells[0][0].instrument=static_cast<unsigned char>(time/25); p.Observe(draft,time); CHECK(!p.TryBegin(baseline,time)); }
    CHECK(p.TryBegin(baseline,250)); Sent(p,1); p.Tick(6250); CHECK(p.Recovering());
    p.Disconnect(); CHECK(!p.Supported()); Discover(p,2,0,1);
    CHECK(!p.TryBegin(baseline,7000)); Read(p,baseline.pattern,2,0,0); Read(p,draft,3,1,1);
    CHECK_EQ(p.Phase(),HostPreviewPhase::Accepted); CHECK(SamePattern(*p.RecoveredDraft(),draft));
    CHECK(!p.TryBegin(baseline,8000)); CHECK(Reply(p,"BTPREVIEW1 APPLIED 1 1"));
    Discover(p,2,1,0); Read(p,draft,4,0,1); CHECK_EQ(p.Phase(),HostPreviewPhase::Synchronized);
    auto restore=baseline.pattern; p.Observe(restore,9000); CHECK(p.TryBegin(baseline,9075));
}

namespace {
struct PreviewPort : SerialTransport {
    PatternBringUpControl control; PatternPublication preview,publication;
    PatternPreviewReadback metadata; DevicePatternSnapshot baseline=PreviewBaseline();
    std::int16_t pcm[64]{}; bool online=true, capability=true; unsigned limit=3;
    std::string input, output, partial; std::vector<std::int16_t> audio; unsigned writes=0;
    bool asynchronous=false,ownership_violation=false,hold_snapshot=false,reject_stale_preview=false;
    std::string delayed_snapshot;
    std::string owned_write; unsigned completed_write=0;
    void SubmitPreview() {
        CHECK(preview.Freeze());
        const auto id=preview.Identity();
        input+="BTPREVIEW1 SUBMITTED 1 "+std::to_string(id)+"\n";
        if (reject_stale_preview) {
            reject_stale_preview=false;
            CHECK(metadata.Accepted(preview,id,false));
            input+="BTPREVIEW1 REJECTED 1 "+std::to_string(id)+" handoff-error\n";
            return;
        }
        CHECK_EQ(control.SubmitPreview(*preview.Frozen(),id),PatternRequestStatus::Accepted);
        Advance(0);
    }
    void CompleteWrite(unsigned count=96) {
        CHECK(!owned_write.empty()); CHECK(!completed_write);
        completed_write=std::min<unsigned>(count,static_cast<unsigned>(owned_write.size()));
        output.append(owned_write.data(),completed_write); partial.append(owned_write.data(),completed_write);
        const auto end=partial.find('\n');
        if(end!=std::string::npos) {const auto line=partial.substr(0,end); partial.erase(0,end+1); Handle(line);}
    }
    PreviewPort() {
        std::fill(std::begin(pcm),std::end(pcm),11); NativeRateSampleBindings b{}; b.count=1;
        b.bindings[0]={7,60,{pcm,64,100}};
        CHECK_EQ(control.InitializeAudio(12753,100,baseline.pattern,b),PatternPlayerStatus::Success); metadata.working=baseline.pattern;
    }
    bool Open(FILE*,const char*) override { return online; }
    bool Healthy() override { return online; }
    void Close() override { input.clear(); partial.clear(); owned_write.clear(); completed_write=0; }
    const char* Error() const override { return "fixture disconnect"; }
    int Read(char* data,unsigned count) override {
        const auto n=std::min<std::size_t>(count,input.size()); std::memcpy(data,input.data(),n); input.erase(0,n); return static_cast<int>(n);
    }
    int Write(const char* data,unsigned count) override {
        ++writes;
        if(asynchronous) {
            if(!owned_write.empty() && (count<owned_write.size() || std::memcmp(data,owned_write.data(),owned_write.size()))) ownership_violation=true;
            if(completed_write) {const auto done=completed_write; completed_write=0; owned_write.clear(); return static_cast<int>(done);}
            if(owned_write.empty()) owned_write.assign(data,std::min(count,limit));
            return 0;
        }
        const auto n=std::min(count,limit); output.append(data,n); partial.append(data,n);
        auto end=partial.find('\n');
        if(end!=std::string::npos) { const auto line=partial.substr(0,end); partial.erase(0,end+1); Handle(line); }
        return static_cast<int>(n);
    }
    bool gain_capability=false, sparse_capability=false,tempo_capability=false,tempo_uncertain=false;
    std::string TempoReply() {
        const auto s=control.Snapshot();char text[128];
        const TempoState state{s.settled_tempo_id,s.applied_tempo_id,tempo_uncertain?3:s.next_tempo_id,
            tempo_uncertain?2:s.pending_tempo_id,s.tempo,s.published_tempo};
        CHECK(FormatTempoState(state,text,sizeof(text)));return text;
    }
    void State() {
        const auto s=control.Snapshot();
        input+="BTTEST1 STATE "+std::string(s.running?"PLAYING":s.transport==PatternTransportState::Paused?"PAUSED":"IDLE")+"\n";
        input+="BTPATTERN1 SNAPCAP 2\nBTPATTERN1 TRANSPORTCAP 1\nBTPUBLISH1 CAP 1\nBTPUBLISH1 PAUSEDCAP 1\n";
        input+="BTPUBLISH1 NEXT 1 "+std::to_string(publication.NextIdentity())+"\n";
        if(capability) input+="BTPREVIEW1 CAP 1\nBTPREVIEW1 NEXT 1 "+std::to_string(preview.NextIdentity())+"\nBTPREVIEW1 STATE 1 "+
            std::to_string(s.published_id)+" "+std::to_string(s.working_id)+" "+std::to_string(s.pending_preview_id)+"\n";
        if(tempo_capability) input+="BTTEMPO1 CAP 1\nBTPUBLISH1 TEMPOCAP 2\n"+TempoReply();
        if(sparse_capability) input+="BTPREVIEW1 DELTACAP 1\n";
        if(gain_capability) {
            char gain_state[96]; CHECK(FormatPatternGainState(s.gains,s.applied_gain_id,s.next_gain_id,gain_state,sizeof(gain_state)));
            input+="BTGAIN1 CAP 1\n"; input+=gain_state;
        }
        input+="BTPATTERN1 POS 2 "+std::to_string(s.running?1:s.transport==PatternTransportState::Paused?2:0)+" "+
            std::to_string(s.position.valid)+" "+std::to_string(s.position.absolute_tick)+" "+std::to_string(s.position.pattern_row)+" "+
            std::to_string(s.position.loop_index)+" "+std::to_string(baseline.pattern.active_rows)+" "+std::to_string(baseline.pattern.active_channels)+"\n";
    }
    void Snapshot(const RealtimePattern& pattern,unsigned id,bool working) {
        PatternSnapshotSender sender(pattern,working?control.Snapshot().tempo:control.Snapshot().published_tempo); CHECK(sender.SetWorkingNamespace(working)); CHECK(sender.Begin(id,0,2));
        while(sender.HasData()) { std::size_t n=0; const auto* data=sender.Data(n); if(hold_snapshot) delayed_snapshot.append(data,n); else input.append(data,n); sender.Consume(n); }
    }
    virtual void Handle(const std::string& line) {
        std::uint32_t tempo_fields[2]{};
        if(tempo_capability && SnapshotFields(line.data(),line.size(),"BTTEMPO1 SET 1 ",tempo_fields,2)) {
            CHECK_EQ(control.SubmitTempo(tempo_fields[1],tempo_fields[0]),PatternRequestStatus::Accepted);Advance(0);return;
        }
        if(line=="BTTEMPO1 GET 1" && tempo_capability) { input+=TempoReply();return; }
        if(line=="BTTEST1 HELLO" || line=="BTTEST1 STATUS") { if(line=="BTTEST1 HELLO") {preview.NewSession(); publication.NewSession();} State(); return; }
        std::uint32_t f[5]{}; unsigned version=0,id=0;
        if(ParseSnapshotRequest(line.data(),line.size(),id,version)) { Snapshot(baseline.pattern,id,false); return; }
        if(SnapshotFields(line.data(),line.size(),"BTPREVIEW1 GET 1 ",f,2)) {
            const auto revision=f[1]?metadata.pending_id:metadata.working_id;
            input+="BTPREVIEW1 READ 1 "+std::to_string(f[0])+" "+std::to_string(f[1])+" "+std::to_string(metadata.published_id)+" "+std::to_string(revision)+"\n";
            Snapshot(f[1]?metadata.pending:metadata.working,f[0],true); return;
        }
        if(line=="BTTEST1 START" || line=="BTTEST1 STOP" || line=="BTTEST1 PAUSE" || line=="BTTEST1 CONTINUE") {
            CHECK_EQ(control.Submit(line=="BTTEST1 START"?PatternRequest::Start:line=="BTTEST1 STOP"?PatternRequest::Stop:
                line=="BTTEST1 PAUSE"?PatternRequest::Pause:PatternRequest::Continue),PatternRequestStatus::Accepted); Advance(0); return;
        }
        if(line=="BTGAIN1 GET 1") {
            const auto s=control.Snapshot(); char state[96];
            CHECK(FormatPatternGainState(s.gains,s.applied_gain_id,s.next_gain_id,state,sizeof(state))); input+=state; return;
        }
        PatternGainMessage gain;
        if(ParsePatternGains(line.data(),line.size(),gain)) {
            CHECK_EQ(control.SubmitGains(gain.gains,gain.id),PatternRequestStatus::Accepted);
            input+="BTGAIN1 SUBMITTED 1 "+std::to_string(gain.id)+"\n"; Advance(0); return;
        }
        SparsePreviewMessage delta;
        if(ParseSparsePreview(line.data(),line.size(),delta)) {
            const auto base=metadata.pending_id?metadata.pending_id:metadata.working_id;
            const auto result=preview.AcceptSparse(delta,0,metadata.pending_id?metadata.pending:metadata.working,base,publication.Busy());
            if(result==PublicationStatus::Ready) {
                SubmitPreview();
            } else if(result==PublicationStatus::Receiving && delta.kind==PublicationKind::Begin)
                input+="BTPREVIEW1 RECEIVING 1 "+std::to_string(delta.fields[0])+"\n";
            else if(result!=PublicationStatus::Receiving)
                input+="BTPREVIEW1 ERROR 1 "+std::to_string(delta.fields[0])+" "+std::to_string(unsigned(result))+"\n";
            return;
        }
        const bool is_preview=line.find("BTPREVIEW1")==0; PublicationMessage m;
        if(!ParsePublication(line.data(),line.size(),m,is_preview)) { CHECK(false); return; }
        auto& transfer=is_preview?preview:publication; const auto result=transfer.Accept(m,0,(is_preview?publication:preview).Busy());
        const auto prefix=is_preview?"BTPREVIEW1":"BTPUBLISH1";
        if(result==PublicationStatus::Ready && is_preview) SubmitPreview();
        else if(result==PublicationStatus::Ready) {
            CHECK(transfer.Freeze());
            CHECK_EQ(control.SubmitPattern(*transfer.Frozen(),transfer.Identity(),transfer.Tempo()),PatternRequestStatus::Accepted);
            input+=std::string(prefix)+" SUBMITTED 1 "+std::to_string(m.fields[0])+"\n"; Advance(0);
        } else if(result==PublicationStatus::Receiving && is_preview && m.kind==PublicationKind::Begin)
            input+="BTPREVIEW1 RECEIVING 1 "+std::to_string(m.fields[0])+"\n";
        else if(result!=PublicationStatus::Receiving) input+=std::string(prefix)+" ERROR 1 "+std::to_string(m.fields[0])+" "+std::to_string(unsigned(result))+"\n";
    }
    void Advance(unsigned count) {
        std::int16_t out[128]{}; control.AudioBlock(out,count,true); audio.insert(audio.end(),out,out+count);
        PatternAppliedRequest ack;
        while(control.TakeApplied(ack)) {
            const auto id=std::to_string(ack.publication_id);
            if(ack.request==PatternRequest::Tempo) {input+=TempoReply();}
            else if(ack.request==PatternRequest::Gains) { input+="BTGAIN1 APPLIED 1 "+id+"\n"; }
            else if(ack.request==PatternRequest::Preview) {
                CHECK(metadata.Accepted(preview,ack.publication_id,ack.result==PatternPlayerStatus::Success));
                input+=ack.result==PatternPlayerStatus::Success?"BTPREVIEW1 ACCEPTED 1 "+id+"\n":"BTPREVIEW1 REJECTED 1 "+id+" unsupported-pitch\n";
            } else if(ack.request==PatternRequest::PreviewApplied) {
                CHECK(metadata.Applied(ack.publication_id)); input+="BTPREVIEW1 APPLIED 1 "+id+"\n";
            } else if(ack.request==PatternRequest::PreviewSuperseded) {
                metadata.Superseded(ack.publication_id); input+="BTPREVIEW1 SUPERSEDED 1 "+id+"\n";
            } else if(ack.request==PatternRequest::Replace) {
                CHECK(publication.Complete(ack.publication_id,ack.result==PatternPlayerStatus::Success,baseline.pattern));
                if(ack.result==PatternPlayerStatus::Success) {metadata.Published(baseline.pattern,ack.publication_id); input+="BTPUBLISH1 APPLIED 1 "+id+"\n";}
                else input+="BTPUBLISH1 REJECTED 1 "+id+" playing-or-paused\n";
            } else input+="BTTEST1 "+std::string(ack.request==PatternRequest::Start?"STARTED":ack.request==PatternRequest::Stop?"STOPPED":
                ack.request==PatternRequest::Pause?"PAUSED":"CONTINUED")+"\n";
        }
    }
};
struct PreviewSession {
    PreviewPort* port=new PreviewPort;
    BringUpSerial serial;
    explicit PreviewSession(FILE* log=nullptr):serial(log,std::unique_ptr<SerialTransport>(port)) {}
    LocalPatternEditor editor; unsigned now=0,step_ms=10;
    void Tick() { serial.Tick(now); serial.SyncEditor(editor,now); now+=step_ms; }
    void Pump(unsigned steps=250) { for(unsigned i=0;i<steps;++i) Tick(); }
    void Note(unsigned value) { CHECK(editor.Apply(EditorAction::SetValue,value)); Tick(); }
};
}
TEST_CASE(AutomaticPreviewPcmRestorePublicationAndLegacyFallback) {
    PreviewSession s; s.Pump(); CHECK(s.editor.Ready()); CHECK(!s.editor.Dirty());
    CHECK(s.port->output.find("BTPREVIEW1 GET 1 ")!=std::string::npos);
    CHECK(s.editor.Apply(EditorAction::Down)); s.Note(60); CHECK(s.editor.Dirty()); s.Pump();
    CHECK_EQ(s.port->metadata.working.cells[1][0].note,60); CHECK_EQ(s.port->baseline.pattern.cells[1][0].note,NOTE_OFF);
    CHECK(s.editor.Dirty()); CHECK(s.serial.Start()); s.Pump(30); s.port->Advance(12);
    for(auto sample:s.port->audio) { if(sample) CHECK_EQ(sample,11); }
    CHECK_EQ(s.port->audio.size(),12);
    for(unsigned i=0;i<12;++i) CHECK_EQ(s.port->audio[i],11);
    CHECK_EQ(s.port->audio.back(),11); CHECK(s.serial.Stop()); s.Pump(30);
    CHECK(s.editor.Apply(EditorAction::Restore)); s.Tick(); s.Pump(); CHECK(!s.editor.Dirty());
    CHECK_EQ(s.port->metadata.working.cells[1][0].note,NOTE_OFF);
    CHECK(s.serial.Start()); s.Pump(30); s.port->Advance(12); CHECK_EQ(s.port->audio.back(),0);
    CHECK(s.serial.Stop()); s.Pump(30); s.Note(60);
    CHECK(s.serial.Publish(s.editor,s.now)); CHECK(s.editor.Locked()); s.Pump(400);
    CHECK(!s.editor.Dirty()); CHECK_EQ(s.port->baseline.pattern.cells[1][0].note,60);
    CHECK_EQ(s.port->metadata.working.cells[1][0].note,60);
    CHECK(s.editor.CanUndo()); CHECK(s.editor.Undo()); s.Tick(); s.Pump(400);
    CHECK(s.editor.Dirty()); CHECK_EQ(s.port->metadata.working.cells[1][0].note,NOTE_OFF);
    CHECK_EQ(s.port->baseline.pattern.cells[1][0].note,60);
    CHECK(s.editor.Redo()); s.Tick(); s.Pump(400); CHECK(!s.editor.Dirty());
    CHECK_EQ(s.port->metadata.working.cells[1][0].note,60);
    PreviewSession legacy; legacy.port->capability=false; legacy.Pump(); CHECK(legacy.editor.Ready());
    CHECK(legacy.editor.Apply(EditorAction::Down)); legacy.Note(60); legacy.Pump();
    CHECK(legacy.port->output.find("BTPREVIEW1")==std::string::npos); CHECK_EQ(legacy.port->metadata.working.cells[1][0].note,NOTE_OFF);
}
TEST_CASE(AutomaticPreviewRejectionReconnectAndF4InFlight) {
    PreviewSession s; s.Pump(); CHECK(s.editor.Apply(EditorAction::Down)); s.Note(61); s.Pump();
    CHECK(s.editor.Dirty()); CHECK_EQ(s.editor.Draft()->cells[1][0].note,61);
    CHECK(std::strstr(s.serial.PublicationStatus(),"unsupported-pitch"));
    const auto sent=s.port->output; s.Pump(); CHECK_EQ(s.port->output.find("BTPREVIEW1 BEGIN",sent.size()),std::string::npos);
    s.port->online=false; s.Tick(); CHECK(s.editor.Ready()); CHECK(s.editor.Locked()); s.port->online=true; s.Pump(400);
    CHECK(s.editor.Ready()); CHECK_EQ(s.editor.Draft()->cells[1][0].note,61); CHECK(s.editor.Dirty());
    CHECK(s.serial.ReconnectRecoveryPending());CHECK(!s.serial.Start());
    CHECK(s.serial.RestoreReconnectDraft(s.editor,s.now)); // Discard only the rejected local edit.
    CHECK(s.serial.ReconnectRecoveryPending());CHECK(!s.editor.Dirty());
    CHECK(s.serial.Publish(s.editor,s.now));s.Pump(700);CHECK(!s.serial.ReconnectRecoveryPending());
    s.Note(60); s.now+=100; s.Tick(); s.Tick(); // Partial BEGIN in flight.
    CHECK(s.editor.Apply(EditorAction::Restore)); s.Tick(); s.Pump(400);
    CHECK_EQ(s.port->metadata.working.cells[1][0].note,NOTE_OFF); CHECK(!s.editor.Dirty());
    CHECK(s.serial.Start()); s.Pump(30); s.Note(60); s.Pump(100);
    CHECK(!s.serial.Publish(s.editor,s.now)); // Playing publication remains blocked.
    CHECK(s.serial.Pause()); s.Pump(60); // Transport interrupts preview at complete line boundaries.
    CHECK(s.serial.Paused()); s.Pump(400);
    CHECK(s.serial.Continue()); s.Pump(30); s.port->Advance(1); s.Pump(400);
    CHECK_EQ(s.port->metadata.working.cells[1][0].note,60);
}

TEST_CASE(AutomaticPreviewF5SelectedRevisionAndPausePriorityDuringPartialTransfer) {
    PreviewSession s; s.Pump(); CHECK(s.editor.Apply(EditorAction::Down)); s.Note(61);
    s.now+=100; s.Tick(); s.Tick(); // Older unsupported revision's BEGIN is partially written.
    s.Note(60); CHECK(s.serial.Publish(s.editor,s.now)); const auto cursor=s.editor.Cursor();
    CHECK(!s.editor.Apply(EditorAction::Restore)); s.Pump(400);
    CHECK(!s.editor.Dirty()); CHECK_EQ(s.editor.Cursor().row,cursor.row);
    CHECK_EQ(s.port->baseline.pattern.cells[1][0].note,60); CHECK_EQ(s.port->metadata.working.cells[1][0].note,60);
    const auto revision=s.port->metadata.published_id; s.Pump(300); CHECK_EQ(s.port->metadata.published_id,revision);
    CHECK(s.serial.Start()); s.Pump(20); CHECK(s.editor.Apply(EditorAction::Restore));
    const auto mark=s.port->output.size();
    CHECK(s.editor.Apply(EditorAction::NoteOff)); s.Tick(); s.now+=100;
    for(unsigned i=0;i<80 && s.port->output.find("BTPREVIEW1 BEGIN",mark)==std::string::npos;++i) s.Tick();
    const auto begin=s.port->output.find("BTPREVIEW1 BEGIN",mark); CHECK(begin!=std::string::npos);
    CHECK(s.serial.Pause()); s.Pump(100);
    const auto pause=s.port->output.find("BTTEST1 PAUSE\n",begin);
    const auto commit=s.port->output.find("BTPREVIEW1 COMMIT",begin);
    CHECK(pause!=std::string::npos); CHECK(commit!=std::string::npos); CHECK(pause<commit);
    CHECK(s.serial.Paused()); CHECK(s.serial.Stop()); s.Pump(30); CHECK(s.serial.Stopped());
}
TEST_CASE(HostPreviewMalformedReadbackNeverPublishesOrChangesDirtyBaseline) {
    HostPatternPreview p; Discover(p); auto b=PreviewBaseline();
    char request[96]; std::size_t n=0; CHECK(p.BeginRead(1,0,request,sizeof(request),n));
    CHECK(!Reply(p,"BTPREVIEW1 READ 2 1 0 0 0"));
    CHECK(!Reply(p,"BTPREVIEW1 READ 1 2 0 0 0"));
    CHECK(Reply(p,"BTPREVIEW1 READ 1 1 0 0 0"));
    CHECK(Reply(p,"BTPREVIEW1 BEGIN 2 1 2 1 12753 2"));
    CHECK(Reply(p,"BTPREVIEW1 CELL 2 1 0 60 7 2"));
    CHECK(p.Recovering()); CHECK(!p.RecoveredDraft());
    Discover(p); Read(p,b.pattern,2,0,0); CHECK(p.RecoveredDraft());
    LocalPatternEditor editor; std::optional<LivePlaybackView> live=LivePlaybackView{true,true,{false,false,0,0,0,2,1}};
    live->device_pattern=b; editor.Sync(live); CHECK(editor.Ready());
    auto edited=b.pattern; edited.cells[0][0].note=61; CHECK(editor.RecoverDraft(edited));
    CHECK(editor.Dirty()); CHECK_EQ(editor.Baseline()->pattern.cells[0][0].note,60);
}

TEST_CASE(HostPreviewLateReceiptAndFreshCleanReconnectDoNotResend) {
    HostPatternPreview p; auto baseline=PreviewBaseline(); Discover(p); Read(p,baseline.pattern,1,0,0);
    auto draft=baseline.pattern; draft.cells[1][0]={60,7}; p.Observe(draft,0); CHECK(p.TryBegin(baseline,75));
    for(unsigned i=0;p.Sending() && i<130;++i) {
        char line[96]; std::size_t n=0; CHECK(p.FormatLine(line,sizeof(line),n)); p.BeforeWrite(); p.LineComplete();
    }
    // USB backpressure may delay RECEIVING until after COMMIT was transmitted.
    CHECK(Reply(p,"BTPREVIEW1 RECEIVING 1 1")); CHECK(Reply(p,"BTPREVIEW1 SUBMITTED 1 1"));
    CHECK(Reply(p,"BTPREVIEW1 ACCEPTED 1 1")); CHECK(Reply(p,"BTPREVIEW1 APPLIED 1 1"));
    Discover(p,2,1); Read(p,draft,2,0,1); CHECK_EQ(p.Phase(),HostPreviewPhase::Synchronized);
    p.RetainLocal(false); p.Disconnect(); Discover(p,3,2); auto remote=draft; remote.cells[0][0]={NOTE_EMPTY,7};
    Read(p,remote,3,0,2); CHECK(SamePattern(*p.RecoveredDraft(),remote)); CHECK(!p.TryBegin(baseline,1000));
}

TEST_CASE(HostGainSerialPcmTransportPreviewPublicationAndReconnect) {
    PreviewSession s; s.port->gain_capability=true;
    Pcm16ChannelGains initial; initial.channels[0]=32768;
    CHECK_EQ(s.port->control.SubmitGains(initial,1),PatternRequestStatus::Accepted); s.port->Advance(0);
    s.Pump(); CHECK(s.serial.ChannelGainsAvailable()); CHECK_EQ(s.serial.ChannelGains()->gains.channels[0],32768u);
    CHECK(s.port->output.find("BTGAIN1 SET")==std::string::npos);
    const auto accepted=*s.serial.ChannelGains();
    s.port->input+="BTGAIN1 STATE 1 "+std::string(300,'9')+"\n";
    s.port->input+="BTGAIN1 STATE 1 1 2 65537 0 0 0 0 0 0 0\n";
    s.Tick(); CHECK(s.serial.Connected()); CHECK(s.editor.Ready());
    CHECK_EQ(s.serial.ChannelGains()->gains.channels[0],accepted.gains.channels[0]);
    CHECK(s.serial.Start()); s.Pump(30); s.port->Advance(1); CHECK_EQ(s.port->audio.back(),6); // ties away from zero
    // A queued complete gain line must yield to transport before its first byte.
    auto first=initial; first.channels[0]=16384; CHECK(s.serial.RequestChannelGains(first));
    const auto ordering=s.port->output.size(); CHECK(s.serial.Pause()); s.Pump(100);
    const auto pause=s.port->output.find("BTTEST1 PAUSE",ordering);
    const auto gain=s.port->output.find("BTGAIN1 SET",ordering);
    CHECK(pause!=std::string::npos); CHECK(gain!=std::string::npos); CHECK(pause<gain);
    CHECK(s.serial.Continue()); s.Pump(40);
    auto desired=initial; desired.channels[0]=0; CHECK(s.serial.RequestChannelGains(desired));
    s.port->limit=1; s.Tick(); s.Tick(); CHECK(s.serial.Pause());
    s.Pump(400); CHECK(s.serial.Paused()); CHECK_EQ(s.serial.ChannelGains()->gains.channels[0],0u);
    CHECK(!s.editor.Dirty()); CHECK(!s.editor.CanUndo());
    CHECK(s.serial.Continue()); s.Pump(40); s.port->Advance(1); CHECK_EQ(s.port->audio.back(),0);
    CHECK(s.editor.Apply(EditorAction::Down)); s.Note(60); s.Pump(1000); CHECK(s.editor.Dirty());
    CHECK(s.serial.Stop()); s.Pump(50); CHECK(s.serial.Publish(s.editor,s.now)); s.Pump(1000);
    CHECK(!s.editor.Dirty()); CHECK_EQ(s.serial.ChannelGains()->gains.channels[0],0u);
    CHECK_EQ(s.port->baseline.pattern.cells[1][0].note,60);
    s.port->online=false; s.Tick(); CHECK(!s.serial.ChannelGainsAvailable()); CHECK(!s.serial.DesiredChannelGains());
    const auto offset=s.port->output.size(); s.port->online=true; s.Pump(1000);
    CHECK(s.serial.ChannelGainsAvailable()); CHECK_EQ(s.serial.ChannelGains()->gains.channels[0],0u);
    CHECK(s.port->output.find("BTGAIN1 SET",offset)==std::string::npos);
    PreviewSession legacy; legacy.Pump(); CHECK(!legacy.serial.RequestChannelGains(initial));
    CHECK(legacy.port->output.find("BTGAIN1")==std::string::npos);
}

TEST_CASE(WindowsDiagnosticGainSubmissionOnceLeavesPatternAndTransportIndependent) {
    PreviewSession s; s.port->gain_capability=true; s.Pump();
    const auto baseline=s.port->baseline.pattern;
    BroTracker::DiagnosticChannelGainRequest config("16384,65536,65536,65536,65536,65536,65536,65536");
    BroTracker::Pcm16ChannelGains request;
    CHECK(config.TakeRequest(s.serial.Connected(),s.serial.ChannelGainsSupported(),s.serial.ChannelGainsSynchronized(),request));
    CHECK(s.serial.RequestChannelGains(request)); s.Pump();
    CHECK_EQ(s.serial.ChannelGains()->gains.channels[0],16384u);
    CHECK(s.serial.ChannelGainsSynchronized()); CHECK(!s.serial.Playing()); CHECK(!s.editor.Dirty()); CHECK(!s.editor.CanUndo());
    CHECK(BroTracker::SamePattern(baseline,s.port->baseline.pattern));
    const auto after=s.port->output.size();
    CHECK(!config.TakeRequest(true,true,true,request)); s.Pump();
    CHECK(s.port->output.find("BTGAIN1 SET",after)==std::string::npos);
    s.port->online=false; s.Tick(); CHECK(!config.TakeRequest(false,false,false,request));
    s.port->online=true; s.Pump(500); CHECK(!config.TakeRequest(true,true,true,request));
    CHECK_EQ(s.serial.ChannelGains()->gains.channels[0],16384u);
    CHECK(s.port->output.find("BTGAIN1 SET",after)==std::string::npos);
}

TEST_CASE(PreviewReadyWritesHaveBoundedServiceLatency) {
    PreviewSession s; s.port->limit=96;
    s.port->baseline.pattern.active_rows=16; s.port->baseline.pattern.active_channels=2;
    NativeRateSampleBindings bindings{}; bindings.count=1;
    bindings.bindings[0]={7,60,{s.port->pcm,64,100}};
    CHECK_EQ(s.port->control.InitializeAudio(12753,100,s.port->baseline.pattern,bindings),PatternPlayerStatus::Success);
    s.port->metadata.working=s.port->baseline.pattern;
    s.Pump(); CHECK(s.editor.Ready());
    CHECK(s.editor.Apply(EditorAction::Down)); s.Note(60);
    s.now+=100;
    // Ready I/O must drain a complete small transfer without one SDL frame per cell.
    s.Tick(); s.Tick();
    CHECK(s.port->output.find("BTPREVIEW1 COMMIT")!=std::string::npos);
}
TEST_CASE(PreviewResetDiscardsOldDraftButPoweredReconnectRetainsWorking) {
    HostPatternPreview p; auto baseline=PreviewBaseline();
    Discover(p,5,4); auto working=baseline.pattern; working.cells[0][0].note=62;
    Read(p,working,1,0,4); CHECK(SamePattern(*p.RecoveredDraft(),working));
    p.RecoveredInstalled(); p.RetainLocal(true); p.Disconnect();
    Discover(p,5,4); Read(p,working,2,0,4);
    CHECK(SamePattern(*p.RecoveredDraft(),working));
    p.RecoveredInstalled(); p.Disconnect(); Discover(p,1,0);
    Read(p,baseline.pattern,3,0,0);
    CHECK(SamePattern(*p.RecoveredDraft(),baseline.pattern));
    CHECK_EQ(p.Phase(),HostPreviewPhase::Synchronized);
    CHECK(!p.TryBegin(baseline,1000));
}

TEST_CASE(PreviewDelayedReadbackPreservesNewerEditsAndFreshHostAdoptsPoweredWorking) {
    HostPatternPreview p; auto baseline=PreviewBaseline(); Discover(p,5,4);
    auto working=baseline.pattern; working.cells[0][0].note=62;
    Read(p,working,1,0,4); CHECK(SamePattern(*p.RecoveredDraft(),working));
    CHECK_EQ(p.Phase(),HostPreviewPhase::Synchronized);
    CHECK(!p.TryBegin(baseline,1000)); // New host must not restore its boot baseline.
    p.RecoveredInstalled(); auto draft=working; draft.cells[0][0].note=63;
    p.Observe(draft,1100); CHECK(p.TryBegin(baseline,1175)); Sent(p,5);
    CHECK(Reply(p,"BTPREVIEW1 ACCEPTED 1 5")); CHECK(Reply(p,"BTPREVIEW1 APPLIED 1 5"));
    auto newer=draft; newer.cells[0][0].note=64; p.Observe(newer,1200);
    Discover(p,6,5); Read(p,draft,2,0,5);
    CHECK(SamePattern(*p.RecoveredDraft(),newer));
    CHECK(p.TryBegin(baseline,1300)); Sent(p,6);
    CHECK(Reply(p,"BTPREVIEW1 ACCEPTED 1 6")); CHECK(Reply(p,"BTPREVIEW1 APPLIED 1 6"));
    Discover(p,7,6); Read(p,newer,3,0,6);
    CHECK_EQ(p.Phase(),HostPreviewPhase::Synchronized);
}

TEST_CASE(PreviewServiceStopsOnBackpressureWithoutLosingLatestRevision) {
    PreviewSession s; s.Pump(); CHECK(s.editor.Apply(EditorAction::Down)); s.Note(60);
    s.port->limit=0; s.now+=100; s.Tick();
    const auto before=s.port->writes; s.Tick(); CHECK_EQ(s.port->writes,before+1);
    CHECK(s.serial.Connected()); CHECK(s.editor.Dirty());
    CHECK(s.editor.Apply(EditorAction::Restore)); s.Tick();
    s.port->limit=3; s.Pump(500);
    CHECK(SamePattern(s.port->metadata.working,s.port->baseline.pattern));
    CHECK(!s.editor.Dirty()); CHECK(s.serial.Connected());
}

TEST_CASE(PreviewResetAfterFirstReceiptBeforeNextRefreshDropsStaleDraft) {
    HostPatternPreview p; auto baseline=PreviewBaseline(); Discover(p); Read(p,baseline.pattern,1,0,0);
    auto draft=baseline.pattern; draft.cells[0][0].note=62;
    p.Observe(draft,100); CHECK(p.TryBegin(baseline,175)); Sent(p,1);
    p.RetainLocal(true); p.Disconnect(); Discover(p,1,0);
    Read(p,baseline.pattern,2,0,0);
    CHECK(SamePattern(*p.RecoveredDraft(),baseline.pattern));
    CHECK(!p.TryBegin(baseline,1000));
}

TEST_CASE(PreviewStopDuringTransferAndRecoveryPreservesDraftWithoutF5) {
    for(bool dirty : {false,true}) for(bool recovery : {false,true}) {
        PreviewSession s; s.Pump(); CHECK(s.serial.Start()); s.Pump(30);
        if(dirty) { CHECK(s.editor.Apply(EditorAction::Down)); s.Note(60); }
        s.port->limit=1; s.now+=100; s.Tick(); s.Tick();
        if(recovery) { s.port->online=false; s.Tick(); s.port->online=true; s.Pump(1000); }
        const auto draft=*s.editor.Draft(); const auto baseline=*s.editor.Baseline();
        const auto mark=s.port->output.size(); CHECK(s.serial.Stop()); s.port->limit=3; s.Pump(1000);
        CHECK(s.serial.Stopped()); CHECK(s.serial.Connected()); CHECK(s.editor.Ready());
        CHECK(SamePattern(draft,*s.editor.Draft())); CHECK(SamePattern(baseline.pattern,s.editor.Baseline()->pattern));
        CHECK(s.port->output.find("BTTEST1 STOP\n",mark)!=std::string::npos);
        CHECK(s.port->output.find("BTTEST1 START\n",mark)==std::string::npos);
        CHECK(s.port->output.find("BTPUBLISH1 BEGIN",mark)==std::string::npos);
    }
}

TEST_CASE(PreviewDiagnosticsCorrelateLocalRevisionAndWireTimestamps) {
    BroTracker::ConfigureHostLogging(BroTracker::HostLogMode::Debug);
    FILE* log=std::tmpfile(); CHECK(log!=nullptr);
    {
        PreviewSession s(log); s.Pump();
        CHECK(s.editor.Apply(EditorAction::Down)); s.Note(60); s.Pump();
        std::rewind(log); std::string text; char chunk[256];
        while(std::fgets(chunk,sizeof(chunk),log)) text+=chunk;
        CHECK(text.find("[host_ms=")!=std::string::npos);
        CHECK(text.find("local draft changed: checksum=")!=std::string::npos);
        CHECK(text.find("TX complete: BTPREVIEW1 COMMIT")!=std::string::npos);
        CHECK(text.find("RX: BTPREVIEW1 APPLIED")!=std::string::npos);
    }
    std::fclose(log);
    BroTracker::ConfigureHostLogging(BroTracker::HostLogMode::Basic);
}

TEST_CASE(PreviewAsyncOwnedCellCannotBeReplacedByStopAtZeroReportedOffset) {
    for(unsigned completion : {3u,96u}) {
        PreviewSession s; s.Pump(); CHECK(s.serial.Start()); s.Pump(30);
        CHECK(s.editor.Apply(EditorAction::Down)); s.Note(60); const auto draft=*s.editor.Draft();
        s.port->asynchronous=true; s.port->limit=96; s.now+=100;
        for(unsigned i=0;i<300 && s.port->owned_write.find("BTPREVIEW1 CELL")!=0;++i) {
            if(!s.port->owned_write.empty()) s.port->CompleteWrite();
            s.Tick();
        }
        CHECK(s.port->owned_write.find("BTPREVIEW1 CELL")==0);
        const auto cell=s.port->owned_write; CHECK(s.serial.Stop());
        const auto before=s.port->output.size(); s.Tick(); s.Tick(); // Backpressure must retain payload.
        CHECK_EQ(s.port->owned_write,cell); CHECK(!s.port->ownership_violation);
        s.port->CompleteWrite(completion); s.Tick();
        for(unsigned i=0;i<500 && !s.serial.Stopped();++i) {
            if(!s.port->owned_write.empty()) s.port->CompleteWrite(completion);
            s.Tick();
        }
        CHECK(!s.port->ownership_violation); CHECK(s.serial.Stopped()); CHECK(s.serial.Connected());
        CHECK(SamePattern(draft,*s.editor.Draft()));
        const auto wire=s.port->output.substr(before);
        CHECK(wire.find("BTTEST1 STOP\n")!=std::string::npos);
        CHECK(wire.find("BTTEST1 START\n")==std::string::npos);
        CHECK(wire.find("BTPUBLISH1 BEGIN")==std::string::npos);
    }
}

TEST_CASE(PreviewAsyncStopDisconnectRecoveryRetainsDraftWithoutReplay) {
    PreviewSession s; s.Pump(); CHECK(s.serial.Start()); s.Pump(30);
    CHECK(s.editor.Apply(EditorAction::Down)); s.Note(60); const auto draft=*s.editor.Draft();
    s.port->asynchronous=true; s.port->limit=96; s.now+=100;
    for(unsigned i=0;i<300 && s.port->owned_write.find("BTPREVIEW1 CELL")!=0;++i) {
        if(!s.port->owned_write.empty()) { s.port->CompleteWrite(); }
        s.Tick();
    }
    CHECK(s.port->owned_write.find("BTPREVIEW1 CELL")==0); CHECK(s.serial.Stop()); s.Tick();
    CHECK(!s.port->ownership_violation);
    s.port->online=false; s.Tick(); CHECK(s.editor.Ready()); CHECK(s.editor.Locked());
    const auto mark=s.port->output.size(); s.port->asynchronous=false; s.port->online=true; s.Pump(1000);
    CHECK(s.serial.Connected()); CHECK(s.serial.Playing()); CHECK(SamePattern(draft,*s.editor.Draft()));
    const auto recovery=s.port->output.substr(mark);
    CHECK(recovery.find("BTTEST1 START\n")==std::string::npos);
    CHECK(recovery.find("BTTEST1 STOP\n")==std::string::npos);
    CHECK(recovery.find("BTPUBLISH1 BEGIN")==std::string::npos);
    CHECK(s.serial.Stop()); s.Pump(100); CHECK(s.serial.Stopped());
}

TEST_CASE(PreviewLatestAppliedRevisionNeedNotReadBackObsoleteCandidate) {
    HostPatternPreview p; const auto baseline=PreviewBaseline(); Discover(p); Read(p,baseline.pattern,1,0,0);
    auto first=baseline.pattern; first.cells[1][0]={60,7}; p.Observe(first,100);
    CHECK(p.TryBegin(baseline,175)); Sent(p,1);
    auto latest=first; latest.cells[0][0]={NOTE_EMPTY,7}; p.Observe(latest,200);
    CHECK(Reply(p,"BTPREVIEW1 ACCEPTED 1 1",210)); CHECK(Reply(p,"BTPREVIEW1 APPLIED 1 1",220));
    Discover(p,2,1);
    CHECK(p.TryBegin(baseline,275)); // No obsolete-candidate GET round trip.
    Sent(p,2); CHECK(Reply(p,"BTPREVIEW1 ACCEPTED 1 2")); CHECK(Reply(p,"BTPREVIEW1 APPLIED 1 2"));
    Discover(p,3,2); Read(p,latest,2,0,2); CHECK_EQ(p.Phase(),HostPreviewPhase::Synchronized);
}

TEST_CASE(PreviewAsyncRepeatedEditsConvergeAndDoNotReplaceFrozenLines) {
    for(unsigned slice : {16u,2u}) {
        PreviewSession s; s.port->limit=96;
        s.port->baseline.pattern.active_rows=16; s.port->baseline.pattern.active_channels=3;
        NativeRateSampleBindings bindings{}; bindings.count=1; bindings.bindings[0]={7,60,{s.port->pcm,64,100}};
        CHECK_EQ(s.port->control.InitializeAudio(12753,100,s.port->baseline.pattern,bindings),PatternPlayerStatus::Success);
        s.port->metadata.working=s.port->baseline.pattern; s.Pump();
        CHECK(s.editor.Apply(EditorAction::Down)); s.Note(60);
        s.port->asynchronous=true; s.step_ms=slice; s.now+=100;
        unsigned cells=0; bool latest=false;
        for(unsigned i=0;i<2000;++i) {
            if(!s.port->owned_write.empty()) {
                if(s.port->owned_write.find("BTPREVIEW1 CELL")==0) {
                    ++cells;
                    if(cells==5) {CHECK(s.editor.Apply(EditorAction::NoteOff)); s.serial.SyncEditor(s.editor,s.now);}
                    if(cells==8) {CHECK(s.editor.Apply(EditorAction::SetValue,60)); s.serial.SyncEditor(s.editor,s.now);}
                    if(cells==10) {CHECK(s.editor.Apply(EditorAction::Clear)); s.serial.SyncEditor(s.editor,s.now); latest=true;}
                }
                s.port->CompleteWrite();
            }
            s.Tick();
            if(latest && SamePattern(s.port->metadata.working,*s.editor.Draft()) &&
                std::strstr(s.serial.PublicationStatus(),"synchronized")) break;
        }
        CHECK(latest); CHECK(!s.port->ownership_violation); CHECK(s.serial.Connected());
        CHECK(SamePattern(s.port->metadata.working,*s.editor.Draft()));
        CHECK_EQ(s.port->baseline.pattern.cells[1][0].note,NOTE_OFF);
        CHECK(s.editor.Dirty()); CHECK(s.port->output.find("BTPUBLISH1 BEGIN")==std::string::npos);
    }
}

TEST_CASE(PreviewAsyncEditsDuringStartedReadbackDrainThenConverge) {
    PreviewSession s; s.Pump(); CHECK(s.editor.Apply(EditorAction::Down));
    s.port->asynchronous=true; s.port->limit=96; s.port->hold_snapshot=true;
    s.Note(60); s.now+=100;
    for(unsigned i=0;i<500 && s.port->delayed_snapshot.empty();++i) {
        if(!s.port->owned_write.empty()) {s.port->CompleteWrite();}
        s.Tick();
    }
    CHECK(!s.port->delayed_snapshot.empty());
    CHECK(s.editor.Apply(EditorAction::Clear)); s.serial.SyncEditor(s.editor,s.now);
    const auto latest=*s.editor.Draft(); const auto mark=s.port->output.size();
    for(unsigned i=0;i<10;++i) s.Tick();
    CHECK(s.port->output.find("BTPREVIEW1 BEGIN",mark)==std::string::npos);
    s.port->input+=s.port->delayed_snapshot; s.port->delayed_snapshot.clear(); s.port->hold_snapshot=false;
    for(unsigned i=0;i<1000;++i) {
        if(!s.port->owned_write.empty()) {s.port->CompleteWrite(3);}
        s.Tick();
        if(SamePattern(s.port->metadata.working,latest) && std::strstr(s.serial.PublicationStatus(),"synchronized")) break;
    }
    CHECK(!s.port->ownership_violation); CHECK(s.serial.Connected());
    CHECK(SamePattern(latest,*s.editor.Draft())); CHECK(SamePattern(latest,s.port->metadata.working));
    CHECK(s.editor.Dirty()); CHECK_EQ(s.editor.Baseline()->pattern.cells[1][0].note,NOTE_OFF);
}

TEST_CASE(HostPreviewUnknownInstrumentStaysExplicitAndDoesNotBecomeApplied) {
    HostPatternPreview p; const auto baseline=PreviewBaseline(); Discover(p); Read(p,baseline.pattern,1,0,0);
    p.RecoveredInstalled(); auto draft=baseline.pattern; draft.cells[0][0]={60,99};
    p.Observe(draft,10); CHECK(p.TryBegin(baseline,85)); Sent(p,1);
    CHECK(Reply(p,"BTPREVIEW1 REJECTED 1 1 unknown-instrument"));
    CHECK_EQ(p.Phase(),HostPreviewPhase::Rejected); CHECK(std::strstr(p.Status(),"unknown-instrument"));
    CHECK(std::strstr(p.Status(),"draft not playing"));
    CHECK(!Reply(p,"BTPREVIEW1 APPLIED 1 1"));
    Discover(p,2); CHECK(!p.TryBegin(baseline,1000));
    CHECK_EQ(draft.cells[0][0].instrument,99); CHECK_EQ(draft.cells[0][0].note,60);
    CHECK_EQ(baseline.pattern.cells[0][0].instrument,7);
}

TEST_CASE(HostSerialStalePreviewReadsBackWithoutReplayingDraftOrInterruptingPlayback) {
    for (const bool sparse : {false,true}) {
        PreviewSession s;
        s.port->sparse_capability=sparse;
        s.Pump();
        CHECK(s.editor.Ready());
        CHECK(s.serial.Start());
        s.Pump(30);
        CHECK(s.serial.Playing());
        s.port->Advance(4);
        const auto sample=s.port->control.Snapshot().next_sample;
        const auto baseline=*s.editor.Baseline();
        const auto mark=s.port->output.size();
        s.port->reject_stale_preview=true;
        CHECK(s.editor.Apply(EditorAction::Down));
        s.Note(60);
        const auto draft=*s.editor.Draft();
        s.Pump(500);
        CHECK(!s.port->reject_stale_preview);
        const auto wire=s.port->output.substr(mark);
        const auto begin=wire.find(sparse ? "BTPREVIEW1 DBEGIN " : "BTPREVIEW1 BEGIN ");
        CHECK(begin!=std::string::npos);
        const auto commit=wire.find(sparse ? "BTPREVIEW1 DCOMMIT " : "BTPREVIEW1 COMMIT ",begin);
        CHECK(commit!=std::string::npos);
        CHECK(wire.find("BTPREVIEW1 GET 1 ",commit)!=std::string::npos);
        CHECK(wire.find("BTPREVIEW1 BEGIN ",commit)==std::string::npos);
        CHECK(wire.find("BTPREVIEW1 DBEGIN ",commit)==std::string::npos);
        CHECK(wire.find("BTPUBLISH1 BEGIN")==std::string::npos);
        for (const auto* command : {"START","STOP","PAUSE","CONTINUE"})
            CHECK(wire.find(std::string("BTTEST1 ")+command)==std::string::npos);
        CHECK(s.editor.Dirty());
        CHECK(!s.editor.Locked());
        CHECK(SamePattern(*s.editor.Draft(),draft));
        CHECK(SamePattern(s.port->metadata.working,baseline.pattern));
        CHECK(s.serial.Playing());
        CHECK_EQ(s.port->control.Snapshot().transport,PatternTransportState::Playing);
        CHECK_EQ(s.port->control.Snapshot().fault,PatternFault::None);
        CHECK_EQ(s.port->control.Snapshot().next_sample,sample);
        s.port->Advance(4);
        CHECK_EQ(s.port->control.Snapshot().next_sample,sample+4);
    }
}

TEST_CASE(SparseSerialAsyncCrossChannelLatestStopAndReconnect) {
    for(unsigned fragment:{3u,96u}) {
        PreviewSession s; s.port->sparse_capability=true;
        s.port->baseline.pattern.active_rows=32; s.port->baseline.pattern.active_channels=8;
        NativeRateSampleBindings bindings{}; bindings.count=1;bindings.bindings[0]={7,60,{s.port->pcm,64,100}};
        CHECK_EQ(s.port->control.InitializeAudio(12753,100,s.port->baseline.pattern,bindings),PatternPlayerStatus::Success);
        s.port->metadata.working=s.port->baseline.pattern;
        s.Pump(); CHECK(s.editor.Ready()); CHECK(s.serial.Start());s.Pump(30);
        const auto start=s.port->output.size(); CHECK(s.editor.Apply(EditorAction::Down)); s.Note(60);
        s.port->asynchronous=true; s.port->limit=96; s.now+=100;
        bool edited=false,stopped=false;
        for(unsigned i=0;i<2000;++i) {
            if(!s.port->owned_write.empty()) {
                if(!edited && s.port->owned_write.find("BTPREVIEW1 DCELL")==0) {
                    CHECK(s.editor.Apply(EditorAction::Clear));
                    CHECK(s.editor.Apply(EditorAction::NextChannel));
                    CHECK(s.editor.Apply(EditorAction::SetValue,60)); // explicit instrument selection is a separate edit
                    CHECK(s.editor.Apply(EditorAction::Right)); CHECK(s.editor.Apply(EditorAction::SetValue,7));
                    s.serial.SyncEditor(s.editor,s.now); edited=true;
                    CHECK(s.serial.Stop()); stopped=true;
                    const auto frozen=s.port->owned_write; s.Tick();s.Tick(); CHECK_EQ(s.port->owned_write,frozen);
                }
                s.port->CompleteWrite(fragment);
            }
            s.Tick();
            if(edited && SamePattern(s.port->metadata.working,*s.editor.Draft()) &&
                std::strstr(s.serial.PublicationStatus(),"synchronized") && s.serial.Stopped()) break;
        }
        CHECK(edited && stopped); CHECK(!s.port->ownership_violation); CHECK(s.serial.Connected());
        CHECK(SamePattern(s.port->metadata.working,*s.editor.Draft())); CHECK(s.editor.Dirty());
        const auto wire=s.port->output.substr(start);
        CHECK(wire.find("BTPREVIEW1 BEGIN")==std::string::npos);
        CHECK(wire.find("BTPREVIEW1 GET")==std::string::npos); // matched ACK chain, no per-edit full readback
        CHECK(wire.find("BTTEST1 STOP\n")!=std::string::npos);
        CHECK(wire.find("BTPUBLISH1 BEGIN")==std::string::npos);
        CHECK_EQ(s.port->metadata.working.cells[1][1].instrument,7);
        const auto saved=*s.editor.Draft(); s.port->online=false;s.Tick();CHECK(s.editor.Ready()); CHECK(s.editor.Locked());
        s.port->asynchronous=false;s.port->online=true;s.Pump(1000);
        CHECK(s.serial.Connected());CHECK(!s.serial.Playing() && !s.serial.Paused());CHECK(SamePattern(saved,*s.editor.Draft()));
    }
}

TEST_CASE(SparseSerialModeledLatencySeparatesTransmitAcceptanceAndApplication) {
    std::size_t reference=0;
    for(unsigned rows:{16u,32u,64u}) {
        PreviewSession s;s.port->sparse_capability=true;s.port->limit=96;
        s.port->baseline.pattern.active_rows=static_cast<std::uint8_t>(rows);s.port->baseline.pattern.active_channels=8;
        NativeRateSampleBindings bindings{};bindings.count=1;bindings.bindings[0]={7,60,{s.port->pcm,64,100}};
        CHECK_EQ(s.port->control.InitializeAudio(12753,100,s.port->baseline.pattern,bindings),PatternPlayerStatus::Success);
        s.port->metadata.working=s.port->baseline.pattern;s.Pump();CHECK(s.serial.Start());s.Pump(30);s.port->Advance(5);
        const auto edit=s.now;CHECK(s.editor.Apply(EditorAction::Down));s.Note(60);
        const auto mark=s.port->output.size();s.port->asynchronous=true;s.step_ms=2;
        unsigned first_tx=0,commit_tx=0,accepted=0,applied=0;bool advanced=false;
        for(unsigned i=0;i<1000;++i) {
            if(!s.port->owned_write.empty()) {
                if(!first_tx && s.port->owned_write.find("BTPREVIEW1 DBEGIN")==0) first_tx=s.now;
                if(s.port->owned_write.find("BTPREVIEW1 DCOMMIT")==0) commit_tx=s.now;
                s.port->CompleteWrite();
            }
            s.Tick();
            if(!accepted && s.port->metadata.pending_id) accepted=s.now;
            if(accepted && !advanced) {s.port->Advance(8);advanced=true;}
            if(advanced && std::strstr(s.serial.PublicationStatus(),"synchronized")) {applied=s.now;break;}
        }
        CHECK(first_tx>=edit+75);CHECK(commit_tx>=first_tx);CHECK(accepted>=commit_tx);CHECK(applied>=accepted);
        const auto wire=s.port->output.substr(mark);std::size_t bytes=0;unsigned lines=0;
        for(std::size_t offset=0;offset<wire.size();) {
            const auto end=wire.find('\n',offset);CHECK(end!=std::string::npos);if(end==std::string::npos)break;
            if(wire.compare(offset,10,"BTPREVIEW1")==0) {bytes+=end+1-offset;++lines;}offset=end+1;
        }
        CHECK_EQ(lines,3);if(!reference)reference=bytes;CHECK_EQ(bytes,reference);
        CHECK(!s.port->ownership_violation);CHECK_EQ(s.port->metadata.working.cells[1][0].note,60);
        std::printf("Sparse BringUpSerial injected 2ms service rows=%u bytes=%zu edit->firstTX=%u commit=%u ACCEPTED=%u APPLIED=%u ms\n",
            rows,bytes,first_tx-edit,commit_tx-edit,accepted-edit,applied-edit);
    }
}

TEST_CASE(SparseReviewPausedF5ReadbackRebaseThenPreviewRestoreKeepsBaselineSeparate) {
    PreviewSession s;s.port->sparse_capability=true;s.Pump();
    CHECK(s.serial.Start());s.Pump(30);s.port->Advance(5);CHECK(s.serial.Pause());s.Pump(30);CHECK(s.serial.Paused());
    CHECK(s.editor.Apply(EditorAction::Down));s.Note(60);s.Pump(200);
    CHECK_EQ(s.port->metadata.working.cells[1][0].note,60);CHECK(s.editor.Dirty());
    CHECK(s.serial.Publish(s.editor,s.now));s.Pump(500);
    CHECK_EQ(s.port->baseline.pattern.cells[1][0].note,60);CHECK(!s.editor.Dirty());CHECK(s.serial.Paused());
    CHECK(s.editor.Apply(EditorAction::Clear));s.Pump(500);
    CHECK_EQ(s.port->metadata.working.cells[1][0].note,NOTE_EMPTY);CHECK(s.editor.Dirty());
    CHECK_EQ(s.port->baseline.pattern.cells[1][0].note,60);CHECK(s.serial.Paused());
    const auto published=s.port->metadata.published_id;CHECK(published);
    CHECK(s.editor.Apply(EditorAction::Restore));s.Pump(500);
    CHECK_EQ(s.port->metadata.working.cells[1][0].note,60);CHECK(!s.editor.Dirty());
    CHECK_EQ(s.port->metadata.published_id,published);CHECK(s.serial.Paused());CHECK(s.serial.Connected());
}

TEST_CASE(SparseReviewStateMismatchDuringOwnedPartialLinePreservesStopAndRecoversDraft) {
    for(unsigned fragment:{3u,96u}) {
        PreviewSession s;s.port->sparse_capability=true;s.Pump();CHECK(s.serial.Start());s.Pump(30);
        CHECK(s.editor.Apply(EditorAction::Down));s.Note(60);const auto draft=*s.editor.Draft();
        s.port->asynchronous=true;s.port->limit=96;s.now+=100;
        for(unsigned i=0;i<300 && s.port->owned_write.find("BTPREVIEW1 DCELL")!=0;++i) {
            if(!s.port->owned_write.empty()) {s.port->CompleteWrite();}
            s.Tick();
        }
        CHECK(s.port->owned_write.find("BTPREVIEW1 DCELL")==0);
        const auto frozen=s.port->owned_write;const auto mark=s.port->output.size();
        s.port->input+="BTPREVIEW1 STATE 1 0 21 0\n";s.Tick();
        CHECK(std::strstr(s.serial.PublicationStatus(),"uncertain"));
        CHECK(s.serial.Stop());s.Tick();CHECK_EQ(s.port->owned_write,frozen);
        for(unsigned i=0;i<500 && !s.serial.Stopped();++i) {
            if(!s.port->owned_write.empty()) {s.port->CompleteWrite(fragment);}
            s.Tick();
        }
        CHECK(s.serial.Stopped());CHECK(s.serial.Connected());CHECK(!s.port->ownership_violation);
        const auto wire=s.port->output.substr(mark);CHECK(wire.find(frozen+"BTTEST1 STOP\n")==0);
        CHECK(wire.find("DCOMMIT")==std::string::npos);CHECK(SamePattern(draft,*s.editor.Draft()));
        CHECK(SamePattern(s.port->metadata.working,s.port->baseline.pattern));
        s.port->online=false;s.Tick();s.port->asynchronous=false;s.port->online=true;s.Pump(1000);
        CHECK(s.serial.Connected());CHECK(!s.serial.Playing());CHECK(SamePattern(draft,*s.editor.Draft()));
        CHECK(s.port->output.find("DCOMMIT",mark)==std::string::npos); // no blind replay after uncertain interruption
        CHECK(s.port->output.find("BTTEST1 START",mark)==std::string::npos);
    }
}
TEST_CASE(SparseReviewLateCapabilityCannotReuseLegacyUnverifiedCache) {
    HostPatternPreview p;const auto baseline=PreviewBaseline();Discover(p);Read(p,baseline.pattern,1,0,0);
    auto first=baseline.pattern;first.cells[1][0]={60,7};p.Observe(first,1);CHECK(p.TryBegin(baseline,76));Sent(p,1);
    p.Observe(baseline.pattern,100);CHECK(Reply(p,"BTPREVIEW1 ACCEPTED 1 1"));CHECK(Reply(p,"BTPREVIEW1 APPLIED 1 1"));
    CHECK(Reply(p,kSparsePreviewCapability));Discover(p,2,1);CHECK(p.TryBegin(baseline,175));
    char text[96];std::size_t n=0;CHECK(p.FormatLine(text,sizeof(text),n));
    CHECK(std::string(text,n).find("BTPREVIEW1 BEGIN 1 ")==0); // full fallback until a revision has verified cells
    CHECK_EQ(p.Phase(),HostPreviewPhase::Sending);Sent(p,2);
    CHECK(Reply(p,"BTPREVIEW1 ACCEPTED 1 2"));CHECK(Reply(p,"BTPREVIEW1 APPLIED 1 2"));
    Discover(p,3,2);Read(p,baseline.pattern,2,0,2);CHECK_EQ(p.Phase(),HostPreviewPhase::Synchronized);
}

TEST_CASE(PlayingEditPowerLossAutomaticallyRecoversWorkingDraftWithoutPublish) {
    for(bool sparse:{false,true}) for(bool unsent:{false,true}) {
        PreviewSession s;s.port->sparse_capability=sparse;s.Pump();
        CHECK(s.serial.Start());s.Pump(30);
        CHECK(s.editor.Apply(EditorAction::Down));s.Note(60);s.Pump(500);
        CHECK(s.editor.Apply(EditorAction::Right));const auto cursor=s.editor.Cursor();
        const auto published=*s.editor.Baseline();
        if(unsent) {s.port->limit=0;CHECK(s.editor.Apply(EditorAction::Clear));s.Tick();}
        const auto retained=*s.editor.Draft();
        s.port->online=false;s.Tick();
        s.port->~PreviewPort();new(s.port) PreviewPort;s.port->sparse_capability=sparse;
        s.Pump(1200);
        CHECK(!s.serial.ReconnectRecoveryPending());CHECK(!s.editor.Locked());
        CHECK(SamePattern(*s.editor.Draft(),retained));CHECK(SamePattern(s.port->metadata.working,retained));
        CHECK(SamePattern(s.port->baseline.pattern,published.pattern));CHECK(s.editor.Dirty());
        CHECK_EQ(s.editor.Cursor().row,cursor.row);CHECK_EQ(s.editor.Cursor().channel,cursor.channel);CHECK_EQ(s.editor.Cursor().field,cursor.field);
        CHECK(!s.serial.Playing());CHECK(s.serial.Stopped() || !s.serial.Playing());
        CHECK(s.port->output.find("BTPREVIEW1 BEGIN")!=std::string::npos);
        CHECK(s.port->output.find("BTPUBLISH1 BEGIN")==std::string::npos);CHECK(s.port->output.find("BTTEST1 START")==std::string::npos);
        CHECK(s.port->output.find("BTSTORE1") == std::string::npos);
        CHECK(s.editor.Apply(EditorAction::Left));CHECK(s.editor.Apply(EditorAction::SetValue,60));
        CHECK(s.serial.Start());s.Pump(50);CHECK(s.serial.Playing());
        CHECK(s.serial.Pause());s.Pump(50);CHECK(s.serial.Paused());
        CHECK(s.serial.Continue());s.Pump(50);CHECK(s.serial.Playing());
        CHECK(s.serial.Stop());s.Pump(50);CHECK(s.serial.Stopped());
    }
}
TEST_CASE(PoweredReconnectWithIdenticalPublishedAndWorkingReadbackNeedsNoWrites) {
    PreviewSession s;s.Pump();CHECK(s.editor.Apply(EditorAction::Down));s.Note(60);s.Pump(500);
    const auto draft=*s.editor.Draft();s.port->online=false;s.Tick();
    const auto mark=s.port->output.size();s.port->online=true;s.Pump(700);
    CHECK(!s.serial.ReconnectRecoveryPending());CHECK(!s.editor.Locked());CHECK(SamePattern(*s.editor.Draft(),draft));
    const auto wire=s.port->output.substr(mark);
    CHECK(wire.find("BTPUBLISH1 BEGIN")==std::string::npos);CHECK(wire.find("BTPREVIEW1 BEGIN")==std::string::npos);
    CHECK(wire.find("BTTEST1 START")==std::string::npos);
}

TEST_CASE(RejectedExplicitReconnectRecoveryKeepsLocalWorkAndDoesNotRetry) {
    PreviewSession s;s.Pump();CHECK(s.editor.Apply(EditorAction::Down));s.Note(61);s.Pump(300);
    const auto draft=*s.editor.Draft();const auto baseline=*s.editor.Baseline();
    s.port->online=false;s.Tick();s.port->~PreviewPort();new(s.port) PreviewPort;s.Pump(700);
    CHECK(s.serial.ReconnectRecoveryPending());CHECK(s.serial.Publish(s.editor,s.now));s.Pump(700);
    CHECK(s.serial.ReconnectRecoveryPending());CHECK(s.editor.Locked());
    CHECK(SamePattern(*s.editor.Draft(),draft));CHECK(SamePattern(s.editor.Baseline()->pattern,baseline.pattern));
    const auto mark=s.port->output.size();s.Pump(700);
    CHECK(s.port->output.substr(mark).find("BTPUBLISH1 BEGIN")==std::string::npos);
    const auto before=s.port->output.size();
    CHECK(s.serial.RestoreReconnectDraft(s.editor,s.now));CHECK(s.serial.ReconnectRecoveryPending());
    CHECK(!s.editor.Dirty());CHECK(SamePattern(*s.editor.Draft(),baseline.pattern));s.Pump(100);
    CHECK(s.port->output.substr(before).find("BTPUBLISH1 BEGIN")==std::string::npos);
    CHECK(s.port->output.substr(before).find("BTPREVIEW1 BEGIN")==std::string::npos);
    CHECK(!s.serial.ReconnectRecoveryPending());CHECK(!s.editor.Locked());
}
TEST_CASE(ExplicitReconnectRecoveryCanReplaceDifferentBootDimensions) {
    PreviewSession s;s.Pump();const auto retained=*s.editor.Draft();
    s.port->online=false;s.Tick();s.port->~PreviewPort();new(s.port) PreviewPort;
    s.port->baseline.pattern.active_rows=1;s.port->metadata.working=s.port->baseline.pattern;s.Pump(700);
    CHECK(s.serial.ReconnectRecoveryPending());CHECK_EQ(s.serial.PlaybackView(s.now)->device_pattern->pattern.active_rows,2);
    CHECK(s.serial.Publish(s.editor,s.now));s.Pump(900);
    CHECK(!s.serial.ReconnectRecoveryPending());CHECK(SamePattern(s.port->baseline.pattern,retained));
}

TEST_CASE(InterruptedExplicitReconnectPublicationIsReadBackNeverReplayed) {
    PreviewSession s;s.Pump();CHECK(s.editor.Apply(EditorAction::Down));s.Note(60);s.Pump(400);
    const auto draft=*s.editor.Draft();
    s.port->online=false;s.Tick();s.port->~PreviewPort();new(s.port) PreviewPort;s.port->baseline.pattern.cells[0][0].note=NOTE_EMPTY;s.port->metadata.working=s.port->baseline.pattern;s.Pump(700);
    CHECK(s.serial.ReconnectRecoveryPending());CHECK(s.serial.Publish(s.editor,s.now));
    s.port->limit=1;s.Tick(); // Incomplete explicit recovery write.
    s.port->online=false;s.Tick();s.port->~PreviewPort();new(s.port) PreviewPort;s.port->baseline.pattern.cells[0][0].note=NOTE_EMPTY;s.port->metadata.working=s.port->baseline.pattern;s.Pump(700);
    CHECK(s.serial.ReconnectRecoveryPending());CHECK(s.editor.Locked());CHECK(SamePattern(*s.editor.Draft(),draft));
    CHECK(s.port->output.find("BTPUBLISH1 BEGIN")==std::string::npos);
    CHECK(s.port->output.find("BTTEST1 START")==std::string::npos);
    CHECK(!s.serial.Start());
}

TEST_CASE(UncertainExplicitReconnectRecoveryF5ReadsAgainWithoutPublicationReplay) {
    PreviewSession s;s.Pump();CHECK(s.editor.Apply(EditorAction::Down));s.Note(60);s.Pump(400);
    const auto draft=*s.editor.Draft();
    s.port->online=false;s.Tick();s.port->~PreviewPort();new(s.port) PreviewPort;s.port->baseline.pattern.cells[0][0].note=NOTE_EMPTY;s.port->metadata.working=s.port->baseline.pattern;s.Pump(700);
    CHECK(s.serial.Publish(s.editor,s.now));s.port->hold_snapshot=true;s.Pump(900);
    CHECK(s.serial.ReconnectRecoveryPending());CHECK(SamePattern(*s.editor.Draft(),draft));
    s.port->hold_snapshot=false;s.port->delayed_snapshot.clear();const auto mark=s.port->output.size();
    CHECK(s.serial.Publish(s.editor,s.now));s.Pump(900);
    CHECK(s.port->output.substr(mark).find("BTPATTERN1 GET")!=std::string::npos);
    CHECK(s.port->output.substr(mark).find("BTPUBLISH1 BEGIN")==std::string::npos);
    CHECK(!s.serial.ReconnectRecoveryPending());CHECK(!s.editor.Dirty());
}

TEST_CASE(ReconnectRestoreRetainsOldPublishedBaselineRatherThanAdoptingBootData) {
    PreviewSession s;s.Pump();
    CHECK(s.editor.Apply(EditorAction::Down));s.Note(60);CHECK(s.serial.Publish(s.editor,s.now));s.Pump(700);
    const auto published=*s.editor.Baseline();CHECK(!s.editor.Dirty());
    s.Note(61);s.Pump(300);CHECK(s.editor.Dirty());
    s.port->online=false;s.Tick();s.port->~PreviewPort();new(s.port) PreviewPort;s.Pump(700);
    const auto mark=s.port->output.size();CHECK(s.serial.RestoreReconnectDraft(s.editor,s.now));
    CHECK(s.serial.ReconnectRecoveryPending());CHECK(SamePattern(*s.editor.Draft(),published.pattern));
    CHECK(SamePattern(s.editor.Baseline()->pattern,published.pattern));CHECK(!s.editor.Dirty());
    CHECK(!SamePattern(*s.editor.Draft(),s.port->baseline.pattern));s.Pump(100);
    CHECK(s.port->output.substr(mark).find("BTPUBLISH1 BEGIN")==std::string::npos);
    CHECK(!s.serial.Start());CHECK(s.serial.Publish(s.editor,s.now));s.Pump(700);
    CHECK(!s.serial.ReconnectRecoveryPending());CHECK(SamePattern(s.port->baseline.pattern,published.pattern));
}

TEST_CASE(ReconnectQueuedPublishCannotResumePreviewBeforeEditorSync) {
    PreviewSession s;s.Pump();CHECK(s.editor.Apply(EditorAction::Down));s.Note(60);
    const auto draft=*s.editor.Draft();CHECK(s.serial.Publish(s.editor,s.now));
    s.port->online=false;s.serial.Tick(s.now++); // No SyncEditor yet.
    s.port->~PreviewPort();new(s.port) PreviewPort;
    for(unsigned i=0;i<800;++i) {s.now+=10;s.serial.Tick(s.now);}
    CHECK(s.serial.ReconnectRecoveryPending());CHECK(SamePattern(*s.editor.Draft(),draft));
    CHECK(s.port->output.find("BTPUBLISH1 BEGIN")==std::string::npos);
    CHECK(s.port->output.find("BTPREVIEW1 BEGIN")==std::string::npos);
    CHECK(s.port->output.find("BTPREVIEW1 DBEGIN")==std::string::npos);
    s.serial.SyncEditor(s.editor,s.now);CHECK(s.editor.Locked());CHECK(SamePattern(*s.editor.Draft(),draft));
}

TEST_CASE(ReconnectRetainsLastVerifiedWorkingTempoDuringLaterTempoUncertainty) {
    PreviewSession s;s.port->tempo_capability=true;s.Pump();
    CHECK_EQ(s.port->control.SubmitTempo(14000,1),PatternRequestStatus::Accepted);s.port->Advance(0);s.port->input+=s.port->TempoReply();s.Pump(50);
    CHECK_EQ(s.serial.Tempo().State().tempo,14000u);
    s.port->tempo_uncertain=true;s.port->input+=s.port->TempoReply();s.Pump(10);
    CHECK(!s.serial.Tempo().Available());
    s.port->online=false;s.Tick();s.port->~PreviewPort();new(s.port) PreviewPort;s.port->tempo_capability=true;s.Pump(700);
    s.Pump(900);
    CHECK(!s.serial.ReconnectRecoveryPending());CHECK_EQ(s.port->control.Snapshot().tempo,14000u);
    CHECK_EQ(s.editor.Baseline()->tempo_hundredths,12753u);
    CHECK(s.port->output.find("BTPUBLISH1 BEGIN")==std::string::npos);
}

TEST_CASE(AutomaticReconnectWaitsForReadbackAndKeepsStopAvailable) {
    PreviewSession s;s.Pump();CHECK(s.serial.Start());s.Pump(50);CHECK(s.editor.Apply(EditorAction::Down));s.Note(60);s.Pump(400);
    const auto retained=*s.editor.Draft();const auto cursor=s.editor.Cursor();
    s.port->online=false;s.Tick();s.port->~PreviewPort();new(s.port) PreviewPort;
    s.port->hold_snapshot=true;s.Pump(800);
    CHECK(s.serial.ReconnectRecoveryPending());CHECK(s.editor.Locked());CHECK(!s.serial.Start());
    CHECK(!s.editor.Apply(EditorAction::Clear));CHECK(SamePattern(*s.editor.Draft(),retained));
    CHECK_EQ(s.editor.Cursor().row,cursor.row);CHECK(s.serial.Stop());s.Pump(50);CHECK(s.serial.Stopped());
    CHECK(s.port->output.find("BTPREVIEW1 BEGIN")==std::string::npos);
    s.port->hold_snapshot=false;s.port->delayed_snapshot.clear();
    s.port->online=false;s.Tick();s.port->online=true;s.Pump(1200);
    CHECK(!s.serial.ReconnectRecoveryPending());CHECK(!s.editor.Locked());CHECK(SamePattern(s.port->metadata.working,retained));
    CHECK(s.port->output.find("BTTEST1 START")==std::string::npos);
}

TEST_CASE(PoweredStoppedNewerWorkingStateIsNeverOverwrittenByRetainedHostDraft) {
    PreviewSession s;s.Pump();CHECK(s.editor.Apply(EditorAction::Down));s.Note(60);s.Pump(400);
    const auto retained=*s.editor.Draft();s.port->online=false;s.Tick();
    auto newer=retained;newer.cells[0][0].note=NOTE_EMPTY;
    const auto id=s.port->preview.NextIdentity();
    CHECK(StageStoredPattern(s.port->preview,newer,12753,0));
    CHECK_EQ(s.port->control.SubmitPreview(*s.port->preview.Frozen(),id),PatternRequestStatus::Accepted);s.port->Advance(0);
    const auto mark=s.port->output.size();s.port->online=true;s.Pump(900);
    CHECK(s.serial.ReconnectRecoveryPending());CHECK(s.editor.Locked());CHECK(SamePattern(*s.editor.Draft(),retained));
    CHECK(SamePattern(s.port->metadata.working,newer));
    CHECK(s.port->output.substr(mark).find("BTPREVIEW1 BEGIN")==std::string::npos);
    CHECK(s.port->output.substr(mark).find("BTPUBLISH1 BEGIN")==std::string::npos);CHECK(s.serial.Stop());s.Pump(50);CHECK(s.serial.Stopped());
}

TEST_CASE(AutomaticRecoveryDoesNotUnlockBeforeFullReadbackOrRetryUncertainWrite) {
    PreviewSession s;s.port->sparse_capability=true;s.Pump();CHECK(s.serial.Start());s.Pump(50);
    CHECK(s.editor.Apply(EditorAction::Down));s.Note(60);s.Pump(400);const auto retained=*s.editor.Draft();
    s.port->online=false;s.Tick();s.port->~PreviewPort();new(s.port) PreviewPort;s.port->sparse_capability=true;
    for(unsigned i=0;i<1000 && s.port->output.find("BTPREVIEW1 COMMIT")==std::string::npos;++i)s.Tick();
    CHECK(s.port->output.find("BTPREVIEW1 COMMIT")!=std::string::npos);
    s.port->hold_snapshot=true;s.Pump(900);
    CHECK(s.serial.ReconnectRecoveryPending());CHECK(s.editor.Locked());CHECK(!s.serial.Start());
    CHECK(SamePattern(*s.editor.Draft(),retained));CHECK(SamePattern(s.port->metadata.working,retained));
    CHECK(s.serial.Stop());s.Pump(50);CHECK(s.serial.Stopped());
    const auto mark=s.port->output.size();s.Pump(700);
    CHECK(s.port->output.substr(mark).find("BTPREVIEW1 BEGIN")==std::string::npos);
    CHECK(s.port->output.find("BTPUBLISH1 BEGIN")==std::string::npos);CHECK(s.port->output.find("BTTEST1 START")==std::string::npos);
    s.port->hold_snapshot=false;s.port->delayed_snapshot.clear();s.port->online=false;s.Tick();s.port->online=true;s.Pump(900);
    CHECK(!s.serial.ReconnectRecoveryPending());CHECK(!s.editor.Locked());CHECK(SamePattern(*s.editor.Draft(),retained));
    CHECK(s.port->output.substr(mark).find("BTPREVIEW1 BEGIN")==std::string::npos);
}

TEST_CASE(NormalConfiguredSessionLaunchPlayingEditPowerLossRecoversWithoutF3) {
    for(bool sparse:{false,true}) {
        PreviewSession s;s.serial.SetStartupPattern("patern4");s.port->sparse_capability=sparse;
        const auto published=s.port->baseline.pattern;
        auto saved=published;saved.cells[1][0].note=60;
        NativeRateSampleBindings bindings{};bindings.count=1;bindings.bindings[0]={7,60,{s.port->pcm,64,100}};
        CHECK_EQ(s.port->control.InitializeAudio(12753,100,saved,bindings),PatternPlayerStatus::Success);
        s.port->metadata.working=saved;s.Pump(500);CHECK(s.serial.StartupPatternReady());CHECK(s.editor.Dirty());
        CHECK(s.serial.Start());s.Pump(50);s.port->Advance(64);CHECK(s.editor.Apply(EditorAction::Down));
        CHECK(s.editor.Apply(EditorAction::NoteOff));s.Tick();s.Pump(400);const auto draft=*s.editor.Draft();const auto cursor=s.editor.Cursor();
        CHECK(SamePattern(draft,published));CHECK(!SamePattern(draft,saved));
        s.port->online=false;s.Tick();s.port->~PreviewPort();new(s.port) PreviewPort;s.port->sparse_capability=sparse;
        CHECK_EQ(s.port->control.InitializeAudio(12753,100,saved,bindings),PatternPlayerStatus::Success);s.port->metadata.working=saved;
        BringUpControls controls(s.serial,nullptr);
        for(unsigned i=0;i<1200;++i) {
            if(i==20)controls.Request(BringUpAction::ResetStop,"Enter during recovery",s.now);
            controls.Tick(s.now);s.serial.SyncEditor(s.editor,s.now);s.now+=10;
        }
        CHECK(!s.serial.ReconnectRecoveryPending());CHECK(s.serial.StartupPatternReady());CHECK(!s.editor.Locked());
        CHECK(SamePattern(*s.editor.Draft(),draft));CHECK(SamePattern(s.port->metadata.working,draft));
        CHECK_EQ(s.editor.Cursor().row,cursor.row);CHECK_EQ(s.editor.Cursor().channel,cursor.channel);
        CHECK(!s.serial.Playing());CHECK(!controls.StopPending());CHECK(!s.serial.TransportPending());
        CHECK_EQ(s.port->control.Snapshot().transport,PatternTransportState::Stopped);CHECK_EQ(s.port->control.Snapshot().next_sample,0u);
        CHECK(s.port->output.find("BTTEST1 START")==std::string::npos);CHECK(s.port->output.find("BTPUBLISH1 BEGIN")==std::string::npos);CHECK(s.port->output.find("BTSTORE1 LOAD")==std::string::npos);
        controls.Request(BringUpAction::ResetStop,"Enter after recovery",s.now);controls.Tick(s.now++);s.Pump(50);controls.Tick(s.now++);
        CHECK(s.serial.Stopped());CHECK(!controls.StopPending());
        controls.Request(BringUpAction::PatternToggle,"Space after STOP",s.now);s.Pump(50);CHECK(s.serial.Playing());
        CHECK(s.editor.Apply(EditorAction::SetValue,60));
    }
}

namespace {
struct ContextPort : PreviewPort {
    static constexpr char boot[]="0123456789abcdef0123456789abcdef";
    std::string nonce=boot;
    UsbPatternTarget target;
    unsigned context=0, pattern=0, pending=0, pending_pattern=0, entry=0;
    bool opened=false, settle=false, lose_commit_reply=false, drop_preview_commit=false;
    const char* disposition="ACCEPTED";
    std::string retained_commit, receipt, replacement, outgoing_tail;
    RealtimePattern accepted;
    ContextPort() { limit=512; sparse_capability=true; }
    void StateTarget() {
        if(settle) { input+="BTTARGET1 SETTLING 1\n"; settle=false; return; }
        input+="BTTARGET1 STATE 1 "+std::to_string(context)+" "+std::to_string(pattern)+" "+
            std::to_string(metadata.published_id)+" "+std::to_string(metadata.working_id)+" "+
            std::to_string(metadata.pending_id)+" "+std::to_string(pending)+" "+
            std::to_string(pending_pattern)+" "+std::to_string(entry)+" "+
            std::to_string(publication.NextIdentity())+" "+std::to_string(context!=0)+"\n";
    }
    void WrapFeedback(std::size_t offset,unsigned origin) {
        while(offset<input.size()) {
            const auto end=input.find('\n',offset);
            CHECK(end!=std::string::npos);
            if(input.compare(offset,11,"BTPREVIEW1 ")==0 &&
               input.compare(offset+11,6,"BEGIN ") && input.compare(offset+11,5,"CELL ") &&
               input.compare(offset+11,4,"END ")) {
                const auto prefix="BTPREVIEW2 "+std::to_string(origin)+" ";
                input.replace(offset,11,prefix);
                offset=end+1+prefix.size()-11;
            } else offset=end+1;
        }
    }
    void AdvanceContext(unsigned samples) {
        const auto offset=input.size();
        Advance(samples);
        WrapFeedback(offset,context);
    }
    void NotifyOutgoing(unsigned outgoing) {
        input+="BTTARGET1 OUTGOING 1 "+std::to_string(outgoing)+" "+
            std::to_string(context)+" "+std::to_string(pattern)+"\n";
    }
    void Commit(unsigned outgoing=0) {
        CHECK(pending);
        const auto old=context++;
        const auto key=std::to_string(pending)+" "+std::to_string(old)+" "+std::to_string(pending_pattern);
        retained_commit="BTTARGET1 COMMITTED 1 "+key+" "+std::to_string(context)+" "+
            std::to_string(entry)+" 4294967320 4294967390 "+std::to_string(outgoing)+"\n";
        receipt="BTTARGET1 DONE 1 "+key+"\n";
        if(!lose_commit_reply) input+=retained_commit;
        pattern=pending_pattern; pending=pending_pattern=entry=0;
        metadata.working=accepted; metadata.working_id=metadata.pending_id=0;
    }
    void Handle(const std::string& line) override {
        if(line=="BTTEST1 HELLO") {
            opened=false;
            PreviewPort::Handle(line);
            input+=std::string("BTDEVICE1 CAP 1\nBTDEVICE1 FACTS 1 123 ")+nonce+
                " uninitialized default\nBTTARGET1 CAP 1\n";
            return;
        }
        if(line==std::string("BTTARGET1 OPEN 1 ")+nonce) { opened=true; StateTarget(); return; }
        if(line=="BTTARGET1 GET 1") { CHECK(opened); StateTarget(); input+=retained_commit+receipt; return; }
        std::uint32_t id=0;
        if(SnapshotFields(line.data(),line.size(),"BTTARGET1 GET 1 ",&id,1)) {
            CHECK(opened);
            if(id==pending) input+="BTTARGET1 ACCEPTED 1 "+std::to_string(pending)+" "+
                std::to_string(context)+" "+std::to_string(pending_pattern)+"\n";
            else if(retained_commit.find("COMMITTED 1 "+std::to_string(id)+" ")!=std::string::npos)
                input+=retained_commit;
            else if(replacement.find("REPLACED 1 "+std::to_string(id)+" ")!=std::string::npos)
                input+=replacement;
            else if(id==999) input+="BTTARGET1 DONE 1 999 0 42\n";
            else input+="BTTARGET1 UNKNOWN 1 "+std::to_string(id)+" 0 0\n";
            return;
        }
        UsbTargetMessage message;
        if(ParseUsbTarget(line.data(),line.size(),message)) {
            CHECK(opened);
            const auto kind=message.publication.kind;
            if(kind==PublicationKind::Begin) target=message.target;
            if(kind!=PublicationKind::Cell) CHECK_EQ(message.target.context,context);
            const auto status=publication.Accept(message.publication,0);
            const auto key=std::to_string(target.request)+" "+std::to_string(target.context)+" "+std::to_string(target.pattern);
            if(kind==PublicationKind::Begin) input+="BTTARGET1 RECEIVING 1 "+key+"\n";
            if(kind==PublicationKind::Commit) {
                CHECK_EQ(status,PublicationStatus::Ready);
                CHECK(publication.Freeze());
                input+="BTTARGET1 SUBMITTED 1 "+key+"\n";
                if(std::strcmp(disposition,"ACCEPTED")==0) {
                    if(pending) {
                        replacement="BTTARGET1 REPLACED 1 "+std::to_string(pending)+" "+
                            std::to_string(context)+" "+std::to_string(pending_pattern)+" "+std::to_string(target.request)+"\n";
                        input+=replacement;
                    }
                    pending=target.request; pending_pattern=target.pattern; entry=target.entry;
                    accepted=*publication.Frozen();
                }
                receipt="BTTARGET1 "+std::string(disposition)+" 1 "+key+"\n";
                input+=receipt; publication.Finish();
            }
            return;
        }
        if(line.find("BTPREVIEW2 ")==0) {
            CHECK(opened);
            auto plain=line;
            auto size=plain.size();
            std::uint32_t wire_context=0;
            CHECK(UnwrapContextualPreview(plain.data(),size,wire_context));
            plain.resize(size);
            CHECK_EQ(wire_context,context);
            if(drop_preview_commit && plain.find("BTPREVIEW1 COMMIT ")==0) return;
            const auto offset=input.size();
            PreviewPort::Handle(plain);
            WrapFeedback(offset,context);
            if(!outgoing_tail.empty() && plain.find("BTPREVIEW1 GET ")==0) {
                const auto end=input.find('\n',offset);
                CHECK(end!=std::string::npos);
                if(end!=std::string::npos) input.insert(end+1,outgoing_tail);
                outgoing_tail.clear();
            }
            return;
        }
        if(line=="BTTEST1 STOP" && pending) {
            receipt="BTTARGET1 CANCELED 1 "+std::to_string(pending)+" "+
                std::to_string(context)+" "+std::to_string(pending_pattern)+"\n";
            input+=receipt; pending=pending_pattern=entry=0;
        }
        PreviewPort::Handle(line);
    }
};
}

TEST_CASE(ContextualTargetBlockNegotiatesAndReusesCellOrderingAndCommit) {
    for(bool framed:{false,true}) for(bool capability:{false,true}) {
        HostPatternTarget host;
        CHECK(host.Response("BTTARGET1 CAP 1"));
        if(capability) CHECK(host.Response("BTTARGET1 BLOCKCAP 1"));
        char line[512];
        const auto command=[&] {
            const auto size=host.Command(ContextPort::boot,line,sizeof(line),1,framed);
            return std::string_view(line,size?size-1:0);
        };
        CHECK(command().find("BTTARGET1 OPEN 1 ")==0);
        CHECK(host.Response("BTTARGET1 STATE 1 4 1 0 0 0 0 0 0 1 1"));
        auto draft=PreviewBaseline().pattern;
        draft.active_rows=32;
        draft.active_channels=8;
        CHECK(host.Begin(1,2,0,draft,1));
        PatternPublication stage;
        unsigned writes=0, blocks=0;
        while(host.Sending() && writes<260) {
            const auto wire=command();
            TargetCellBlock block;
            if(ParseTargetCellBlock(wire,block)) {
                CHECK_EQ(block.context,4u);
                CHECK_EQ(AcceptTargetCellBlock(stage,block,1),PublicationStatus::Receiving);
                ++blocks;
            } else {
                UsbTargetMessage message;
                CHECK(ParseUsbTarget(wire.data(),wire.size(),message));
                const auto expected=message.publication.kind==PublicationKind::Commit?
                    PublicationStatus::Ready:PublicationStatus::Receiving;
                CHECK_EQ(stage.Accept(message.publication,1),expected);
            }
            host.BeforeWrite();
            host.LineComplete();
            ++writes;
        }
        CHECK_EQ(blocks,framed && capability?4u:0u);
        CHECK_EQ(writes,framed && capability?6u:258u);
        CHECK(stage.Freeze());
        if(stage.Frozen()) CHECK(SamePattern(*stage.Frozen(),draft));
    }
}

TEST_CASE(ContextualTargetBlockRejectsInvalidOrIncompleteStaging) {
    PatternPublication stage;
    std::uint32_t request=0;
    const auto begin=[&] {
        ++request;
        CHECK_EQ(stage.Accept({PublicationKind::Begin,{request,32,1,32}},0),PublicationStatus::Receiving);
    };
    for(const auto cells:{"", "ff", "ggff00", "ffff02"}) {
        begin();
        CHECK(AcceptTargetCellBlock(stage,{request,1,0,cells},0)!=PublicationStatus::Receiving);
        CHECK(!stage.Busy());
    }
    begin();
    CHECK_EQ(AcceptTargetCellBlock(stage,{request-1,1,0,"ffff00"},0),PublicationStatus::Identity);
    CHECK(stage.Busy());
    CHECK_EQ(AcceptTargetCellBlock(stage,{request,1,0,"ffff00"},0),PublicationStatus::Receiving);
    CHECK_EQ(AcceptTargetCellBlock(stage,{request,1,0,"ffff00"},0),PublicationStatus::Cell);
    CHECK(!stage.Busy());
    begin();
    CHECK_EQ(AcceptTargetCellBlock(stage,{request,1,512,"ffff00"},0),PublicationStatus::Malformed);
    begin();
    CHECK_EQ(AcceptTargetCellBlock(stage,{request,1,0,"ffff00"},0),PublicationStatus::Receiving);
    CHECK_EQ(stage.Accept({PublicationKind::Commit,{request,32,0}},0),PublicationStatus::Completion);
    CHECK(!stage.Freeze());
}

TEST_CASE(ContextualTargetAndPreviewThroughExistingSerialOwner) {
    auto activation=[](unsigned context) {
        PatternActivation key{};
        std::memcpy(key.boot.data(),ContextPort::boot,sizeof(ContextPort::boot));
        key.context=context;
        return key;
    };
    auto* port=new ContextPort;
    BringUpSerial serial(nullptr,std::unique_ptr<SerialTransport>(port));
    LocalPatternEditor editor;
    unsigned now=0;
    auto pump=[&](unsigned steps=140) {
        for(unsigned i=0;i<steps;++i) {
            serial.Tick(now); serial.SyncEditor(editor,now); now+=10;
        }
    };
    const auto& targets=serial.PatternTarget();
    port->settle=true;
    pump();
    CHECK(targets.supported);
    CHECK(targets.Settled());
    if(!targets.Settled()) return;
    CHECK(serial.ReadPatternContext(activation(0)));
    CHECK(port->output.find(std::string("BTTARGET1 OPEN 1 ")+ContextPort::boot+"\n")!=std::string::npos);
    CHECK(port->output.find("BTPREVIEW1 GET")==std::string::npos);
    CHECK(serial.Start()); pump();
    auto draft=port->baseline.pattern;
    draft.active_rows=64;
    CHECK(serial.PreparePatternTarget(activation(0),42,32,draft,now));
    pump();
    const auto first=targets.Request().request;
    CHECK_EQ(targets.Request().phase,TargetPhase::Accepted);
    CHECK_EQ(targets.State()->context,0u);
    CHECK_EQ(targets.State()->pending,first);
    CHECK(serial.Pause()); pump(); CHECK(serial.Paused());
    CHECK_EQ(targets.State()->pending,first);
    port->disposition="REJECTED";
    CHECK(serial.PreparePatternTarget(activation(0),43,0,draft,now)); pump();
    CHECK_EQ(targets.Request().phase,TargetPhase::Rejected);
    CHECK_EQ(targets.State()->pending,first);
    port->disposition="STALE";
    CHECK(serial.PreparePatternTarget(activation(0),43,0,draft,now)); pump();
    CHECK_EQ(targets.Request().phase,TargetPhase::Stale);
    CHECK_EQ(targets.State()->pending,first);
    port->disposition="ACCEPTED";
    CHECK(serial.PreparePatternTarget(activation(0),42,32,draft,now)); pump();
    CHECK(targets.State()->pending!=first);
    const auto pending=targets.State()->pending;
    CHECK(serial.QueryPatternTarget(first)); pump();
    CHECK_EQ(targets.QueryResult().phase,TargetPhase::Replaced);
    CHECK_EQ(targets.QueryResult().replacement,pending);
    port->online=false; pump(1);
    CHECK(!targets.State());
    CHECK_EQ(targets.Request().phase,TargetPhase::Unknown);
    const auto reconnect=port->output.size();
    port->online=true; pump(250);
    CHECK_EQ(targets.Request().phase,TargetPhase::Accepted);
    CHECK_EQ(targets.State()->pending,pending);
    CHECK(port->output.find("BTTARGET1 BEGIN",reconnect)==std::string::npos);
    CHECK(port->output.find("BTTEST1 START",reconnect)==std::string::npos);
    CHECK(port->output.find("BTTEST1 CONTINUE",reconnect)==std::string::npos);
    CHECK(serial.Continue()); pump();
    port->NotifyOutgoing(9); pump(1);
    CHECK_EQ(targets.State()->context,0u);
    CHECK_EQ(targets.Outgoing().request,9u);
    CHECK_EQ(targets.Occurrence().target.request,0u);
    port->Commit(9); pump();
    CHECK_EQ(targets.Outgoing().request,9u);
    CHECK_EQ(targets.Outgoing().context,0u);
    CHECK_EQ(targets.Occurrence().outgoing_edit,9u);
    CHECK_EQ(targets.Occurrence().entry,32u);
    CHECK_EQ(targets.Occurrence().sample,4294967390ull);
    CHECK_EQ(targets.Request().phase,TargetPhase::Committed);
    CHECK(!serial.ReadPatternContext(activation(0)));
    CHECK(serial.ReadPatternContext(activation(1)));
    CHECK_EQ(targets.State()->pattern,42u);
    CHECK(!serial.EditPatternContext(activation(0),draft,now));
    CHECK(!serial.PreparePatternTarget(activation(0),42,0,draft,now));
    CHECK(serial.QueryPatternTarget(999)); pump();
    CHECK_EQ(targets.QueryResult().phase,TargetPhase::Done);
    CHECK_EQ(targets.State()->context,1u);
    CHECK(serial.QueryPatternTarget(777)); pump();
    CHECK_EQ(targets.QueryResult().phase,TargetPhase::Unknown);
    CHECK_EQ(targets.State()->context,1u);

    // Start a working read on the outgoing context and delay its raw frames.
    port->hold_snapshot=true;
    const auto old_read_mark=port->output.size();
    port->metadata.working_id=33;
    pump(180);
    CHECK(port->output.find("BTPREVIEW2 1 GET",old_read_mark)!=std::string::npos);
    CHECK(!port->delayed_snapshot.empty());
    // Repeated logical Pattern, same dimensions, different activation.
    CHECK(serial.PreparePatternTarget(activation(1),42,0,draft,now)); pump();
    port->online=false; pump(1);
    port->lose_commit_reply=true;
    port->Commit();
    port->hold_snapshot=false;
    port->outgoing_tail=port->delayed_snapshot;
    port->online=true; pump(250);
    CHECK_EQ(targets.State()->context,2u);
    CHECK_EQ(targets.State()->pattern,42u);
    CHECK_EQ(targets.Request().phase,TargetPhase::Committed);
    CHECK(!serial.ReadPatternContext(activation(1)));
    CHECK(serial.ReadPatternContext(activation(2)));
    CHECK(port->outgoing_tail.empty());
    auto another_boot=activation(2);
    another_boot.boot[0]='f';
    CHECK(!serial.ReadPatternContext(another_boot));
    CHECK(!serial.EditPatternContext(another_boot,draft,now));
    port->input+="BTPREVIEW2 1 APPLIED 1 1\nBTPREVIEW2 1 READ 1 1 0 0 0\n"+
        port->delayed_snapshot;
    pump();
    CHECK(serial.ReadPatternContext(activation(2)));
    CHECK(serial.PreparePatternTarget(activation(2),44,0,draft,now)); pump();
    CHECK(serial.Stop()); pump();
    CHECK(serial.Stopped());
    CHECK_EQ(targets.Request().phase,TargetPhase::Canceled);
    CHECK_EQ(targets.State()->pending,0u);
    CHECK_EQ(targets.State()->context,2u);
}

TEST_CASE(ContextualFullAndDifferentialPreviewReadback) {
    auto activation=[](unsigned context) {
        PatternActivation key{};
        std::memcpy(key.boot.data(),ContextPort::boot,sizeof(ContextPort::boot));
        key.context=context;
        return key;
    };
    auto* port=new ContextPort;
    BringUpSerial serial(nullptr,std::unique_ptr<SerialTransport>(port));
    LocalPatternEditor editor;
    unsigned now=0;
    auto pump=[&] {
        for(unsigned i=0;i<140;++i) {
            serial.Tick(now); serial.SyncEditor(editor,now); now+=10;
        }
    };
    pump();
    const auto* working=serial.ReadPatternContext(activation(0));
    CHECK(working);
    if(!working) return;
    auto draft=*working;
    draft.cells[1][0]={60,7};
    CHECK(serial.EditPatternContext(activation(0),draft,now,true));
    pump();
    CHECK(port->output.find("BTPREVIEW2 0 BEGIN 1")!=std::string::npos);
    CHECK(port->output.find("BTPREVIEW2 0 COMMIT 1")!=std::string::npos);
    port->AdvanceContext(1);
    pump();
    working=serial.ReadPatternContext(activation(0));
    CHECK(working && SamePattern(*working,draft));
    const auto mark=port->output.size();
    draft.cells[1][0]={NOTE_OFF,255};
    CHECK(serial.EditPatternContext(activation(0),draft,now));
    pump();
    CHECK(port->output.find("BTPREVIEW2 0 DBEGIN 1",mark)!=std::string::npos);
    CHECK(port->output.find("BTPREVIEW2 0 DCOMMIT 1",mark)!=std::string::npos);
    port->AdvanceContext(1);
    pump();
    working=serial.ReadPatternContext(activation(0));
    CHECK(working && SamePattern(*working,draft));
}

TEST_CASE(ContextualSinglePatternRetainedDraftRecoversOnlyOnVerifiedNewBoot) {
    auto* port=new ContextPort;
    BringUpSerial serial(nullptr,std::unique_ptr<SerialTransport>(port));
    LocalPatternEditor editor;
    unsigned now=0;
    auto tick=[&] { serial.Tick(now); serial.SyncEditor(editor,now); now+=10; };
    auto pump=[&] { for(unsigned i=0;i<500;++i) tick(); };
    pump();
    CHECK(editor.Ready());
    if(!editor.Ready()) return;
    CHECK(serial.Start()); pump();
    // Keep an edit in BTX while the published baseline and device revisions stay at boot values.
    port->limit=0;
    CHECK(editor.Apply(EditorAction::Down));
    CHECK(editor.Apply(EditorAction::SetValue,60)); tick();
    const auto draft=*editor.Draft();
    const auto baseline=*editor.Baseline();
    const auto cursor=editor.Cursor();
    CHECK(editor.Dirty());
    port->online=false; tick();
    CHECK_EQ(port->control.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);
    port->Advance(0);
    port->input.clear();
    port->limit=512;
    const auto mark=port->output.size();
    port->online=true; pump();
    CHECK(serial.ReconnectRecoveryPending());
    CHECK(editor.Locked());
    CHECK(port->output.find("BTPREVIEW2 0 BEGIN",mark)==std::string::npos);

    port->online=false; tick();
    port->~ContextPort();
    new(port) ContextPort;
    port->nonce[0]='f';
    port->drop_preview_commit=true;
    for(unsigned i=0;i<500 && port->output.find("BTPREVIEW2 0 COMMIT")==std::string::npos;++i)
        tick();
    CHECK(port->output.find("BTPREVIEW2 0 COMMIT")!=std::string::npos);
    port->online=false; tick();
    const auto uncertain=port->output.size();
    port->drop_preview_commit=false;
    port->online=true; pump();
    CHECK(serial.ReconnectRecoveryPending());
    CHECK(editor.Locked());
    CHECK(port->output.find("BTPREVIEW2 0 BEGIN",uncertain)==std::string::npos);
    CHECK(SamePattern(port->metadata.working,baseline.pattern));

    port->online=false; tick();
    port->~ContextPort();
    new(port) ContextPort;
    port->nonce[0]='e';
    pump();
    CHECK(!serial.ReconnectRecoveryPending());
    CHECK(!editor.Locked());
    CHECK(SamePattern(*editor.Draft(),draft));
    CHECK(SamePattern(port->metadata.working,draft));
    CHECK(SamePattern(port->baseline.pattern,baseline.pattern));
    CHECK_EQ(editor.Cursor().row,cursor.row);
    CHECK(editor.Dirty());
    CHECK(port->output.find("BTPREVIEW2 0 BEGIN 1")!=std::string::npos);
    CHECK(port->output.find("BTPUBLISH1 BEGIN")==std::string::npos);
    CHECK(port->output.find("BTTEST1 START")==std::string::npos);
    CHECK(port->output.find("BTTEST1 CONTINUE")==std::string::npos);
}
