#include "bringup/pattern_fixture.h"
#include "test_framework.h"
#include "bringup/pattern_publication.h"
#include "bringup/pattern_player_selection.h"
#include "bringup/pattern_target_usb.h"
#include <string>
#include <vector>
#include <cstring>

using namespace BroTracker;
namespace BroTracker {
struct PatternControlAckTestAccess {
    template<class Control>
    static void Fill(Control& control) {
        CHECK_EQ(control.applied_count_,0u);
        CHECK_EQ(control.notification_count_,0u);
        // Request admission reserves ACK slots while a target is pending.
        // Seed older ACKs to exercise the exact full-FIFO boundary.
        for (std::uint32_t id=1; id<=kPatternRequestCapacity; ++id)
            control.Notify(PatternRequest::Gains,id);
        CHECK_EQ(control.applied_count_,kPatternRequestCapacity);
    }

    template<class Control>
    static std::size_t Deferred(const Control& control) { return control.notification_count_; }
};
}
namespace {
    const std::int16_t pcm[] = {10,20,30,40,50,60,70,80};
    SelectedPatternBindings Bindings() {
        SelectedPatternBindings b{}; b.count=1; b.bindings[0]={7,60,{pcm,8,100}}; return b;
    }
    RealtimePattern Pattern() {
        RealtimePattern p; p.active_rows=2; p.active_channels=1;
        p.cells[0][0]={60,7}; p.cells[1][0]={NOTE_OFF,255};
        p.note_off_timing[1][0]=NoteOffTiming::EndOfPosition; return p;
    }
    std::vector<std::string> Transfer(const RealtimePattern& p, unsigned id) {
        std::vector<std::string> lines;
        lines.push_back("BTPUBLISH1 BEGIN 1 "+std::to_string(id)+" "+std::to_string(p.active_rows)+" "+
            std::to_string(p.active_channels)+" "+std::to_string(p.active_rows*p.active_channels));
        auto hash=PublicationHeaderHash(p.active_rows,p.active_channels);
        unsigned index=0;
        for(unsigned r=0;r<p.active_rows;++r) for(unsigned c=0;c<p.active_channels;++c) {
            const auto cell=p.cells[r][c]; const auto timing=static_cast<unsigned>(p.note_off_timing[r][c]);
            lines.push_back("BTPUBLISH1 CELL 1 "+std::to_string(id)+" "+std::to_string(index++)+" "+
                std::to_string(cell.note)+" "+std::to_string(cell.instrument)+" "+std::to_string(timing));
            hash=SnapshotHashByte(SnapshotHashByte(SnapshotHashByte(hash,cell.note),cell.instrument),
                static_cast<std::uint8_t>(timing));
        }
        lines.push_back("BTPUBLISH1 COMMIT 1 "+std::to_string(id)+" "+std::to_string(index)+" "+std::to_string(hash));
        return lines;
    }
    PublicationStatus Feed(PatternPublication& p, const std::string& line, unsigned now=0) {
        PublicationMessage message;
        if (!ParsePublication(line.data(),line.size(),message)) { p.Cancel(); return PublicationStatus::Malformed; }
        return p.Accept(message,now);
    }
    void Stage(PatternPublication& p, const RealtimePattern& pattern, unsigned id) {
        const auto lines=Transfer(pattern,id);
        for(unsigned i=0;i<lines.size();++i)
            CHECK_EQ(Feed(p,lines[i]),i+1==lines.size() ? PublicationStatus::Ready : PublicationStatus::Receiving);
        CHECK(p.Freeze()); CHECK(p.Frozen());
    }
    void Same(const RealtimePattern& a, const RealtimePattern& b) {
        CHECK_EQ(a.active_rows,b.active_rows); CHECK_EQ(a.active_channels,b.active_channels);
        for(unsigned r=0;r<kRealtimePatternRowCapacity;++r) for(unsigned c=0;c<kRealtimePatternChannelCapacity;++c) {
            CHECK_EQ(a.cells[r][c].note,b.cells[r][c].note);
            CHECK_EQ(a.cells[r][c].instrument,b.cells[r][c].instrument);
            CHECK_EQ(a.note_off_timing[r][c],b.note_off_timing[r][c]);
        }
    }
}

TEST_CASE(VariableBringUp_PublicationAudioApplyReadbackAndImmutableHandoff) {
    auto active=Pattern(); auto next=active; next.active_rows=3; next.cells[0][0]={NOTE_EMPTY,7};
    next.cells[1][0]={60,255}; next.note_off_timing[1][0]=NoteOffTiming::Arrival;
    next.cells[2][0]={NOTE_OFF,255}; next.note_off_timing[2][0]=NoteOffTiming::EndOfPosition;
    PatternPublication publication; SelectedPatternBringUpControl control;
    CHECK_EQ(control.InitializeAudio(12753,100,active,Bindings()),PatternPlayerStatus::Success);
    Stage(publication,next,1);
    CHECK_EQ(control.SubmitPattern(*publication.Frozen(),1),PatternRequestStatus::Accepted);
    CHECK_EQ(control.SubmitPattern(*publication.Frozen(),1),PatternRequestStatus::Full);
    const auto frozen=*publication.Frozen();
    CHECK_EQ(Feed(publication,Transfer(active,2)[0]),PublicationStatus::Busy);
    CHECK_EQ(Feed(publication,Transfer(next,1).back()),PublicationStatus::Busy);
    publication.NewSession(); publication.Cancel(); CHECK(!publication.Tick(6000)); Same(*publication.Frozen(),frozen);
    CHECK(!publication.Complete(2,true,active)); Same(active,Pattern());
    std::int16_t out[12]; control.AudioBlock(out,1,true);
    CHECK_EQ(control.Snapshot().transport,PatternTransportState::Stopped);
    CHECK_EQ(control.Snapshot().next_sample,0); CHECK(!control.Snapshot().position.valid);
    PatternAppliedRequest applied; CHECK(control.TakeApplied(applied));
    CHECK_EQ(applied.request,PatternRequest::Replace); CHECK_EQ(applied.publication_id,1);
    CHECK_EQ(applied.result,PatternPlayerStatus::Success);
    Same(active,Pattern()); // Readback changes only after acknowledgement synchronization.
    CHECK(publication.Complete(applied.publication_id,true,active)); Same(active,next);
    // Exact v2 snapshot readback and OFF metadata from the applied source.
    PatternSnapshotSender sender(active,12753); PatternSnapshotAssembler assembly;
    CHECK(sender.Begin(1,0,2)); CHECK(assembly.Request(1,0,2));
    while(sender.HasData()) {
        std::size_t count; const auto* data=sender.Data(count);
        (void)assembly.Accept(data,count-1,1); sender.Consume(count);
    }
    CHECK(assembly.Snapshot()); Same(assembly.Snapshot()->pattern,next);
    CHECK_EQ(Feed(publication,Transfer(next,1)[0]),PublicationStatus::Identity); // Lost ACK is not retried.
    CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    control.AudioBlock(out,12,true); CHECK_EQ(out[11],10); // Retained tempo/rate/binding.
}

TEST_CASE(VariableBringUp_PublicationRejectsMalformedOrderCountChecksumAndTimeout) {
    const auto pattern=Pattern(); const auto good=Transfer(pattern,1);
    for (const auto& bad : {std::string("BTPUBLISH1 BEGIN 2 1 2 1 2"),
        std::string("BTPUBLISH1 BEGIN 1 0 2 1 2"),std::string("BTPUBLISH1 BEGIN 1 4294967296 2 1 2"),
        std::string("BTPUBLISH1 CELL 1 1 0 254 255 2 extra"),std::string(96,'x')}) {
        PublicationMessage untouched{PublicationKind::Commit,{99,0,0,0,0}}, output=untouched;
        CHECK(!ParsePublication(bad.data(),bad.size(),output)); CHECK_EQ(output.fields[0],99);
    }
    for(unsigned failure=0;failure<8;++failure) {
        PatternPublication p; CHECK_EQ(Feed(p,good[0]),PublicationStatus::Receiving);
        PublicationStatus result;
        switch(failure) {
        case 0: result=Feed(p,"BTPUBLISH1 CELL 1 1 1 60 7 0"); break; // Out of order.
        case 1: result=Feed(p,"BTPUBLISH1 CELL 1 2 0 60 7 0"); break; // Identity.
        case 2: result=Feed(p,"BTPUBLISH1 CELL 1 1 0 23 7 0"); break;
        case 3: result=Feed(p,"BTPUBLISH1 CELL 1 1 0 60 256 0"); break;
        case 4: result=Feed(p,"BTPUBLISH1 CELL 1 1 0 60 7 2"); break;
        case 5: result=Feed(p,good.back()); break; // Incomplete.
        case 6: Feed(p,good[1]); result=Feed(p,good[1]); break; // Duplicate.
        default: Feed(p,good[1]); Feed(p,good[2]); result=Feed(p,"BTPUBLISH1 COMMIT 1 1 2 0"); break;
        }
        CHECK(result != PublicationStatus::Receiving && result != PublicationStatus::Ready);
        CHECK(!p.Busy()); CHECK(!p.Frozen());
    }
    PatternPublication p;
    CHECK_EQ(Feed(p,"BTPUBLISH1 BEGIN 1 1 65 1 65"),PublicationStatus::Dimensions);
    CHECK_EQ(Feed(p,"BTPUBLISH1 BEGIN 1 1 2 1 3"),PublicationStatus::Dimensions);
    Feed(p,good[0]); CHECK(!p.Tick(4999)); CHECK(p.Tick(5000)); CHECK(!p.Freeze());
    CHECK_EQ(Feed(p,good.back()),PublicationStatus::Identity);
    Feed(p,Transfer(pattern,2)[0]); p.NewSession(); CHECK(!p.Busy());
    CHECK_EQ(Feed(p,Transfer(pattern,2)[0]),PublicationStatus::Identity);
    Stage(p,pattern,3); p.NewSession(); CHECK(p.Submitted());
}

