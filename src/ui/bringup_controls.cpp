#include "bringup_controls.h"
#include "editor_repeat.h"
#include "pattern_screen.h"
#include "host_logging.h"
#include <algorithm>
#include <sstream>
#include <iomanip>
namespace {
const char* TraceActionName(BringUpAction action) {
    switch(action){
    case BringUpAction::None:return "None";
    case BringUpAction::Start:return "Start";
    case BringUpAction::Stop:return "Stop";
    case BringUpAction::StopExit:return "StopExit";
    case BringUpAction::Exit:return "Exit";
    case BringUpAction::PatternToggle:return "PatternToggle";
    case BringUpAction::ResetStop:return "ResetStop";
    case BringUpAction::ScreenLeft:return "ScreenLeft";
    case BringUpAction::ScreenRight:return "ScreenRight";
    case BringUpAction::ScreenUp:return "ScreenUp";
    case BringUpAction::ScreenDown:return "ScreenDown";
    case BringUpAction::BrowserUp:return "BrowserUp";
    case BringUpAction::BrowserDown:return "BrowserDown";
    case BringUpAction::BrowserAudition:return "BrowserAudition";
    case BringUpAction::BrowserConfirm:return "BrowserConfirm";
    case BringUpAction::BrowserCancel:return "BrowserCancel";
    case BringUpAction::BrowserBack:return "BrowserBack";
    case BringUpAction::BrowserFocus:return "BrowserFocus";
    case BringUpAction::InstrumentCancel:return "InstrumentCancel";
    case BringUpAction::InstrumentSample:return "InstrumentSample";
    case BringUpAction::InstrumentMidi:return "InstrumentMidi";
    case BringUpAction::InstrumentSynth:return "InstrumentSynth";
    case BringUpAction::InstrumentTypeNext:return "InstrumentTypeNext";
    case BringUpAction::InstrumentPreviousField:return "InstrumentPreviousField";
    case BringUpAction::InstrumentNextField:return "InstrumentNextField";
    case BringUpAction::InstrumentIncrease:return "InstrumentIncrease";
    case BringUpAction::InstrumentDecrease:return "InstrumentDecrease";
    case BringUpAction::InstrumentActivate:return "InstrumentActivate";
    }return "unknown";
}
constexpr std::array<const char*,3> kSampleBrowserStartupRoots{{"/Samples","/BroTracker","/"}};
class ControlTraceState {
    BringUpControls& controls_;const char* cause_;
public:
    ControlTraceState(BringUpControls& c,const char* why):controls_(c),cause_(why){}
    ~ControlTraceState(){controls_.TraceTransition(cause_);}
};
class ControlTraceAction {
    BringUpControls& controls_;BroTracker::DevTraceRequest request_;std::string before_;
public:
    ControlTraceAction(BringUpControls& c,FILE* log,const char* name):controls_(c),request_(log,name) {
        if(BroTracker::HostDebugLogging())before_=c.TraceSnapshot();
    }
    BroTracker::DevTraceRequest& Request(){return request_;}
    ~ControlTraceAction(){if(BroTracker::HostDebugLogging()){
        const auto after=controls_.TraceSnapshot();controls_.TraceTransition("action completion");
        BroTracker::HostLogf(BroTracker::HostTraceFile(),BroTracker::HostLogLevel::Debug,"Trace action","id=%llu observation=%s status=%s; admission belongs to child request or explicit input filter",(unsigned long long)request_.Id(),after==before_?"no-observable-change":"changed",controls_.ScreenStatus());
    }}
};
}
std::string BringUpControls::TraceSnapshot()const {
    if(!BroTracker::HostDebugLogging())return {};
    const auto& view=file_browser_.View();std::ostringstream s;
    s<<"screen="<<(wav_picker_?"sample-browser":load_save_screen_?"load-save":instrument_screen_?"instrument":"pattern")
     <<" modal(text,replace,browser,recovery)="<<text_entry.active<<','<<replace_prompt_<<','<<browser_confirm_<<','<<recovery_confirm_
     <<" screen_phase="<<unsigned(screen_phase_)<<" browser_focus="<<unsigned(browser_focus_)<<" action="<<browser_action_
     <<" directory="<<std::quoted(file_browser_.Directory())<<" selection="<<view.selected<<'/'<<view.names.size();
    if(view.selected<view.names.size())s<<" selected="<<std::quoted(view.names[view.selected]);
    s<<" accepted_name="<<std::quoted(SaveName())<<" text(draft,caret,key,error)="<<std::quoted(text_entry.draft)<<','<<text_entry.caret<<','<<text_entry.selected<<','<<std::quoted(text_entry.error)
     <<" keyboard(overlay,lower,abcd)="<<text_entry.overlay<<','<<text_entry.lower<<','<<text_entry.abcd
     <<" instrument(slot,field,focus,type)="<<instrument_number_<<','<<instrument_field_<<','<<InstrumentFocus()<<','<<InstrumentDraftTypeCode()
     <<" candidate="<<std::quoted(InstrumentDraftResource())<<" live(confirm,rollback,closing)="<<assignment_confirm_<<','<<assignment_rollback_<<','<<visit_closing_
     <<" status="<<std::quoted(screen_status_)<<" connected="<<serial_.Connected()<<" transport="<<(serial_.Playing()?"playing":serial_.Paused()?"paused":"stopped/unknown")
     <<" blocked="<<serial_.UserActionsBlocked()<<" transport_pending="<<serial_.TransportPending()<<" file_pending="<<serial_.FilePending()
     <<" document_revision="<<serial_.WorkingTune().Revision()<<" pattern="<<serial_.BttPatternId()<<" bpm="<<serial_.WorkingTune().Bpm()
     <<" load="<<unsigned(serial_.PatternLoadResult())<<" save="<<unsigned(serial_.BttSaveResult().state)<<':'<<std::quoted(serial_.BttSaveResult().reason)
     <<" destination="<<std::quoted(serial_.BttDestination())<<" instrument_pending="<<serial_.InstrumentCommitPending()<<" instrument_error="<<std::quoted(serial_.InstrumentCommitError())
     <<" visit(active,ready,error)="<<serial_.InstrumentVisitActive()<<','<<serial_.InstrumentVisitReady()<<','<<std::quoted(serial_.InstrumentVisitError())
     <<" session(lineage,persisted,saved)="<<std::quoted(std::string(serial_.SessionLineage()))<<','<<serial_.SessionLineagePersisted()<<','<<serial_.SessionSaveSucceeded()
     <<" audition_error="<<std::quoted(serial_.WavAuditionError())<<" exit="<<std::quoted(serial_.ExitStatus());
    if(editor_ && editor_->Ready()) {const auto c=editor_->Cursor();s<<" cursor(row,channel,field,header)="<<c.row<<','<<c.channel<<','<<unsigned(c.field)<<','<<c.header<<" editor_locked="<<editor_->Locked();}
    return s.str();
}
void BringUpControls::ActivateTextKey(const TextEntry::Key& key) {
    ControlTraceAction trace(*this,log_,"ActivateTextKey");trace.Request().Detail("label=%s action=%d character=%u",key.label.c_str(),key.action,unsigned(uint8_t(key.character)));
    text_entry.Activate(key,EditableSaveName());
}
std::string BringUpControls::TraceInputContext()const {
    if(!BroTracker::HostDebugLogging())return {};
    std::ostringstream s;s<<"screen="<<(wav_picker_?"sample-browser":load_save_screen_?"load-save":instrument_screen_?"instrument":"pattern")
        <<" focus(browser,instrument)="<<unsigned(browser_focus_)<<','<<InstrumentFocus()<<" text_modal="<<text_entry.active
        <<" confirmation="<<(browser_confirm_||replace_prompt_||recovery_confirm_)<<" blocked(serial,screen)="<<serial_.UserActionsBlocked()<<','<<PatternInputBlocked();return s.str();
}
bool BringUpControls::TraceTransition(const char* cause) {
    if(!BroTracker::HostDebugLogging())return false;
    auto state=TraceSnapshot();if(state==trace_state_)return false;
    const auto change=BroTracker::NextHostTraceId();
    for(size_t at=0;at<state.size();at+=1000)BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Trace state","change=%llu cause=%s part=%u/%u state=%.*s",
        (unsigned long long)change,cause,unsigned(at/1000+1),unsigned((state.size()+999)/1000),int(std::min<size_t>(1000,state.size()-at)),state.data()+at);
    trace_state_=std::move(state);return true;
}
void BringUpControls::Log(const char* message) {
    BroTracker::HostLog(log_,BroTracker::ClassifyHostDiagnostic("Controls",message),"Controls",message);
}
std::array<bool,8> BringUpControls::LoadSaveEnabled()const {
    return {false,serial_.NewTuneAvailable(),false,false,serial_.FileBrowserAvailable() && serial_.TuneLoadAvailable(),serial_.FileBrowserAvailable() && serial_.CompleteTuneSaveAvailable(),
        serial_.FileBrowserAvailable() && serial_.PatternPathsSupported(),serial_.FileBrowserAvailable() && serial_.PatternPathsSupported() && serial_.NamedPatternSaveAvailable()};
}
void BringUpControls::ChooseLoadSaveAction(unsigned action,std::uint32_t now) {
    ControlTraceAction trace(*this,log_,"ChooseLoadSaveAction");
    trace.Request().Detail("action=%u",action);
    if(text_entry.active || !GeneralLoadSaveScreen() || action>=8 || BrowserLoading() || BrowserConfirming())return;
    if(action!=browser_action_) {
        browser_action_=action;save_name_.clear();
        screen_status_.clear();
    }
    if(action==5)InitializeTuneSaveName();
    browser_focus_=LoadSaveSection::Actions;
    ConfigureBrowserFilter();
    file_browser_.SetRows(FileBrowserListArea(file_browser_.Directory(),LoadSaveBrowserBounds()).rows);
    if(!browser_initialized_)OpenGeneralBrowser(now);
}
void BringUpControls::InitializeTuneSaveName() {
    if(tune_name_initialized_)return;
    tune_name_initialized_=true;
    const auto& path=serial_.BttDestination();const auto slash=path.rfind('/');
    tune_save_name_=slash==path.npos?path:path.substr(slash+1);
    if(BroTracker::BttFilename(tune_save_name_))tune_save_name_.resize(tune_save_name_.size()-4);
}
void BringUpControls::CycleBrowserFocus(bool reverse) {
    ControlTraceAction trace(*this,log_,"CycleBrowserFocus");
    trace.Request().Detail("reverse=%u",unsigned(reverse));
    if(text_entry.active || !GeneralLoadSaveScreen() || BrowserLoading() || BrowserConfirming())return;
    const std::array<LoadSaveSection,4> sections=SaveNameVisible()?
        std::array<LoadSaveSection,4>{LoadSaveSection::Actions,LoadSaveSection::Name,LoadSaveSection::Browser,LoadSaveSection::Filter}:
        std::array<LoadSaveSection,4>{LoadSaveSection::Actions,LoadSaveSection::Browser,LoadSaveSection::Filter};
    const unsigned count=SaveNameVisible()?4:3;
    const auto found=std::find(sections.begin(),sections.begin()+count,browser_focus_);
    const unsigned current=found==sections.begin()+count?0:unsigned(found-sections.begin());
    browser_focus_=sections[(current+(reverse?count-1:1))%count];
}
void BringUpControls::ConfigureBrowserFilter() {
    const auto filter=browser_action_==0 || browser_action_==2 || browser_action_==3?FileBrowser::Filter::Project:
        browser_action_==6 || browser_action_==7?FileBrowser::Filter::Pattern:FileBrowser::Filter::Tune;
    file_browser_.ConfigureFilter(filter,show_all_files_);
}
void BringUpControls::ToggleShowAllFiles() {
    ControlTraceAction trace(*this,log_,"ToggleShowAllFiles");
    trace.Request().Detail("toggle-filter");
    if(text_entry.active || !GeneralLoadSaveScreen() || BrowserLoading() || browser_confirm_ ||
       (serial_.UserActionsBlocked() && !(serial_.BttMismatch() && !serial_.BttLoadInProgress())))return;
    show_all_files_=!show_all_files_;ConfigureBrowserFilter();
}
void BringUpControls::BeginNameEdit(TextEntry::Source source) {
    ControlTraceAction trace(*this,log_,"BeginNameEdit");
    trace.Request().Detail("source=%u",unsigned(source));
    if(text_entry.active || quit_ || exit_after_stop_ || ScreenPending() || serial_.UserActionsBlocked() || !GeneralLoadSaveScreen() || !SaveNameVisible() || BrowserLoading() || BrowserConfirming() || !LoadSaveEnabled()[browser_action_])return;
    browser_focus_=LoadSaveSection::Name;
    text_entry.Begin(SaveName(),source,{BroTracker::kDevelopmentStemMaximum,
        [](char c){return (c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_' || c=='-';},
        [](const std::string& value){return BroTracker::ValidDevelopmentStem(value)?std::string{}:std::string("Enter 1-24 letters, digits, underscore or hyphen");},
        "Use letters, digits, underscore or hyphen"});
}
void BringUpControls::StartTuneSave(const std::string& target,std::uint32_t now) {
    const std::string frozen=target;
    serial_.CancelWavDirectory();wav_collecting_=false;
    const auto* blocker=serial_.CompleteTuneSaveBlocker();
    if(*blocker){screen_status_=blocker;return;}
    tune_saving_=editor_ && serial_.RequestBttSave(*editor_,frozen.c_str(),now,true);
    browser_saving_=tune_saving_ && GeneralLoadSaveScreen();
    screen_status_=editor_?serial_.BttSaveResult().reason:"Synchronize the editor before Save";
}
void BringUpControls::ConfirmTuneSave(std::uint32_t) {
    if(text_entry.active || BrowserConfirming() || BrowserLoading() || !GeneralLoadSaveScreen() ||
       browser_action_!=5 || !SaveNameFocused())return;
    if(!BroTracker::ValidDevelopmentStem(tune_save_name_) || general_browser_.directory.empty() || file_browser_.Loading()) {
        screen_status_="Confirm a directory and enter a valid Tune name";return;
    }
    if(!LoadSaveEnabled()[5]){screen_status_=serial_.CompleteTuneSaveBlocker();return;}
    const auto& directory=general_browser_.directory;
    tune_save_target_=(directory=="/"?std::string{}:directory.substr(1)+"/")+tune_save_name_+".btt";
    tune_save_confirm_=true;tune_save_ok_=false; // Cancel is the initial dialog choice.
}
void BringUpControls::ResolveTuneSave(bool ok,std::uint32_t now) {
    if(!tune_save_confirm_)return;
    const auto target=tune_save_target_;tune_save_confirm_=false;
    if(ok)StartTuneSave(target,now);
    else screen_status_="Save cancelled; name and directory retained";
}
void BringUpControls::QuickSave(std::uint32_t now) {
    if(text_entry.active || BrowserConfirming() || BrowserLoading() || instrument_screen_ || wav_picker_ ||
       ScreenPending() || quit_ || exit_after_stop_)return;
    const auto target=serial_.BttDestination(); // Never derive Quick Save from a draft.
    if(target.empty()) {
        if(!GeneralLoadSaveScreen()) {
            Request(BringUpAction::ScreenLeft,"Quick Save needs a name",now);
            quick_name_pending_=ScreenPending();
        }
        if(GeneralLoadSaveScreen()) {
            ChooseLoadSaveAction(5,now);browser_focus_=LoadSaveSection::Name;
            screen_status_="Enter a Tune name and destination, then Enter/A to confirm";
        }
        return;
    }
    StartTuneSave(target,now);
}
void BringUpControls::EditSaveName(std::string_view text,bool backspace) {
    ControlTraceAction trace(*this,log_,"EditSaveName");
    trace.Request().Detail("text=%.*s backspace=%u",int(text.size()),text.data(),unsigned(backspace));
    if(!SaveNameFocused())return;
    if(!text_entry.active)BeginNameEdit(TextEntry::Source::Keyboard);
    if(!text_entry.active)return;
    if(backspace)text_entry.Backspace();else text_entry.Insert(text);
}
void BringUpControls::SaveNamedPattern(std::uint32_t now) {
    ControlTraceAction trace(*this,log_,"SaveNamedPattern");
    trace.Request().Detail("accepted-name-save");
    if(browser_action_==5){ConfirmTuneSave(now);return;}
    if(text_entry.active || quit_ || exit_after_stop_ || ScreenPending() || serial_.UserActionsBlocked() || !GeneralLoadSaveScreen() || !SaveNameFocused() || BrowserLoading() || BrowserConfirming())return;
    if((browser_action_!=7 && browser_action_!=5) || !LoadSaveEnabled()[browser_action_] || general_browser_.directory.empty() || !BroTracker::ValidDevelopmentStem(save_name_)) {
        screen_status_="Save unavailable: confirm a directory and enter a valid name";return;
    }
    serial_.CancelWavDirectory();wav_collecting_=false;
    const auto& directory=general_browser_.directory;
    const auto target=(directory=="/"?std::string{}:directory.substr(1)+"/")+save_name_+(browser_action_==5?".btt":".btp");
    if(serial_.WorkingTune().Ready()) {
        browser_saving_=editor_ && serial_.RequestBttSave(*editor_,target.c_str(),now,browser_action_==5,browser_action_==7);
        screen_status_=serial_.BttSaveResult().reason;
    }else {
        browser_saving_=serial_.RequestPatternSaveAs(target,now,BringUpSerial::LoadPath::SdRelative);
        screen_status_=browser_saving_?"Saving pattern...":"Pattern Save unavailable; synchronize first";
    }
}
void BringUpControls::OpenGeneralBrowser(std::uint32_t now) {
    browser_initialized_=true;
    if(browser_owner_==BrowserOwner::General) {
        const auto& view=file_browser_.View();
        if(general_browser_.choice.empty() && view.selected<view.names.size())general_browser_.choice=view.names[view.selected];
    }
    if(browser_owner_!=BrowserOwner::General)file_browser_.Reset(FileBrowser::Content::Files);
    ConfigureBrowserFilter();
    browser_owner_=BrowserOwner::General;
    const auto directory=general_browser_.directory.empty()?std::string("/BroTracker"):general_browser_.directory;
    general_browser_.root_fallback=directory=="/BroTracker";
    if(!serial_.FileBrowserAvailable()){screen_status_="File browser requires BROWSECAP firmware";return;}
    OpenBrowserDirectory(directory,now);
}
FileListView BringUpControls::BrowserList()const {
    if(replace_prompt_)return FileListView{};
    if(recovery_screen_) {FileListView view;view.names={serial_.AbandonedInstrumentVisit()?"Roll back abandoned Instrument visit":"Recover retained host work"};return view;}
    return file_browser_.View();
}
bool BringUpControls::FileListNavigationAvailable()const {
    if(text_entry.active || quit_ || exit_after_stop_ || (serial_.UserActionsBlocked() && !(serial_.BttMismatch() && !serial_.BttLoadInProgress() && load_save_screen_ && !wav_picker_)))return false;
    return (wav_picker_ || (load_save_screen_ && !recovery_screen_ && browser_focus_==LoadSaveSection::Browser && !BrowserLoading() && !browser_confirm_)) && !replace_prompt_ && !file_browser_.Loading();
}
void BringUpControls::NavigateFileList(std::int64_t steps) {
    ControlTraceAction trace(*this,log_,"NavigateFileList");
    trace.Request().Detail("steps=%lld",(long long)steps);
    if(!FileListNavigationAvailable() || !steps)return;
    const auto previous=file_browser_.View().selected;
    if(browser_owner_==BrowserOwner::General)general_browser_.choice.clear();
    file_browser_.Move(steps);
    if(file_browser_.View().selected!=previous)audition_feedback_.clear();
}
void BringUpControls::ClickFileList(int x,int y,bool confirm,std::uint32_t now) {
    ControlTraceAction trace(*this,log_,"ClickFileList");
    trace.Request().Detail("x=%d y=%d confirm=%u",x,y,unsigned(confirm));
    if(text_entry.active || TuneSaveConfirming())return;
    if(GeneralLoadSaveScreen() && !BrowserLoading() && !browser_confirm_) {
        if(LoadSaveActionsBounds().Contains(x,y)) {
            browser_focus_=LoadSaveSection::Actions;
            const unsigned action=(y-kLoadSaveActionTop)/kLoadSaveActionStep;
            if(x>=kLoadSaveActionLeft && x<kLoadSaveActionLeft+kLoadSaveActionWidth &&
               y>=kLoadSaveActionTop && action<8 && (y-kLoadSaveActionTop)%kLoadSaveActionStep<kLoadSaveActionHeight) {
                ChooseLoadSaveAction(action,now);if(confirm)Request(BringUpAction::BrowserConfirm,"Action double-click",now);
            }
            return;
        }
        if(SaveNameVisible() && LoadSaveNameBounds().Contains(x,y)) {
            browser_focus_=LoadSaveSection::Name;
            if(browser_action_!=5)BeginNameEdit(TextEntry::Source::Mouse);
            else if(confirm)ConfirmTuneSave(now);
            return;
        }
        if(LoadSaveFilterBounds().Contains(x,y)) {browser_focus_=LoadSaveSection::Filter;if(!confirm)ToggleShowAllFiles();return;}
        if(LoadSaveBrowserBounds().Contains(x,y))browser_focus_=LoadSaveSection::Browser;
    }
    if(!FileListNavigationAvailable())return;
    const auto area=wav_picker_?SampleBrowserListArea(file_browser_.Directory()):FileBrowserListArea(file_browser_.Directory(),LoadSaveBrowserBounds());
    const auto entry=area.EntryAt(file_browser_.View(),x,y);
    if(!entry)return;
    if(*entry!=file_browser_.View().selected)audition_feedback_.clear();
    if(browser_owner_==BrowserOwner::General)general_browser_.choice.clear();
    if(!file_browser_.Highlight(*entry))return;
    if(confirm)Request(BringUpAction::BrowserConfirm,"File browser double-click",now);
}
std::string BringUpControls::BrowserText()const {
    if(recovery_screen_ && saved_recovery_screen_)return serial_.SavedRecoveryText();
    if(tune_save_confirm_)return std::string(tune_save_target_==serial_.BttDestination()?"Save Tune":"Save As")+
        "\n/"+tune_save_target_+"\n\nOK saves this Tune. Cancel keeps the draft.";
    if(replace_prompt_)return std::string(serial_.LiveEditSupported()?"Replace current Sample WAV?\nOld: ":"Replace saved Sample WAV?\nOld: ")+SavedInstrumentPath()+"\nNew: "+replacement_candidate_+(serial_.LiveEditSupported()?"\n\nEnter / A: prepare and apply\nEscape / B: keep current path":"\n\nEnter / A: stage replacement\nEscape / B: keep saved path");
    if(wav_picker_)return !audition_feedback_.empty()?audition_feedback_:
        serial_.WavAuditionError().empty()?file_browser_.Message():serial_.WavAuditionError();
    if(recovery_screen_ && serial_.AbandonedInstrumentVisit())
        return recovery_confirm_?"Confirm again to restore the Instrument visit's original bindings.":"Select the abandoned Instrument visit to review rollback.";
    if(recovery_screen_)return recovery_confirm_?"Confirm recovery: replace device RAM with retained host work? Confirm again, or Cancel to keep both unchanged.":"Host work retained. Select recovery to review before replacing device RAM. No pattern file is overwritten.";
    if(browser_saving_)return "Saving pattern; waiting for confirmed result...";
    if(browser_loading_)return serial_.PublicationStatus();
    if(browser_confirm_)return "Replace the current working session with "+selected_load_path_+"?\n\nConfirm: Load\nCancel: keep current work";
    if(browser_owner_==BrowserOwner::General && file_browser_.HasError())return file_browser_.Message();
    if(!screen_status_.empty() && screen_status_.find("Session saved")==std::string::npos)return screen_status_;
    switch(browser_action_) {
        case 0:case 2:case 3:return "Project operations are not implemented";
        case 1:return serial_.NewTuneAvailable()?"Create an empty tune and replace the current session":"New Tune requires NEWCAP firmware";
        case 5: {
            if(serial_.Connected() && !serial_.FileBrowserAvailable())return "Save unavailable: firmware lacks directory browsing capability";
            const auto* reason=serial_.CompleteTuneSaveBlocker();
            if(*reason)return std::string("Save unavailable: ")+reason;
            return "Type/Y: edit | Enter/A: confirm Save | Ctrl+S/X: current named Tune";
        }
        case 7:
            if(serial_.WorkingTune().Ready() && *serial_.NamedPatternSaveBlocker())return std::string("Save unavailable: ")+serial_.NamedPatternSaveBlocker();
            return "Enter/A: Edit | Ctrl+S/X: Save .btp";
        case 6:return file_browser_.Message();
        default:return file_browser_.Message();
    }

}
void BringUpControls::OpenSampleBrowser(std::uint32_t now) {
    ControlTraceAction trace(*this,log_,"OpenSampleBrowser");
    trace.Request().Detail("sample-browser-open");
    auto directory=sample_browser_.directory;
    if(directory.empty()) {
        const auto resource=SavedInstrumentPath();
        if(resource!="None" && BroTracker::InstrumentDefinitions::ValidResource(resource.c_str())) {
            directory="/"+resource;
            directory.erase(std::max<std::size_t>(1,directory.rfind('/')));
        }
    }
    sample_browser_.next_startup_root=0;
    if(directory.empty())directory=kSampleBrowserStartupRoots[sample_browser_.next_startup_root++];
    else {
        const auto root=std::find(kSampleBrowserStartupRoots.begin(),kSampleBrowserStartupRoots.end(),directory);
        if(root!=kSampleBrowserStartupRoots.end())sample_browser_.next_startup_root=root-kSampleBrowserStartupRoots.begin()+1;
    }
    if(browser_owner_==BrowserOwner::General) {
        const auto& view=file_browser_.View();
        if(general_browser_.choice.empty() && view.selected<view.names.size())general_browser_.choice=view.names[view.selected];
    }
    browser_owner_=BrowserOwner::Sample;
    wav_picker_=true;
    file_browser_.Reset();
    OpenBrowserDirectory(directory,now);
}
void BringUpControls::DisableBrowserStartupFallback() {
    if(browser_owner_==BrowserOwner::General)general_browser_.root_fallback=false;
    else if(browser_owner_==BrowserOwner::Sample)sample_browser_.next_startup_root=kSampleBrowserStartupRoots.size();
}
bool BringUpControls::TryBrowserStartupFallback(std::uint32_t now) {
    if(browser_owner_==BrowserOwner::General) {
        if(!general_browser_.root_fallback)return false;
        general_browser_.root_fallback=false;OpenBrowserDirectory("/",now);return true;
    }
    if(browser_owner_==BrowserOwner::Sample && sample_browser_.next_startup_root<kSampleBrowserStartupRoots.size()) {
        OpenBrowserDirectory(kSampleBrowserStartupRoots[sample_browser_.next_startup_root++],now);return true;
    }
    return false;
}
void BringUpControls::FailBrowserDirectory(BroTracker::WavDirectoryResult result) {
    DisableBrowserStartupFallback();wav_collecting_=false;file_browser_.Fail(result);
}
void BringUpControls::OpenBrowserDirectory(const std::string& path,std::uint32_t now) {
    ControlTraceAction trace(*this,log_,"OpenBrowserDirectory");
    trace.Request().Detail("path=%s",path.c_str());
    serial_.CancelWavDirectory();
    audition_feedback_.clear();
    const bool samples=browser_owner_==BrowserOwner::Sample;
    file_browser_.Begin(path,samples?serial_.WavDirectoryVersion():9);wav_collecting_=serial_.RequestWavDirectory(path,0,false,now,!samples);
    if(!wav_collecting_)FailBrowserDirectory(BroTracker::WavDirectoryResult::Busy);
}
void BringUpControls::LoadSelected(std::uint32_t now) {
    ControlTraceAction trace(*this,log_,"LoadSelected");
    trace.Request().Detail("load-selected");
    browser_confirm_=false;
    if(serial_.RequestPatternLoad(selected_load_path_,now,BringUpSerial::LoadPath::SdRelative)) {
        browser_loading_=true;screen_status_="Loading pattern; please wait";
    } else screen_status_="Pattern Load unavailable: STOP and synchronize first";
}
bool BringUpControls::InstrumentTypeEditable()const {
    return instrument_screen_ && (!serial_.LiveEditSupported() || serial_.InstrumentVisitReady()) && serial_.InstrumentCollectionKnown() && instrument_number_<=serial_.InstrumentCollectionLimit() &&
        (instrument_number_==serial_.InstrumentCollectionSize()+1 || (serial_.ReplaceSupported() && serial_.InspectedType(instrument_number_)) ||
            (instrument_number_<=99 && original_types_[instrument_number_-1]));
}
bool BringUpControls::HasLiveTypes()const {
    for(auto type:original_types_)if(type)return true;return false;
}
bool BringUpControls::LiveTypesSettled()const {
    if(live_type_inflight_ || live_type_failed_)return false;
    for(unsigned i=0;i<99;++i)if(original_types_[i] && (desired_types_[i]!=applied_types_[i] || desired_resources_[i]!=applied_resources_[i] || desired_channels_[i]!=applied_channels_[i] || desired_tuning_[i]!=applied_tuning_[i]))return false;
    return true;
}
bool BringUpControls::CaptureLiveDefinition() {
    if(!instrument_number_ || instrument_number_>serial_.InstrumentCollectionSize())return false;
    const auto slot=instrument_number_-1;
    if(original_types_[slot]) {
        if(applied_types_[slot]==1 && !applied_tuning_[slot].Valid()) {
            const auto tuning=serial_.InspectedSampleTuning(instrument_number_);
            if(tuning.Valid()) {
                applied_tuning_[slot]=tuning;
                if(desired_types_[slot]==1 && !desired_tuning_[slot].Valid())desired_tuning_[slot]=tuning;
                if(original_types_[slot]==1 && applied_resources_[slot]==original_resources_[slot] &&
                    !original_tuning_[slot].Valid())original_tuning_[slot]=tuning;
            }
        }
        return true;
    }
    const auto type=serial_.InspectedType(instrument_number_);
    const auto tuning=serial_.InspectedSampleTuning(instrument_number_);
    if(!type || (type==2 && serial_.MidiInstrumentChannelSupported() && !serial_.InspectedMidiChannel(instrument_number_)) ||
        (type==1 && serial_.SampleTuningSupported() && !tuning.Valid()))return false;
    if(!original_types_[slot]) {
        original_types_[slot]=desired_types_[slot]=applied_types_[slot]=serial_.InspectedType(instrument_number_);
        original_channels_[slot]=desired_channels_[slot]=applied_channels_[slot]=serial_.InspectedMidiChannel(instrument_number_);
        original_tuning_[slot]=desired_tuning_[slot]=applied_tuning_[slot]=tuning;
        const auto path=serial_.InstrumentResource();
        original_resources_[slot]=desired_resources_[slot]=applied_resources_[slot]=original_types_[slot]==1 && BroTracker::InstrumentDefinitions::ValidResource(path.c_str())?path:std::string{};
    }
    return true;
}
bool BringUpControls::StageLiveSample(const std::string& path,std::uint32_t now) {
    if(!serial_.LiveEditSupported() || !serial_.InstrumentVisitReady() || !CaptureLiveDefinition())return false;
    const auto slot=instrument_number_-1;
    desired_types_[slot]=1;desired_channels_[slot]=0;desired_resources_[slot]=path;live_type_failed_=false;
    if(serial_.SampleTuningSupported() && !desired_tuning_[slot].Valid())desired_tuning_[slot]=BroTracker::kDefaultSampleTuning;
    definition_draft_={};sample_path_.clear();draft_slot_=0;TickLiveTypes(now);return true;
}
void BringUpControls::TickLiveTypes(std::uint32_t now) {
    if(live_type_inflight_ && !serial_.InstrumentCommitPending()) {
        const bool success=serial_.InstrumentCommitSucceeded();
        const bool known_failure=(serial_.InstrumentCommitResult()<=7 || serial_.InstrumentCommitResult()==9);
        if(success) {
            applied_types_[live_type_slot_]=live_type_sent_;
            applied_resources_[live_type_slot_]=live_resource_sent_;
            const auto channel=serial_.InstrumentCommitMidiChannel();
            applied_channels_[live_type_slot_]=channel?channel:live_channel_sent_;
            applied_tuning_[live_type_slot_]=serial_.InstrumentCommitTuning();
            if(applied_tuning_[live_type_slot_].Valid() && desired_types_[live_type_slot_]==1 &&
                !desired_tuning_[live_type_slot_].Valid())
                desired_tuning_[live_type_slot_]=applied_tuning_[live_type_slot_];
            // A zero draft requested the device's default. Resolve it without
            // changing the visit baseline or a draft queued while in flight.
            if(channel && desired_types_[live_type_slot_]==2 && !desired_channels_[live_type_slot_])
                desired_channels_[live_type_slot_]=channel;
        }
        else if(!known_failure) {
            applied_types_[live_type_slot_]=0;
            if(!serial_.InstrumentCommitPreservesSource())applied_resources_[live_type_slot_].clear();
        }
        const auto slot=live_type_slot_;
        const bool outstanding=desired_types_[slot]!=applied_types_[slot] ||
            desired_resources_[slot]!=applied_resources_[slot] || desired_channels_[slot]!=applied_channels_[slot] ||
            desired_tuning_[slot]!=applied_tuning_[slot];
        // An explicit Escape can retry a rejected RESTORE. Never automatically
        // resubmit it each tick or release an unresolved rollback snapshot.
        live_type_failed_=!success && !serial_.InstrumentCommitCancelled() && outstanding;
        live_type_inflight_=false;
        if(!success && !serial_.InstrumentCommitCancelled()) {
            screen_status_=serial_.InstrumentCommitError()+(known_failure?"; previous binding retained, retry with Load or roll back":"; outcome unconfirmed, roll back to restore the retained snapshot");
            assignment_confirm_=false;
        } else if(success)screen_status_="Instrument applied in Teensy RAM; keep the visit or roll back to the original";
    }
    if(live_type_inflight_ || live_type_failed_ || serial_.InstrumentCommitPending())return;
    for(unsigned i=0;i<99;++i)if(original_types_[i] && (desired_types_[i]!=applied_types_[i] || desired_resources_[i]!=applied_resources_[i] || desired_channels_[i]!=applied_channels_[i] || desired_tuning_[i]!=applied_tuning_[i])) {
        const bool restore=assignment_rollback_ || (desired_types_[i]==original_types_[i] && desired_resources_[i]==original_resources_[i] && desired_channels_[i]==original_channels_[i] && desired_tuning_[i]==original_tuning_[i]);
        const bool tuning_only=!restore && desired_types_[i]==1 && applied_types_[i]==1 &&
            desired_resources_[i]==applied_resources_[i] && desired_tuning_[i]!=applied_tuning_[i];
        if(desired_types_[i]==1 && desired_resources_[i].empty() && !restore && !tuning_only) {
            screen_status_="Select a WAV with Load; the current playable binding is retained";return;
        }
        const auto tuning=tuning_only?desired_tuning_[i]:BroTracker::SampleTuning{};
        const bool accepted=serial_.LiveEditSupported()?serial_.ReplaceLiveDefinition(i+1,desired_types_[i],desired_resources_[i].c_str(),now,restore,desired_channels_[i],tuning):serial_.ReplaceLiveType(i+1,desired_types_[i],now);
        if(accepted) {
            live_type_slot_=i;live_type_sent_=desired_types_[i];live_channel_sent_=desired_channels_[i];live_resource_sent_=desired_resources_[i];live_type_inflight_=true;
            live_tuning_sent_=desired_tuning_[i];
            screen_status_=assignment_rollback_?"Restoring original definition and binding; waiting for device application":"Preparing/applying instrument in Teensy RAM";
        } else screen_status_=serial_.InstrumentCommitError();
        return;
    }
}
bool BringUpControls::InstrumentVisitModified()const {
    if(!instrument_screen_)return false;
    if(instrument_number_!=instrument_entry_.number)return true;
    if(draft_slot_==instrument_number_ &&
        ((definition_draft_.explicit_type && definition_draft_.type!=serial_.InspectedType(draft_slot_)) ||
         (!sample_path_.empty() && sample_path_!=SavedInstrumentPath())))return true;
    for(unsigned i=0;i<original_types_.size();++i) {
        if(!original_types_[i])continue;
        if(desired_types_[i]!=original_types_[i] || desired_resources_[i]!=original_resources_[i] ||
            applied_types_[i]!=original_types_[i] || applied_resources_[i]!=original_resources_[i] || desired_channels_[i]!=original_channels_[i] ||
            applied_channels_[i]!=original_channels_[i] || desired_tuning_[i]!=original_tuning_[i] ||
            applied_tuning_[i]!=original_tuning_[i])return true;
    }
    // A superseded write may still apply before its acknowledgement arrives.
    return live_type_inflight_ && (live_type_sent_!=original_types_[live_type_slot_] ||
        live_resource_sent_!=original_resources_[live_type_slot_] || live_channel_sent_!=original_channels_[live_type_slot_] ||
        live_tuning_sent_!=original_tuning_[live_type_slot_]);
}
bool BringUpControls::InstrumentDraftChanged()const {
    return draft_slot_==instrument_number_ && ((definition_draft_.explicit_type &&
        InstrumentDraftTypeCode()!=serial_.InspectedType(instrument_number_)) || !sample_path_.empty());
}
void BringUpControls::CloseInstrumentView() {
    instrument_screen_=false;
    sample_browser_.directory.clear();
}
void BringUpControls::FinishInstrumentVisit() {
    ControlTraceAction trace(*this,log_,"FinishInstrumentVisit");
    trace.Request().Detail("finish-visit");
    if(serial_.InstrumentVisitActive()) {
        serial_.EndInstrumentVisit();visit_closing_=true;screen_status_="Finishing Instrument visit; retaining sources until device acknowledgement";return;
    }
    visit_closing_=false;
    if(editor_)editor_->RestoreCursor(instrument_entry_.source);
    CloseInstrumentView();instrument_entry_pattern_.reset();
    definition_draft_={};sample_path_.clear();draft_slot_=0;
    live_assignment_=assignment_confirm_=assignment_rollback_=false;
    original_channels_.fill(0);desired_channels_.fill(0);applied_channels_.fill(0);
    original_tuning_.fill({});desired_tuning_.fill({});applied_tuning_.fill({});
    ReleaseInstrumentFineTune();
    original_types_.fill(0);desired_types_.fill(0);applied_types_.fill(0);
    live_type_inflight_=live_type_failed_=false;
    original_resources_.fill({});desired_resources_.fill({});applied_resources_.fill({});
    screen_status_.clear();
}
unsigned BringUpControls::InstrumentDraftTypeCode()const {
    if(instrument_number_ && instrument_number_<=99 && original_types_[instrument_number_-1])return desired_types_[instrument_number_-1];
    return instrument_number_==draft_slot_?definition_draft_.type:serial_.InspectedType(instrument_number_)?serial_.InspectedType(instrument_number_):1;
}
std::string BringUpControls::InstrumentDraftType()const {
    if(!InstrumentTypeEditable())return {};
    const auto type=InstrumentDraftTypeCode();return type==1?"Sample":type==2?"MIDI":"Sine Synth";
}
std::string BringUpControls::SavedInstrumentPath()const {
    if(instrument_number_ && instrument_number_<=99 && original_types_[instrument_number_-1])return applied_types_[instrument_number_-1]==1?applied_resources_[instrument_number_-1]:std::string{};
    return serial_.InspectedSample(instrument_number_)?serial_.InstrumentResource():std::string{};
}
std::string BringUpControls::InstrumentAssignedResource()const {
    if(!serial_.Connected())return "Unknown";
    if(instrument_number_ && instrument_number_<=99 && original_types_[instrument_number_-1]) {
        if(!applied_types_[instrument_number_-1])return "Unknown";
        const auto path=SavedInstrumentPath();
        return path.empty()?"None":path;
    }
    return serial_.InstrumentResource();
}
std::string_view BringUpControls::AcknowledgedSamplePath()const {
    if(!serial_.Connected() || !instrument_number_ || instrument_number_>99)return {};
    const auto slot=instrument_number_-1;
    if(original_types_[slot])return applied_resources_[slot];
    return serial_.AcknowledgedSamplePath(instrument_number_);
}
const std::string& BringUpControls::CacheInstrumentName(const std::string& resource) {
    if(resource!=cached_name_resource_) {
        cached_name_resource_=resource;
        cached_instrument_name_=BroTracker::InstrumentDefinitions::ValidResource(resource.c_str())?
            resource.substr(resource.find_last_of('/')+1):std::string{};
    }
    return cached_instrument_name_;
}
std::string BringUpControls::InstrumentLoadWarning()const {
    if(!serial_.InspectedSample(instrument_number_))return {};
    const auto status=serial_.InstrumentAvailabilityText();
    return status=="Prepared"?std::string{}:"Load warning: "+status+"; locate WAV with Load";
}
unsigned BringUpControls::InstrumentMidiChannel()const {
    if(!serial_.MidiInstrumentChannelSupported() || !instrument_number_ || instrument_number_>99)return 0;
    const auto idx=instrument_number_-1;
    if(original_types_[idx] && applied_types_[idx]!=2)return 0;
    return applied_channels_[idx]?applied_channels_[idx]:serial_.InspectedMidiChannel(instrument_number_);
}
BroTracker::SampleTuning BringUpControls::InstrumentSampleTuning()const {
    if(!serial_.SampleTuningSupported() || InstrumentDraftTypeCode()!=1 || !instrument_number_ || instrument_number_>99)return {};
    const auto slot=instrument_number_-1;
    return original_types_[slot] && applied_tuning_[slot].Valid()?
        applied_tuning_[slot]:serial_.InspectedSampleTuning(instrument_number_);
}
bool BringUpControls::InstrumentSampleTuningEditable()const {
    if(!instrument_screen_ || !serial_.InstrumentVisitReady() || !serial_.SampleTuningSupported() ||
        !instrument_number_ || instrument_number_>99 || InstrumentDraftTypeCode()!=1)return false;
    const auto slot=instrument_number_-1;
    return original_types_[slot]?applied_types_[slot]==1:serial_.InspectedSample(instrument_number_);
}
void BringUpControls::ReleaseInstrumentFineTune(BringUpAction action) {
    if(action==BringUpAction::None || action==fine_tune_held_)fine_tune_held_=BringUpAction::None;
}
void BringUpControls::StepSampleTuning(BringUpAction action,std::uint32_t now) {
    ControlTraceAction trace(*this,log_,"StepSampleTuning");
    trace.Request().Detail("action=%u",unsigned(action));
    if(!CaptureLiveDefinition()) {
        screen_status_="Waiting for confirmed Sample tuning";
        return;
    }
    auto& tuning=desired_tuning_[instrument_number_-1];
    if(!tuning.Valid())return;
    auto& value=instrument_field_==RootNoteField?tuning.root:tuning.cents;
    const unsigned minimum=instrument_field_==RootNoteField?kPatternNoteMinimum:0;
    const unsigned maximum=instrument_field_==RootNoteField?unsigned(kPatternNoteMaximum):BroTracker::kSampleFineTuneMaximum;
    const auto next=action==BringUpAction::InstrumentIncrease?std::min(maximum,value+1):value>minimum?value-1:minimum;
    if(next==value)return;
    value=next;
    live_type_failed_=false;TickLiveTypes(now);
}
bool BringUpControls::InstrumentMidiChannelEditable()const {
    return instrument_screen_ && serial_.InstrumentVisitReady() && InstrumentDraftTypeCode()==2 && InstrumentMidiChannel();
}
bool BringUpControls::InstrumentLoadAvailable()const {
    const bool sample=InstrumentTypeEditable()?InstrumentDraftType()=="Sample":serial_.InspectedSample(instrument_number_) && serial_.RelinkSupported();
    return instrument_screen_ && (serial_.MidiRecoveryStopped() || serial_.InstrumentVisitReady()) && (!serial_.LiveEditSupported() || !serial_.InstrumentCommitPending()) && !wav_picker_ && !definition_return_ && sample && serial_.WavPickerAvailable() &&
        !serial_.UserActionsBlocked() && !serial_.FilePending() && !serial_.TransportPending() && !serial_.PublicationBusy();
}
void BringUpControls::Request(BringUpAction action, const char* source, std::uint32_t now) {
    ControlTraceAction trace(*this,log_,"Request");
    trace.Request().Detail("action=%s(%u) source=%s",TraceActionName(action),unsigned(action),source?source:"none");
    if(tune_save_confirm_) {
        if(action==BringUpAction::BrowserConfirm)ResolveTuneSave(tune_save_ok_,now);
        else if(action==BringUpAction::BrowserCancel || action==BringUpAction::BrowserBack)ResolveTuneSave(false,now);
        else if(action==BringUpAction::Exit){ResolveTuneSave(false,now);}
        else return;
        if(action!=BringUpAction::Exit)return;
    }
    if(text_entry.active){if(action==BringUpAction::Exit)text_entry.Cancel();else return;}
    if(load_save_screen_ && browser_loading_ && action==BringUpAction::BrowserCancel){serial_.CancelBttLoad();browser_loading_=serial_.BttLoadInProgress();screen_status_=serial_.PatternLoadStatus();return;}
    if (action == BringUpAction::None || quit_) return;
    if(action==BringUpAction::Exit && (wav_picker_ || load_save_screen_)) {serial_.CancelWavDirectory();wav_collecting_=false;}
    if(action==BringUpAction::Exit)serial_.CancelWavAudition();
    if(instrument_screen_ && !wav_picker_ && (action==BringUpAction::BrowserCancel || action==BringUpAction::BrowserBack))action=BringUpAction::InstrumentCancel;
    if(action==BringUpAction::InstrumentCancel && !exit_after_stop_ && InstrumentCancellationAvailable()) {
        if(visit_closing_)return;
        serial_.CancelLiveDefinition();
        if(live_assignment_ || HasLiveTypes()) {
            assignment_confirm_=false;assignment_rollback_=true;
            for(unsigned i=0;i<99;++i)if(original_types_[i]){desired_types_[i]=original_types_[i];desired_resources_[i]=original_resources_[i];desired_channels_[i]=original_channels_[i];desired_tuning_[i]=original_tuning_[i];}
            live_type_failed_=false;
            definition_draft_={};sample_path_.clear();draft_slot_=0;
            screen_status_="Restoring original assignment; waiting for device application";
            if(live_assignment_ && editor_ && editor_->RestoreInstrumentAt(instrument_entry_.source,instrument_entry_.original))serial_.SyncEditor(*editor_,now);
            return;
        }
        if(serial_.InstrumentVisitActive()){FinishInstrumentVisit();return;}
        definition_return_=replacement_return_=replace_prompt_=false;definition_draft_={};sample_path_.clear();draft_slot_=0;
        if(ScreenPending())serial_.CancelQueuedScreenSave();screen_phase_=ScreenPhase::Idle;CloseInstrumentView();
        if(editor_)editor_->RestoreCursor(instrument_entry_.source);
        instrument_entry_pattern_.reset();
        screen_status_="Instrument cancelled; cell unchanged";return;
    }
    if(action==BringUpAction::Exit) {
        screen_phase_=ScreenPhase::Idle;
        if(!exit_after_stop_) {exit_after_stop_=true;stop_pending_=restart_pending_=false;serial_.BeginExit(now);}
        quit_=serial_.ExitReady();return;
    }
    if(exit_after_stop_)return;
    // Report setup failures even before editor synchronization has completed.
    // A playing engine must still be pausable after a conflicting reconnect.
    if(serial_.Connected() && !serial_.AudioTransportReady() &&
        (action==BringUpAction::Start || (action==BringUpAction::PatternToggle &&
        (!serial_.SupportsPatternTransport() || !serial_.Playing())))) {
        Log(serial_.AudioReadinessStatus());return;
    }
    if(serial_.Connected() && !serial_.MidiDelayReady() &&
        (action==BringUpAction::Start || (action==BringUpAction::PatternToggle &&
        (!serial_.SupportsPatternTransport() || !serial_.Playing())))) {
        Log(serial_.MidiDelayStatus());return;
    }
    if(load_save_screen_ && action==BringUpAction::ScreenLeft)action=BringUpAction::BrowserBack;
    if(serial_.BttMismatch() && !serial_.SavedRecoveryAvailable() && !serial_.AbandonedInstrumentVisit() && action==BringUpAction::ScreenLeft && !load_save_screen_ && serial_.MidiRecoveryStopped()) {
        // Do not save an old host draft onto a different device document. Keep
        // the prior durable checkpoint; explicit file confirmation is still required.
        recovery_screen_=false;load_save_screen_=true;browser_initialized_=browser_confirm_=false;show_all_files_=false;
        browser_focus_=LoadSaveSection::Actions;screen_status_="Device/host mismatch: prior host draft and checkpoint retained; explicit Load replaces only after validation";return;
    }
    const bool recovery_available=serial_.RecoveryMenuAvailable();
    // Instrument owns Left for browsing; explicit recovery is entered from Pattern.
    if(action==BringUpAction::ScreenLeft && recovery_available && !load_save_screen_ && !instrument_screen_) {
        saved_recovery_screen_=serial_.SavedRecoveryAvailable();
        if(saved_recovery_screen_ && !serial_.BeginSavedRecovery(now))return;
        recovery_screen_=load_save_screen_=true;recovery_confirm_=false;return;
    }
    if(recovery_screen_ && saved_recovery_screen_) {
        if(action==BringUpAction::BrowserConfirm) {
            if(serial_.ConfirmSavedRecovery(now))saved_recovery_screen_=recovery_screen_=load_save_screen_=false;
        }else if(action==BringUpAction::BrowserCancel || action==BringUpAction::BrowserBack || action==BringUpAction::ScreenRight) {
            serial_.CancelSavedRecovery();
            saved_recovery_screen_=recovery_screen_=load_save_screen_=false;
        }
        return;
    }
    if(recovery_screen_) {
        if(action==BringUpAction::BrowserCancel || action==BringUpAction::BrowserBack || action==BringUpAction::ScreenRight) {
            if(recovery_confirm_ && (action==BringUpAction::BrowserCancel || action==BringUpAction::BrowserBack))recovery_confirm_=false;
            else recovery_screen_=load_save_screen_=false;
        } else if(action==BringUpAction::BrowserConfirm && recovery_available) {
            if(!recovery_confirm_)recovery_confirm_=true;
            else if(serial_.RecoverRetainedWork(now))recovery_screen_=load_save_screen_=false;
        }
        if(action!=BringUpAction::ResetStop)return;
    }
    if(wav_picker_ && replace_prompt_) {
        if(action==BringUpAction::BrowserCancel || action==BringUpAction::BrowserBack || action==BringUpAction::ScreenLeft || action==BringUpAction::ScreenRight) {
            serial_.CancelWavAudition();
            replace_prompt_=wav_picker_=false;replacement_candidate_.clear();sample_path_.clear();definition_draft_.sample=nullptr;
            screen_status_="Replacement declined; saved WAV path retained";return;
        }
        if(action==BringUpAction::BrowserConfirm && !serial_.UserActionsBlocked()) {
            serial_.CancelWavAudition();
            if(StageLiveSample(replacement_candidate_,now)){replace_prompt_=wav_picker_=false;return;}
            sample_path_=replacement_candidate_;definition_draft_.sample=sample_path_.c_str();definition_draft_.explicit_type=true;draft_slot_=instrument_number_;
            replace_prompt_=wav_picker_=false;screen_status_="Replacement staged; confirm return to prepare before replacing";return;
        }
        if(action!=BringUpAction::ResetStop)return;
    }
    if(wav_picker_) {
        if(action==BringUpAction::BrowserCancel || action==BringUpAction::BrowserBack || action==BringUpAction::ScreenRight || action==BringUpAction::ScreenLeft) {
            serial_.CancelWavAudition();serial_.CancelWavDirectory();wav_collecting_=false;
            wav_picker_=false;screen_status_="WAV selection cancelled; previous draft retained";return;
        }
        if(action==BringUpAction::BrowserAudition) {
            std::string path;
            if(!replace_prompt_ && file_browser_.Select(path)==2) {
                if(serial_.RequestWavAudition(path))audition_feedback_.clear();
                else audition_feedback_=serial_.LiveWavAuditionSupported()?"Audition unavailable while device is busy":
                    "Audition requires confirmed STOP and audition-capable firmware";
            }
            return;
        }
        if(!serial_.UserActionsBlocked() && !file_browser_.Loading()) {
            if(action==BringUpAction::BrowserUp)NavigateFileList(-1);
            if(action==BringUpAction::BrowserDown)NavigateFileList(1);
            if(action==BringUpAction::BrowserConfirm) {
                std::string path;const auto selection=file_browser_.Select(path);
                if(selection==1){DisableBrowserStartupFallback();OpenBrowserDirectory(path,now);}
                if(selection==2) {
                    serial_.CancelWavAudition();serial_.CancelWavDirectory();wav_collecting_=false;
                    const auto saved=SavedInstrumentPath();
                    if(!saved.empty() && saved!=path) {replacement_candidate_=path;replace_prompt_=true;screen_status_="Confirm Sample WAV replacement";return;}
                    if(StageLiveSample(path,now)){wav_picker_=false;return;}
                    sample_path_=path;definition_draft_.sample=sample_path_.c_str();definition_draft_.explicit_type=true;draft_slot_=instrument_number_;
                    wav_picker_=false;screen_status_="WAV selected; confirm return to prepare and define, or cancel";
                }
            }
        }
        if(action!=BringUpAction::ResetStop)return;
    }
    const bool instrument_transport=action==BringUpAction::PatternToggle && InstrumentTransportAvailable();
    if(instrument_screen_ && !instrument_transport) {
        if((assignment_confirm_ || assignment_rollback_ || visit_closing_) && action!=BringUpAction::ResetStop)return;
        if(action==BringUpAction::InstrumentPreviousField || action==BringUpAction::InstrumentNextField) {
            if(!definition_return_) {
                ReleaseInstrumentFineTune();
                std::array<unsigned,5> fields{0,0,0,0,0};
                unsigned count=1;
                if(InstrumentSampleTuningEditable()){fields[count++]=RootNoteField;fields[count++]=FineTuneField;}
                if(InstrumentLoadAvailable())fields[count++]=1;
                else if(InstrumentMidiChannelEditable())fields[count++]=3;
                fields[count++]=2;
                const auto end=fields.begin()+count;
                const auto it=std::find(fields.begin(),end,instrument_field_);
                const unsigned index=it==end?0:unsigned(it-fields.begin());
                instrument_field_=fields[(index+(action==BringUpAction::InstrumentNextField?1:count-1))%count];
            }
            return;
        }
        if(action==BringUpAction::InstrumentActivate) {
            if(InstrumentFocus()==1)action=BringUpAction::BrowserConfirm;
            else return;
        }
        if(action==BringUpAction::InstrumentIncrease || action==BringUpAction::InstrumentDecrease) {
            if(serial_.UserActionsBlocked() || !editor_ || editor_->Locked()) {
                screen_status_="Type draft unavailable: synchronize/recover first";return;
            }
            if(InstrumentFocus()==2) {
                if(definition_return_ || !serial_.LivePatternEditingAvailable() || !serial_.InstrumentCollectionKnown()) {
                    screen_status_="Slot selection unavailable: connect and synchronize live Pattern editing";return;
                }
                if(InstrumentDraftChanged()) {screen_status_="Slot selection blocked: Type/WAV draft retained; cancel or finish it first";return;}
                if(!LiveTypesSettled()) {screen_status_="Slot selection waits for the live Type acknowledgement";return;}
                const auto count=std::min(99u,serial_.InstrumentCollectionSize());
                if(!count) {screen_status_="No defined instrument slots available";return;}
                const auto next=action==BringUpAction::InstrumentIncrease?std::min(count,instrument_number_+1):std::min(count,instrument_number_>1?instrument_number_-1:1);
                if(next==instrument_number_)return;
                instrument_number_=next;
                definition_draft_={};sample_path_.clear();draft_slot_=0;
                serial_.InspectInstrument(instrument_number_);
                screen_status_="Browsing instrument slots; keep to assign";return;
            }
            if(instrument_field_==3) {
                if(!InstrumentMidiChannelEditable() || !CaptureLiveDefinition())return;
                const auto slot=instrument_number_-1;
                const auto current=desired_channels_[slot]?desired_channels_[slot]:InstrumentMidiChannel();
                const auto next=action==BringUpAction::InstrumentIncrease?std::min(16u,current+1):std::max(1u,current-1);
                if(next==current)return;
                desired_channels_[slot]=next;live_type_failed_=false;TickLiveTypes(now);return;
            }
            if(instrument_field_>=RootNoteField) {
                if(!InstrumentSampleTuningEditable())return;
                if(instrument_field_==FineTuneField) {
                    fine_tune_held_=action;fine_tune_started_=fine_tune_last_=now;fine_tune_repeated_=false;
                }
                StepSampleTuning(action,now);
                return;
            }
            if(InstrumentFocus()!=0 || !InstrumentTypeEditable() || definition_return_)return;
            const auto type=InstrumentDraftTypeCode();
            const auto next=action==BringUpAction::InstrumentIncrease?type%3+1:(type+1)%3+1;
            const auto slot=instrument_number_-1;
            if(serial_.LiveEditSupported() && instrument_number_<=serial_.InstrumentCollectionSize() && CaptureLiveDefinition()) {
                desired_types_[slot]=next;
                desired_channels_[slot]=next==2?original_channels_[slot]:0;
                desired_tuning_[slot]=next==1?original_tuning_[slot]:BroTracker::SampleTuning{};
                desired_resources_[slot]=next==1 && original_types_[slot]==1?original_resources_[slot]:std::string{};
                if(live_type_inflight_)serial_.CancelLiveDefinition();
                live_type_failed_=false;definition_draft_={};draft_slot_=0;sample_path_.clear();TickLiveTypes(now);return;
            }
            if(serial_.LiveTypeSupported() && instrument_number_<=serial_.InstrumentCollectionSize() &&
                (type==2 || type==3) && (next==2 || next==3) && !InstrumentDraftChanged()) {
                if(!original_types_[slot])original_types_[slot]=applied_types_[slot]=serial_.InspectedType(instrument_number_);
                desired_types_[slot]=next;
                definition_draft_={};draft_slot_=0;sample_path_.clear();
                TickLiveTypes(now);return;
            }
            if(original_types_[slot]) {screen_status_="Sample conversion is outside live MIDI/Synth editing; roll back to restore the visit";return;}
            draft_slot_=instrument_number_;definition_draft_.type=next;
            definition_draft_.explicit_type=true;definition_draft_.sample=definition_draft_.type==1 && !sample_path_.empty()?sample_path_.c_str():nullptr;
            screen_status_=serial_.MidiRecoveryStopped()?"Type draft changed; confirm return or cancel":"Type draft changed locally; STOP before applying, or roll back to discard";return;
        }

        if(action==BringUpAction::BrowserConfirm) {
            if(InstrumentLoadAvailable() && !serial_.PatternListBusy()) {
                OpenSampleBrowser(now);screen_status_="Sample Load";
            } else if(serial_.LiveEditSupported() && !serial_.InstrumentVisitReady()) {
                screen_status_="Load WAV is waiting for the live Instrument visit";
            } else if(serial_.TransportPending()) {
                screen_status_="Load WAV is waiting for transport acknowledgement";
            } else screen_status_=!serial_.MidiRecoveryStopped() && !serial_.LiveEditSupported()
                ?"WAV Load requires STOP; local Type draft retained":"Sample Load unavailable; check Type and pending work";
            return;
        }
        if(definition_return_ && action!=BringUpAction::ResetStop)return;

        if(action==BringUpAction::ScreenDown) {
            const auto limit=serial_.InstrumentCollectionLimit();
            BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Instrument confirm",
                "slot=%u count=%u limit=%u focus=%d draft_type=%u saved_type=%u blocked=%u file=%u publication=%u transport=%u editor=%u locked=%u",
                instrument_number_,serial_.InstrumentCollectionSize(),limit,InstrumentFocus(),InstrumentDraftTypeCode(),
                serial_.InspectedType(instrument_number_),unsigned(serial_.UserActionsBlocked()),unsigned(serial_.FilePending()),
                unsigned(serial_.PublicationBusy()),unsigned(serial_.TransportPending()),unsigned(editor_!=nullptr),unsigned(editor_ && editor_->Locked()));
            if(!limit || instrument_number_>limit) {
                screen_status_=!limit?"Return unavailable: waiting for instrument collection; cancel is available":"Return unavailable: select a numbered slot or cancel";
                return;
            }

            if(serial_.UserActionsBlocked() || serial_.FilePending() || serial_.PublicationBusy() || serial_.TransportPending() ||
                !editor_ || editor_->Locked()) {
                screen_status_="Return unavailable: synchronize/recover before instrument assignment";return;
            }
            const bool existing=!serial_.InstrumentCollectionSupported() || instrument_number_<=serial_.InstrumentCollectionSize();
            const auto type=InstrumentDraftTypeCode();
            const auto path=!sample_path_.empty()?sample_path_:type==1 && serial_.InspectedSample(instrument_number_)?SavedInstrumentPath():std::string{};
            const bool changed=draft_slot_==instrument_number_ && ((definition_draft_.explicit_type && type!=serial_.InspectedType(instrument_number_)) || !sample_path_.empty());
            const auto* pattern=editor_->Draft();
            const auto source=instrument_entry_.source;
            const bool assignment_unchanged=pattern && source.row<pattern->active_rows && source.channel<pattern->active_channels &&
                instrument_number_==instrument_entry_.number && pattern->cells[source.row][source.channel].instrument==instrument_entry_.original;
            // Keeping the resolved entry slot preserves its raw reference, including 0xff.
            const bool assign_browsed=existing && instrument_number_!=instrument_entry_.number && !live_assignment_;
            if(live_assignment_ || HasLiveTypes() || assign_browsed) {
                if(HasLiveTypes() && desired_types_[instrument_number_-1]==1 && desired_resources_[instrument_number_-1].empty()) {
                    screen_status_="Choose a WAV with Load before confirming, or roll back to discard";return;
                }
                if(changed) {screen_status_="Type/WAV draft is not applied; discard it or cancel before returning";return;}
                if(assign_browsed) {
                    if(!serial_.LivePatternEditingAvailable() ||
                        !editor_->AssignInstrumentAt(instrument_entry_.source,instrument_number_-1)) {
                        screen_status_="Slot assignment blocked; synchronize first";return;
                    }
                    live_assignment_=true;
                }
                assignment_confirm_=true;serial_.SyncEditor(*editor_,now);
                screen_status_="Keeping live assignment; waiting for device application";return;
            }
            if(existing && !changed && assignment_unchanged) {
                FinishInstrumentVisit();return;
            }
            if(!serial_.MidiRecoveryStopped()) {
                screen_status_="Pending instrument or assignment change requires STOP; draft retained, roll back to discard";return;
            }
            BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Instrument confirm",
                "branch=%s type=%u explicit=%u path=%u",existing?(changed?"replace":"assign"):"define-or-assign",type,
                unsigned(definition_draft_.explicit_type),unsigned(!path.empty()));
            if(existing && changed && type==1 && path.empty()) {screen_status_="No sample selected; use Load WAV before confirming";return;}
            if(existing && changed) {
                const bool accepted=serial_.ReplaceSupported()?serial_.ReplaceInstrument(instrument_number_,type,type==1?path.c_str():nullptr,now):
                    type==1 && serial_.RelinkInstrument(instrument_number_,path.c_str(),now);
                if(accepted) {definition_return_=replacement_return_=true;screen_status_="Preparing instrument update on Teensy...";}
                else screen_status_=serial_.InstrumentCommitError();return;
            }
            if(!existing && !(type==1 && path.empty())) {
                definition_draft_.sample=type==1?sample_path_.c_str():nullptr;
                if(!definition_draft_.Qualifies()){screen_status_="Choose a Type before confirming";return;}
                if(serial_.CommitInstrument(type,definition_draft_.sample,now)){definition_return_=true;screen_status_="Committing definition on Teensy...";}
                else screen_status_=serial_.InstrumentCommitError();return;
            }
            if(!editor_->AssignInstrumentAt(instrument_entry_.source,instrument_number_-1)) {screen_status_="Assignment blocked; cancel or synchronize";return;}
            serial_.SyncEditor(*editor_,now);
            CloseInstrumentView();screen_status_.clear();
        }
        if(action!=BringUpAction::ResetStop)return;
    }
    if(serial_.UserActionsBlocked() && !(action==BringUpAction::ResetStop && serial_.StopAvailable()) &&
       !(load_save_screen_ && serial_.BttMismatch() && action>=BringUpAction::BrowserUp))return;
    if(load_save_screen_ && (browser_loading_ || browser_saving_) && action!=BringUpAction::ResetStop)return;
    if(load_save_screen_ && action>=BringUpAction::BrowserUp) {
        if(action==BringUpAction::BrowserFocus){CycleBrowserFocus();return;}
        if(action==BringUpAction::BrowserCancel || action==BringUpAction::BrowserBack) {
            if(browser_confirm_){browser_confirm_=false;screen_status_.clear();}
            else if(action==BringUpAction::BrowserBack && browser_focus_!=LoadSaveSection::Actions){browser_focus_=LoadSaveSection::Actions;}
            else {serial_.CancelWavDirectory();wav_collecting_=false;load_save_screen_=false;screen_status_.clear();}
            return;
        }
        if(browser_confirm_) {if(action==BringUpAction::BrowserConfirm)LoadSelected(now);return;}
        if(browser_focus_==LoadSaveSection::Filter) {
            if(action==BringUpAction::BrowserConfirm)ToggleShowAllFiles();
            return;
        }
        if(browser_focus_==LoadSaveSection::Actions) {
            if(action==BringUpAction::BrowserUp || action==BringUpAction::BrowserDown) {
                ChooseLoadSaveAction(action==BringUpAction::BrowserUp?browser_action_?browser_action_-1:0:std::min(7u,browser_action_+1),now);screen_status_.clear();
            }
            if(action!=BringUpAction::BrowserConfirm)return;
            if(!LoadSaveEnabled()[browser_action_]){screen_status_.clear();return;}
            if(browser_action_==1) {
                serial_.CancelWavDirectory();wav_collecting_=false;
                browser_loading_=serial_.RequestNewTune(now);save_name_.clear();
                screen_status_=browser_loading_?"Creating and saving new tune...":"New Tune unavailable: wait for synchronization";
                return;
            }
            browser_focus_=SaveNameVisible()?LoadSaveSection::Name:LoadSaveSection::Browser;screen_status_.clear();return;
        }
        if(action==BringUpAction::BrowserUp || action==BringUpAction::BrowserDown){screen_status_.clear();NavigateFileList(action==BringUpAction::BrowserUp?-1:1);return;}
        if(action!=BringUpAction::BrowserConfirm)return;
        if(SaveNameFocused()) {if(browser_action_==5)ConfirmTuneSave(now);else BeginNameEdit(TextEntry::Source::Keyboard);return;}
        std::string path;const auto selection=file_browser_.Select(path);
        if(selection==1){general_browser_.choice.clear();DisableBrowserStartupFallback();screen_status_.clear();OpenBrowserDirectory(path,now);return;}
        if(selection!=2)return;
        const auto slash=path.rfind('/');const auto filename=slash==path.npos?path:path.substr(slash+1);
        if(!LoadSaveEnabled()[browser_action_])return;
        if(browser_action_==5){screen_status_="Return to Name; Enter/A confirms this name and destination";return;}
        if(browser_action_==7){screen_status_="Tab to Name; confirm a name, then Ctrl+S or controller X to save";return;}
        if(browser_action_==4 && !BroTracker::BttFilename(filename) && !BroTracker::BttWorkLoadPath(path)){screen_status_="Select a native BTT tune";return;}
        if(browser_action_==6 && !BroTracker::ValidPatternTarget(path)) {
            screen_status_="Select a supported .btp or .btdev file";return;
        }
        serial_.CancelWavDirectory();wav_collecting_=false;
        selected_load_path_=path;
        if(confirm_load_replace_)browser_confirm_=true;else LoadSelected(now);
        return;
    }
    if(action>=BringUpAction::BrowserUp || action==BringUpAction::ScreenDown)return;
    if(action==BringUpAction::ScreenRight) {
        if(!ScreenPending()) {serial_.CancelWavDirectory();wav_collecting_=false;browser_confirm_=false;load_save_screen_=false;screen_status_="";}
        return;
    }
    if(action==BringUpAction::ScreenUp && PatternCellsBlocked()) return;
    if(action==BringUpAction::ScreenLeft || action==BringUpAction::ScreenUp) {
        if(PatternInputBlocked())return;
        instrument_destination_=action==BringUpAction::ScreenUp;
        if(instrument_destination_) {
            instrument_entry_=editor_?CaptureInstrumentEntry(*editor_,serial_.InstrumentCollectionSupported()):InstrumentEntry{};
            if(!instrument_entry_) {screen_status_=instrument_entry_.reason;return;}
            if(!serial_.Playing() && !serial_.LiveEditSupported() && !serial_.SessionSnapshotAvailable()) {screen_status_="Instrument unavailable: update session-snapshot firmware";return;}
        } // One transition, regardless of repeated input.
        if(serial_.FilePending() || serial_.PublicationBusy() || serial_.TransportPending()) {
            screen_status_="Load / Save unavailable: wait for current operation";return;
        }
        instrument_entry_pattern_.reset();
        live_assignment_=assignment_confirm_=assignment_rollback_=false;
        original_channels_.fill(0);desired_channels_.fill(0);applied_channels_.fill(0);
        original_tuning_.fill({});desired_tuning_.fill({});applied_tuning_.fill({});
        original_types_.fill(0);desired_types_.fill(0);applied_types_.fill(0);live_type_inflight_=live_type_failed_=false;
        if(instrument_destination_ && (serial_.Playing() || serial_.LiveEditSupported())) {
            // Capture before exposing the screen. No SD request or transport command:
            // the retained editor owns undo, and this copy is only the entry baseline.
            instrument_entry_pattern_=*editor_->Draft();
            instrument_number_=instrument_entry_.number;instrument_field_=0;
            definition_draft_={};sample_path_.clear();draft_slot_=0;
            definition_return_=replacement_return_=replace_prompt_=false;
            instrument_screen_=true;
            if(serial_.LiveEditSupported())serial_.BeginInstrumentVisit(now);
            screen_status_=serial_.LiveEditSupported()?"Entry captured in BTX RAM | Live slot, Type and WAV editing":serial_.LiveTypeSupported()?"Entry captured in BTX RAM | Live slot and MIDI/Synth Type editing":
                "Entry captured in BTX RAM | Live slot editing; live Type requires LIVETYPECAP firmware";
            return;
        }
        browser_initialized_=browser_confirm_=false;browser_focus_=LoadSaveSection::Actions;browser_saving_=false;save_name_.clear();show_all_files_=false;
        screen_started_=now;
        if(serial_.Playing() || serial_.Paused() || serial_.Done()) {
            if(!serial_.Stop()) {screen_status_="Screen entry: STOP unavailable";return;}
            screen_phase_=ScreenPhase::Stop;screen_status_="Screen entry: waiting for STOP acknowledgement";
        } else if(serial_.MidiRecoveryStopped()) {
            if(serial_.RequestFile(BringUpSerial::FileAction::Session,now,true,instrument_destination_?&instrument_entry_.source:nullptr)) {
                screen_phase_=ScreenPhase::Save;screen_status_="Screen entry: saving session";
            } else screen_status_="Screen entry: session save unavailable";
        } else screen_status_="Screen entry: stopped state unconfirmed";
        return;
    }
    if(PatternInputBlocked() && action!=BringUpAction::ResetStop && !instrument_transport)return;
    if (action == BringUpAction::PatternToggle) {
        if (!serial_.SupportsPatternTransport()) action = BringUpAction::Start;
        else {
            if (stop_pending_ || exit_after_stop_ || serial_.TransportPending()) return;
            if (serial_.Paused()) { if (serial_.Continue()) Log("CONTINUE queued"); else Log(serial_.Status()); }
            else if (serial_.Playing()) { if (serial_.Pause()) Log("PAUSE queued"); }
            else { if (serial_.Start()) Log("START from pattern zero queued"); else Log(serial_.Status()); }
            return;
        }
    }
    const bool active = serial_.Connected() && (!serial_.Finished() || serial_.PublicationBusy());
    const bool exit = action == BringUpAction::Exit || (action == BringUpAction::StopExit && !active);
    const char* verb = exit ? "EXIT" : action == BringUpAction::Start ? (active ? "RESTART" : "START") : "STOP";
    BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Controls","%s requested by %s",verb,source);
    if (exit) exit_after_stop_ = true;
    if (stop_pending_ || (exit_after_stop_ && !exit)) { Log("action suppressed: shutdown/STOP pending"); return; }
    if (action == BringUpAction::Start) {
        if (!serial_.Connected()) Log("START ignored: waiting for Teensy handshake");
        else if (serial_.StartPending()) Log("START/RESTART suppressed: START pending");
        else if (serial_.Start()) {
            restart_pending_ = active;
            Log(active ? "RESTART queued via START" : "START queued");
        }
        else Log(serial_.Status());
        return;
    }
    if (!active && !(action == BringUpAction::ResetStop && serial_.Connected())) {
        quit_ = exit_after_stop_;
        Log(quit_ ? "EXIT: no STOP necessary" : "STOP: already ready/stopped/finished; staying");
    } else if (serial_.Stop()) {
        stop_pending_ = true;
        stop_started_ = now;
        Log(exit_after_stop_ ? "STOP queued; EXIT after acknowledgement" : "STOP queued; remain in application");
    }
}
void BringUpControls::Tick(std::uint32_t now) {
    ControlTraceState trace(*this,"automatic tick/result");
    serial_.Tick(now);
    const bool handoff=HoldingPatternBrowse() && serial_.TunePatternHandoffPending();
    if(!serial_.Playing() || serial_.TransportPending() || PatternInputBlocked() ||
       (!handoff && (!serial_.TuneEditorOwnsActivation() || serial_.UserActionsBlocked())))
        EndPatternNavigation();
    // Keep the cadence through handoff. NavigatePattern still admits only
    // verified edits and targets, and missed repeats carry no work forward.
    if(held_pattern_navigation_!=PatternNavigation::None && pattern_repeat_.Due(now))
        (void)NavigatePattern(held_pattern_navigation_,now);
    if(serial_.TakeInstrumentVisitBootLost() && instrument_screen_) {
        wav_picker_=wav_collecting_=replace_prompt_=definition_return_=replacement_return_=false;
        replacement_candidate_.clear();
        FinishInstrumentVisit();
        screen_status_=serial_.InstrumentVisitError();
    }
    if(fine_tune_held_!=BringUpAction::None) {
        if(instrument_field_!=FineTuneField || !InstrumentSampleTuningEditable() || serial_.UserActionsBlocked() ||
            !editor_ || editor_->Locked() || assignment_confirm_ || assignment_rollback_ || visit_closing_ || wav_picker_)ReleaseInstrumentFineTune();
        else if(now-fine_tune_last_>=EditorRepeatTiming::Interval(now-fine_tune_started_,fine_tune_repeated_)) {
            fine_tune_last_=now;fine_tune_repeated_=true;
            StepSampleTuning(fine_tune_held_,now);
        }
    }
    if(visit_closing_ && !serial_.InstrumentVisitActive())FinishInstrumentVisit();
    if(instrument_screen_ && !serial_.InstrumentVisitError().empty())screen_status_=serial_.InstrumentVisitError();
    if(HasLiveTypes() && !visit_closing_)TickLiveTypes(now);
    if((assignment_confirm_ || assignment_rollback_) && !visit_closing_ && editor_) {
        if(live_assignment_ && assignment_rollback_ && !editor_->RestoreInstrumentAt(instrument_entry_.source,instrument_entry_.original))
            screen_status_="Rollback pending: synchronize/recover before restoring the original assignment";
        else {
            serial_.SyncEditor(*editor_,now);
            if(LiveTypesSettled() && (!live_assignment_ || (editor_->Draft() && serial_.WorkingPatternApplied(*editor_->Draft()))))FinishInstrumentVisit();
            else if(LiveTypesSettled())screen_status_=std::string(assignment_rollback_?"Rollback pending: ":"Assignment confirmation pending: ")+serial_.WorkingPatternStatus();
        }
    }
    if(instrument_screen_)serial_.InspectInstrument(instrument_number_);
    if(instrument_screen_ && instrument_field_==1 && !wav_picker_ &&
       !serial_.TransportPending() && !InstrumentLoadAvailable())instrument_field_=0;
    if(instrument_screen_ && serial_.UserActionsBlocked())
        screen_status_="Return unavailable: synchronize/recover before instrument assignment";
    if(definition_return_ && !serial_.InstrumentCommitPending()) {
        definition_return_=false;
        if(!serial_.InstrumentCommitSucceeded()) {screen_status_=serial_.InstrumentCommitError();replacement_return_=false;}
        else if(replacement_return_) {replacement_return_=false;CloseInstrumentView();if(editor_)editor_->RestoreCursor(instrument_entry_.source);sample_path_.clear();definition_draft_={};draft_slot_=0;screen_status_="Instrument updated; Pattern references unchanged";}
        else if(editor_ && editor_->AssignInstrumentAt(instrument_entry_.source,instrument_number_-1)) {serial_.SyncEditor(*editor_,now);CloseInstrumentView();definition_draft_={};draft_slot_=0;screen_status_.clear();}
        else screen_status_="Definition committed; assignment blocked. Retry return or cancel";
    }
    if(exit_after_stop_ && serial_.ExitReady()) {quit_=true;return;}
    if(ScreenPending()) {
        if(serial_.UserActionsBlocked(screen_phase_==ScreenPhase::Save)) {
            screen_phase_=ScreenPhase::Idle;screen_status_="Screen entry cancelled: device unavailable or synchronizing";
        } else if(screen_phase_==ScreenPhase::Stop) {
            if(serial_.Stopped() && serial_.MidiRecoveryStopped()) {
                if(serial_.RequestFile(BringUpSerial::FileAction::Session,now,true,instrument_destination_?&instrument_entry_.source:nullptr)) {
                    screen_phase_=ScreenPhase::Save;screen_status_="Screen entry: saving session";
                } else {screen_phase_=ScreenPhase::Idle;screen_status_="Screen entry: session save unavailable";}
            } else if(now-screen_started_>=12500) {
                screen_phase_=ScreenPhase::Idle;screen_status_="Screen entry: STOP unconfirmed";
            }
        } else if(!serial_.FilePending()) {
            // A refused checkpoint must not lock the owner out of browsing a
            // saved Tune. Device Load/Save guards still own every storage write.
            const bool saved=serial_.SessionSaveSucceeded() && serial_.MidiRecoveryStopped();
            const bool browse=serial_.SessionSaveRecoveryRequired() && serial_.MidiRecoveryStopped();
            load_save_screen_=(saved || browse) && !instrument_destination_;
            instrument_screen_=saved && instrument_destination_;
            if(instrument_screen_) {instrument_field_=0;replacement_return_=false;instrument_number_=instrument_entry_.number;definition_draft_={};sample_path_.clear();draft_slot_=0;definition_return_=false;}
            screen_phase_=ScreenPhase::Idle;
            screen_status_=instrument_screen_?"Session saved | Instrument":load_save_screen_?
                (saved?"Session saved | Load / Save":"Session NOT saved: recovery required | Load / Save"):
                "Screen entry: session save failed; current work retained";
        }
    }
    if(quick_name_pending_ && !ScreenPending()) {
        quick_name_pending_=false;
        if(GeneralLoadSaveScreen()){ChooseLoadSaveAction(5,now);browser_focus_=LoadSaveSection::Name;screen_status_="Enter a Tune name and destination, then Enter/A to confirm";}
    }
    if(tune_saving_) {
        screen_status_=serial_.BttSaveResult().reason;
        if(!serial_.BttSaveInProgress()) {
            tune_saving_=browser_saving_=false;
            const auto& result=serial_.BttSaveResult();
            if(result.state==BringUpSerial::BttSaveState::Saved && result.file_saved) {
                browser_action_=5;InitializeTuneSaveName();ConfigureBrowserFilter();
                const auto slash=result.target.rfind('/');
                general_browser_.directory=slash==result.target.npos?"/":"/"+result.target.substr(0,slash);
                general_browser_.choice=slash==result.target.npos?result.target:result.target.substr(slash+1);
                if(GeneralLoadSaveScreen()) {
                    browser_focus_=LoadSaveSection::Browser;browser_initialized_=true;
                    OpenBrowserDirectory(general_browser_.directory,now);
                }else browser_initialized_=false; // Apply selection when the browser next opens.
            }
        }
    }
    if((wav_picker_ || load_save_screen_) && wav_collecting_ && !serial_.PatternListBusy()) {
        if(!serial_.PatternListReady()) {
            if(serial_.WavDirectoryError()!=BroTracker::WavDirectoryResult::Missing || !TryBrowserStartupFallback(now)) {
                FailBrowserDirectory(serial_.WavDirectoryError());
            }
        }
        else {
            // The successful initial page is the first progressive batch, even
            // when empty. Never probe/reopen it or apply startup policy later.
            DisableBrowserStartupFallback();
            const auto& page=serial_.WavDirectoryPage();
            const bool opening=file_browser_.Loading();
            if(!file_browser_.Accept(page))FailBrowserDirectory(BroTracker::WavDirectoryResult::ReadError);
            else {
                if(opening) {
                    if(browser_owner_==BrowserOwner::Sample)sample_browser_.directory=file_browser_.Directory();
                    else if(browser_owner_==BrowserOwner::General)general_browser_.directory=file_browser_.Directory();
                    file_browser_.SetRows(browser_owner_==BrowserOwner::Sample?SampleBrowserListArea(file_browser_.Directory()).rows:FileBrowserListArea(file_browser_.Directory(),LoadSaveBrowserBounds()).rows);
                }
                if(browser_owner_==BrowserOwner::General && !general_browser_.choice.empty()) {
                    const auto& names=file_browser_.View().names;
                    const auto found=std::find(names.begin(),names.end(),general_browser_.choice);
                    if(found!=names.end()){file_browser_.Highlight(unsigned(found-names.begin()));general_browser_.choice.clear();}
                }
                if(page.done)wav_collecting_=false;
                else if(!serial_.RequestWavDirectory(page.directory,page.next,false,now,browser_owner_==BrowserOwner::General)) FailBrowserDirectory(BroTracker::WavDirectoryResult::Busy);
            }
        }
    }
    if(load_save_screen_ && !recovery_screen_) {
        if(wav_picker_) {}
        else if(browser_saving_) {
            if(serial_.WorkingTune().Ready()) {
                screen_status_=serial_.BttSaveResult().reason;
                if(!serial_.BttSaveInProgress()) {
                    browser_saving_=false;
                    const auto& result=serial_.BttSaveResult();
                    if(result.state==BringUpSerial::BttSaveState::Saved && (browser_action_==7 || result.session_persisted))load_save_screen_=false;
                }
            }else if(!serial_.FilePending()) {
                browser_saving_=false;
                if(serial_.PatternSaveSucceeded()) {load_save_screen_=false;screen_status_=std::string("Pattern saved: ")+serial_.PatternSource();}
                else screen_status_="Pattern Save failed/uncertain; working pattern retained; see device status";
            }
        } else if(browser_loading_) {
            const auto result=serial_.PatternLoadResult();
            if(result==BringUpSerial::PatternLoadState::Succeeded) {
                browser_loading_=false;load_save_screen_=false;screen_status_=serial_.PatternLoadStatus();
            } else if(result==BringUpSerial::PatternLoadState::Failed) {
                browser_loading_=false;screen_status_=serial_.PatternLoadStatus();
            }
        } else if(!browser_initialized_)OpenGeneralBrowser(now);
    }
    if (!stop_pending_) return;
    if (serial_.Stopped()) {
        Log(exit_after_stop_ ? "STOP acknowledged; EXIT" : "STOP acknowledged; transport stopped");
        stop_pending_ = false;
        quit_ = exit_after_stop_;
    } else if (!serial_.Connected() || (exit_after_stop_ && now - stop_started_ >= 12500)) {
        Log(exit_after_stop_ ? "STOP unconfirmed (disconnect/timeout); EXIT" : "STOP unconfirmed; remaining in application");
        stop_pending_ = false;
        quit_ = exit_after_stop_;
    }
}

