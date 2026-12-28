#include "test_framework.h"
#include "bringup/production_bulk_link.h"
#include "bringup/checkpoint_restart_lease.h"
#include "bringup/serial_tx_queue.h"
#include <vector>
#include <string>
#include <algorithm>
using namespace BroTracker;
using namespace BroTracker::Bulk;
namespace {
struct Wire final:Transport {std::vector<uint8_t> in,out;unsigned max=13;bool zero=false,fatal=false,oversized=false;
 int Read(uint8_t* p,unsigned)override{if(fatal)return -1;if(in.empty())return 0;*p=in.front();in.erase(in.begin());return 1;}
 int Write(const uint8_t* p,unsigned n)override{if(fatal)return -1;if(oversized)return int(n+1);if(zero)return 0;n=std::min(n,max);out.insert(out.end(),p,p+n);return int(n);}
};
struct Time final:Clock{uint32_t Micros()override{return 0;}};
struct Route final:ProductionBulkLink::Routing {bool room=true;unsigned stops=0;std::vector<uint32_t> audition_cancels;std::vector<std::string> commands,replies;
 bool CommandRoom()const override{return room;}
 void Command(Bytes b)override{CHECK_EQ(b.data[b.size],0u);commands.emplace_back(reinterpret_cast<const char*>(b.data));}
 void Stop()override{++stops;}
 void CancelAudition(uint32_t id)override{audition_cancels.push_back(id);}
 void Reply(const char* p)override{replies.emplace_back(p);}
};
const char* boot="0123456789abcdef0123456789abcdef";
const char* enter="BTBULK1 ENTER 1 11111111111111111111111111111111";
struct Setup {Buffers b;TextStorage text;Route route;ProductionBulkLink owner{b,text,route};Wire wire;Time time;uint32_t now=1;Id nonce{};
 Setup(){nonce.fill(0x11);owner.Observe(true,1);}
 void Step(unsigned n=1){while(n--)owner.Service(wire,time,now++);}
 void Feed(Kind kind,Bytes bytes={},Id op={},uint16_t direction=0){Header h;h.kind=kind;h.link=nonce;h.operation=op;h.flags=direction;uint8_t tmp[568];auto n=Encode(h,Payload::Span(bytes),tmp,sizeof(tmp));wire.in.insert(wire.in.end(),tmp,tmp+n);}
 void Text(const char* p){Feed(Kind::Text,{reinterpret_cast<const uint8_t*>(p),uint16_t(std::strlen(p))});}
 void Connect(){CHECK(owner.Entry(enter,boot,true,true,now));Step(40);CHECK(owner.Mode()==Mode::AwaitAck);wire.out.clear();Feed(Kind::LinkAck);Step(40);CHECK(owner.Framed());wire.out.clear();}
};
}
TEST_CASE(ProductionLinkEntryGuardsAndReadyAreExplicit) {
 Setup s;CHECK(s.owner.Legacy());CHECK(s.owner.Entry(enter,boot,false,true,1));CHECK(s.owner.Legacy());CHECK_EQ(s.route.stops,0u);
 CHECK(s.owner.Entry(enter,boot,true,false,1));CHECK(s.owner.Legacy());CHECK(s.owner.Entry(enter,"",true,true,1));CHECK(s.owner.Legacy());
 CHECK(!ProductionBulkLink::Capable(""));CHECK(ProductionBulkLink::Capable(boot));
 CHECK(s.owner.Entry(enter,boot,true,true,1));s.wire.zero=true;s.Step();CHECK_EQ(s.wire.out.size(),0u);CHECK(s.owner.Transition());
 s.wire.zero=false;s.Step();CHECK(s.owner.Transition());CHECK_EQ(s.owner.Output(s.wire,reinterpret_cast<const uint8_t*>("NO RAW"),6),0);
 s.Step(40);CHECK(s.owner.Mode()==Mode::AwaitAck);std::string reply(s.wire.out.begin(),s.wire.out.end());CHECK(reply==std::string("BTBULK1 READY 1 ")+"11111111111111111111111111111111 "+boot+" 512 4\n");
}
TEST_CASE(ProductionLinkTextRoutingFragmentationAndOutputHaveOneOwner) {
 Setup s;s.Connect();s.Text("BTDEVICE1 GE");s.Step(4);CHECK(s.route.commands.empty());s.Text("T 1\nBTTEST1 STATUS\n");s.Step(10);
 CHECK_EQ(s.route.commands.size(),2u);CHECK_EQ(s.route.commands[0],"BTDEVICE1 GET 1");CHECK_EQ(s.route.commands[1],"BTTEST1 STATUS");
 const uint8_t response[]="BTTEST1 STATE IDLE\n";CHECK_EQ(s.owner.Output(s.wire,response,sizeof(response)-1),int(sizeof(response)-1));s.Step(20);
 Decoder decoder;uint8_t raw[576];unsigned frames=0;for(auto c:s.wire.out)if(decoder.Feed(c,raw)==Decoder::Event::Frame){++frames;CHECK(ReadHeader(raw).kind==Kind::Text);}
 CHECK_EQ(frames,1u);
}
TEST_CASE(ProductionLinkPriorityStopDiscardsPartialTextAndBypassesReplyAdmission) {
 Setup s;s.Connect();s.route.room=false;s.Text("BTTEST1 STA");s.Step(4);s.Feed(Kind::Stop);s.Step(4);CHECK_EQ(s.route.stops,1u);CHECK(s.route.commands.empty());
 s.Text("RT\n");s.Step(4);s.Text("\n");s.Step(4);s.route.room=true;s.Text("BTDEVICE1 GET 1\n");s.Step(5);
 CHECK(std::find(s.route.commands.begin(),s.route.commands.end(),"BTTEST1 START")==s.route.commands.end());CHECK_EQ(s.route.commands.back(),"BTDEVICE1 GET 1");
}
TEST_CASE(ProductionLinkUnsupportedOpenNeverOwnsOperationOrStorage) {
 Setup s;s.Connect();static const uint8_t path[]="Tunes/no-write.btt";Descriptor d;d.total=4096;d.path={path,sizeof(path)-1};Id op;op.fill(0x42);
 auto payload=DescribePayload(d);uint8_t body[512];for(unsigned i=0;i<payload.size;++i)body[i]=payload.byte(payload.context,i);
 for(unsigned direction:{0u,1u}){if(!direction)d.total=0;else d.total=4096;payload=DescribePayload(d);for(unsigned i=0;i<payload.size;++i)body[i]=payload.byte(payload.context,i);s.Feed(Kind::Open,{body,payload.size},op,uint16_t(direction));s.Step(30);CHECK(!s.owner.State().Active());}
 Decoder decoder;uint8_t raw[576];unsigned errors=0;for(auto c:s.wire.out)if(decoder.Feed(c,raw)==Decoder::Event::Frame){auto h=ReadHeader(raw);CHECK(h.kind==Kind::Error);CHECK(h.operation==op);CHECK_EQ(h.value,uint32_t(Fault::Unsupported));++errors;}CHECK_EQ(errors,2u);
}
TEST_CASE(ProductionLinkLostRequiresObservedResetAndFreshLink) {
 Setup s;s.Connect();s.Text("BTTEST1 STA");s.Step();s.owner.Observe(false,1);CHECK(s.owner.Legacy());s.owner.Observe(true,1);
 CHECK(s.owner.Entry(enter,boot,true,true,s.now));s.Step(40);CHECK(s.owner.Mode()==Mode::Lost); // Reused nonce must not re-enter.
 s.owner.Observe(false,1);s.owner.Observe(true,2);const char* fresh="BTBULK1 ENTER 1 22222222222222222222222222222222";CHECK(s.owner.Entry(fresh,boot,true,true,s.now));s.Step(40);CHECK(s.owner.Mode()==Mode::AwaitAck);
 s.now+=2000;s.Step();CHECK(s.owner.Mode()==Mode::Lost);CHECK_EQ(s.owner.Output(s.wire,reinterpret_cast<const uint8_t*>("HELLO"),5),0);CHECK(s.route.commands.empty());
}