TEST_CASE(VariableBringUp_PublicationAudioStateAndResolutionRejectionPreserveOldPattern) {
    for(unsigned mode=0;mode<5;++mode) {
        auto active=Pattern(); PatternPublication p; SelectedPatternBringUpControl c;
        CHECK_EQ(c.InitializeAudio(12753,100,active,Bindings()),PatternPlayerStatus::Success);
        std::int16_t out[1]; PatternAppliedRequest ack;
        if (mode<2) {
            CHECK_EQ(c.Submit(PatternRequest::Start),PatternRequestStatus::Accepted); c.AudioBlock(out,1,true); CHECK(c.TakeApplied(ack));
            if(mode==1) { CHECK_EQ(c.Submit(PatternRequest::Pause),PatternRequestStatus::Accepted); c.AudioBlock(out,1,true); CHECK(c.TakeApplied(ack)); }
        }
        auto candidate=active;
        if(mode==1) candidate.active_rows=1;
        if(mode==2) candidate.cells[0][0].instrument=99;
        if(mode==3) candidate.cells[0][0].instrument=99;
        if(mode==4) candidate.cells[0][0].instrument=254;
        Stage(p,candidate,1); CHECK_EQ(c.SubmitPattern(*p.Frozen(),1),PatternRequestStatus::Accepted);
        const auto state=c.Snapshot(); c.AudioBlock(out,1,true); CHECK(c.TakeApplied(ack));
        CHECK_EQ(ack.result,mode==0 ? PatternPlayerStatus::InvalidTransportState : mode==1 ? PatternPlayerStatus::InvalidDimensions :
            mode==2 ? PatternPlayerStatus::UnknownInstrument : mode==3 ? PatternPlayerStatus::UnknownInstrument : PatternPlayerStatus::UnknownInstrument);
        CHECK_EQ(c.Snapshot().transport,state.transport);
        CHECK(p.Complete(ack.publication_id,false,active)); Same(active,Pattern());
        CHECK_EQ(c.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted); c.AudioBlock(out,1,true); CHECK(c.TakeApplied(ack));
        CHECK_EQ(c.Submit(PatternRequest::Start),PatternRequestStatus::Accepted); c.AudioBlock(out,1,true); CHECK_EQ(out[0],10);
    }
}

TEST_CASE(VariableBringUp_PublicationSharesBoundedAckFifoAndFairReadbackMux) {
    auto active=Pattern(); PatternPublication p; SelectedPatternBringUpControl c;
    CHECK_EQ(c.InitializeAudio(12753,100,active,Bindings()),PatternPlayerStatus::Success);
    for(unsigned i=0;i<kPatternRequestCapacity;++i) CHECK_EQ(c.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);
    Stage(p,active,1); CHECK_EQ(c.SubmitPattern(*p.Frozen(),1),PatternRequestStatus::Full);
    p.Finish(); // Definitely unsubmitted: rejection allows release, not a host timeout.
    std::int16_t out; c.AudioBlock(&out,1,true); // Fill ACK FIFO.
    Stage(p,active,2); CHECK_EQ(c.SubmitPattern(*p.Frozen(),2),PatternRequestStatus::Accepted);
    c.AudioBlock(&out,1,true); CHECK(p.Submitted());
    PatternAppliedRequest ack; for(unsigned i=0;i<kPatternRequestCapacity;++i) { CHECK(c.TakeApplied(ack)); CHECK_EQ(ack.request,PatternRequest::Stop); }
    c.AudioBlock(&out,1,true); CHECK(c.TakeApplied(ack)); CHECK_EQ(ack.publication_id,2);
    CHECK(p.Complete(2,true,active));
    PatternSnapshotSender snapshot(active,12753); PatternTelemetrySender position;
    PatternOutputMux mux(position,snapshot); CHECK(snapshot.Begin(1,0,2));
    position.Offer({false,false,0,0,0,2,1});
    CHECK_EQ(mux.Select(true,false),PatternOutputLane::Command); // APPLIED first.
    std::size_t count; (void)position.Data(count); mux.Consume(PatternOutputLane::Position,2);
    CHECK_EQ(mux.Select(true,false),PatternOutputLane::Position); // Finish partial line.
    (void)position.Data(count); mux.Consume(PatternOutputLane::Position,count);
    CHECK_EQ(mux.Select(true,false),PatternOutputLane::Command);
    CHECK_EQ(mux.Select(false,false),PatternOutputLane::Snapshot);
    (void)snapshot.Data(count); mux.Consume(PatternOutputLane::Snapshot,count);
    position.Offer({false,false,0,0,0,2,1}); CHECK_EQ(mux.Select(false,false),PatternOutputLane::Position);
}

TEST_CASE(VariableBringUp_PublicationAndSnapshotsCannotMixRevisions) {
    auto active=Pattern(); PatternPublication p; PatternSnapshotSender snapshot(active,12753);
    PublicationMessage begin; const auto line=Transfer(active,1)[0];
    CHECK(ParsePublication(line.data(),line.size(),begin));
    CHECK(snapshot.Begin(1,0,2,p.Busy()));
    CHECK_EQ(p.Accept(begin,0,snapshot.HasData()),PublicationStatus::SnapshotBusy); CHECK(!p.Busy());
    snapshot.Clear(); CHECK_EQ(p.Accept(begin,0,snapshot.HasData()),PublicationStatus::Receiving);
    CHECK(!snapshot.Begin(2,0,2,p.Busy()));
    p.NewSession(); CHECK(snapshot.Begin(2,0,2,p.Busy())); snapshot.Clear();
    Stage(p,active,2); CHECK(!snapshot.Begin(3,0,2,p.Busy()));
    p.NewSession(); CHECK(!snapshot.Begin(3,0,2,p.Busy()));
    CHECK(p.Complete(2,true,active)); CHECK(snapshot.Begin(3,0,2,p.Busy()));
}

TEST_CASE(VariableBringUp_PublicationChecksAudioStateInTransportFifoOrderAndFullCapacity) {
    auto active=Pattern(); PatternPublication p; SelectedPatternBringUpControl control;
    CHECK_EQ(control.InitializeAudio(12753,100,active,Bindings()),PatternPlayerStatus::Success);
    Stage(p,active,1);
    CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    CHECK_EQ(control.SubmitPattern(*p.Frozen(),1),PatternRequestStatus::Accepted);
    CHECK_EQ(control.Snapshot().transport,PatternTransportState::Stopped); // Not the application authority.
    CHECK_EQ(control.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);
    std::int16_t out; control.AudioBlock(&out,1,true); PatternAppliedRequest ack;
    CHECK(control.TakeApplied(ack)); CHECK_EQ(ack.request,PatternRequest::Start);
    CHECK(control.TakeApplied(ack)); CHECK_EQ(ack.result,PatternPlayerStatus::InvalidTransportState);
    CHECK(p.Complete(1,false,active)); CHECK(control.TakeApplied(ack)); CHECK_EQ(ack.request,PatternRequest::Stop);
    CHECK_EQ(control.Snapshot().transport,PatternTransportState::Stopped); CHECK_EQ(out,0);
    RealtimePattern maximum;
    Stage(p,maximum,2); CHECK_EQ(p.Frozen()->active_rows,16); CHECK_EQ(p.Frozen()->active_channels,8);
    CHECK_EQ(control.SubmitPattern(*p.Frozen(),2),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,1,true); CHECK(control.TakeApplied(ack)); CHECK_EQ(ack.result,PatternPlayerStatus::Success);
    CHECK(p.Complete(2,true,active)); Same(active,maximum);
    CHECK_EQ(control.Snapshot().next_sample,0);
}
TEST_CASE(VariableBringUp_PublicationChecksumIncludesDimensionsAndOffTiming) {
    const auto pattern=Pattern(); auto lines=Transfer(pattern,1);
    for(unsigned kind=0;kind<2;++kind) {
        PatternPublication p;
        if(kind==0) lines[0]="BTPUBLISH1 BEGIN 1 1 1 2 2"; // Same count, changed dimensions.
        else { lines=Transfer(pattern,1); lines[2].back()='0'; } // Valid but tampered OFF mode.
        Feed(p,lines[0]); Feed(p,lines[1]); Feed(p,lines[2]);
        CHECK_EQ(Feed(p,lines[3]),PublicationStatus::Completion); CHECK(!p.Freeze());
    }
}

TEST_CASE(VariableBringUp_PublicationNextIdentityDiscoverySurvivesSessionsAndExhaustion) {
    PatternPublication p; char line[64];
    const auto discover = [&](std::uint32_t expected) {
        CHECK_EQ(p.NextIdentity(),expected); CHECK(p.FormatDiscovery(line,sizeof(line)));
        CHECK_EQ(std::string(line),"BTPUBLISH1 NEXT 1 "+std::to_string(expected)+"\n");
    };
    discover(1);
    auto active=Pattern(); SelectedPatternBringUpControl control;
    CHECK_EQ(control.InitializeAudio(12753,100,active,Bindings()),PatternPlayerStatus::Success);
    Stage(p,active,1); discover(2);
    const auto frozen=*p.Frozen(); p.NewSession(); discover(2); Same(*p.Frozen(),frozen);
    CHECK_EQ(control.SubmitPattern(*p.Frozen(),1),PatternRequestStatus::Accepted);
    std::int16_t out; control.AudioBlock(&out,1,true); PatternAppliedRequest ack; CHECK(control.TakeApplied(ack));
    CHECK(p.Complete(1,true,active)); discover(2);
    Feed(p,Transfer(active,2)[0]); p.NewSession(); discover(3); // HELLO/disconnect cancellation.
    Feed(p,Transfer(active,3)[0]); CHECK(p.Tick(5000)); discover(4);
    Feed(p,Transfer(active,4)[0]); CHECK_EQ(Feed(p,"BTPUBLISH1 CELL 1 4 0 60 7 9"),PublicationStatus::Cell); discover(5);
    Stage(p,active,5); CHECK(p.Complete(5,false,active)); discover(6); // Rejected after staging.
    CHECK_EQ(Feed(p,"BTPUBLISH1 BEGIN 1 99 65 1 65"),PublicationStatus::Dimensions); discover(6);
    const auto before=control.Snapshot();
    for(unsigned i=0;i<3;++i) { p.NewSession(); discover(6); }
    CHECK_EQ(control.Snapshot().transport,before.transport); CHECK_EQ(control.Snapshot().next_sample,before.next_sample);
    CHECK_EQ(control.Snapshot().position.valid,before.position.valid); Same(active,Pattern());
    Stage(p,active,UINT32_MAX); discover(0); p.NewSession(); discover(0);
    CHECK(p.Complete(UINT32_MAX,false,active)); discover(0);
    CHECK_EQ(Feed(p,Transfer(active,UINT32_MAX)[0]),PublicationStatus::Identity);
    CHECK_EQ(Feed(p,Transfer(active,1)[0]),PublicationStatus::Identity); discover(0);
}