void BringUpControls::ObserveEditor(LocalPatternEditor& editor) {
    editor_=&editor;
    if(!serial_.Playing()) {
        EndPatternNavigation();
        pattern_browse_.reset();
        editor_->FollowPlaybackPage();
        return;
    }
    if(!serial_.TuneEditorOwnsActivation() || serial_.UserActionsBlocked()) {
        if(!HoldingPatternBrowse() || !serial_.TunePatternHandoffPending()) EndPatternNavigation();
        return;
    }
    if(!pattern_browse_) return;
    const auto current=serial_.PatternTarget().Activation();
    if(current && (current->boot!=pattern_browse_->origin.boot ||
                   current->context!=pattern_browse_->origin.context)) {
        pattern_browse_.reset();
        if(!HoldingPatternBrowse()) EndPatternNavigation();
        return;
    }
    const auto* state=serial_.PatternTarget().State();
    if(!state) return;
    const auto request=serial_.PatternTarget().Request();
    using Phase=BroTracker::TargetPhase;
    const bool settled_without_target=request.request==pattern_browse_->request &&
        (request.phase==Phase::Rejected || request.phase==Phase::Stale ||
         request.phase==Phase::Canceled || request.phase==Phase::Busy ||
         request.phase==Phase::Malformed || request.phase==Phase::Identity ||
         request.phase==Phase::Timeout || request.phase==Phase::NotOpen);
    if(!settled_without_target) return;
    pattern_browse_.reset();
    if(state->pending && current) {
        PatternBrowse accepted;
        if(serial_.ReadTuneTarget(state->pending_pattern,accepted.snapshot.pattern)) {
            accepted.page={state->pending_pattern,state->entry};
            accepted.origin=*current;
            accepted.request=state->pending;
            accepted.snapshot.version=2;
            accepted.snapshot.tempo_hundredths=serial_.WorkingTune().Bpm();
            accepted.snapshot.transfer_id=state->pending;
            pattern_browse_=std::move(accepted);
        }
    }
    if(!pattern_browse_) editor_->FollowPlaybackPage();
}

