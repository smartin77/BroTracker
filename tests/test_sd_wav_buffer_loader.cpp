#include "bringup/binary_transport.h"
#include "bringup/variable_rate_player_adapter.h"
#include "ui/binary_transport_host.h"
#include "bringup/pattern_fixture.h"
#include "bringup/instrument_identity.h"
#include "core/playback/variable_rate_sample_commands.h"
#include "core/audio/pcm16_mixer.h"
#include "firmware/teensy/BroTracker/sd_wav_inspection.h"
#include "test_framework.h"
#include "firmware/teensy/BroTracker/sd_wav_buffer_loader.h"
#include "firmware/teensy/BroTracker/sd_wav_preparation.h"
using namespace BroTracker;
namespace {
void Fixture() {
    FakeSd::Reset();
    FakeSd::bytes={'R','I','F','F',40,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,
        1,0,1,0,0x44,0xac,0,0,0x88,0x58,1,0,2,0,16,0,'d','a','t','a',4,0,0,0,1,0,0xff,0xff};
}
unsigned exclusions=0;
void ExcludedWriter() { ++exclusions; CHECK(!SdAccess::AcquireWrite()); }
void Released() { CHECK(SdAccess::AcquireWrite()); SdAccess::ReleaseWrite(); }
}
TEST_CASE(SdBootPreparationSuccessFailureAndBoundedReport) {
    for(unsigned mode=0;mode<5;++mode) {
        Fixture(); std::int16_t pcm[2]={9,9}; SdWavPreparation preparation;
        if(mode==1) FakeSd::fail_open=true;
        if(mode==2) FakeSd::bytes[20]=3;
        if(mode==3) FakeSd::short_at=44;
        preparation.Prepare(mode!=4,"Samples/test2.wav",pcm,2);
        CHECK(preparation.attempted);
        CHECK_EQ(preparation.view.frame_count,mode==0 ? 2 : 0);
        CHECK_EQ(preparation.view.data,mode==0 ? pcm : nullptr);
        const auto opens=FakeSd::opens;
        preparation.Prepare(true,"Samples/test2.wav",pcm,2); CHECK_EQ(FakeSd::opens,opens);
        SdPreparationReport report; CHECK(report.Offer(preparation)); CHECK(!report.Offer(preparation));
        for(unsigned budget=0;report.HasData() && budget<160;++budget) {
            std::size_t n; const char* data=report.Data(n); CHECK(n<160);
            report.Consume(0); CHECK(data==report.Data(n)); report.Consume(1);
        }
        CHECK(!report.HasData()); report.Reset(); CHECK(report.Offer(preparation)); Released();
    }
    Fixture(); std::int16_t pcm[2]; SdWavPreparation preparation;
    preparation.Prepare(true,"Samples/test2.wav",pcm,1);
    CHECK_EQ(preparation.result.load_status,WavBufferStatus::InsufficientCapacity);
    CHECK_EQ(preparation.view.data,nullptr); Released();
    preparation.capacity=UINT64_MAX; preparation.address=UINTPTR_MAX;
    preparation.view.frame_count=SIZE_MAX; preparation.view.sample_rate_hz=UINT32_MAX;
    SdPreparationReport report; CHECK(report.Offer(preparation));
    std::size_t n; const char* data=report.Data(n); CHECK(n<160); CHECK_EQ(data[n-1],'\n');
    report.Consume(3); CHECK(report.Partial()); report.Reset(); CHECK(!report.HasData());
}
TEST_CASE(SdWavAdapterSuccessAndSharedLockLifetime) {
    Fixture(); exclusions=0; FakeSd::on_read=ExcludedWriter;
    std::int16_t pcm[2]={9,9}; Pcm16MonoView view;
    const auto result=LoadWavBufferFromSd("/sample.wav",pcm,2,view);
    CHECK_EQ(result.status,SdWavBufferStatus::Success); CHECK_EQ(pcm[0],1); CHECK_EQ(pcm[1],-1);
    CHECK_EQ(view.data,pcm); CHECK_EQ(view.frame_count,2); CHECK_EQ(view.sample_rate_hz,44100);
    CHECK(exclusions>0); CHECK_EQ(FakeSd::opens,1); CHECK_EQ(FakeSd::closes,1); Released();
}
TEST_CASE(SdWavAdapterFailuresReleaseFileAndLockAndPreserveMetadata) {
    for(unsigned mode=0;mode<8;++mode) {
        Fixture(); std::int16_t pcm[2]={9,9}; Pcm16MonoView view{pcm,99,123};
        const char* path="/sample.wav"; auto expected=SdWavBufferStatus::LoadFailed;
        if(mode==0) { path=nullptr; expected=SdWavBufferStatus::InvalidPath; }
        if(mode==1) { path=""; expected=SdWavBufferStatus::InvalidPath; }
        if(mode==2) { FakeSd::fail_open=true; expected=SdWavBufferStatus::OpenFailed; }
        if(mode==3) { FakeSd::directory=true; expected=SdWavBufferStatus::Directory; }
        if(mode==4) FakeSd::short_at=44;
        if(mode==5) FakeSd::fail_seek=true;
        if(mode==6) FakeSd::negative_read=true;
        if(mode==7) FakeSd::bytes[20]=3;
        FakeSd::on_read=ExcludedWriter;
        const auto result=LoadWavBufferFromSd(path,pcm,2,view);
        CHECK_EQ(result.status,expected); CHECK_EQ(view.data,pcm); CHECK_EQ(view.frame_count,99); CHECK_EQ(view.sample_rate_hz,123);
        CHECK_EQ(pcm[0],9); CHECK_EQ(pcm[1],9);
        CHECK_EQ(FakeSd::closes,mode<3 ? 0 : 1); Released();
    }
}
TEST_CASE(SdWavAdapterSeekNarrowingAndWriterExclusion) {
    Fixture(); {
        SdWavBufferReader reader; CHECK_EQ(reader.Open("/sample.wav"),SdWavBufferStatus::Success);
        CHECK(!reader.Seek(std::uint64_t(UINT32_MAX)+1)); CHECK_EQ(FakeSd::seeks,0);
        std::uint8_t byte; FakeSd::negative_read=true; CHECK_EQ(reader.Read(&byte,1),0);
        CHECK(!SdAccess::AcquireWrite()); reader.Close(); Released();
    }
    CHECK_EQ(FakeSd::closes,1);
    CHECK(SdAccess::AcquireWrite());
    std::int16_t pcm[2]; Pcm16MonoView view;
    CHECK_EQ(LoadWavBufferFromSd("/sample.wav",pcm,2,view).status,SdWavBufferStatus::OpenFailed);
    SdAccess::ReleaseWrite(); Released();
}