TEST_CASE(VariableBringUp_PausedPublicationSynchronizesReadbackWithoutRestartAndDiscoveryFits) {
    CHECK_EQ(kPatternDiscoveryReplyCount,16);
    const char* discovery[]={"BTTEST1 STATE PAUSED","BTPATTERN1 SNAPCAP 2","BTPATTERN1 SNAPCAP 1",
        "BTPATTERN1 TRANSPORTCAP 1",kPatternPublicationCapability,kPausedPatternPublicationCapability,"BTPUBLISH1 NEXT 1 1",
        "BTPREVIEW1 CAP 1",kSparsePreviewCapability,"BTPREVIEW1 NEXT 1 1","BTPREVIEW1 STATE 1 0 0 0","BTGAIN1 CAP 1",
        "BTGAIN1 STATE 1 0 1 65536 65536 65536 65536 65536 65536 65536 65536","BTTEMPO1 CAP 1","BTPUBLISH1 TEMPOCAP 2","BTTEMPO1 STATE 1 0 0 1 0 12500 12500"};
    CHECK_EQ(sizeof(discovery)/sizeof(discovery[0]),kPatternDiscoveryReplyCount);
    for(const auto* line:discovery) CHECK(std::strlen(line)<kPatternSnapshotLineCapacity);
    auto active=Pattern(); PatternPublication p; SelectedPatternBringUpControl control;
    CHECK_EQ(control.InitializeAudio(12753,100,active,Bindings()),PatternPlayerStatus::Success);
    CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    std::int16_t out[32]{}; control.AudioBlock(out,24,true); PatternAppliedRequest ack; CHECK(control.TakeApplied(ack));
    CHECK_EQ(control.Submit(PatternRequest::Pause),PatternRequestStatus::Accepted);
    control.AudioBlock(out,1,true); CHECK(control.TakeApplied(ack)); const auto before=control.Snapshot();
    auto next=active; next.cells[before.position.pattern_row][0]={NOTE_OFF,255};
    next.note_off_timing[before.position.pattern_row][0]=NoteOffTiming::EndOfPosition;
    Stage(p,next,1); CHECK_EQ(control.SubmitPattern(*p.Frozen(),1),PatternRequestStatus::Accepted);
    control.AudioBlock(out,1,true); CHECK(control.TakeApplied(ack)); CHECK_EQ(ack.result,PatternPlayerStatus::Success);
    CHECK_EQ(control.Snapshot().transport,PatternTransportState::Paused); CHECK_EQ(out[0],0);
    CHECK_EQ(control.Snapshot().position.absolute_tick,before.position.absolute_tick);
    CHECK_EQ(control.Snapshot().position.loop_index,before.position.loop_index);
    CHECK_EQ(control.Snapshot().next_sample,before.next_sample); Same(active,Pattern());
    CHECK(p.Complete(1,true,active)); Same(active,next);
    CHECK_EQ(control.Submit(PatternRequest::Continue),PatternRequestStatus::Accepted);
    control.AudioBlock(out,1,true); CHECK(control.TakeApplied(ack)); CHECK_EQ(out[0],0);
    CHECK_EQ(control.Snapshot().position.pattern_row,before.position.pattern_row);
}


#include "bringup/pattern_preview.h"
namespace {
    PublicationStatus PreviewFeed(PatternPublication& p,std::string line,unsigned now=0,bool busy=false) {
        line.replace(0,10,"BTPREVIEW1"); PublicationMessage message;
        if (!ParsePublication(line.data(),line.size(),message,true)) { p.Cancel(); return PublicationStatus::Malformed; }
        return p.Accept(message,now,busy);
    }
    void PreviewStage(PatternPublication& p,const RealtimePattern& pattern,unsigned id) {
        const auto lines=Transfer(pattern,id);
        for(unsigned i=0;i<lines.size();++i)
            CHECK_EQ(PreviewFeed(p,lines[i]),i+1==lines.size()?PublicationStatus::Ready:PublicationStatus::Receiving);
        CHECK(p.Freeze());
    }
    void PreviewDrain(SelectedPatternBringUpControl& c,PatternPublication& transfer,PatternPreviewReadback& state,
        std::vector<PatternAppliedRequest>& log) {
        PatternAppliedRequest ack;
        while(c.TakeApplied(ack)) {
            log.push_back(ack);
            if(ack.request==PatternRequest::Preview) CHECK(state.Accepted(transfer,ack.publication_id,ack.result==PatternPlayerStatus::Success));
            if(ack.request==PatternRequest::PreviewApplied) CHECK(state.Applied(ack.publication_id));
            if(ack.request==PatternRequest::PreviewSuperseded) state.Superseded(ack.publication_id);
        }
    }
}
TEST_CASE(VariableBringUp_SharedPreviewPayloadWaitsForSnapshotAndPreviewRelease) {
    const auto source=Pattern();
    PatternPublication preview;
    PatternSnapshotSender snapshot(preview.SnapshotSource(),12753);
    CHECK(preview.StageSnapshot(source,snapshot));
    CHECK(snapshot.Begin(1,0,2,false,16));
    std::size_t count=0;
    snapshot.Data(count);
    CHECK(count>1);
    snapshot.Consume(1);
    snapshot.Tick(kPatternSnapshotTimeoutMs);
    CHECK(snapshot.HasData());
    CHECK(!preview.StageSnapshot(RealtimePattern{},snapshot));
    CHECK_EQ(PreviewFeed(preview,Transfer(source,1).front(),0,snapshot.HasData()),PublicationStatus::SnapshotBusy);
    const SparsePreviewMessage begin{PublicationKind::Begin,{1,0,1}};
    CHECK_EQ(preview.AcceptSparse(begin,0,source,0,snapshot.HasData()),PublicationStatus::SnapshotBusy);
    Same(preview.SnapshotSource(),source);
    snapshot.Consume(count-1);
    CHECK(!snapshot.HasData());
    CHECK_EQ(preview.AcceptSparse(begin,0,source,0,snapshot.HasData()),PublicationStatus::Receiving);
    CHECK(!preview.StageSnapshot(RealtimePattern{},snapshot));
    preview.NewSession();

    PreviewStage(preview,source,2);
    preview.NewSession();
    CHECK(!preview.StageSnapshot(RealtimePattern{},snapshot));
    Same(*preview.Frozen(),source);
    PatternPreviewReadback readback;
    CHECK(readback.Accepted(preview,2,true));
    CHECK(preview.StageSnapshot(readback.pending,snapshot));
    CHECK(snapshot.Begin(2,0,2));
    CHECK(readback.Applied(2));
    CHECK_EQ(readback.pending_id,0);
    Same(preview.SnapshotSource(),source);
    snapshot.Clear();
    CHECK(preview.StageSnapshot(readback.working,snapshot));
    Same(preview.SnapshotSource(),source);
}

TEST_CASE(VariableBringUp_PreviewTransferStrictValidationIdentityTimeoutAndFrozenSession) {
    const auto pattern=Pattern(); PatternPublication p; char discovery[96];
    CHECK(FormatPreviewDiscovery(p,discovery,sizeof(discovery))); CHECK_EQ(std::string(discovery),"BTPREVIEW1 NEXT 1 1\n");
    auto lines=Transfer(pattern,1);
    CHECK_EQ(PreviewFeed(p,lines[0],0,true),PublicationStatus::SnapshotBusy);
    CHECK_EQ(p.NextIdentity(),1);
    CHECK_EQ(PreviewFeed(p,lines[0]),PublicationStatus::Receiving);
    CHECK_EQ(PreviewFeed(p,"BTPUBLISH1 CELL 1 1 1 60 7 0"),PublicationStatus::Cell);
    CHECK(!p.Busy()); CHECK_EQ(p.NextIdentity(),2); // Rejected staging still consumes ID.
    CHECK_EQ(PreviewFeed(p,lines[0]),PublicationStatus::Identity);
    lines=Transfer(pattern,2); CHECK_EQ(PreviewFeed(p,lines[0]),PublicationStatus::Receiving);
    CHECK_EQ(PreviewFeed(p,"BTPUBLISH1 CELL 1 2 0 60 7 2"),PublicationStatus::Cell);
    CHECK_EQ(PreviewFeed(p,"BTPUBLISH1 BEGIN 1 4294967296 2 1 2"),PublicationStatus::Malformed);
    lines=Transfer(pattern,3); CHECK_EQ(PreviewFeed(p,lines[0]),PublicationStatus::Receiving);
    CHECK(p.Tick(5000)); CHECK_EQ(p.NextIdentity(),4); p.NewSession(); CHECK_EQ(p.NextIdentity(),4);
    lines=Transfer(pattern,4);
    for(unsigned i=0;i+1<lines.size();++i) CHECK_EQ(PreviewFeed(p,lines[i]),PublicationStatus::Receiving);
    CHECK_EQ(PreviewFeed(p,"BTPUBLISH1 COMMIT 1 4 2 0"),PublicationStatus::Completion);
    PreviewStage(p,pattern,5); const auto frozen=*p.Frozen(); p.NewSession(); p.Cancel();
    CHECK(!p.Tick(UINT32_MAX)); Same(*p.Frozen(),frozen);
    CHECK_EQ(PreviewFeed(p,Transfer(pattern,5).back()),PublicationStatus::Busy);
    RealtimePattern ignored; CHECK(p.Complete(5,false,ignored));
    CHECK_EQ(PreviewFeed(p,Transfer(pattern,5).back()),PublicationStatus::Identity);
    PreviewStage(p,pattern,UINT32_MAX); CHECK(p.Complete(UINT32_MAX,false,ignored));
    CHECK(FormatPreviewDiscovery(p,discovery,sizeof(discovery))); CHECK_EQ(std::string(discovery),"BTPREVIEW1 NEXT 1 0\n");
    CHECK(!FormatPreviewState(UINT32_MAX,UINT32_MAX,UINT32_MAX,discovery,8));
    CHECK(FormatPreviewState(UINT32_MAX,UINT32_MAX,UINT32_MAX,discovery,sizeof(discovery)));
}
TEST_CASE(VariableBringUp_PreviewAudioAcceptanceApplicationSupersessionAndSeparateBaseline) {
    auto baseline=Pattern(); baseline.cells[1][0]={60,7};
    PatternPreviewReadback metadata; metadata.working=baseline;
    PatternPublication preview; SelectedPatternBringUpControl control;
    CHECK_EQ(control.InitializeAudio(12753,100,baseline,Bindings()),PatternPlayerStatus::Success);
    CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    std::int16_t out[128]{}; control.AudioBlock(out,5,true); PatternAppliedRequest ack; CHECK(control.TakeApplied(ack));
    auto next=baseline; next.cells[1][0]={NOTE_OFF,255};
    PreviewStage(preview,next,1); CHECK_EQ(control.SubmitPreview(*preview.Frozen(),1),PatternRequestStatus::Accepted);
    CHECK_EQ(control.SubmitPattern(baseline,1),PatternRequestStatus::Full); // Frozen conflict.
    control.AudioBlock(out,1,true); CHECK_EQ(out[0],60);
    std::vector<PatternAppliedRequest> events; PreviewDrain(control,preview,metadata,events);
    CHECK_EQ(events.size(),1); CHECK_EQ(events[0].request,PatternRequest::Preview);
    CHECK_EQ(metadata.pending_id,1); CHECK_EQ(metadata.working_id,0); Same(metadata.working,baseline);
    CHECK_EQ(control.Snapshot().pending_preview_id,1);
    // Reconnect does not clear accepted candidate or playback; cancelled staging does not apply.
    preview.NewSession(); CHECK_EQ(preview.NextIdentity(),2);
    auto newest=next; newest.note_off_timing[1][0]=NoteOffTiming::EndOfPosition;
    PreviewStage(preview,newest,2); CHECK_EQ(control.SubmitPreview(*preview.Frozen(),2),PatternRequestStatus::Accepted);
    control.AudioBlock(out,1,true); PreviewDrain(control,preview,metadata,events);
    CHECK_EQ(events[1].request,PatternRequest::PreviewSuperseded); CHECK_EQ(events[1].publication_id,1);
    CHECK_EQ(metadata.pending_id,2);
    CHECK_EQ(control.Submit(PatternRequest::Pause),PatternRequestStatus::Accepted);
    control.AudioBlock(out,1,true); PreviewDrain(control,preview,metadata,events);
    CHECK_EQ(metadata.pending_id,2); CHECK_EQ(control.Snapshot().transport,PatternTransportState::Paused);
    CHECK_EQ(control.Submit(PatternRequest::Continue),PatternRequestStatus::Accepted);
    control.AudioBlock(out,1,true); PreviewDrain(control,preview,metadata,events);
    CHECK_EQ(metadata.working_id,2); CHECK_EQ(metadata.pending_id,0); CHECK_EQ(out[0],10);
    Same(metadata.working,newest); CHECK_EQ(baseline.cells[1][0].note,60);
    // Playing publication still rejects, preview rejection preserves applied metadata.
    PatternPublication publish; Stage(publish,baseline,1);
    CHECK_EQ(control.SubmitPattern(*publish.Frozen(),1),PatternRequestStatus::Accepted);
    control.AudioBlock(out,0,true); CHECK(control.TakeApplied(ack)); CHECK_EQ(ack.result,PatternPlayerStatus::InvalidTransportState);
    CHECK(publish.Complete(1,false,baseline)); CHECK_EQ(metadata.working_id,2);
    auto bad=newest; bad.cells[0][0]={61,99}; PreviewStage(preview,bad,3);
    CHECK_EQ(control.SubmitPreview(*preview.Frozen(),3),PatternRequestStatus::Accepted);
    control.AudioBlock(out,0,true); PreviewDrain(control,preview,metadata,events);
    CHECK_EQ(events.back().result,PatternPlayerStatus::UnknownInstrument); CHECK_EQ(metadata.working_id,2);
    CHECK_EQ(control.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);
    control.AudioBlock(out,1,true); CHECK(control.TakeApplied(ack)); CHECK_EQ(out[0],0);
    Stage(publish,baseline,2); CHECK_EQ(control.SubmitPattern(*publish.Frozen(),2),PatternRequestStatus::Accepted);
    control.AudioBlock(out,1,true); CHECK(control.TakeApplied(ack)); CHECK_EQ(ack.result,PatternPlayerStatus::Success);
    CHECK(publish.Complete(2,true,baseline)); metadata.Published(baseline,2);
    CHECK_EQ(metadata.working_id,0); CHECK_EQ(metadata.published_id,2); Same(metadata.working,baseline);
}
TEST_CASE(VariableBringUp_PreviewActualBoundaryReadbackPartialLinesAndBackpressure) {
    auto baseline=Pattern(); baseline.cells[1][0]={60,7}; auto next=baseline; next.cells[1][0]={NOTE_OFF,255};
    SelectedPatternBringUpControl control; PatternPublication transfer; PatternPreviewReadback state; state.working=baseline;
    CHECK_EQ(control.InitializeAudio(12753,100,baseline,Bindings()),PatternPlayerStatus::Success);
    CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    std::int16_t out[128]{}; control.AudioBlock(out,10,true); PatternAppliedRequest ack; CHECK(control.TakeApplied(ack));
    PreviewStage(transfer,next,1); CHECK_EQ(control.SubmitPreview(*transfer.Frozen(),1),PatternRequestStatus::Accepted);
    control.AudioBlock(out,1,true); CHECK_EQ(control.Snapshot().working_id,0); // [10,11), boundary at 11 excluded.
    std::vector<PatternAppliedRequest> log; PreviewDrain(control,transfer,state,log);
    control.AudioBlock(out,1,true); CHECK_EQ(out[0],0); PreviewDrain(control,transfer,state,log);
    CHECK_EQ(log.back().request,PatternRequest::PreviewApplied); CHECK_EQ(state.working_id,1); Same(state.working,next);
    const auto frozen_readback=state.working;
    PatternSnapshotSender sender(frozen_readback,12753); CHECK(sender.SetWorkingNamespace(true)); CHECK(sender.Begin(9,0,2));
    PatternTelemetrySender telemetry; telemetry.Offer({true,true,96,1,0,2,1}); PatternOutputMux mux(telemetry,sender);
    std::string result; unsigned steps=0;
    while(sender.HasData() || telemetry.HasData()) {
        CHECK(++steps<2000); if(steps>=2000) break;
        const auto lane=mux.Select(false,false); std::size_t count=0;
        const auto* bytes=lane==PatternOutputLane::Position?telemetry.Data(count):sender.Data(count);
        const auto n=std::min<std::size_t>(3,count); result.append(bytes,n); mux.Consume(lane,n);
    }
    CHECK(result.find("BTPREVIEW1 BEGIN 2 9 2 1 12753 2\n")!=std::string::npos);
    CHECK(result.find("BTPREVIEW1 CELL 2 9 1 254 255 1\n")!=std::string::npos);
    CHECK(result.find("BTPREVIEW1 END 2 9 2 ")!=std::string::npos);
    CHECK(result.find("BTPATTERN1 POS ")!=std::string::npos);
    // Publication source remains baseline, and discovery does not mutate transport.
    const auto before=control.Snapshot(); char line[96]; CHECK(FormatPreviewDiscovery(transfer,line,sizeof(line)));
    CHECK_EQ(control.Snapshot().next_sample,before.next_sample);
}