PatternPage BringUpControls::DisplayedPatternPage() const {
    if(pattern_browse_) return pattern_browse_->page;
    const auto owned=serial_.OwnedTunePattern();
    return {owned?owned:serial_.BttPatternId(),editor_?editor_->PageStart():0};
}

bool BringUpControls::NavigatePattern(PatternNavigation action,std::uint32_t now) {
    if(action==PatternNavigation::None || !editor_ || !editor_->Ready() || PatternInputBlocked() ||
       serial_.UserActionsBlocked()) return false;
    const bool page=action==PatternNavigation::PreviousPage || action==PatternNavigation::NextPage;
    const bool forward=action==PatternNavigation::NextPage || action==PatternNavigation::NextPattern;
    if(!serial_.Playing()) return !pattern_browse_ && !page && editor_->SelectPage(forward);
    if(!serial_.TuneEditorOwnsActivation() || !serial_.WorkingTune().Ready()) return false;

    auto displayed=DisplayedPatternPage();
    const auto* state=serial_.PatternTarget().State();
    const bool page_of_pending=page && state && state->pending;
    if(page_of_pending && !pattern_browse_) displayed={state->pending_pattern,state->entry};
    const auto& tune=serial_.WorkingTune();
    const auto rows=[&](std::uint32_t id) {
        btt::Pattern p;
        return tune.ReadPattern(id,p)==btt::Result::Ok?unsigned(p.rows):0;
    };
    std::optional<PatternPage> next;
    if(!page) {
        next=AdjacentPatternPage(tune.PatternList(),displayed,forward,rows);
    } else if(rows(displayed.pattern)==64 && displayed.first_row==(forward?0u:32u)) {
        next=PatternPage{displayed.pattern,forward?32u:0u};
    }
    if(!next) return false;
    if(!pattern_browse_ && !page_of_pending && next->pattern==serial_.OwnedTunePattern()) {
        if(!editor_->BrowsePlayingPage(next->first_row)) return false;
        temporary_playback_page_=page;
        return true;
    }

    serial_.SyncEditor(*editor_,now);
    const auto origin=serial_.PatternTarget().Activation();
    if(!origin) return false;
    PatternBrowse browse;
    if(!serial_.PrepareTunePatternTarget(next->pattern,next->first_row,*editor_,now,&browse.snapshot.pattern))
        return false;
    browse.page=*next;
    browse.origin=*origin;
    browse.request=serial_.PatternTarget().Request().request;
    browse.snapshot.version=2;
    browse.snapshot.transfer_id=browse.request;
    browse.snapshot.tempo_hundredths=tune.Bpm();
    pattern_browse_=std::move(browse);
    return true;
}