TEST_CASE(DevelopmentWavInspectionExactPathsNoPcmAndFailures) {
    for(unsigned mode=0;mode<10;++mode) {
        Fixture();
        if(mode==1) FakeSd::fail_open=true;
        if(mode==2) FakeSd::directory=true;
        if(mode==3) {
            FakeSd::bytes[20]=3;FakeSd::bytes[32]=4;FakeSd::bytes[34]=32;
            constexpr unsigned byte_rate=44100*4;
            for(unsigned i=0;i<4;++i)FakeSd::bytes[28+i]=(byte_rate>>(8*i))&255;
        }
        if(mode==4) FakeSd::bytes.pop_back();
        if(mode==5) FakeSd::short_at=0;
        if(mode==6) FakeSd::fail_seek=true;
        if(mode==7) FakeSd::bytes[0]='X';
        if(mode==9) FakeSd::failed_path="Samples/test2.wav";
        FakeSd::on_read=ExcludedWriter;
        DevelopmentWavInspection inspection; inspection.InspectOnce(mode!=8);
        CHECK_EQ(FakeSd::opens,mode==8?0:3);
        for(unsigned i=0;i<FakeSd::paths.size();++i) CHECK_EQ(FakeSd::paths[i],std::string(kDevelopmentWavPaths[i]));
        CHECK(std::string(kDevelopmentWavPaths[0])=="Samples/test.wav");
        CHECK(std::string(kDevelopmentWavPaths[1])=="Samples/test2.wav");
        CHECK(std::string(kDevelopmentWavPaths[2])=="Samples/test3.wav");
        CHECK(FakeSd::highest_read_end<=44); // Headers only; no fake PCM read.
        const auto opens=FakeSd::opens; inspection.InspectOnce(true); CHECK_EQ(FakeSd::opens,opens);
        std::uint64_t total=999; CHECK_EQ(inspection.Total(total),mode==0);
        CHECK_EQ(total,mode==0?12:999); Released();
        if(mode==0) for(const auto& f:inspection.files) {
            CHECK_EQ(f.metadata.file_bytes,48); CHECK_EQ(f.metadata.frames,2);
            CHECK_EQ(f.metadata.required_pcm_bytes,4); CHECK_EQ(f.metadata.duration_us,45);
        }
        CHECK_EQ(FakeSd::closes,mode==1 || mode==8 ? 0 : mode==9 ? 2 : 3);
        if(mode==9) { CHECK_EQ(inspection.files[0].validation,WavBufferStatus::Success);
            CHECK_EQ(inspection.files[1].open_status,SdWavBufferStatus::OpenFailed);
            CHECK_EQ(inspection.files[2].validation,WavBufferStatus::Success); }
        if(mode==1) CHECK_EQ(inspection.files[0].open_status,SdWavBufferStatus::OpenFailed);
        if(mode==2) CHECK_EQ(inspection.files[0].open_status,SdWavBufferStatus::Directory);
        if(mode==3) CHECK_EQ(inspection.files[0].validation,WavBufferStatus::UnsupportedFormat);
        if(mode==4) CHECK_EQ(inspection.files[0].validation,WavBufferStatus::Truncated);
        if(mode==5 || mode==6) CHECK_EQ(inspection.files[0].validation,WavBufferStatus::IoError);
        if(mode==7) CHECK_EQ(inspection.files[0].validation,WavBufferStatus::InvalidContainer);
        WavInspectionReport report; report.Offer(inspection);
        std::string text;
        for(unsigned budget=0;report.HasData() && budget<1024;++budget) {
            std::size_t count=0; const char* data=report.Data(count); CHECK(count<256 && count>0);
            const char c=*data; report.Consume(0); CHECK_EQ(*report.Data(count),c);
            if(report.Partial()) report.Offer(inspection); // Never replaces owned partial line.
            text+=c; report.Consume(1);
        }
        CHECK(!report.HasData()); CHECK_EQ(std::count(text.begin(),text.end(),'\n'),4);
        CHECK(text.find("Samples/test.wav")!=std::string::npos);
        CHECK(text.find(mode==0?"WAVTOTAL 1 1 12":"WAVTOTAL 1 0 0")!=std::string::npos);
        report.Offer(inspection); std::size_t count=0; report.Data(count); report.Consume(1);
        CHECK(report.Partial()); report.Reset(); CHECK(!report.HasData());
    }
}
TEST_CASE(DevelopmentWavReportWorstCaseFieldsAndCheckedTotal) {
    DevelopmentWavInspection inspection; inspection.attempted=inspection.sd_ready=true;
    for(auto& f:inspection.files) {
        f.open_status=SdWavBufferStatus::Success; f.validation=WavBufferStatus::Success;
        auto& m=f.metadata; m.file_known=m.format_known=m.data_known=m.duration_known=true;
        m.file_bytes=m.data_bytes=m.frames=m.duration_us=m.required_pcm_bytes=UINT64_MAX;
        m.format=m.channels=m.bits=UINT16_MAX; m.sample_rate=UINT32_MAX;
    }
    std::uint64_t total=123; CHECK(!inspection.Total(total)); CHECK_EQ(total,123);
    WavInspectionReport report; report.Offer(inspection);
    for(unsigned i=0;i<4;++i) { std::size_t count=0; const char* data=report.Data(count);
        CHECK(count>0 && count<256); CHECK_EQ(data[count-1],'\n'); report.Consume(count); }
    CHECK(!report.HasData());
}