TEST_CASE(VariableBringUp_PreviewStopStartAndPublicationSupersedePendingWithoutBaselineMutation) {
    auto baseline=Pattern(); auto next=baseline; next.cells[1][0]={60,7};
    SelectedPatternBringUpControl c; PatternPublication transfer; PatternPreviewReadback state; state.working=baseline;
    CHECK_EQ(c.InitializeAudio(12753,100,baseline,Bindings()),PatternPlayerStatus::Success);
    CHECK_EQ(c.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    std::int16_t out[32]{}; c.AudioBlock(out,5,true); PatternAppliedRequest ack; CHECK(c.TakeApplied(ack));
    PreviewStage(transfer,next,1); CHECK_EQ(c.SubmitPreview(*transfer.Frozen(),1),PatternRequestStatus::Accepted);
    std::vector<PatternAppliedRequest> events;
    c.AudioBlock(out,0,true); PreviewDrain(c,transfer,state,events); CHECK_EQ(state.pending_id,1);
    CHECK_EQ(c.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);
    c.AudioBlock(out,1,true); PreviewDrain(c,transfer,state,events);
    CHECK_EQ(events[1].request,PatternRequest::Stop); CHECK_EQ(events[2].request,PatternRequest::PreviewApplied);
    CHECK_EQ(state.working_id,1); CHECK_EQ(c.Snapshot().next_sample,0); CHECK_EQ(out[0],0);
    CHECK_EQ(c.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    c.AudioBlock(out,5,true); PreviewDrain(c,transfer,state,events);
    PreviewStage(transfer,baseline,2); CHECK_EQ(c.SubmitPreview(*transfer.Frozen(),2),PatternRequestStatus::Accepted);
    c.AudioBlock(out,0,true); PreviewDrain(c,transfer,state,events); CHECK_EQ(state.pending_id,2);
    CHECK_EQ(c.Submit(PatternRequest::Pause),PatternRequestStatus::Accepted);
    c.AudioBlock(out,0,true); PreviewDrain(c,transfer,state,events);
    const auto before=c.Snapshot(); PatternPublication publication; Stage(publication,next,3);
    CHECK_EQ(c.SubmitPattern(*publication.Frozen(),3),PatternRequestStatus::Accepted);
    c.AudioBlock(out,1,true);
    CHECK(c.TakeApplied(ack)); CHECK_EQ(ack.request,PatternRequest::PreviewSuperseded); CHECK_EQ(ack.publication_id,2);
    state.Superseded(2); CHECK(c.TakeApplied(ack)); CHECK_EQ(ack.request,PatternRequest::Replace);
    CHECK_EQ(ack.result,PatternPlayerStatus::Success); CHECK(publication.Complete(3,true,baseline)); state.Published(baseline,3);
    CHECK_EQ(state.pending_id,0); CHECK_EQ(state.working_id,0); CHECK_EQ(c.Snapshot().published_id,3);
    CHECK_EQ(c.Snapshot().transport,PatternTransportState::Paused); CHECK_EQ(c.Snapshot().position.absolute_tick,before.position.absolute_tick);
    Same(state.working,next);
}

TEST_CASE(VariableBringUp_PreviewImmediateStoppedPausedAndAckBackpressure) {
    const auto baseline=Pattern(); auto next=baseline; next.cells[1][0]={60,7};
    for(bool paused:{false,true}) {
        SelectedPatternBringUpControl c; PatternPublication p; PatternPreviewReadback state; state.working=baseline;
        CHECK_EQ(c.InitializeAudio(12753,100,baseline,Bindings()),PatternPlayerStatus::Success);
        std::int16_t out[32]{}; PatternAppliedRequest ack;
        if(paused) {
            CHECK_EQ(c.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
            c.AudioBlock(out,5,true); CHECK(c.TakeApplied(ack));
            CHECK_EQ(c.Submit(PatternRequest::Pause),PatternRequestStatus::Accepted);
            c.AudioBlock(out,1,true); CHECK(c.TakeApplied(ack));
        }
        const auto before=c.Snapshot(); PreviewStage(p,next,1);
        CHECK_EQ(c.SubmitPreview(*p.Frozen(),1),PatternRequestStatus::Accepted);
        p.NewSession(); CHECK(p.Submitted()); // Frozen storage is NOT cancelled by reconnect.
        c.AudioBlock(out,1,true); std::vector<PatternAppliedRequest> events; PreviewDrain(c,p,state,events);
        CHECK_EQ(events.size(),2); CHECK_EQ(events[0].request,PatternRequest::Preview); CHECK_EQ(events[1].request,PatternRequest::PreviewApplied);
        CHECK_EQ(out[0],0); CHECK_EQ(c.Snapshot().transport,before.transport); CHECK_EQ(c.Snapshot().next_sample,before.next_sample);
        CHECK_EQ(state.working_id,1); Same(state.working,next);
    }
    SelectedPatternBringUpControl c; PatternPublication transfer; PatternPreviewReadback state; state.working=baseline;
    CHECK_EQ(c.InitializeAudio(12753,100,baseline,Bindings()),PatternPlayerStatus::Success);
    for(unsigned i=0;i<6;++i) CHECK_EQ(c.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);
    std::int16_t out[32]{}; c.AudioBlock(out,1,true);
    PreviewStage(transfer,next,1); CHECK_EQ(c.SubmitPreview(*transfer.Frozen(),1),PatternRequestStatus::Accepted);
    c.AudioBlock(out,1,true); CHECK_EQ(c.Snapshot().working_id,0); CHECK(transfer.Submitted());
    std::vector<PatternAppliedRequest> events; PreviewDrain(c,transfer,state,events); CHECK_EQ(events.size(),6);
    c.AudioBlock(out,1,true); PreviewDrain(c,transfer,state,events);
    CHECK_EQ(events.size(),8); CHECK_EQ(state.working_id,1); CHECK(!transfer.Busy());
}

TEST_CASE(VariableBringUp_TransposedPublicationPreviewAndExactReadback) {
    auto baseline=Pattern(); auto pitched=baseline; pitched.cells[0][0].note=61;
    PatternPublication publication; SelectedPatternBringUpControl control;
    CHECK_EQ(control.InitializeAudio(12753,100,baseline,Bindings()),PatternPlayerStatus::Success);
    Stage(publication,pitched,1);
    CHECK_EQ(control.SubmitPattern(*publication.Frozen(),1),PatternRequestStatus::Accepted);
    publication.NewSession(); CHECK(publication.Submitted()); // Frozen through reconnect.
    std::int16_t out[16]{}; control.AudioBlock(out,0,true);
    PatternAppliedRequest ack; CHECK(control.TakeApplied(ack)); CHECK_EQ(ack.result,PatternPlayerStatus::Success);
    CHECK(publication.Complete(1,true,baseline)); CHECK_EQ(baseline.cells[0][0].note,61);
    PatternSnapshotSender sender(baseline,12753); PatternSnapshotAssembler assembly;
    CHECK(sender.Begin(1,0,2)); CHECK(assembly.Request(1,0,2));
    while(sender.HasData()) { std::size_t n; const auto* data=sender.Data(n); (void)assembly.Accept(data,n-1,1); sender.Consume(n); }
    CHECK(assembly.Snapshot()); Same(assembly.Snapshot()->pattern,baseline);
    CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    control.AudioBlock(out,3,true); CHECK(control.TakeApplied(ack));
    CHECK_EQ(out[0],10); CHECK_EQ(out[1],21); CHECK_EQ(out[2],31);
    PatternPublication preview; PatternPreviewReadback readback; readback.working=baseline;
    auto draft=baseline; draft.cells[0][0].note=72;
    PreviewStage(preview,draft,1);
    CHECK_EQ(control.SubmitPreview(*preview.Frozen(),1),PatternRequestStatus::Accepted);
    control.AudioBlock(out,0,true); std::vector<PatternAppliedRequest> log; PreviewDrain(control,preview,readback,log);
    CHECK_EQ(readback.pending_id,1); CHECK_EQ(readback.working_id,0);
    CHECK_EQ(control.Submit(PatternRequest::Pause),PatternRequestStatus::Accepted);
    control.AudioBlock(out,1,true); CHECK(control.TakeApplied(ack)); CHECK_EQ(out[0],0);
    CHECK_EQ(control.Submit(PatternRequest::Continue),PatternRequestStatus::Accepted);
    control.AudioBlock(out,3,true); CHECK(control.TakeApplied(ack)); PreviewDrain(control,preview,readback,log);
    CHECK_EQ(readback.working_id,1); CHECK_EQ(out[0],10); CHECK_EQ(out[1],30); CHECK_EQ(out[2],50);
    CHECK_EQ(baseline.cells[0][0].note,61); // Preview never changes baseline.
    CHECK_EQ(control.Submit(PatternRequest::Pause),PatternRequestStatus::Accepted);
    control.AudioBlock(out,0,true); CHECK(control.TakeApplied(ack)); const auto paused=control.Snapshot();
    auto lowered=draft; lowered.cells[0][0].note=48; Stage(publication,lowered,2);
    CHECK_EQ(control.SubmitPattern(*publication.Frozen(),2),PatternRequestStatus::Accepted);
    control.AudioBlock(out,3,true); CHECK(control.TakeApplied(ack)); CHECK_EQ(ack.result,PatternPlayerStatus::Success);
    CHECK(publication.Complete(2,true,baseline)); readback.Published(baseline,2);
    CHECK_EQ(control.Snapshot().position.absolute_tick,paused.position.absolute_tick);
    CHECK_EQ(control.Snapshot().transport,PatternTransportState::Paused); for(unsigned i=0;i<3;++i) CHECK_EQ(out[i],0);
    CHECK_EQ(control.Submit(PatternRequest::Continue),PatternRequestStatus::Accepted);
    control.AudioBlock(out,4,true); CHECK(control.TakeApplied(ack));
    const std::int16_t expected[]={10,15,20,25}; for(unsigned i=0;i<4;++i) CHECK_EQ(out[i],expected[i]);
}

TEST_CASE(VariableBringUpStoppedDraftRetainsUnavailableWavWithoutPlaybackSubstitution) {
    const std::int16_t wav[]={-100,-200};
    // test2 failed to load; only test3 exists, still raw 3/display 04 (never substituted for missing Sample 01).
    const auto fixture=SelectDevelopmentFixture({},Pcm16MonoView{wav,2,44100});
    CHECK_EQ(fixture.bindings.bindings[2].instrument,3);
    SelectedPatternBringUpControl control;
    CHECK_EQ(control.InitializeAudio(12753,44100,fixture.pattern,fixture.bindings),PatternPlayerStatus::Success);
    auto bad=fixture.pattern; bad.cells[0][2]={60,0};
    PatternPublication transfer; PreviewStage(transfer,bad,1);
    PatternPreviewReadback metadata; metadata.working=fixture.pattern;
    CHECK_EQ(control.SubmitPreview(*transfer.Frozen(),1),PatternRequestStatus::Accepted);
    std::int16_t out=777; control.AudioBlock(&out,0,true);
    std::vector<PatternAppliedRequest> events; PreviewDrain(control,transfer,metadata,events);
    CHECK_EQ(events.size(),2); CHECK_EQ(events[0].result,PatternPlayerStatus::Success);
    CHECK_EQ(metadata.working_id,1); CHECK_EQ(metadata.pending_id,0); Same(metadata.working,bad);
    CHECK_EQ(bad.cells[0][2].note,60); CHECK_EQ(bad.cells[0][2].instrument,0); CHECK_EQ(out,777);
    CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,1,true); PatternAppliedRequest ack; CHECK(control.TakeApplied(ack)); CHECK_EQ(out,0);
}

TEST_CASE(VariableBringUp_PublicationAcceptsNumberedUndefinedSlotWithoutFallback) {
    auto active=Pattern(); PatternPublication publication; SelectedPatternBringUpControl control;
    CHECK_EQ(control.InitializeAudio(12753,100,active,Bindings()),PatternPlayerStatus::Success);
    auto candidate=active; candidate.cells[0][0].instrument=5;
    Stage(publication,candidate,1); CHECK_EQ(control.SubmitPattern(*publication.Frozen(),1),PatternRequestStatus::Accepted);
    std::int16_t out[1]; PatternAppliedRequest ack;
    control.AudioBlock(out,1,true); CHECK(control.TakeApplied(ack)); CHECK_EQ(ack.result,PatternPlayerStatus::Success);
    CHECK(publication.Complete(ack.publication_id,true,active)); Same(active,candidate);
    CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    control.AudioBlock(out,1,true); CHECK_EQ(out[0],0); CHECK(control.TakeApplied(ack)); CHECK_EQ(ack.result,PatternPlayerStatus::Success);
}

namespace {
    using PreparedPlayer = VariableRatePatternPlayer;
    using PreparedControl = BasicPatternBringUpControl<SelectedPatternPlayer, SelectedPatternBindings, true>;
    using PreparationKind = PreparedPlayer::PreparationKind;

    PreparedPlayer::PreparedPattern PrepareFor(PreparedControl& control,
        PreparationKind kind, const RealtimePattern& candidate, const SelectedPatternBindings& bindings,
        const RealtimePattern& active, const RealtimePattern* pending = nullptr,
        const RealtimePattern* target = nullptr, std::uint8_t entry = 0) {
        const auto source = control.CapturePreparation();
        CHECK_EQ(source.pending != 0, pending != nullptr);
        CHECK_EQ(source.target != 0, target != nullptr);
        return PreparedPlayer::Prepare(source.playback,kind,candidate,bindings,&active,pending,target,entry);
    }

    PatternAppliedRequest HandoffEvent(PreparedControl& control, PatternRequest kind,
        std::uint32_t id, PatternPlayerStatus status = PatternPlayerStatus::Success) {
        PatternAppliedRequest event;
        CHECK(control.TakeApplied(event));
        CHECK_EQ(event.request,kind);
        CHECK_EQ(event.publication_id,id);
        CHECK_EQ(event.result,status);
        return event;
    }

    void RenderTo(PreparedControl& control, std::uint64_t sample) {
        std::int16_t out[128]{};
        while (control.Snapshot().next_sample < sample) {
            const auto before=control.Snapshot().next_sample;
            control.AudioBlock(out,static_cast<std::size_t>(std::min<std::uint64_t>(128,sample-before)),true);
            const auto after=control.Snapshot().next_sample;
            CHECK(after > before);
            if (after <= before) break;
        }
    }

    std::uint64_t HandoffRowSample(unsigned row, unsigned rate) {
        MusicalTickCursor cursor;
        CHECK_EQ(cursor.Configure(12000,rate),TickCursorStatus::Success);
        std::uint64_t sample=0;
        CHECK_EQ(cursor.SampleAtTick(row*kTicksPerRow,sample),TickCursorStatus::Success);
        return sample;
    }
}

TEST_CASE(VariableBringUp_PreparedHandoffFIFOStalenessAndPausedRetry) {
    auto active=Pattern();
    auto edit=active;
    edit.note_off_timing[1][0]=NoteOffTiming::Arrival;
    const auto bindings=Bindings();
    PreparedControl control;
    CHECK_EQ(control.InitializeAudio(12000,100,active,bindings),PatternPlayerStatus::Success);
    CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    RenderTo(control,1);
    HandoffEvent(control,PatternRequest::Start,0);

    auto plan=PrepareFor(control,PreparationKind::Working,edit,bindings,active);
    CHECK_EQ(plan.result,VariableRatePatternPlayerStatus::Success);
    CHECK_EQ(control.Snapshot().pending_preview_id,0u);
    CHECK_EQ(control.Submit(PatternRequest::Pause),PatternRequestStatus::Accepted);
    CHECK_EQ(control.SubmitPrepared(plan,1),PatternRequestStatus::Accepted);
    std::int16_t out{};
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Pause,0);
    HandoffEvent(control,PatternRequest::Preview,1,PatternPlayerStatus::StalePreparation);
    CHECK_EQ(control.Snapshot().transport,PatternTransportState::Paused);
    CHECK_EQ(control.Snapshot().fault,PatternFault::None);

    PatternPublication preview;
    PreviewStage(preview,edit,2);
    plan=PrepareFor(control,PreparationKind::Working,*preview.Frozen(),bindings,active);
    CHECK_EQ(control.SubmitPrepared(plan,2),PatternRequestStatus::Accepted);
    preview.NewSession();
    CHECK(preview.Submitted());
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Preview,2);
    PatternPreviewReadback readback;
    readback.Published(active,0);
    CHECK(readback.Accepted(preview,2,true));
    CHECK_EQ(readback.working_id,0u);
    Same(readback.pending,edit);
    HandoffEvent(control,PatternRequest::PreviewApplied,2);
    CHECK(readback.Applied(2));
    Same(readback.working,edit);
    CHECK_EQ(control.Submit(PatternRequest::Continue),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,1,true);
    HandoffEvent(control,PatternRequest::Continue,0);
    CHECK_EQ(control.Snapshot().position.pattern_row,0u);

    plan=PrepareFor(control,PreparationKind::Working,active,bindings,edit);
    CHECK_EQ(control.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);
    CHECK_EQ(control.SubmitPrepared(plan,3),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Stop,0);
    HandoffEvent(control,PatternRequest::Preview,3,PatternPlayerStatus::StalePreparation);
    CHECK_EQ(control.Snapshot().working_id,2u);
}