void BringUpControls::BeginPatternNavigation(PatternNavigation action,std::uint32_t now) {
    EndPatternNavigation();
    if(NavigatePattern(action,now) && serial_.Playing()) {
        held_pattern_navigation_=action;
        pattern_repeat_.Begin(now);
    }
}

void BringUpControls::EndPatternNavigation() noexcept {
    held_pattern_navigation_=PatternNavigation::None;
    if(temporary_playback_page_ && editor_) editor_->FollowPlaybackPage();
    temporary_playback_page_=false;
}

void BringUpControls::DescribePattern(HostPanelInformation& panel) const {
    panel.tune_title_state=serial_.TuneTitleStatus();
    const auto& tune=serial_.WorkingTune();
    if(!tune.Ready()) return;
    const auto& patterns=tune.PatternList();
    const auto displayed=std::find(patterns.begin(),patterns.end(),DisplayedPatternPage().pattern);
    if(displayed!=patterns.end()) {
        panel.btt_pattern_id=static_cast<unsigned>(displayed-patterns.begin()+1);
        panel.btt_displayed_pattern=*displayed;
    }
    panel.btt_tempo_hundredths=tune.Bpm();
    unsigned digits=1;
    for(auto count=patterns.size();count>=10;count/=10) ++digits;
    panel.btt_pattern_digits=std::max(2u,digits);
    panel.browsed_pattern=BrowsedPattern();
    if(pattern_browse_) panel.browsed_page=pattern_browse_->page.first_row;
}