namespace {
const char* unsupported_path=nullptr;
void FormatPerPath(const char* path) { FakeSd::bytes[20]=unsupported_path && std::string(path)==unsupported_path ? 3 : 1; }
}
TEST_CASE(TwoDevelopmentWavsPrepareIndependentlyAndKeepExactPaths) {
    CHECK_EQ(kDevelopmentManualWavFrameCapacity*2,136568);
    for(unsigned mode=0;mode<8;++mode) {
        Fixture(); std::int16_t pcm2[2]={9,9},pcm3[2]={8,8}; SdWavPreparation test2,test3;
        unsupported_path=mode==3?kDevelopmentWavPaths[1]:mode==4?kDevelopmentWavPaths[2]:nullptr;
        FakeSd::on_open=FormatPerPath; FakeSd::on_read=ExcludedWriter;
        FakeSd::failed_path=mode==1?kDevelopmentWavPaths[1]:mode==2?kDevelopmentWavPaths[2]:nullptr;
        PrepareDevelopmentWavs(mode!=7,test2,pcm2,mode==5?1:2,test3,pcm3,mode==6?1:2);
        const bool valid2=mode!=1 && mode!=3 && mode!=5 && mode!=7;
        const bool valid3=mode!=2 && mode!=4 && mode!=6 && mode!=7;
        CHECK_EQ(test2.view.data,valid2?pcm2:nullptr); CHECK_EQ(test3.view.data,valid3?pcm3:nullptr);
        if(valid2) { CHECK_EQ(pcm2[0],1); CHECK_EQ(pcm2[1],-1); }
        if(valid3) { CHECK_EQ(pcm3[0],1); CHECK_EQ(pcm3[1],-1); }
        if(mode!=7) { CHECK_EQ(FakeSd::paths.size(),2); CHECK_EQ(FakeSd::paths[0],"Samples/test2.wav"); CHECK_EQ(FakeSd::paths[1],"Samples/test3.wav"); }
        const auto opens=FakeSd::opens;
        PrepareDevelopmentWavs(true,test2,pcm2,2,test3,pcm3,2); CHECK_EQ(FakeSd::opens,opens); Released();
        SdPreparationReport report; CHECK(report.Offer(test3,kDevelopmentWavPaths[2]));
        std::size_t length=0; const char* line=report.Data(length);
        CHECK(std::string(line,length).find("BTPATTERN1 WAVPREP 2 Samples/test3.wav ")==0);
        report.Consume(1); CHECK(report.Partial()); CHECK(!report.Offer(test2));
        report.Consume(length-1); CHECK(report.HasData()); CHECK(!report.Partial());
        line=report.Data(length); CHECK(std::string(line,length).find("BTPATTERN1 WAVHASH 1 Samples/test3.wav ")==0);
        report.Consume(length); CHECK(!report.HasData());
    }
    SdWavPreparation maximum; maximum.capacity=UINT64_MAX; maximum.address=UINTPTR_MAX;
    maximum.view.frame_count=SIZE_MAX; maximum.view.sample_rate_hz=UINT32_MAX;
    SdPreparationReport report; CHECK(report.Offer(maximum,kDevelopmentWavPaths[2]));
    std::size_t length=0; report.Data(length); CHECK(length<160);
}