TEST_CASE(ProductionLinkOversizeBusyAndEntryFailureDoNotExecuteOrGuessTextMode) {
 Setup s;s.Connect();std::string large(700,'X');large+="\nBTDEVICE1 GET 1\n";
 for(unsigned at=0;at<large.size();at+=100){auto n=std::min<unsigned>(100,large.size()-at);s.Feed(Kind::Text,{reinterpret_cast<const uint8_t*>(large.data()+at),uint16_t(n)});s.Step(4);}
 CHECK_EQ(s.route.commands.size(),1u);CHECK_EQ(s.route.commands[0],"BTDEVICE1 GET 1");
 s.route.room=false;s.Text("BTTEST1 START\n");s.Step(4);CHECK_EQ(s.route.commands.size(),1u);s.Feed(Kind::Stop);s.Step(4);CHECK_EQ(s.route.stops,1u);s.route.room=true;s.Step();CHECK_EQ(s.route.replies.back(),"BTTEST1 REJECTED 1 START cancelled-by-stop\n");
 Setup lost;lost.owner.Entry(enter,boot,true,true,1);lost.wire.zero=true;lost.now=2001;lost.Step();CHECK(lost.owner.Mode()==Mode::Lost);lost.owner.Observe(false,1);CHECK(lost.owner.Legacy());
}
TEST_CASE(ExistingFifoOwnsLongDiagnosticLineWithoutAnotherBufferOrTruncation) {
 SerialTxQueue queue;std::string line(1536,'W');line+='\n';CHECK(!queue.Push(line.c_str()));CHECK(queue.PushSpan(line.data(),line.size()));
 std::string read;while(queue.Count()){std::size_t n;auto p=queue.Data(n);n=std::min<std::size_t>(n,37);read.append(p,n);queue.Consume(unsigned(n));}
 CHECK_EQ(read,line);CHECK_EQ(sizeof(queue),6376u);
}

