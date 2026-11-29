// Dedicated-card diagnostic only. Uses the shared BTX editor/client and normal
// Windows serial transport. Identity/card/staging are checked by run.py first.
#include "ui/bringup_serial.h"
#include <chrono>
#include <thread>
#include <fstream>
using namespace BroTracker;
namespace {
const auto start=std::chrono::steady_clock::now();
unsigned Now(){return unsigned(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count());}
struct Recording final:SerialTransport {
    std::unique_ptr<SerialTransport> inner=MakeSerialTransport();
    std::ofstream raw,events;FILE* log;
    Recording(const std::filesystem::path& root,FILE* output):raw(root/"serial.raw",std::ios::binary),events(root/"serial-events.log"),log(output){}
    bool Open(FILE*,const char* device)override{return raw && events && inner->Open(log,device);}
    void Close()override{inner->Close();}
    bool Healthy()override{return inner->Healthy() && bool(raw) && bool(events);}
    const char* Error()const override{return inner->Error();}
    void Record(const char* direction,const char* p,unsigned n){events<<Now()<<' '<<direction<<' ';constexpr char hex[]="0123456789abcdef";
        for(unsigned i=0;i<n;++i){const auto b=uint8_t(p[i]);events<<hex[b>>4]<<hex[b&15];}events<<'\n';events.flush();}
    int Read(char* p,unsigned n)override{const auto count=inner->Read(p,n);if(count>0){raw.write(p,count);raw.flush();Record("RX",p,count);}return count;}
    int Write(const char* p,unsigned n)override{const auto count=inner->Write(p,n);if(count>0)Record("TX",p,count);return count;}
};
}
int main(int argc,char** argv) {
    if(argc!=4 || !ValidDeviceBoard(argv[2]) || (!ValidDeviceBoot(argv[3]) && std::strcmp(argv[3],"unavailable")))return 2;
    const auto root=std::filesystem::absolute(std::filesystem::u8path(argv[1]));if(!std::filesystem::create_directory(root))return 3;
    FILE* log=_wfopen((root/"client.log").c_str(),L"w");if(!log)return 4;
    std::unique_ptr<FILE,decltype(&std::fclose)> logs(log,std::fclose);std::setvbuf(log,nullptr,_IONBF,0);
    BringUpSerial client(log,std::make_unique<Recording>(root,log));LocalPatternEditor editor;
    unsigned step=0;bool exporting=false,identified=false;
    while(Now()<180000) {
        const auto now=Now();client.Tick(now);client.SyncEditor(editor,now);
        if(const auto* facts=client.DeviceFacts()) {
            if(std::strcmp(facts->board,argv[2]) || std::strcmp(*facts->boot?facts->boot:"unavailable",argv[3]))return 5;
            identified=true;
        }
        if(identified && editor.Ready() && client.MidiRecoveryStopped() && client.LivePatternEditingAvailable() && client.WorkingPatternApplied(*editor.Draft())) {
            bool ok=true;
            switch(step) {
            case 0:if(editor.Draft()->active_rows!=8 || editor.Draft()->active_channels!=8 || editor.Draft()->cells[0][0].note!=60 || client.Tempo().State().tempo!=13750)return 11;editor.RestoreCursor({0,0,EditField::Note,false});ok=editor.Apply(EditorAction::SetValue,69);break;
            case 1:ok=editor.AssignInstrumentAt({0,0,EditField::Note,false},0);break;
            case 2:editor.RestoreCursor({1,1,EditField::Note,false});ok=editor.Apply(EditorAction::NoteOff);break;
            case 3:editor.RestoreCursor({1,1,EditField::Instrument,false});ok=editor.Apply(EditorAction::Increment);break;
            case 4:ok=client.StepTempo(100);break;
            case 5:if(client.Tempo().State().tempo!=13850 || client.Tempo().Desired()!=13850)break;step=6;break;
            case 6:if(client.RequestBttExport(now,root/"candidates")){exporting=true;step=7;}break;
            default:break;
            }
            if(!ok){std::fprintf(log,"ACTION FAILED step %u\n",step);return 6;}
            if(step<5){std::fprintf(log,"EDIT step %u\n",step);++step;}
        }
        if(exporting && !client.BttExportActive()) {
            if(!client.BttCandidate() || !client.MidiRecoveryStopped())return 7;
            const auto& source=*client.BttCandidate();std::ofstream output(root/"exported.btt",std::ios::binary);uint8_t bytes[512];
            for(unsigned at=0;at<source.size();at+=512){const unsigned n=std::min<unsigned>(512,source.size()-at);if(source.read(at,bytes,n)!=n)return 8;output.write(reinterpret_cast<const char*>(bytes),n);}
            output.close();if(!output)return 9;std::fprintf(log,"PASS accepted edits and complete export; stopped\n");return 0;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    std::fprintf(log,"TIMEOUT step %u: %s; %s\n",step,client.WorkingPatternStatus(),client.PublicationStatus());return 10;
}
