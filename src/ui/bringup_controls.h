#pragma once
#include "bringup_serial.h"
#include "file_list.h"
#include "text_entry.h"
#include "wav_browser.h"
#include "instrument_navigation.h"
#include "pattern_navigation.h"
#include "navigation_repeat.h"
#include <array>
struct HostPanelInformation;
// Temporary host test controls; no engine or final-protocol responsibilities.
enum class BringUpAction { None, Start, Stop, StopExit, Exit, PatternToggle, ResetStop, ScreenLeft, ScreenRight, ScreenUp, ScreenDown, BrowserUp, BrowserDown, BrowserAudition, BrowserConfirm, BrowserCancel, BrowserBack, BrowserFocus, InstrumentCancel, InstrumentSample, InstrumentMidi, InstrumentSynth, InstrumentTypeNext, InstrumentPreviousField, InstrumentNextField, InstrumentIncrease, InstrumentDecrease, InstrumentActivate };
class BringUpControls {
public:
    BringUpControls(BringUpSerial& serial, FILE* log) : serial_(serial), log_(log) {}
    void Request(BringUpAction action, const char* source, std::uint32_t now);
    bool FileListNavigationAvailable()const;
    void NavigateFileList(std::int64_t steps);
    void ClickFileList(int x,int y,bool confirm,std::uint32_t now);
    void ObserveEditor(LocalPatternEditor& editor);
    bool NavigatePattern(PatternNavigation action,std::uint32_t now);
    void BeginPatternNavigation(PatternNavigation action,std::uint32_t now);
    void EndPatternNavigation() noexcept;
    PatternPage DisplayedPatternPage() const;
    void DescribePattern(HostPanelInformation& panel) const;
    bool PatternCellsBlocked() const { return pattern_browse_.has_value(); }
    const BroTracker::DevicePatternSnapshot* BrowsedPattern() const {
        return pattern_browse_ ? &pattern_browse_->snapshot : nullptr;
    }
    bool InstrumentCancellationAvailable()const{return (instrument_screen_ && !wav_picker_) || (ScreenPending() && instrument_destination_);}
    bool InstrumentScreen()const{return instrument_screen_;}
    bool InstrumentTransportAvailable()const {
        return instrument_screen_ && !wav_picker_ && !ScreenPending() &&
            !assignment_confirm_ && !assignment_rollback_ && !visit_closing_ && !definition_return_ &&
            serial_.Connected() && !serial_.UserActionsBlocked();
    }
    const BroTracker::RealtimePattern* InstrumentEntryPattern()const{return instrument_entry_pattern_?&*instrument_entry_pattern_:nullptr;}
    bool InstrumentVisitModified()const;
    unsigned OriginalInstrumentNumber()const{return instrument_entry_.number;}
    unsigned InstrumentDraftTypeCode()const;
    std::string InstrumentDraftType()const;
    bool InstrumentTypeEditable()const;
    unsigned InstrumentField()const{return instrument_field_;}
    unsigned InstrumentMidiChannel()const;
    bool InstrumentMidiChannelEditable()const;
    static constexpr unsigned RootNoteField=4,FineTuneField=5;
    BroTracker::SampleTuning InstrumentSampleTuning()const;
    bool InstrumentSampleTuningEditable()const;
    int InstrumentFocus()const{
        if(instrument_field_>=RootNoteField)return InstrumentSampleTuningEditable()?int(instrument_field_):-1;
        return instrument_field_==3?(InstrumentMidiChannelEditable()?3:-1):instrument_field_==2?2:InstrumentTypeEditable()?int(instrument_field_):serial_.InspectedSample(instrument_number_)?1:-1;
    }
    void ReleaseInstrumentFineTune(BringUpAction action=BringUpAction::None);
    bool ReplacementConfirming()const{return replace_prompt_;}
    std::string InstrumentLoadWarning()const;
    std::string SavedInstrumentPath()const;
    std::string InstrumentAssignedResource()const;
    std::string_view AcknowledgedSamplePath()const;
    const std::string& CacheInstrumentName(const std::string& resource);
    unsigned InstrumentNumber()const{return instrument_number_;}
    void Tick(std::uint32_t now);
    void SetConfirmLoadReplace(bool value){confirm_load_replace_=value;}
    std::string WavDirectory()const{return file_browser_.Directory();}
    unsigned LoadSaveAction()const{return browser_action_;}
    bool SaveNameVisible()const{return browser_action_==3 || browser_action_==5 || browser_action_==7;}
    bool SaveNameFocused()const{return browser_focus_==LoadSaveSection::Name;}
    LoadSaveSection LoadSaveFocus()const{return browser_focus_;}
    bool GeneralLoadSaveScreen()const{return load_save_screen_ && !recovery_screen_;}
    const std::string& SaveName()const{return browser_action_==5?tune_save_name_:save_name_;}
    std::array<bool,8> LoadSaveEnabled()const;
    void ChooseLoadSaveAction(unsigned action,std::uint32_t now);
    void CycleBrowserFocus(bool reverse=false);
    bool ShowAllFiles()const{return show_all_files_;}
    void ToggleShowAllFiles();
    TextEntry text_entry;
    void ActivateTextKey(const TextEntry::Key& key);
    void BeginNameEdit(TextEntry::Source source);
    void SaveNamedPattern(std::uint32_t now);
    void QuickSave(std::uint32_t now);
    void ConfirmTuneSave(std::uint32_t now);
    void ResolveTuneSave(bool ok,std::uint32_t now);
    bool TuneSaveConfirming()const{return tune_save_confirm_;}
    const std::string& TuneSaveTarget()const{return tune_save_target_;}
    bool TuneSaveOkSelected()const{return tune_save_ok_;}
    void SelectTuneSaveOk(bool ok){tune_save_ok_=ok;}
    void EditSaveName(std::string_view text,bool backspace=false);