TEST_CASE(ProductionLinkCorruptionAbandonsLogicalTextUntilExplicitLf) {
 Setup s;s.Connect();s.Text("BTTEST1 STA");s.Step(4);
 Header h;h.kind=Kind::Text;h.link=s.nonce;const uint8_t suffix[]="RT\n";uint8_t encoded[568];auto n=Encode(h,Payload::Span({suffix,sizeof(suffix)-1}),encoded,sizeof(encoded));encoded[n-3]^=0x40;
 s.wire.in.insert(s.wire.in.end(),encoded,encoded+n);s.Step(10);s.Text("RT\n");s.Step(5);
 CHECK(s.route.commands.empty());s.Text("BTDEVICE1 GET 1\n");s.Step(5);CHECK_EQ(s.route.commands.back(),"BTDEVICE1 GET 1");
}

TEST_CASE(ProductionLinkLegacyOutputConsumerOnlyAdvancesValidatedAcceptedBytes) {
 // This is the exact production FlushSerial Output -> Consume boundary.
 for(bool oversized:{false,true}){
  Setup s;SerialTxQueue q;CHECK(q.Push("BTTEST1 STATE IDLE\n"));
  const unsigned before=q.Used();CHECK_EQ(before,19u);
  std::size_t n;auto p=q.Data(n);s.wire.fatal=!oversized;s.wire.oversized=oversized;
  q.Consume(s.owner.Output(s.wire,reinterpret_cast<const uint8_t*>(p),unsigned(n)));
  CHECK_EQ(q.Used(),before);CHECK(s.owner.Mode()==Mode::Lost);
  s.wire.fatal=s.wire.oversized=false;s.Step(5);CHECK(!s.owner.Observe(true,1));
  CHECK_EQ(s.owner.Output(s.wire,reinterpret_cast<const uint8_t*>(p),unsigned(n)),0u);
  CHECK(s.owner.Mode()==Mode::Lost);CHECK(s.wire.out.empty());CHECK_EQ(q.Used(),before);
  // Only an observed disconnect or lifecycle-generation change restores ownership.
  CHECK(oversized?s.owner.Observe(true,2):s.owner.Observe(false,1));
  CHECK(s.owner.Legacy());if(!oversized)s.owner.Observe(true,1);
  s.wire.zero=true;q.Consume(s.owner.Output(s.wire,reinterpret_cast<const uint8_t*>(p),unsigned(n)));
  CHECK_EQ(q.Used(),before);CHECK(s.owner.Legacy());
  s.wire.zero=false;s.wire.max=7;
  q.Consume(s.owner.Output(s.wire,reinterpret_cast<const uint8_t*>(p),unsigned(n)));
  CHECK_EQ(q.Used(),before-7);CHECK(q.Partial());
  while(q.Count()){p=q.Data(n);q.Consume(s.owner.Output(s.wire,reinterpret_cast<const uint8_t*>(p),unsigned(n)));}
  CHECK_EQ(std::string(s.wire.out.begin(),s.wire.out.end()),"BTTEST1 STATE IDLE\n");
 }
}