TEST_CASE(VariableBringUp_PreparedPublicationUsesExistingFrozenReadbackBoundary) {
    auto active=Pattern();
    auto next=active;
    next.cells[1][0]={60,7};
    const auto bindings=Bindings();
    PreparedControl control;
    CHECK_EQ(control.InitializeAudio(12000,100,active,bindings),PatternPlayerStatus::Success);
    CHECK_EQ(control.SubmitPattern(next,1),PatternRequestStatus::InvalidRequest);
    PatternPublication publication;
    Stage(publication,next,1);
    const auto plan=PrepareFor(control,PreparationKind::Publication,*publication.Frozen(),bindings,active);
    CHECK_EQ(control.SubmitPrepared(plan,1),PatternRequestStatus::Accepted);
    CHECK_EQ(control.Snapshot().published_id,0u);
    publication.NewSession();
    CHECK(publication.Submitted());
    std::int16_t out{};
    control.AudioBlock(&out,0,true);
    CHECK_EQ(HandoffEvent(control,PatternRequest::Replace,1).context,0u);
    CHECK(publication.Complete(1,true,active));
    Same(active,next);
    CHECK_EQ(control.Snapshot().published_id,1u);
    CHECK_EQ(control.Snapshot().pattern_context,1u);
}

TEST_CASE(VariableBringUp_PreparedTargetsAndEditsSupersedeAndCancelIndependently) {
    RealtimePattern active,target;
    active.active_rows=16;
    active.cells[0][0]={NOTE_EMPTY,7};
    target.active_rows=16;
    target.cells[0][0]={60,kNoInstrumentUpdate};
    auto compatible=active;
    compatible.cells[3][0]={60,7};
    auto incompatible=compatible;
    incompatible.cells[4][0]={NOTE_EMPTY,200};
    auto invalid=target;
    invalid.cells[0][0]={60,200};
    const auto bindings=Bindings();
    PreparedControl control;
    CHECK_EQ(control.InitializeAudio(12000,100,active,bindings),PatternPlayerStatus::Success);
    CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    RenderTo(control,1);
    HandoffEvent(control,PatternRequest::Start,0);

    std::int16_t out{};
    auto plan=PrepareFor(control,PreparationKind::Target,target,bindings,active);
    CHECK_EQ(control.SubmitPrepared(plan,10),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Target,10);
    CHECK_EQ(control.Snapshot().pending_target_id,10u);

    plan=PrepareFor(control,PreparationKind::Target,invalid,bindings,active,nullptr,&target);
    CHECK_EQ(plan.result,VariableRatePatternPlayerStatus::UnknownInstrument);
    CHECK_EQ(control.SubmitPrepared(plan,11),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Target,11,PatternPlayerStatus::UnknownInstrument);
    CHECK_EQ(control.Snapshot().pending_target_id,10u);

    plan=PrepareFor(control,PreparationKind::Target,target,bindings,active,nullptr,&target);
    CHECK_EQ(control.SubmitPrepared(plan,12),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::TargetCanceled,10);
    HandoffEvent(control,PatternRequest::Target,12);
    CHECK_EQ(control.Snapshot().pending_target_id,12u);

    plan=PrepareFor(control,PreparationKind::Working,compatible,bindings,active,nullptr,&target);
    CHECK_EQ(control.SubmitPrepared(plan,1),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Preview,1);
    CHECK_EQ(control.Snapshot().pending_preview_id,1u);
    CHECK_EQ(control.Snapshot().working_id,0u);

    plan=PrepareFor(control,PreparationKind::Working,incompatible,bindings,active,&compatible,&target);
    CHECK(plan.cancel_target);
    CHECK_EQ(control.SubmitPrepared(plan,2),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::PreviewSuperseded,1);
    HandoffEvent(control,PatternRequest::Preview,2);
    HandoffEvent(control,PatternRequest::TargetCanceled,12);
    CHECK_EQ(control.Snapshot().pending_target_id,0u);
    CHECK_EQ(control.Snapshot().pending_preview_id,2u);
    CHECK_EQ(control.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Stop,0);
    HandoffEvent(control,PatternRequest::PreviewApplied,2);
}