    std::string BrowserDisplayDirectory()const{return file_browser_.DisplayDirectory();}
    bool WavPicker()const{return wav_picker_;}
    bool InstrumentLoadAvailable()const;
    std::string InstrumentDraftResource()const{
        if(instrument_number_ && instrument_number_<=99 && original_types_[instrument_number_-1] && desired_types_[instrument_number_-1]==1 && desired_resources_[instrument_number_-1]!=applied_resources_[instrument_number_-1])return desired_resources_[instrument_number_-1];
        return instrument_number_==draft_slot_ && definition_draft_.type==1?sample_path_:std::string{};
    }
    bool BrowserInputAvailable()const{return (wav_picker_ || InstrumentLoadAvailable() || load_save_screen_) && (!browser_loading_ || serial_.BttLoadInProgress()) && !browser_saving_;}
    bool RecoveryScreen()const{return recovery_screen_;}
    bool BrowserConfirming()const{return browser_confirm_ || recovery_confirm_ || tune_save_confirm_;}
    bool BrowserLoading()const{return browser_loading_ || browser_saving_;}
    std::string BrowserText()const;
    FileListView BrowserList()const;
    bool LoadSaveScreen() const {return load_save_screen_ || wav_picker_;}
    bool ScreenPending() const {return screen_phase_!=ScreenPhase::Idle;}
    bool PatternInputBlocked() const {return exit_after_stop_ || ScreenPending() || load_save_screen_ || instrument_screen_;}
    const char* ScreenStatus() const {return screen_status_.c_str();}
    const std::string& ExitStatus()const{return serial_.ExitStatus();}
    bool Quit() const { return quit_; }
    bool StopPending() const { return stop_pending_; }
    bool Exiting() const { return exit_after_stop_; }
    bool RestartPending() const { return restart_pending_; }
    std::string TraceSnapshot()const;
    std::string TraceInputContext()const;
    bool TraceTransition(const char* cause);
private:
    std::string trace_state_;
    void Log(const char* message);
    void FinishInstrumentVisit();
    void CloseInstrumentView();
    bool InstrumentDraftChanged()const;
    bool HasLiveTypes()const;
    bool LiveTypesSettled()const;
    void TickLiveTypes(std::uint32_t now);
    bool CaptureLiveDefinition();
    bool StageLiveSample(const std::string& path,std::uint32_t now);
    void OpenSampleBrowser(std::uint32_t now);
    void OpenBrowserDirectory(const std::string& path,std::uint32_t now);
    FileBrowser file_browser_;bool wav_collecting_=false;
    void OpenGeneralBrowser(std::uint32_t now);
    std::string selected_load_path_,save_name_;
    std::string tune_save_name_,tune_save_target_;
    bool tune_name_initialized_=false,tune_save_confirm_=false,tune_save_ok_=false;
    bool tune_saving_=false,quick_name_pending_=false;
    std::string& EditableSaveName(){return browser_action_==5?tune_save_name_:save_name_;}
    void InitializeTuneSaveName();
    void StartTuneSave(const std::string& target,std::uint32_t now);
    enum class BrowserOwner { None, General, Sample };
    BrowserOwner browser_owner_=BrowserOwner::None;
    struct GeneralBrowserContext {std::string directory,choice;bool root_fallback=false;} general_browser_;
    struct SampleBrowserContext {std::string directory;std::size_t next_startup_root=0;} sample_browser_;
    void DisableBrowserStartupFallback();
    void FailBrowserDirectory(BroTracker::WavDirectoryResult result);
    bool TryBrowserStartupFallback(std::uint32_t now);
    LoadSaveSection browser_focus_=LoadSaveSection::Actions;
    bool show_all_files_=false;
    void ConfigureBrowserFilter();
    void LoadSelected(std::uint32_t now);
    bool confirm_load_replace_=true,browser_confirm_=false,browser_loading_=false,browser_initialized_=false;
    bool recovery_screen_=false,recovery_confirm_=false,saved_recovery_screen_=false;
    bool browser_saving_=false;
    unsigned browser_action_=4;