TEST_CASE(ProductionLinkOwnsDeferredPostStopGetAcrossScratchAndReplyPressure) {
 Setup s;s.Connect();s.route.room=false;
 s.Feed(Kind::Stop);s.Text("\nBTMIDIDELAY1 GET 1 77\n");s.Step(50);
 CHECK_EQ(s.route.stops,1u);CHECK(s.route.commands.empty());CHECK(s.route.replies.empty());
 s.Text("BTTEST1 STATUS\n");s.Step(10);CHECK(s.route.commands.empty());
 CHECK_EQ(s.route.replies.back(),"BTTEST1 STATUSREJECTED 1 busy\n");
 s.route.room=true;s.Step(10);CHECK_EQ(s.route.commands.size(),1u);CHECK_EQ(s.route.commands[0],"BTMIDIDELAY1 GET 1 77");
 s.Step(50);CHECK_EQ(s.route.commands.size(),1u); // Exactly once, no mutation replay.
}
TEST_CASE(ProductionLinkFullSlotRejectsGetWithItsIdAndKeepsAdmittedCommand) {
 Setup s;s.Connect();s.route.room=false;s.Text("BTTEST1 STATUS\n");s.Step(10);
 s.Text("BTMIDIDELAY1 GET 1 87\n");s.Step(10);CHECK_EQ(s.route.replies.back(),"BTMIDIDELAY1 ERROR 1 87 3\n");
 s.Text("BTINS1 EDIT 2 89 0 2 @2d\n");s.Step(10);
 CHECK_EQ(s.route.replies.back(),"BTINS1 REPLACED 1 89 3 0\n");
 s.Text("BTINS1 RESTORE 1 90 0\n");s.Step(10);
 CHECK_EQ(s.route.replies.back(),"BTINS1 REPLACED 1 90 3 0\n");
 s.route.room=true;s.Step(5);CHECK_EQ(s.route.commands.size(),1u);CHECK_EQ(s.route.commands[0],"BTTEST1 STATUS");
}
TEST_CASE(ProductionLinkDisconnectAbandonsDeferredCommandWithoutReplayingOnFreshBoot) {
 Setup s;s.Connect();s.route.room=false;s.Text("BTTEST1 START\n");s.Step(8);s.owner.Observe(false,1);s.owner.Observe(true,2);
 s.route.room=true;s.Step(8);CHECK(s.route.commands.empty());CHECK(s.owner.Legacy());
}