namespace {
void DistinctPcmPerPath(const char* path) {
    // Same format/length, deliberately different signed PCM values for the two paths.
    const bool second=std::string(path)=="Samples/test2.wav";
    FakeSd::bytes[44]=second?0xe8:0x9c; FakeSd::bytes[45]=second?3:0xff;
    FakeSd::bytes[46]=second?0xd0:0x38; FakeSd::bytes[47]=second?7:0xff;
}
}
TEST_CASE(DevelopmentWavDecodedBuffersChecksumsAndFailureValidity) {
    Fixture(); FakeSd::on_open=DistinctPcmPerPath;
    std::int16_t pcm2[2]{},pcm3[2]{}; SdWavPreparation first,second;
    PrepareDevelopmentWavs(true,first,pcm2,2,second,pcm3,2);
    CHECK_EQ(pcm2[0],1000); CHECK_EQ(pcm2[1],2000);
    CHECK_EQ(pcm3[0],-100); CHECK_EQ(pcm3[1],-200);
    CHECK_EQ(first.view.data,pcm2); CHECK_EQ(second.view.data,pcm3);
    CHECK(first.checksum_valid && second.checksum_valid);
    CHECK_EQ(first.pcm_checksum,316024505u); CHECK_EQ(second.pcm_checksum,3536971641u);
    CHECK(first.pcm_checksum!=second.pcm_checksum);
    SdPreparationReport good_report; CHECK(good_report.Offer(first,"Samples/test2.wav"));
    std::size_t remaining=0; good_report.Data(remaining); good_report.Consume(remaining);
    CHECK(!good_report.Partial());
    const char* hash_line=good_report.Data(remaining);
    CHECK_EQ(std::string(hash_line,remaining),"BTPATTERN1 WAVHASH 1 Samples/test2.wav 1 2 "+std::to_string(first.pcm_checksum)+"\n");
    good_report.Consume(remaining+1); CHECK(good_report.HasData()); // Never cross a complete-line span.
    good_report.Consume(remaining); CHECK(!good_report.HasData());
    Fixture(); FakeSd::fail_open=true; SdWavPreparation failed;
    failed.Prepare(true,"Samples/test3.wav",pcm3,2);
    CHECK(!failed.checksum_valid); CHECK_EQ(failed.pcm_checksum,0); CHECK_EQ(failed.view.data,nullptr);
    SdPreparationReport failure_report; CHECK(failure_report.Offer(failed,"Samples/test3.wav"));
    failure_report.Data(remaining); failure_report.Consume(remaining);
    hash_line=failure_report.Data(remaining);
    CHECK_EQ(std::string(hash_line,remaining),"BTPATTERN1 WAVHASH 1 Samples/test3.wav 0 0 0\n");
}

namespace {
void FullRoutingPcmPerPath(const char* path) {
    FakeSd::bytes.resize(52); FakeSd::bytes[4]=44; FakeSd::bytes[40]=8;
    const bool first=std::string(path)=="Samples/test2.wav";
    for(unsigned i=0;i<4;++i) {
        const auto word=static_cast<std::uint16_t>(first?1000*int(i+1):-100*int(i+1));
        FakeSd::bytes[44+i*2]=word&255; FakeSd::bytes[45+i*2]=word>>8;
    }
}
}
TEST_CASE(ExactSdPathsDecodedBuffersBindingsCommandsAndVoiceRouting) {
    Fixture(); FakeSd::on_open=FullRoutingPcmPerPath;
    std::int16_t pcm2[4]{},pcm3[4]{}; SdWavPreparation test2,test3;
    PrepareDevelopmentWavs(true,test2,pcm2,4,test3,pcm3,4);
    CHECK_EQ(FakeSd::paths[0],"Samples/test2.wav"); CHECK_EQ(FakeSd::paths[1],"Samples/test3.wav");
    const auto fixture=SelectDevelopmentFixture(test2.view,test3.view);
    VariableRateSampleCommandPreparer prepare; CHECK_EQ(prepare.Configure(44100,fixture.bindings),VariableSampleCommandStatus::Success);
    RowEventBatch rows; rows.count=5;
    rows.events[0]={0,0,0,0,0,0,60,0}; rows.events[1]={0,0,0,0,0,2,60,3};
    rows.events[2]={0,0,0,0,0,4,60,3}; rows.events[3]={0,0,0,0,0,6,60,0}; rows.events[4]={1,0,0,0,0,6,60,3};
    VariableRateVoiceCommandBatch commands; CHECK_EQ(prepare.Prepare(rows,commands),VariableSampleCommandStatus::Success);
    CHECK_EQ(commands.count,5);
    for(unsigned i=0;i<5;++i) CHECK_EQ(commands.commands[i].sample.data,rows.events[i].instrument==0?pcm2:pcm3);
    std::int16_t channels[8][12]{},mixed[12]{}; VariableRateVoiceOutputs outputs; Pcm16MixInputs inputs;
    for(unsigned c=0;c<8;++c) { outputs.channels[c]=channels[c]; inputs.channels[c]=channels[c]; }
    VariableRateVoiceBlockRenderer render; CHECK_EQ(render.Configure(44100),VariableRateBlockStatus::Success);
    CHECK_EQ(render.Render(outputs,12,commands),VariableRateBlockStatus::Success);
    CHECK_EQ(MixPcm16Mono(inputs,mixed,12),Pcm16MixStatus::Success);
    const std::int16_t expected[]={800,1600,-80,-160,-80,-160,720,1440,2160,2880,0,0};
    for(unsigned i=0;i<12;++i) CHECK_EQ(mixed[i],expected[i]);
}