TEST_CASE(VariableBringUp_PreparedCoincidenceAndRenderFailStopKeepOriginalContext) {
    constexpr unsigned rate=44100;
    const std::int16_t stereo[]={11,-12,13,-14};
    auto bindings=Bindings();
    bindings.bindings[0].sample=Pcm16MonoView{pcm,8,rate};
    bindings.count=2;
    bindings.bindings[1]={8,60,Pcm16MixedSampleView{Pcm16StereoView{stereo,2,rate}}};
    for (const std::uint8_t entry : {0,32}) for (const bool fail : {false,true})
        for (const bool backpressure : {false,true}) {
        RealtimePattern active,target;
        active.active_rows=16;
        active.cells[0][0]={NOTE_EMPTY,8};
        target.active_rows=64;
        target.cells[entry][0]={60,kNoInstrumentUpdate};
        auto edit=active;
        edit.cells[0][0]={60,7};
        PreparedControl control;
        CHECK_EQ(control.InitializeAudio(12000,rate,active,bindings),PatternPlayerStatus::Success);
        CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
        const auto boundary=HandoffRowSample(16,rate);
        RenderTo(control,boundary);
        HandoffEvent(control,PatternRequest::Start,0);

        auto plan=PrepareFor(control,PreparationKind::Target,target,bindings,active,nullptr,nullptr,entry);
        CHECK_EQ(control.SubmitPrepared(plan,10),PatternRequestStatus::Accepted);
        std::int16_t left{}, right{};
        control.AudioBlock(&left,0,true);
        HandoffEvent(control,PatternRequest::Target,10);
        plan=PrepareFor(control,PreparationKind::Working,edit,bindings,active,nullptr,&target);
        CHECK_EQ(control.SubmitPrepared(plan,1),PatternRequestStatus::Accepted);
        control.AudioBlock(&left,0,true);
        HandoffEvent(control,PatternRequest::Preview,1);
        CHECK_EQ(control.Snapshot().pending_preview_id,1u);
        CHECK_EQ(control.Snapshot().pattern_context,0u);
        if (backpressure) PatternControlAckTestAccess::Fill(control);
        control.AudioBlock(&left,1,true,fail ? nullptr : &right);
        if (backpressure) {
            CHECK_EQ(PatternControlAckTestAccess::Deferred(control),2u);
            if (!fail) {
                CHECK_EQ(control.SubmitVolume(80,1),PatternRequestStatus::Accepted);
                // Mono output faults while the committed stereo voice is live.
                // Neither deferred notice has been consumed yet.
                control.AudioBlock(&left,1,true);
                CHECK_EQ(control.Snapshot().transport,PatternTransportState::Stopped);
                CHECK_EQ(control.Snapshot().fault,PatternFault::Render);
                CHECK_EQ(control.Snapshot().volume_percent,100u);
                CHECK_EQ(PatternControlAckTestAccess::Deferred(control),2u);
            }
            for (std::uint32_t id=1; id<=kPatternRequestCapacity; ++id)
                CHECK_EQ(HandoffEvent(control,PatternRequest::Gains,id).context,0u);
        }
        if (fail) {
            CHECK_EQ(HandoffEvent(control,PatternRequest::TargetCanceled,10).context,0u);
            CHECK_EQ(HandoffEvent(control,PatternRequest::PreviewApplied,1).context,0u);
            CHECK_EQ(control.Snapshot().transport,PatternTransportState::Stopped);
            CHECK_EQ(control.Snapshot().fault,PatternFault::Render);
            CHECK_EQ(control.Snapshot().pattern_context,0u);
            CHECK_EQ(left,0);
        } else {
            CHECK_EQ(HandoffEvent(control,PatternRequest::PreviewOutgoing,1).context,0u);
            const auto transition=HandoffEvent(control,PatternRequest::TransitionCommitted,10);
            CHECK_EQ(transition.context,0u);
            CHECK_EQ(transition.transition.entry_row,entry);
            CHECK_EQ(transition.transition.sample_position,boundary);
            CHECK_EQ(control.Snapshot().pattern_context,1u);
            CHECK_EQ(control.Snapshot().working_id,0u);
            if (backpressure) CHECK_EQ(left,0);
            else {
                CHECK_EQ(control.Snapshot().position.pattern_row,entry);
                CHECK_EQ(left,11);
            }
            CHECK_EQ(right,-12);
        }
        PatternAppliedRequest extra;
        CHECK(!control.TakeApplied(extra));
        if (backpressure && !fail) {
            control.AudioBlock(&left,0,true);
            CHECK_EQ(HandoffEvent(control,PatternRequest::MasterVolume,1).context,1u);
            CHECK(!control.TakeApplied(extra));
        }
    }
}

TEST_CASE(VariableBringUp_RenderFaultAppendsCancellationBehindDeferredEditApplication) {
    constexpr unsigned rate=44100;
    const std::int16_t stereo[]={11,-12,13,-14};
    auto bindings=Bindings();
    bindings.bindings[0].sample=Pcm16MonoView{pcm,8,rate};
    bindings.count=2;
    bindings.bindings[1]={8,60,Pcm16MixedSampleView{Pcm16StereoView{stereo,2,rate}}};
    RealtimePattern active,target;
    active.active_rows=16;
    target.active_rows=16;
    auto edit=active;
    edit.cells[1][0]={60,8};
    PreparedControl control;
    CHECK_EQ(control.InitializeAudio(12000,rate,active,bindings),PatternPlayerStatus::Success);
    CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    std::int16_t out{};
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Start,0);
    auto plan=PrepareFor(control,PreparationKind::Target,target,bindings,active);
    CHECK_EQ(control.SubmitPrepared(plan,10),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Target,10);
    plan=PrepareFor(control,PreparationKind::Working,edit,bindings,active,nullptr,&target);
    CHECK_EQ(control.SubmitPrepared(plan,1),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Preview,1);

    PatternControlAckTestAccess::Fill(control);
    RenderTo(control,HandoffRowSample(1,rate));
    CHECK_EQ(PatternControlAckTestAccess::Deferred(control),1u);
    CHECK_EQ(control.Snapshot().working_id,1u);
    CHECK_EQ(control.Snapshot().pending_target_id,10u);
    control.AudioBlock(&out,1,true);
    CHECK_EQ(control.Snapshot().fault,PatternFault::Render);
    CHECK_EQ(control.Snapshot().transport,PatternTransportState::Stopped);
    CHECK_EQ(control.Snapshot().pending_target_id,0u);
    CHECK_EQ(PatternControlAckTestAccess::Deferred(control),2u);
    for (std::uint32_t id=1; id<=kPatternRequestCapacity; ++id)
        CHECK_EQ(HandoffEvent(control,PatternRequest::Gains,id).context,0u);
    CHECK_EQ(HandoffEvent(control,PatternRequest::PreviewApplied,1).context,0u);
    CHECK_EQ(HandoffEvent(control,PatternRequest::TargetCanceled,10).context,0u);
    PatternAppliedRequest extra;
    CHECK(!control.TakeApplied(extra));
}