    enum class ScreenPhase { Idle, Stop, Save };
    ScreenPhase screen_phase_=ScreenPhase::Idle;
    LocalPatternEditor* editor_=nullptr;
    struct PatternBrowse {
        PatternPage page;
        BroTracker::PatternActivation origin;
        std::uint32_t request=0;
        BroTracker::DevicePatternSnapshot snapshot;
    };
    std::optional<PatternBrowse> pattern_browse_;
    PatternNavigation held_pattern_navigation_=PatternNavigation::None;
    bool HoldingPatternBrowse() const noexcept {
        return held_pattern_navigation_==PatternNavigation::PreviousPattern ||
            held_pattern_navigation_==PatternNavigation::NextPattern;
    }
    bool temporary_playback_page_=false;
    NavigationRepeatClock pattern_repeat_;
    InstrumentEntry instrument_entry_{};
    // Host-only entry copy. Editor history stays in LocalPatternEditor.
    std::optional<BroTracker::RealtimePattern> instrument_entry_pattern_;
    bool live_assignment_=false,assignment_confirm_=false,assignment_rollback_=false;
    // MIDI/Synth definitions have no Sample resource. First-touch originals,
    // latest desired values, and acknowledged values stay separate for rollback.
    std::array<unsigned,99> original_channels_{},desired_channels_{},applied_channels_{};
    std::array<BroTracker::SampleTuning,99> original_tuning_{},desired_tuning_{},applied_tuning_{};
    BringUpAction fine_tune_held_=BringUpAction::None;
    std::uint32_t fine_tune_started_=0,fine_tune_last_=0;
    bool fine_tune_repeated_=false;
    void StepSampleTuning(BringUpAction action,std::uint32_t now);
    unsigned live_channel_sent_=0;
    BroTracker::SampleTuning live_tuning_sent_{};
    std::array<unsigned,99> original_types_{},desired_types_{},applied_types_{};
    std::array<std::string,99> original_resources_{},desired_resources_{},applied_resources_{};
    std::string live_resource_sent_;
    std::string cached_name_resource_,cached_instrument_name_;
    bool visit_closing_=false;
    bool live_type_inflight_=false,live_type_failed_=false;
    unsigned live_type_slot_=0,live_type_sent_=0;
    bool instrument_destination_=false,instrument_screen_=false;
    unsigned instrument_number_=1,draft_slot_=0;BroTracker::InstrumentDefinitionDraft definition_draft_{};bool definition_return_=false;
    unsigned instrument_field_=0;bool replacement_return_=false,replace_prompt_=false;std::string replacement_candidate_;
    bool wav_picker_=false;std::string sample_path_;
    bool load_save_screen_=false;
    std::string screen_status_;
    std::string audition_feedback_;
    std::uint32_t screen_started_=0;
    BringUpSerial& serial_;
    FILE* log_;
    bool quit_ = false, stop_pending_ = false, exit_after_stop_ = false, restart_pending_ = false;
    std::uint32_t stop_started_ = 0;
};