TEST_CASE(FifthDevelopmentSampleReusesCheckedSdLoaderWhenCallerStorageExists) {
    Fixture(); FakeSd::on_open=FullRoutingPcmPerPath;
    std::int16_t pcm[4]{}; SdWavPreparation test;
    test.Prepare(true,kDevelopmentWavPaths[0],pcm,4);
    CHECK_EQ(FakeSd::paths.size(),1u);CHECK_EQ(FakeSd::paths[0],"Samples/test.wav");
    CHECK_EQ(test.result.status,SdWavBufferStatus::Success);
    const auto fixture=SelectDevelopmentFixture({}, {}, test.view);
    CHECK_EQ(fixture.bindings.count,3u);
    const auto& binding=fixture.bindings.bindings[2];
    CHECK_EQ(binding.instrument,4u);CHECK_EQ(binding.reference_note,60u);
    CHECK(binding.type==InstrumentType::Sample);CHECK_EQ(binding.sample.data,pcm);
    CHECK_EQ(binding.sample_level_percent,80u);
    SdWavPreparation unavailable;unavailable.Prepare(false,kDevelopmentWavPaths[0],pcm,4);
    CHECK_EQ(SelectDevelopmentFixture({}, {}, unavailable.view).bindings.count,2u);
}

TEST_CASE(InstrumentDefinitionsSurviveActualPreparationFailuresWithoutFallback) {
    for(unsigned mode=0;mode<5;++mode) {
        Fixture();if(mode==1)FakeSd::fail_open=true;if(mode==2)FakeSd::bytes[20]=3;if(mode==3)FakeSd::short_at=44;
        const auto* definition=DevelopmentInstrumentDefinition(0);CHECK(definition);CHECK(definition->type==InstrumentType::Sample);
        DevelopmentWavInspection inspection;inspection.InspectOnce(mode!=4);
        std::int16_t pcm[2];SdWavPreparation preparation;preparation.Prepare(mode!=4,definition->resource,pcm,2);
        const auto availability=SamplePreparationAvailability(*definition,preparation,inspection.files[1]);
        CHECK(availability==(mode==0?InstrumentAvailability::Ready:mode==1?InstrumentAvailability::ResourceUnavailable:mode==4?InstrumentAvailability::StorageUnavailable:InstrumentAvailability::PreparationFailed));
        const auto facts=DevelopmentInstrumentFacts(0,availability);CHECK_EQ(facts.type,1u);CHECK_EQ(std::string(facts.resource),std::string("Samples/test2.wav"));
        char reply[96];CHECK(FormatInstrumentFacts(facts,reply,sizeof(reply)));InstrumentFacts parsed;
        CHECK(ParseInstrumentFacts(reply,std::strlen(reply)-1,parsed));CHECK_EQ(parsed.type,1u);CHECK_EQ(std::string(parsed.resource),std::string(facts.resource));CHECK(parsed.availability==availability);
        const auto playable=SelectDevelopmentFixture(preparation.view).bindings;
        CHECK_EQ(playable.count,mode==0?3u:2u);CHECK_EQ(InstrumentBindingIdentity(playable,0),mode==0?1u:0u);
        CHECK_EQ(InstrumentBindingIdentity(playable,1),2u);CHECK_EQ(InstrumentBindingIdentity(playable,2),3u);
        CHECK(!DevelopmentInstrumentDefinition(98));
    }
    InstrumentDefinition no_sample{InstrumentType::Sample,nullptr};SdWavPreparation preparation;SdWavInspection inspection;
    CHECK(SamplePreparationAvailability(no_sample,preparation,inspection)==InstrumentAvailability::NoResource);
    const auto empty=InstrumentDefinitionFacts(0,&no_sample,InstrumentAvailability::NoResource);char reply[96];
    CHECK_EQ(empty.type,1u);CHECK_EQ(std::string(empty.resource),std::string("-"));CHECK(FormatInstrumentFacts(empty,reply,sizeof(reply)));
    InstrumentFacts parsed;CHECK(ParseInstrumentFacts(reply,std::strlen(reply)-1,parsed));CHECK(parsed.availability==InstrumentAvailability::NoResource);
    const auto* definition=DevelopmentInstrumentDefinition(4);CHECK_EQ(std::string(definition->resource),std::string("Samples/test.wav"));
    CHECK(SamplePreparationAvailability(*definition,preparation,inspection)==InstrumentAvailability::NotPrepared);
}
TEST_CASE(BinaryForegroundSharesCongestedWireWithStartupDiagnosticsAndPriorityStop) {
    namespace Usb = BinaryUsb;
    namespace Transport = BinaryTransport;
    Fixture();
    SdWavPreparation prepared[2];
    int16_t pcm[2][2]{};
    PrepareDevelopmentWavs(true, prepared[0], pcm[0], 2, prepared[1], pcm[1], 2);
    DevelopmentWavInspection inspection;
    inspection.InspectOnce(true);
    static_assert(unsigned(SdWavBufferStatus::LoadFailed) == 4);
    const Transport::Preparation reports[]{
        Transport::StartupPreparation(prepared[0], kDevelopmentWavPaths[1]),
        Transport::StartupPreparation(prepared[1], kDevelopmentWavPaths[2])
    };

    Usb::BootId boot{1};
    Usb::Device device(boot);
    Usb::Host host;
    device.Connect();
    Usb::Control control_frame, response;
    CHECK(host.Start(1, control_frame));
    CHECK(device.Receive(control_frame.View(), response));
    CHECK(host.Receive(response.View(), control_frame));
    CHECK(device.Receive(control_frame.View(), response));
    CHECK(host.Receive(response.View(), control_frame));

    Bulk::Buffers buffers;
    Transport::Packet packet{buffers.slots[0].data()};
    Usb::Decoder decoder;
    Usb::Frame received;
    unsigned offset = 0, pending = 0, wire_bytes = 0;
    const auto enqueue = [&](const Usb::Frame& frame) {
        if (pending) return false;
        offset = 0;
        pending = Usb::Encode(frame, buffers.tx.data(), buffers.tx.size());
        wire_bytes += pending;
        return pending != 0;
    };
    const auto drain = [&](unsigned credit) {
        if (!pending) return false;
        const auto limit = std::min(pending, offset + credit);
        while (offset < limit) {
            const auto next = decoder.Feed(buffers.tx[offset++], buffers.rx.data(), received);
            CHECK_EQ(next, offset == pending ? Usb::Decoder::Event::Frame : Usb::Decoder::Event::More);
        }
        if (offset != pending) return false;
        pending = 0;
        return true;
    };
    const auto drain_record = [&] {
        for (unsigned attempt = 0; attempt < Bulk::Buffers{}.tx.size(); ++attempt)
            if (drain(7)) return true;
        return false;
    };

    BasicPatternBringUpControl<VariableRateBringUpPlayer, VariableRateSampleBindings, true> player;
    RealtimePattern pattern;
    VariableRateSampleBindings bindings;
    CHECK_EQ(player.InitializeAudio(12500, 44100, pattern, bindings), PatternPlayerStatus::Success);
    CHECK_EQ(player.Submit(PatternRequest::Start), PatternRequestStatus::Accepted);
    int16_t audio[16]{};
    player.AudioBlock(audio, 16, true);
    PatternAppliedRequest applied;
    CHECK(player.TakeApplied(applied));
    CHECK(player.Snapshot().running);
    const auto source = player.CapturePreparation();
    auto target = pattern;
    const auto plan = VariableRatePatternPlayer::Prepare(source.playback,
        VariableRatePatternPlayer::PreparationKind::Target, target, bindings, &pattern, nullptr, nullptr, 0);
    CHECK_EQ(player.SubmitPrepared(plan, 1), PatternRequestStatus::Accepted);
    player.AudioBlock(audio, 16, true);
    CHECK(player.TakeApplied(applied));
    CHECK_EQ(applied.request, PatternRequest::Target);

    Transport::StartupReports startup;
    CHECK(startup.Begin(host.ReadyEpoch()));
    const auto offer_startup = [&] {
        return startup.Step(device, packet, reports, 2, inspection, kDevelopmentWavPaths, 3, enqueue);
    };
    CHECK(offer_startup()); // The first startup record owns TX.
    CHECK(!drain(7));        // A partial frame must finish intact.

    Transport::HostTransport host_transport;
    Transport::Completion completion;
    CHECK(host_transport.Begin(host, packet, {Transport::Operation::Pause}));
    Transport::Command command;
    CHECK_EQ(Transport::Admit(device, packet.frame, command), Usb::Result::Accepted);
    CHECK(completion.Begin(player, packet.frame.epoch, packet.frame.request, command, true));
    const auto diagnostics_id = host.IssuePattern();
    CHECK(Transport::WriteCommand(host, packet, diagnostics_id, {Transport::Operation::Diagnostics}));
    CHECK_EQ(Transport::Admit(device, packet.frame, command), Usb::Result::Accepted);
    for (unsigned i = 0; i < 2; ++i) {
        const auto id = host.IssuePattern();
        CHECK(Transport::WriteCommand(host, packet, id, {Transport::Operation::Device}));
        CHECK_EQ(Transport::Admit(device, packet.frame, command), Usb::Result::Accepted);
    }
    CHECK_EQ(host.IssuePattern(), 0u);

    Transport::StopCompletion stop;
    CHECK(host_transport.Stop(host, control_frame));
    CHECK_EQ(stop.Admit(device, control_frame.View()), Usb::Result::Accepted);
    stop.Submit(device, player);
    player.AudioBlock(audio, 16, true);
    CHECK(player.TakeApplied(applied));
    CHECK_EQ(applied.request, PatternRequest::Pause);
    completion.Applied(applied);
    CHECK(player.TakeApplied(applied));
    CHECK(stop.Applied(applied));
    CHECK_EQ(player.Snapshot().transport, PatternTransportState::Stopped);
    CHECK(player.TakeApplied(applied));
    CHECK_EQ(applied.request, PatternRequest::TargetCanceled);
    const BinaryPattern::Notice canceled{applied.request, applied.result, applied.publication_id,
        2, player.Snapshot().pattern_context};
    const auto offer_lifecycle = [&] {
        BinaryPattern::WriteNotice(packet, device.Boot(), canceled);
        return device.StampPattern(packet.frame) && enqueue(packet.frame);
    };
    const auto offer_completion = [&] {
        return completion.SendResult(device, packet, player.Snapshot(), enqueue);
    };
    MidiOutput midi;
    midi.counters.busy = UINT32_MAX;
    Transport::Diagnostics diagnostics;
    diagnostics.midi_busy = midi.counters.busy;
    diagnostics.allocation_failures = player.Snapshot().allocation_failures;
    diagnostics.path_bytes = ResourcePaths().UsedBytes();
    diagnostics.paths = ResourcePaths().UniqueCount();
    diagnostics.path_capacity = kResourcePathBytes;
    diagnostics.path_limit = kResourcePathEntries;
    diagnostics.tx_available = true;
    diagnostics.tx.rejected = UINT32_MAX;
    const auto offer_diagnostics = [&] {
        return Transport::WriteDiagnostics(device, packet, diagnostics_id, diagnostics) && enqueue(packet.frame);
    };
    const auto offer_event = [&] {
        const auto state = player.Snapshot();
        return Transport::WriteEvent(device, packet, {state.failures, state.allocation_failures,
            state.fault, state.last_fault, state.player_error, 1}) && enqueue(packet.frame);
    };
    Transport::Cadence cadence;
    bool lifecycle_pending = true, event_pending = true, diagnostics_pending = true;
    const auto service_reliable = [&] {
        if (stop.SendResult(device, enqueue)) return true;
        if (lifecycle_pending && offer_lifecycle()) {
            lifecycle_pending = false;
            return true;
        }
        if (offer_completion()) return true;
        if (event_pending && offer_event()) {
            event_pending = false;
            return true;
        }
        if (diagnostics_pending && offer_diagnostics()) {
            diagnostics_pending = false;
            return true;
        }
        return false;
    };
    CHECK(!service_reliable());
    CHECK(lifecycle_pending && event_pending && diagnostics_pending && completion.Pending());
    CHECK(!offer_startup());
    CHECK(!cadence.PositionDue(50, false));
    CHECK(!cadence.MeterDue(50, false));
    CHECK(!cadence.PerformanceDue(1000, false));
    CHECK(!drain(0));

    CHECK(drain_record());
    Transport::Preparation preparation;
    CHECK(Transport::ReadPreparation(host, received, preparation));
    CHECK_EQ(preparation.path, reports[0].path);
    CHECK_EQ(preparation.checksum, reports[0].checksum);
    unsigned startup_binary_bytes = wire_bytes;

    CHECK(service_reliable());
    CHECK(drain_record());
    CHECK(host_transport.Receive(host, received));
    CHECK_EQ(host_transport.State().position.transport, PatternTransportState::Stopped);
    CHECK(service_reliable());
    CHECK(drain_record());
    BinaryPattern::Notice notice;
    CHECK(BinaryPattern::ReadNotice(host, received, notice));
    CHECK_EQ(notice.phase, PatternRequest::TargetCanceled);
    CHECK_EQ(notice.identity, 1u);
    CHECK(service_reliable());
    CHECK(drain_record());
    CHECK(host_transport.Receive(host, received));
    CHECK_EQ(host_transport.State().position.transport, PatternTransportState::Stopped);
    CHECK(service_reliable());
    CHECK(drain_record());
    Transport::Event event;
    CHECK(Transport::ReadEvent(host, received, event));
    CHECK_EQ(event.midi_output, 1u);
    CHECK(service_reliable());
    CHECK(drain_record());
    Transport::Diagnostics confirmed;
    CHECK(Transport::ReadDiagnostics(host, received, diagnostics_id, confirmed));
    CHECK(device.FinishPattern(device.ReadyEpoch(), diagnostics_id));
    CHECK_EQ(confirmed.midi_busy, UINT32_MAX);
    CHECK_EQ(confirmed.path_bytes, diagnostics.path_bytes);
    CHECK_EQ(confirmed.path_capacity, kResourcePathBytes);
    CHECK_EQ(confirmed.path_limit, kResourcePathEntries);
    CHECK(confirmed.tx_available);
    CHECK_EQ(confirmed.tx.rejected, UINT32_MAX);
    CHECK(!service_reliable());

    const unsigned before_remaining = wire_bytes;
    CHECK(offer_startup());
    CHECK(drain_record());
    CHECK(Transport::ReadPreparation(host, received, preparation));
    CHECK_EQ(preparation.path, reports[1].path);
    CHECK_EQ(preparation.frames, 2u);
    CHECK_EQ(preparation.capacity, 2u);
    CHECK_EQ(preparation.address, uint64_t(reinterpret_cast<uintptr_t>(pcm[1])));
    for (unsigned i = 0; i < 3; ++i) {
        CHECK(offer_startup());
        CHECK(drain_record());
        Transport::Inspection observed;
        CHECK(Transport::ReadInspection(host, received, observed));
        CHECK_EQ(observed.path, std::string_view(kDevelopmentWavPaths[i]));
        CHECK_EQ(observed.metadata.duration_us, inspection.files[i].metadata.duration_us);
        CHECK_EQ(observed.metadata.required_pcm_bytes, 4u);
    }
    CHECK(offer_startup());
    CHECK(drain_record());
    Transport::InspectionTotal total;
    CHECK(Transport::ReadInspectionTotal(host, received, total));
    CHECK(total.valid);
    CHECK_EQ(total.bytes, 12u);
    CHECK(!offer_startup());
    startup_binary_bytes += wire_bytes - before_remaining;

    const auto framed_text = [&](auto& report) {
        Bulk::Header header;
        header.kind = Bulk::Kind::Text;
        header.link = boot;
        unsigned bytes = 0;
        while (report.HasData()) {
            size_t remaining = 0;
            const auto* line = report.Data(remaining);
            const auto count = uint16_t(std::min<size_t>(64, remaining));
            if (!count) { CHECK(false); break; }
            bytes += Bulk::Encode(header, Bulk::Payload::Span({reinterpret_cast<const uint8_t*>(line), count}),
                buffers.tx.data(), buffers.tx.size());
            report.Consume(count);
        }
        return bytes;
    };
    SdPreparationReport text_prep;
    WavInspectionReport text_inspection;
    unsigned startup_text_bytes = 0;
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(text_prep.Offer(prepared[i], kDevelopmentWavPaths[i + 1]));
        startup_text_bytes += framed_text(text_prep);
    }
    text_inspection.Offer(inspection);
    startup_text_bytes += framed_text(text_inspection);
    std::printf("Startup WAV reports: %u binary, %u production framed text wire bytes\n",
        startup_binary_bytes, startup_text_bytes);

    CHECK(cadence.PositionDue(1001, true));
    CHECK(Transport::WritePosition(device, packet, Transport::FromSnapshot(player.Snapshot())));
    CHECK(enqueue(packet.frame));
    CHECK(drain_record());
    CHECK(host_transport.PositionFrame(host, received, player.Snapshot().pattern_context, 0, 0));
    CHECK(!host_transport.State().position.consumed.valid);

    // A readable mono 32-bit float RIFF file with unsupported encoding.
    FakeSd::bytes[20] = 3;
    FakeSd::bytes[32] = 4;
    FakeSd::bytes[34] = 32;
    constexpr unsigned byte_rate = 44100 * 4;
    for (unsigned i = 0; i < 4; ++i) FakeSd::bytes[28 + i] = uint8_t(byte_rate >> (8 * i));
    DevelopmentWavInspection failed;
    failed.InspectOnce(true);
    const auto& file = failed.files[0];
    CHECK_EQ(file.validation, WavBufferStatus::UnsupportedFormat);
    CHECK(Transport::WriteInspection(device, packet, {kDevelopmentWavPaths[0], file.metadata,
        uint8_t(file.open_status), file.validation, failed.sd_ready}));
    CHECK(enqueue(packet.frame));
    CHECK(drain_record());
    Transport::Inspection observed;
    CHECK(Transport::ReadInspection(host, received, observed));
    CHECK(observed.metadata.file_known);
    CHECK(observed.metadata.format_known);
    CHECK_EQ(observed.validation, WavBufferStatus::UnsupportedFormat);
    auto stale = received;
    ++stale.epoch;
    CHECK(!Transport::ReadInspection(host, stale, observed));
}