TEST_CASE(VariableBringUp_TargetPreparationRejectsChangedRowsAndBindingsWithoutStopping) {
    RealtimePattern active,target;
    active.active_rows=16;
    target.active_rows=16;
    const auto bindings=Bindings();
    PreparedControl control;
    CHECK_EQ(control.InitializeAudio(12000,100,active,bindings),PatternPlayerStatus::Success);
    CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    RenderTo(control,1);
    HandoffEvent(control,PatternRequest::Start,0);
    auto plan=PrepareFor(control,PreparationKind::Target,target,bindings,active);
    RenderTo(control,HandoffRowSample(1,100)+1);
    CHECK_EQ(control.SubmitPrepared(plan,1),PatternRequestStatus::Accepted);
    std::int16_t out{};
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Target,1,PatternPlayerStatus::StalePreparation);

    plan=PrepareFor(control,PreparationKind::Target,target,bindings,active);
    CHECK(control.OutputPlayer().MidiPlayer().SetSampleTuning(7,SampleTuning{61,0}));
    CHECK_EQ(control.SubmitPrepared(plan,2),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Target,2,PatternPlayerStatus::StalePreparation);
    CHECK_EQ(control.Snapshot().transport,PatternTransportState::Playing);
    CHECK_EQ(control.Snapshot().fault,PatternFault::None);

    auto updated=bindings;
    updated.bindings[0].reference_note=61;
    plan=PrepareFor(control,PreparationKind::Target,target,updated,active);
    CHECK_EQ(control.SubmitPrepared(plan,3),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Target,3);
    CHECK_EQ(control.Submit(PatternRequest::Pause),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Pause,0);
    CHECK_EQ(control.Snapshot().pending_target_id,3u);
    CHECK_EQ(control.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);
    control.AudioBlock(&out,0,true);
    HandoffEvent(control,PatternRequest::Stop,0);
    CHECK_EQ(HandoffEvent(control,PatternRequest::TargetCanceled,3).context,0u);
}

namespace {
struct UsbTargetFixture {
    static constexpr unsigned rate=44100;
    PreparedControl control;
    PatternPublication publication;
    PatternPreviewReadback working;
    UsbPatternTargetState usb;
    RealtimePattern storage;
    SelectedPatternBindings bindings=Bindings();
    PreparedPlayer::PreparedPattern plan;
    std::string partial;

    UsbTargetFixture() {
        RealtimePattern initial;
        initial.active_rows=64;
        initial.active_channels=1;
        working.Published(initial,0);
        bindings.bindings[0].sample=Pcm16MonoView{pcm,8,rate};
        CHECK_EQ(control.InitializeAudio(12000,rate,initial,bindings),PatternPlayerStatus::Success);
        CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
        RenderTo(control,1);
        HandoffEvent(control,PatternRequest::Start,0);
    }

    PublicationStatus Line(const std::string& line,unsigned now=0) {
        UsbTargetMessage message;
        if(!ParseUsbTarget(line.data(),line.size(),message)) return PublicationStatus::Malformed;
        const auto kind=message.publication.kind;
        if(kind==PublicationKind::Begin || kind==PublicationKind::Commit) {
            if(!usb.ContextMatches(message.target.context,control.Snapshot().pattern_context) ||
                (kind==PublicationKind::Commit && message.target.context!=usb.incoming.context)) {
                if(kind==PublicationKind::Commit) {
                    publication.Cancel();
                    usb.DiscardIncoming(PatternPlayerStatus::StalePreparation);
                }
                return PublicationStatus::StaleBase;
            }
        }
        const auto result=publication.Accept(message.publication,now);
        if(result==PublicationStatus::Receiving && kind==PublicationKind::Begin) usb.incoming=message.target;
        if(result==PublicationStatus::Ready) {
            CHECK(publication.Freeze());
            const auto source=control.CapturePreparation();
            plan=PreparedPlayer::Prepare(source.playback,PreparationKind::Target,
                *publication.Frozen(),bindings,&working.working,nullptr,
                usb.accepted.request?&storage:nullptr,usb.incoming.entry);
            CHECK_EQ(control.SubmitPrepared(plan,usb.incoming.request),PatternRequestStatus::Accepted);
        }
        return result;
    }

    void Deliver(const RealtimePattern& pattern,unsigned id,unsigned context,unsigned identity,unsigned entry) {
        auto lines=Transfer(pattern,id);
        lines.front()="BTTARGET1 BEGIN 1 "+std::to_string(id)+" "+std::to_string(context)+" "+
            std::to_string(identity)+" "+std::to_string(entry)+" "+std::to_string(pattern.active_rows)+" "+
            std::to_string(pattern.active_channels)+" "+std::to_string(pattern.active_rows*pattern.active_channels);
        lines.back()+=" "+std::to_string(context);
        std::string wire;
        for(auto& line:lines) {
            if(line.find("BTPUBLISH1")==0)line.replace(0,10,"BTTARGET1");
            wire+=line+"\n";
        }
        unsigned line_number=0;
        for(std::size_t offset=0;offset<wire.size();offset+=7) {
            partial+=wire.substr(offset,7);
            for(auto end=partial.find('\n');end!=std::string::npos;end=partial.find('\n')) {
                const auto result=Line(partial.substr(0,end));
                CHECK_EQ(result,++line_number==lines.size()?PublicationStatus::Ready:PublicationStatus::Receiving);
                partial.erase(0,end+1);
            }
        }
        CHECK(partial.empty());
    }

    PatternAppliedRequest Complete(PatternRequest kind,unsigned request,
        PatternPlayerStatus status=PatternPlayerStatus::Success) {
        const auto event=HandoffEvent(control,kind,request,status);
        CHECK(usb.Complete(event,publication,storage,working));
        return event;
    }

    void Process() {
        std::int16_t out{};
        control.AudioBlock(&out,0,true);
    }
};
}

TEST_CASE(VariableBringUp_UsbTargetReplacesInOrderAndKeepsContextAcrossRepeatedActivation) {
    UsbTargetFixture f;
    RealtimePattern target=f.working.working;
    target.cells[32][0]={60,7};
    f.Deliver(target,1,0,9,32);
    f.Process();
    f.Complete(PatternRequest::Target,1);
    CHECK(f.usb.ReservesStorage());
    CHECK_EQ(f.usb.active_context,0u);
    CHECK(!f.usb.contextual_only);
    CHECK(f.usb.AllowsLegacyPreview(0));

    auto invalid=target;
    invalid.cells[32][0]={60,200};
    f.Deliver(invalid,2,0,10,32);
    f.Process();
    f.Complete(PatternRequest::Target,2,PatternPlayerStatus::UnknownInstrument);
    CHECK_EQ(f.usb.accepted.request,1u);
    Same(f.storage,target);
    CHECK_EQ(f.Line("BTTARGET1 BEGIN 1 2 0 10 0 64 1 64"),PublicationStatus::Identity);
    CHECK_EQ(f.Line("BTTARGET1 BEGIN 1 3 1 10 0 64 1 64"),PublicationStatus::StaleBase);
    CHECK_EQ(f.Line("BTTARGET1 BEGIN 1 3 0 10 32 32 1 32"),PublicationStatus::Malformed);

    auto replacement=target;
    replacement.cells[32][0]={NOTE_EMPTY,7};
    f.Deliver(replacement,3,0,9,32);
    f.Process();
    // Disconnection clears serial reception but does not touch the plan or mirror.
    f.publication.NewSession();
    CHECK(f.usb.Staging(f.publication));
    f.Complete(PatternRequest::TargetCanceled,1);
    CHECK(f.usb.Staging(f.publication));
    CHECK(f.usb.StorageReserved(f.publication));
    f.Complete(PatternRequest::Target,3);
    CHECK_EQ(f.usb.accepted.request,3u);
    Same(f.storage,replacement);
    CHECK_EQ(f.usb.Find(1)->phase,PatternRequest::TargetCanceled);
    CHECK_EQ(f.usb.Find(1)->replacement_id,3u);
    CHECK(!f.usb.Complete({PatternRequest::TargetCanceled,PatternPlayerStatus::Success,1},
        f.publication,f.storage,f.working));
    CHECK_EQ(f.usb.accepted.request,3u);
    Same(f.storage,replacement);

    RenderTo(f.control,HandoffRowSample(32,UsbTargetFixture::rate)+1);
    CHECK_EQ(f.control.Snapshot().pending_target_id,3u);
    CHECK_EQ(f.control.Snapshot().pattern_context,0u);
    CHECK_EQ(f.control.Submit(PatternRequest::Pause),PatternRequestStatus::Accepted);
    f.Process();
    HandoffEvent(f.control,PatternRequest::Pause,0);
    CHECK(f.usb.ReservesStorage());
    CHECK_EQ(f.control.Submit(PatternRequest::Continue),PatternRequestStatus::Accepted);
    f.Process();
    HandoffEvent(f.control,PatternRequest::Continue,0);
    RenderTo(f.control,HandoffRowSample(64,UsbTargetFixture::rate)+1);
    f.Complete(PatternRequest::TransitionCommitted,3);
    CHECK_EQ(f.usb.committed_context,1u);
    CHECK_EQ(f.usb.active_pattern,9u);
    CHECK(f.usb.contextual_only);
    CHECK(!f.usb.ReservesStorage());

    f.Deliver(replacement,4,1,9,0);
    f.Process();
    f.Complete(PatternRequest::Target,4);
    RenderTo(f.control,HandoffRowSample(96,UsbTargetFixture::rate)+1);
    f.Complete(PatternRequest::TransitionCommitted,4);
    CHECK_EQ(f.usb.committed_context,2u);
    CHECK_EQ(f.usb.active_pattern,9u);
    CHECK(f.usb.contextual_only);
    CHECK_EQ(f.usb.occurrence.entry_row,0u);
    UsbPatternTargetState::Receipt receipt;
    CHECK_EQ(f.usb.QueryReceipt(3,receipt),UsbPatternTargetState::Query::ReceiptOnly);
    CHECK_EQ(std::string_view(receipt.WirePhase()),"DONE");
    CHECK_EQ(receipt.target.request,3u);
    CHECK_EQ(receipt.target.context,0u);
    CHECK_EQ(receipt.target.pattern,9u);
    CHECK_EQ(f.usb.QueryReceipt(4,receipt),UsbPatternTargetState::Query::Committed);
    CHECK_EQ(receipt.target.context,1u);
    CHECK_EQ(f.usb.committed_context,2u);
    CHECK_EQ(f.usb.occurrence.absolute_tick,96u*kTicksPerRow);
    CHECK_EQ(f.usb.occurrence.sample_position,HandoffRowSample(96,UsbTargetFixture::rate));
    CHECK_EQ(f.Line("BTTARGET1 BEGIN 1 5 1 9 0 64 1 64"),PublicationStatus::StaleBase);
    f.publication.NewSession();
    CHECK(f.usb.contextual_only);
    CHECK(!f.usb.AllowsLegacyPreview(2));
    CHECK_EQ(f.control.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);
    f.Process();
    HandoffEvent(f.control,PatternRequest::Stop,0);
    CHECK(f.control.StorageReady());
    CHECK(!f.usb.ReservesStorage());
    f.usb.Baseline(3);
    CHECK(!f.usb.contextual_only);
    CHECK(f.usb.AllowsLegacyPreview(3));
}