TEST_CASE(ProductionLinkDeferredShortCommandKeepsCStringTerminatorAfterLongRequest) {
 Setup s;s.Connect();s.Text("BTBTT1 CURRENT 1 1 2 3 4\n");s.Step(8);s.route.room=false;
 s.Text("BTTEST1 STATUS\n");s.Step(8);s.route.room=true;s.Step(8);
 CHECK_EQ(s.route.commands.back(),"BTTEST1 STATUS");
}

TEST_CASE(ProductionLinkAuditionCancelFencesDeferredPlayAndPreservesOtherCommands) {
 Setup s;s.Connect();s.route.room=false;
 s.Text("BTWAV1 PLAY 1 4 Samples/a.wav\n");s.Step(4);
 s.Text("BTWAV1 PLAY 1 5 Samples/b.wav\n");s.Step(4);
 CHECK_EQ(s.route.replies.back(),"BTWAV1 RESULT 1 5 3\n");
 s.Text("BTWAV1 CANCEL 1 3\n");s.Step(4);
 s.Text("BTWAV1 CANCEL 1 4\n");s.Step(4);
 CHECK((s.route.audition_cancels==std::vector<uint32_t>{3,4}));
 s.route.room=true;s.Step(4);CHECK(s.route.commands.empty());
 s.route.room=false;s.Text("BTTEST1 STATUS\n");s.Step(4);
 s.Text("BTWAV1 CANCEL 1 6\n");s.Step(4);
 s.route.room=true;s.Step(4);
 CHECK_EQ(s.route.audition_cancels.back(),6u);
 CHECK((s.route.commands==std::vector<std::string>{"BTTEST1 STATUS"}));
}
TEST_CASE(CheckpointRestartRequiresReleaseAndVerifiedDownloadOnTheClaimingLink) {
    CheckpointRestartLease proof;
    Id writer{1}, interrupted{2}, next{3}, last{4};
    CHECK(!proof.Open(next));
    proof.Saved(writer);
    CHECK(!proof.Open(next));
    CHECK(!proof.Release(next));
    CHECK(proof.Release(writer)); // The reply may be lost after this state change.
    CHECK(proof.Open(interrupted));
    CHECK(!proof.Claim(interrupted,proof.Sequence()));
    CHECK(proof.Open(next));
    CHECK(!proof.Claim(interrupted,proof.Sequence()));
    proof.DownloadFinished(next,true);
    CHECK(proof.Release(writer)); // A retry preserves the current reader's receipt.
    CHECK(!proof.Claim(last,proof.Sequence()));
    CHECK(proof.Claim(next,proof.Sequence()));
    CHECK(!proof.Open(last)); // Claim consumed the release, not the checkpoint.
    CHECK(proof.Release(next));
    CHECK(proof.Open(last));
    proof.DownloadFinished(last,true);
    proof.Invalidate();
    CHECK(!proof.Claim(last,proof.Sequence()));
    CHECK(!proof.Release(next));
}
TEST_CASE(CheckpointRestartReplaysClaimOnlyForTheVerifiedConnectionAndProof) {
    CheckpointRestartLease proof;
    const Id writer{1}, reader{2}, other{3};
    proof.Saved(writer);
    const auto sequence=proof.Sequence();
    CHECK(proof.Release(writer));
    CHECK(proof.Open(reader));
    proof.DownloadFinished(other,true);
    CHECK(!proof.Claim(reader,sequence));
    proof.DownloadFinished(reader,true);
    CHECK(proof.Claim(reader,sequence)); // Drop the reply after ownership changes.
    CHECK(proof.Claim(reader,sequence));
    CHECK(!proof.Claim(other,sequence));
    CHECK(!proof.Claim(reader,sequence+1));
    proof.PlaybackRequested();
    CHECK(!proof.Claim(reader,sequence));
    CHECK(proof.Release(reader));
    CHECK(proof.Open(other));
    proof.DownloadFinished(other,true);
    proof.Saved(reader);
    CHECK(!proof.Claim(other,sequence));
    CHECK(!proof.Claim(reader,sequence));
}