TEST_CASE(VariableBringUp_ContextualPositionSenderKeepsAbsoluteTicksAndLocalRows) {
    UsbTargetFixture f;
    auto target=f.working.working;
    target.active_rows=32;
    f.Deliver(target,1,0,10,0);
    f.Process();
    f.Complete(PatternRequest::Target,1);
    RenderTo(f.control,HandoffRowSample(64,UsbTargetFixture::rate)+1);
    f.Complete(PatternRequest::TransitionCommitted,1);
    const auto verify_position=[&](unsigned row,unsigned loop) {
        const auto status=f.control.Snapshot();
        const auto& position=status.position;
        const PatternTelemetry telemetry{status.running,position.valid,position.absolute_tick,
            position.pattern_row,position.loop_index,status.active_rows,status.active_channels,
            status.transport==PatternTransportState::Paused,2,f.usb.contextual_only};
        PatternTelemetrySender sender;sender.Offer(telemetry);
        CHECK(sender.HasData());
        std::size_t length=0;
        const auto* line=sender.Data(length);
        CHECK(length>0);
        if(!length) return;
        PatternTelemetry decoded;
        CHECK(ParsePatternTelemetry(line,length-1,decoded,true));
        CHECK(!ParsePatternTelemetry(line,length-1,decoded));
        CHECK_EQ(decoded.tick,position.absolute_tick);
        CHECK_EQ(decoded.row,row);CHECK_EQ(decoded.loop,loop);
        CHECK(MatchesPatternActivation(decoded,f.usb.occurrence.absolute_tick,f.usb.occurrence.entry_row));
    };
    verify_position(0,0);
    target.active_rows=64;
    f.Deliver(target,2,1,11,32);
    f.Process();
    f.Complete(PatternRequest::Target,2);
    RenderTo(f.control,HandoffRowSample(96,UsbTargetFixture::rate)+1);
    f.Complete(PatternRequest::TransitionCommitted,2);
    verify_position(32,0);
    CHECK_EQ(f.control.Submit(PatternRequest::Pause),PatternRequestStatus::Accepted);
    f.Process();HandoffEvent(f.control,PatternRequest::Pause,0);
    verify_position(32,0);
    CHECK_EQ(f.control.Submit(PatternRequest::Continue),PatternRequestStatus::Accepted);
    f.Process();HandoffEvent(f.control,PatternRequest::Continue,0);
    RenderTo(f.control,HandoffRowSample(128,UsbTargetFixture::rate)+1);
    verify_position(0,1);
}

TEST_CASE(VariableBringUp_UsbPendingTargetQuerySurvivesReceiptEviction) {
    UsbTargetFixture f;
    auto target=f.working.working;
    target.cells[32][0]={60,7};
    f.Deliver(target,1,0,9,32);
    f.Process();
    f.Complete(PatternRequest::Target,1);

    auto invalid=target;
    invalid.cells[32][0]={60,200};
    for (unsigned id=2;id<=6;++id) {
        f.Deliver(invalid,id,0,10,32);
        f.Process();
        f.Complete(PatternRequest::Target,id,PatternPlayerStatus::UnknownInstrument);
    }
    CHECK(f.usb.Find(1)==nullptr);
    UsbPatternTargetState::Receipt receipt;
    CHECK_EQ(f.usb.QueryReceipt(1,receipt),UsbPatternTargetState::Query::ReceiptOnly);
    CHECK_EQ(std::string_view(receipt.WirePhase()),"ACCEPTED");
    CHECK_EQ(receipt.target.request,1u);
    CHECK_EQ(receipt.target.pattern,9u);
    CHECK_EQ(receipt.target.context,0u);
    CHECK_EQ(receipt.target.entry,32u);
    CHECK_EQ(f.control.Snapshot().pending_target_id,1u);
    Same(f.storage,target);

    CHECK_EQ(f.control.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);
    f.Process();
    HandoffEvent(f.control,PatternRequest::Stop,0);
    f.Complete(PatternRequest::TargetCanceled,1);
    CHECK_EQ(f.usb.QueryReceipt(1,receipt),UsbPatternTargetState::Query::ReceiptOnly);
    CHECK_EQ(std::string_view(receipt.WirePhase()),"CANCELED");
    CHECK_EQ(f.usb.QueryReceipt(2,receipt),UsbPatternTargetState::Query::Unknown);
}

TEST_CASE(VariableBringUp_UsbTargetTimeoutStaleCommitAndDelayedStopKeepStorageLease) {
    UsbTargetFixture f;
    const auto target=f.working.working;
    f.Deliver(target,1,0,8,0);
    f.Process();
    f.Complete(PatternRequest::Target,1);
    CHECK_EQ(f.Line("BTTARGET1 BEGIN 1 2 0 8 0 64 1 64"),PublicationStatus::Receiving);
    CHECK_EQ(f.Line("BTTARGET1 COMMIT 1 2 64 0 1"),PublicationStatus::StaleBase);
    CHECK_EQ(f.usb.Find(2)->result,PatternPlayerStatus::StalePreparation);
    CHECK(!f.usb.Staging(f.publication));
    CHECK_EQ(f.Line("BTTARGET1 BEGIN 1 3 0 8 0 64 1 64"),PublicationStatus::Receiving);
    CHECK(f.publication.Tick(kPatternPublicationTimeoutMs));
    f.usb.DiscardIncoming(PatternPlayerStatus::InvalidTransportState);
    CHECK(!f.usb.Staging(f.publication));
    CHECK(f.usb.ReservesStorage());
    CHECK_EQ(f.Line("BTTARGET1 BEGIN 1 4 0 8 0 64 1 64"),PublicationStatus::Receiving);
    CHECK_EQ(f.Line("BTTARGET1 COMMIT 1 4 64 0 0"),PublicationStatus::Completion);
    CHECK_EQ(f.usb.accepted.request,1u);

    CHECK_EQ(f.control.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);
    f.Process();
    f.publication.NewSession();
    HandoffEvent(f.control,PatternRequest::Stop,0);
    CHECK(f.usb.ReservesStorage());
    CHECK(!f.control.StorageReady());
    f.Complete(PatternRequest::TargetCanceled,1);
    CHECK(!f.usb.StorageReserved(f.publication));
    CHECK(f.control.StorageReady());
}

TEST_CASE(VariableBringUp_ContextualPreviewEnvelopeReusesExistingParsers) {
    char line[96]="BTPREVIEW2 4294967295 DBEGIN 1 8 0 1";
    auto length=std::strlen(line);
    std::uint32_t context=0;
    CHECK(UnwrapContextualPreview(line,length,context));
    CHECK_EQ(context,UINT32_MAX);
    SparsePreviewMessage message;
    CHECK(ParseSparsePreview(line,length,message));
    CHECK_EQ(message.fields[0],8u);
    char overflow[]="BTPREVIEW2 4294967296 GET 1 3 0";
    length=std::strlen(overflow);
    CHECK(!UnwrapContextualPreview(overflow,length,context));
}

TEST_CASE(VariableBringUp_UsbTargetLeaseSurvivesCoincidentEditAndDeferredCommit) {
    UsbTargetFixture f;
    auto incoming=f.working.working;
    incoming.cells[0][0]={60,7};
    const auto boundary=HandoffRowSample(64,UsbTargetFixture::rate);
    RenderTo(f.control,boundary);
    f.Deliver(incoming,1,0,9,0);
    f.Process();
    f.Complete(PatternRequest::Target,1);
    auto edit=f.working.working;
    edit.cells[4][0]={60,7};
    PatternPublication preview;
    PreviewStage(preview,edit,1);
    const auto plan=PrepareFor(f.control,PreparationKind::Working,*preview.Frozen(),f.bindings,
        f.working.working,nullptr,&f.storage);
    CHECK_EQ(f.control.SubmitPrepared(plan,1),PatternRequestStatus::Accepted);
    f.Process();
    HandoffEvent(f.control,PatternRequest::Preview,1);
    CHECK(f.working.Accepted(preview,1,true));
    PatternControlAckTestAccess::Fill(f.control);
    RenderTo(f.control,boundary+1);
    CHECK_EQ(f.control.Snapshot().pattern_context,1u);
    CHECK(!f.usb.AllowsLegacyPreview(f.control.Snapshot().pattern_context));
    CHECK(f.usb.ReservesStorage());
    CHECK_EQ(PatternControlAckTestAccess::Deferred(f.control),2u);
    f.publication.NewSession();
    for (std::uint32_t id=1; id<=kPatternRequestCapacity; ++id)
        CHECK_EQ(HandoffEvent(f.control,PatternRequest::Gains,id).context,0u);
    CHECK_EQ(f.Complete(PatternRequest::PreviewOutgoing,1).context,0u);
    CHECK(f.usb.ReservesStorage());
    CHECK_EQ(f.Complete(PatternRequest::TransitionCommitted,1).transition.sample_position,boundary);
    CHECK_EQ(f.usb.committed_outgoing_edit,1u);
    CHECK_EQ(f.usb.committed_context,1u);
    CHECK(!f.usb.ReservesStorage());
    Same(f.working.working,incoming);
    PatternAppliedRequest extra;
    CHECK(!f.control.TakeApplied(extra));
}

TEST_CASE(VariableBringUp_UsbTargetStaleAtAudioAcceptancePreservesAcceptedMirror) {
    UsbTargetFixture f;
    const auto target=f.working.working;
    f.Deliver(target,1,0,8,0);
    f.Process();
    f.Complete(PatternRequest::Target,1);
    PatternControlAckTestAccess::Fill(f.control);
    f.Deliver(target,2,0,9,0);
    RenderTo(f.control,HandoffRowSample(1,UsbTargetFixture::rate)+1);
    CHECK(f.usb.Staging(f.publication));
    for (std::uint32_t id=1; id<=kPatternRequestCapacity; ++id)
        HandoffEvent(f.control,PatternRequest::Gains,id);
    f.Process();
    f.Complete(PatternRequest::Target,2,PatternPlayerStatus::StalePreparation);
    CHECK_EQ(f.usb.Find(2)->result,PatternPlayerStatus::StalePreparation);
    CHECK_EQ(f.usb.accepted.request,1u);
    Same(f.storage,target);
    CHECK_EQ(f.control.Snapshot().transport,PatternTransportState::Playing);
    CHECK_EQ(f.control.Snapshot().fault,PatternFault::None);
}
