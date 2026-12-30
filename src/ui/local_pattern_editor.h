#pragma once
#include <string>
#include "host_logging.h"
#include "bringup/instrument_definition.h"
#include "live_playback_view.h"
#include "pattern_edit_history.h"
#include "pattern_grid.h"
#include "bringup/host_pattern_publication.h"

enum class EditField { Note, Instrument };
using LocalNoteOffTiming = BroTracker::NoteOffTiming; // Compatibility name, core metadata only.
enum class EditorAction { None, Up, Down, Left, Right, NextChannel, PreviousChannel, Increment,
    Decrement, NoteOff, Clear, Restore, SetValue, Undo, Redo, PreviousBeat, NextBeat, AssignInstrument, CancelInstrumentSelection, PreviousPage, NextPage };

inline const char* TraceEditorActionName(EditorAction action) {
    switch(action){
    case EditorAction::PreviousPage:return "PreviousPage";
    case EditorAction::NextPage:return "NextPage";
    case EditorAction::None:return "None";
    case EditorAction::Up:return "Up";
    case EditorAction::Down:return "Down";
    case EditorAction::Left:return "Left";
    case EditorAction::Right:return "Right";
    case EditorAction::NextChannel:return "NextChannel";
    case EditorAction::PreviousChannel:return "PreviousChannel";
    case EditorAction::Increment:return "Increment";
    case EditorAction::Decrement:return "Decrement";
    case EditorAction::NoteOff:return "NoteOff";
    case EditorAction::Clear:return "Clear";
    case EditorAction::Restore:return "Restore";
    case EditorAction::SetValue:return "SetValue";
    case EditorAction::Undo:return "Undo";
    case EditorAction::Redo:return "Redo";
    case EditorAction::PreviousBeat:return "PreviousBeat";
    case EditorAction::NextBeat:return "NextBeat";
    case EditorAction::AssignInstrument:return "AssignInstrument";
    case EditorAction::CancelInstrumentSelection:return "CancelInstrumentSelection";
    }return "unknown";
}
struct EditCursor { unsigned row = 0, channel = 0; EditField field = EditField::Note; bool header=false; };
constexpr unsigned kEditableInstrumentMaximum = 98; // Displayed 99; wire IDs remain unrestricted.

// Host-only, fixed-capacity connection-scoped draft. No transport or publication.
// Sync accepts only the shared parser's complete, validated snapshot. Subsequent
// telemetry/snapshots cannot overwrite edits. Disconnect disables editing and retains
// bounded history privately until recovery; current protocol has no context identity,
// so reconnect conservatively invalidates history even for identical contents.
class LocalPatternEditor
{
public:
    void Sync(const std::optional<LivePlaybackView>& live) noexcept
    {
        if (!live) { ClearCaptured(); FollowPlaybackPage(); instrument_cycle_empty_=false; ready_=false; locked_=false; playing_=false; ChangePage(0); baseline_={}; draft_={}; return; }
        if (ready_) { ObservePlayback(live); return; }
        const auto display = ResolvePatternDisplay(live);
        if (!display.device_pattern) return;
        if (!display.device_pattern->transfer_id || !display.device_pattern->tempo_hundredths) return;
        for (unsigned r = 0; r < display.rows; ++r)
            for (unsigned c = 0; c < display.channels; ++c)
            {
                const auto note = display.device_pattern->pattern.cells[r][c].note;
                if (!IsPatternNote(note) || !BroTracker::ValidNoteOffTiming(display.device_pattern->pattern.note_off_timing[r][c])) return;
            }
        ClearCaptured();
        history_.Clear(); // No protocol-backed context continuity across reconnect.
        instrument_cycle_empty_=false;
        baseline_ = *display.device_pattern;
        draft_ = baseline_.pattern;
        ready_ = true;RestoreCursor(cursor_);ObservePlayback(live);
    }
    void SetLocked(bool locked) noexcept { locked_=locked; }
    bool Locked() const noexcept { return locked_; }
    const BroTracker::DevicePatternSnapshot* Baseline() const noexcept { return ready_ ? &baseline_ : nullptr; }
    // Called only after exact publication readback. Cursor remains independent.
    bool Rebase(const BroTracker::DevicePatternSnapshot& snapshot,std::uint32_t expected_tempo=0) noexcept {
        if(!ready_ || snapshot.version!=2 || snapshot.tempo_hundredths!=(expected_tempo?expected_tempo:baseline_.tempo_hundredths) ||
            !BroTracker::SamePattern(snapshot.pattern,draft_)) return false;
        baseline_=snapshot; draft_=snapshot.pattern; instrument_cycle_empty_=false; return true;
    }
    // Recovery installs verified working metadata (or retained local edits), never
    // rebases the published baseline. Validate before mutation; cursor is independent.
    bool RecoverDraft(const BroTracker::RealtimePattern& pattern) noexcept {
        if(!ready_ || pattern.active_rows!=draft_.active_rows || pattern.active_channels!=draft_.active_channels) return false;
        for(unsigned r=0;r<pattern.active_rows;++r) for(unsigned c=0;c<pattern.active_channels;++c)
            if(!IsPatternNote(pattern.cells[r][c].note) || !BroTracker::ValidNoteOffTiming(pattern.note_off_timing[r][c])) return false;
        if(!BroTracker::SamePattern(draft_,pattern)) { history_.Clear(); instrument_cycle_empty_=false; }
        draft_=pattern; ClearCaptured(); return true;
    }
    bool Ready() const noexcept { return ready_; }
    bool SelectHeader(unsigned channel) noexcept {if(!ready_ || channel>=draft_.active_channels) return false;cursor_.channel=channel;cursor_.header=true;cursor_.row=0;return true;}
    const EditCursor& Cursor() const noexcept { return cursor_; }
    unsigned PageStart() const noexcept { return first_row_; }
    std::uint32_t PageRevision() const noexcept { return page_revision_; }
    bool Playing() const noexcept { return playing_; }
    // Presentation only; never edits music, saved playback continuation or transport.
    bool SelectPage(bool forward) noexcept {
        if(!ready_ || playing_) return false;
        const auto next = forward ? first_row_ + PatternGrid::visible_rows :
            (first_row_ >= PatternGrid::visible_rows ? first_row_ - PatternGrid::visible_rows : first_row_);
        if(next >= draft_.active_rows || next == first_row_) return false;
        const auto screen_row = cursor_.row % PatternGrid::visible_rows;
        ChangePage(next);
        if(!cursor_.header) cursor_.row = std::min(next + screen_row,unsigned(draft_.active_rows)-1);
        return true;
    }
    void RestoreCursor(EditCursor cursor) noexcept {
        if(!ready_)return;
        const auto rows=draft_.active_rows; // Validate stored context against data, independently of viewport.
        cursor.row=cursor.row<rows?cursor.row:rows-1;
        cursor.channel=cursor.channel<draft_.active_channels?cursor.channel:draft_.active_channels-1;
        if(cursor.field!=EditField::Note && cursor.field!=EditField::Instrument)cursor.field=EditField::Note;
        if(cursor.header)cursor.row=0;
        if (UsesPlayingPage()) {
            if (!cursor.header) cursor.row = first_row_ + cursor.row % PatternGrid::visible_rows;
            cursor_ = cursor;
            return;
        }
        cursor_=cursor;
        ChangePage((cursor.row / PatternGrid::visible_rows) * PatternGrid::visible_rows);
    }
    bool BrowsePlayingPage(unsigned first_row) noexcept {
        if(!ready_ || !UsesPlayingPage() || first_row>=draft_.active_rows ||
           first_row%PatternGrid::visible_rows || first_row==first_row_) return false;
        browse_playing_page_=true;
        RestorePageCursor(cursor_,first_row);
        return true;
    }
    void FollowPlaybackPage() noexcept { browse_playing_page_=false; }
    // A verified activation supplies the destination page independently of
    // the source cursor's absolute row and of playback highlighting.
    void RestorePageCursor(EditCursor cursor,unsigned first_row) noexcept {
        if(!ready_ || first_row>=draft_.active_rows || first_row%PatternGrid::visible_rows) return;
        const auto relative=cursor.row%PatternGrid::visible_rows;
        cursor.row=cursor.header?0:std::min(first_row+relative,unsigned(draft_.active_rows)-1);
        cursor.channel=std::min(cursor.channel,unsigned(draft_.active_channels)-1);
        if(cursor.field!=EditField::Note && cursor.field!=EditField::Instrument) cursor.field=EditField::Note;
        cursor_=cursor;
        ChangePage(first_row);
    }
    const BroTracker::RealtimePattern* Draft() const noexcept { return ready_ ? &draft_ : nullptr; }
    std::optional<LocalNoteOffTiming> OffTiming(unsigned row, unsigned channel) const noexcept
    {
        if (!ready_ || row >= draft_.active_rows || channel >= draft_.active_channels) return std::nullopt;
        return draft_.note_off_timing[row][channel];
    }
    bool Dirty() const noexcept
    {
        if (!ready_) return false;
        for (unsigned r = 0; r < draft_.active_rows; ++r)
            for (unsigned c = 0; c < draft_.active_channels; ++c)
                if (draft_.cells[r][c].note != baseline_.pattern.cells[r][c].note ||
                    draft_.cells[r][c].instrument != baseline_.pattern.cells[r][c].instrument ||
                    draft_.note_off_timing[r][c] != baseline_.pattern.note_off_timing[r][c]) return true;
        return false;
    }
    // Clear edit/history context; file Load can retain the current cursor for Sync to clamp.
    void ResetContext(bool retain_cursor=false) noexcept {
        ClearCaptured();
        FollowPlaybackPage();
        instrument_cycle_empty_=false; ready_=locked_=playing_=false; ChangePage(0); baseline_={}; draft_={}; if(!retain_cursor)cursor_={}; history_.Clear();
    }
    bool CanUndo() const noexcept { return ready_ && !locked_ && history_.CanUndo(); }
    bool CanRedo() const noexcept { return ready_ && !locked_ && history_.CanRedo(); }
    bool Undo() noexcept { if(!CanUndo()) return false; const auto before=draft_; if(!history_.Undo(draft_)) return false; Capture(before); instrument_cycle_empty_=false; return true; }
    bool Redo() noexcept { if(!CanRedo()) return false; const auto before=draft_; if(!history_.Redo(draft_)) return false; Capture(before); instrument_cycle_empty_=false; return true; }
    // Selector confirmation: validate the captured cell before moving the cursor.
    // Apply supplies the usual capture/history path; note and timing are untouched.
    void SetInstrumentCollection(bool supported,bool known,unsigned count) noexcept {
        collection_supported_=supported;collection_known_=known;collection_count_=count;
    }
    bool AssignInstrumentAt(EditCursor target,unsigned instrument) noexcept {
        if(!ready_ || locked_ || (collection_supported_ && (!collection_known_ || instrument>=BroTracker::InstrumentSelectionMaximum(collection_count_))) || target.header || (target.field!=EditField::Note && target.field!=EditField::Instrument) || target.row>=draft_.active_rows ||
            target.channel>=draft_.active_channels || instrument>kEditableInstrumentMaximum ||
            (target.field==EditField::Instrument && draft_.cells[target.row][target.channel].note==NOTE_OFF))return false;
        const auto previous=cursor_;cursor_=target;
        if (Apply(EditorAction::AssignInstrument, instrument)) {
            // The assignment targets the captured cell even if playback moved pages.
            if (UsesPlayingPage()) RestoreCursor(target);
            return true;
        }
        cursor_=previous;return false;
    }
    // Visit rollback restores the raw reference, including 0xff (inherit).
    bool RestoreInstrumentAt(EditCursor target,unsigned instrument) noexcept {
        if(!ready_ || locked_ || target.header || target.row>=draft_.active_rows || target.channel>=draft_.active_channels || instrument>255)return false;
        const auto previous=cursor_;cursor_=target;
        const bool restored=Apply(EditorAction::CancelInstrumentSelection,instrument);
        cursor_=previous;return restored;
    }
    // Record resulting data only; navigation/no-ops do not enter history.
    bool Apply(EditorAction action, unsigned value = 0) noexcept {
        BroTracker::DevTraceRequest trace(BroTracker::HostTraceFile(),"editor.Apply");
        if(BroTracker::HostDebugLogging())trace.Detail("resolved_action=%s",TraceEditorActionName(action));
        trace.Detail("action=%u value=%u row=%u channel=%u field=%u locked=%u",unsigned(action),value,cursor_.row,cursor_.channel,unsigned(cursor_.field),unsigned(locked_));
        const bool trace_result=[&]() -> bool {
        if(action==EditorAction::Undo) return Undo();
        if(action==EditorAction::Redo) return Redo();
        if(!ready_) return false;
        const auto before=draft_;
        const bool success=ApplyImpl(action,value);
        if(success) {
            Capture(before);
            history_.Record(before,draft_);
            if((action!=EditorAction::Increment && action!=EditorAction::Decrement) ||
                cursor_.field!=EditField::Instrument || draft_.cells[cursor_.row][cursor_.channel].note==NOTE_OFF)
                instrument_cycle_empty_=false;
        }
        return success;

        }();
        if(BroTracker::HostDebugLogging() && ready_)trace.Detail("after row=%u channel=%u field=%u header=%u note=%u instrument=%u off=%u",cursor_.row,cursor_.channel,unsigned(cursor_.field),unsigned(cursor_.header),unsigned(draft_.cells[cursor_.row][cursor_.channel].note),unsigned(draft_.cells[cursor_.row][cursor_.channel].instrument),unsigned(draft_.note_off_timing[cursor_.row][cursor_.channel]));
        trace.Result(trace_result,trace_result?"applied/navigation":"unready/locked/no-op; no mutation confirmed");
        return trace_result;
    }
    bool TakeCapturedCell(unsigned index,BroTracker::SparsePreviewCell& output) noexcept {
        if(index>=BroTracker::kSparsePreviewCellCapacity || !captured_valid_[index]) return false;
        output=captured_[index];captured_valid_[index]=false;return true;
    }
private:
    void ClearCaptured() noexcept {for(auto& valid:captured_valid_) valid=false;}
    void Capture(const BroTracker::RealtimePattern& before) noexcept {
        for(unsigned r=0;r<draft_.active_rows;++r) for(unsigned c=0;c<draft_.active_channels;++c)
            if(before.cells[r][c].note!=draft_.cells[r][c].note || before.cells[r][c].instrument!=draft_.cells[r][c].instrument ||
                before.note_off_timing[r][c]!=draft_.note_off_timing[r][c]) {
                const auto i=r*BroTracker::kRealtimePatternChannelCapacity+c;
                captured_[i]={static_cast<std::uint8_t>(r),static_cast<std::uint8_t>(c),draft_.cells[r][c].note,
                    draft_.cells[r][c].instrument,draft_.note_off_timing[r][c]};captured_valid_[i]=true;
            }
    }
    BroTracker::SparsePreviewCell captured_[BroTracker::kSparsePreviewCellCapacity]{};
    bool captured_valid_[BroTracker::kSparsePreviewCellCapacity]{};
private:
    // Bounds/unsupported actions reject without changing draft or cursor.
    bool ApplyImpl(EditorAction action, unsigned value) noexcept
    {
        if (!ready_) return false;
        if (locked_ && action != EditorAction::PreviousPage && action != EditorAction::NextPage && action != EditorAction::Up && action != EditorAction::Down &&
            action != EditorAction::PreviousBeat && action != EditorAction::NextBeat &&
            action != EditorAction::Left && action != EditorAction::Right &&
            action != EditorAction::NextChannel && action != EditorAction::PreviousChannel) return false;
        auto next = cursor_;
        switch (action)
        {
        case EditorAction::PreviousPage: return SelectPage(false);
        case EditorAction::NextPage: return SelectPage(true);
        case EditorAction::Up:
            if (next.header) return false;
            if (UsesPlayingPage()) {
                next.row = next.row == first_row_ ? first_row_ + PatternGrid::visible_rows - 1 : next.row - 1;
            } else if (!next.row) {
                next.header = true;
            } else {
                --next.row;
            }
            break;
        case EditorAction::Down:
            if (next.header) {
                next.header = false;
                next.row = UsesPlayingPage() ? first_row_ : 0;
            } else if (UsesPlayingPage()) {
                next.row = next.row + 1 == first_row_ + PatternGrid::visible_rows ? first_row_ : next.row + 1;
            } else {
                if (next.row + 1 >= draft_.active_rows) return false;
                ++next.row;
            }
            break;
        case EditorAction::PreviousBeat: case EditorAction::NextBeat: {
            const unsigned first = UsesPlayingPage() ? first_row_ : 0;
            if (next.header) {
                if (action == EditorAction::PreviousBeat) return false;
                next.header = false;
                next.row = first;
                break;
            }
            if (next.row == first && action == EditorAction::PreviousBeat) {
                next.header = true;
                next.row = 0;
                break;
            }
            next.row = PatternGrid::BeatDestination(next.row, draft_.active_rows, action == EditorAction::NextBeat);
            if (next.row == cursor_.row) return false;
            break;
        }
        case EditorAction::Left:
            if(next.header) {if(!next.channel) return false;--next.channel;break;}
            if (next.field == EditField::Instrument) next.field = EditField::Note;
            else { if (!next.channel) return false; --next.channel; next.field = EditField::Instrument; }
            break;
        case EditorAction::Right:
            if(next.header) {if(next.channel+1>=draft_.active_channels) return false;++next.channel;break;}
            if (next.field == EditField::Note) next.field = EditField::Instrument;
            else { if (next.channel + 1 >= draft_.active_channels) return false; ++next.channel; next.field = EditField::Note; }
            break;
        case EditorAction::NextChannel:
            next.channel = (next.channel + 1) % draft_.active_channels; if(!next.header) next.field = EditField::Note; break;
        case EditorAction::PreviousChannel:
            next.channel = (next.channel + draft_.active_channels - 1) % draft_.active_channels;
            if(!next.header) next.field = EditField::Note; break;
        case EditorAction::AssignInstrument:
            if(next.header || (collection_supported_ && (!collection_known_ || value>=BroTracker::InstrumentSelectionMaximum(collection_count_))) || value>kEditableInstrumentMaximum ||
                (next.field==EditField::Instrument && draft_.cells[next.row][next.channel].note==NOTE_OFF))return false;
            draft_.cells[next.row][next.channel].instrument=static_cast<std::uint8_t>(value);return true;
        case EditorAction::CancelInstrumentSelection:
            if(next.header || value>255)return false;
            draft_.cells[next.row][next.channel].instrument=static_cast<std::uint8_t>(value);return true;
        case EditorAction::Restore:
            draft_ = baseline_.pattern;
            return true;
        case EditorAction::Increment: case EditorAction::Decrement:
        case EditorAction::SetValue: case EditorAction::NoteOff: case EditorAction::Clear:
        {
            if(next.header) return false;
            auto& cell = draft_.cells[next.row][next.channel];
            const bool note = next.field == EditField::Note;
            auto& timing = draft_.note_off_timing[next.row][next.channel];
            if (!note && cell.note == NOTE_OFF)
            {
                if (action == EditorAction::Clear) { timing = LocalNoteOffTiming::Arrival; return true; }
                if (action == EditorAction::Increment || action == EditorAction::Decrement)
                {
                    timing = timing == LocalNoteOffTiming::Arrival ?
                        LocalNoteOffTiming::EndOfPosition : LocalNoteOffTiming::Arrival;
                    return true;
                }
                return false; // No numeric instrument editing for OFF.
            }
            if(!note && collection_supported_) {
                if(action==EditorAction::Clear) {cell.instrument=255;return true;}
                if(!collection_known_)return false;
                if(action==EditorAction::NoteOff)return false;
                unsigned target=value;const auto maximum=BroTracker::InstrumentSelectionMaximum(collection_count_)-1;
                if(action==EditorAction::Increment || action==EditorAction::Decrement) {
                    if(cell.instrument==255)target=0;
                    else if(cell.instrument>maximum)target=maximum;
                    else if(action==EditorAction::Increment)target=cell.instrument<maximum?cell.instrument+1:maximum;
                    else target=cell.instrument?cell.instrument-1:0;
                }
                if(target>maximum)return false;
                cell.instrument=static_cast<std::uint8_t>(target);return true;
            }
            const unsigned old = note ? cell.note : cell.instrument;
            const unsigned minimum = note ? kPatternNoteMinimum : 0;
            const unsigned maximum = note ? kPatternNoteMaximum : kEditableInstrumentMaximum;
            unsigned replacement = value;
            if (action == EditorAction::Clear) {
                replacement = 255;
                if (note) cell.instrument = BroTracker::kNoInstrumentUpdate;
            }
            else if (action == EditorAction::NoteOff) { if (!note) return false; replacement = NOTE_OFF; }
            else if (action == EditorAction::Increment || action == EditorAction::Decrement)
            {
                if (!note) {
                    if(old==BroTracker::kNoInstrumentUpdate) {
                        replacement=instrument_cycle_empty_ && action==EditorAction::Decrement ? maximum : minimum;
                    } else {
                        if(old>maximum) return false; // Preserve higher device IDs; explicit Clear may replace them.
                        replacement=action==EditorAction::Increment ?
                            (old==maximum ? BroTracker::kNoInstrumentUpdate : old+1) :
                            (old==minimum ? BroTracker::kNoInstrumentUpdate : old-1);
                    }
                    instrument_cycle_empty_=replacement==BroTracker::kNoInstrumentUpdate;
                }
                else if (old == NOTE_EMPTY) {
                    replacement = 60; // Yamaha C-3 fallback for empty-note entry.
                    // Bounded preceding-row lookup in this draft channel only.
                    for (unsigned row=next.row; row>0; ) {
                        const auto candidate=draft_.cells[--row][next.channel].note;
                        if (candidate >= kPatternNoteMinimum && candidate <= kPatternNoteMaximum) {
                            replacement=candidate; break;
                        }
                    }
                }
                else if (note && old == NOTE_OFF)
                    replacement = action == EditorAction::Increment ? minimum : maximum;
                else if (old > maximum) replacement = minimum;
                else if (action == EditorAction::Increment) {
                    replacement = old == maximum ? NOTE_OFF : old + 1;
                }
                else {
                    replacement = old == minimum ? NOTE_OFF : old - 1;
                }
            }
            else if (replacement < minimum || replacement > maximum) return false;
            if (note) {
                cell.note = static_cast<Note>(replacement); timing = LocalNoteOffTiming::Arrival;
            }
            else cell.instrument = static_cast<std::uint8_t>(replacement);
            return true;
        }
        default: return false;
        }
        cursor_ = next;
        if(!playing_ && !cursor_.header) ChangePage((cursor_.row / PatternGrid::visible_rows) * PatternGrid::visible_rows);
        return true;
    }
private:
    bool UsesPlayingPage() const noexcept {
        return playing_ && (draft_.active_rows == 32 || draft_.active_rows == 64);
    }
    void ChangePage(unsigned first_row) noexcept {
        if(first_row_ == first_row) return;
        first_row_ = first_row; ++page_revision_; instrument_cycle_empty_=false;
    }
    void ObservePlayback(const std::optional<LivePlaybackView>& live) noexcept {
        playing_ = live && (live->device_playing ||
            (live->telemetry_available && live->position.running && !live->position.paused));
        if(!playing_) { FollowPlaybackPage(); return; }
        if(browse_playing_page_) return;
        const auto display=ResolvePatternDisplay(live);
        // Follow only validated, fresh telemetry for this same selected Pattern.
        if(!display.playback_highlight || !display.device_pattern ||
            display.rows!=draft_.active_rows || display.channels!=draft_.active_channels) return;
        const auto page=(display.row / PatternGrid::visible_rows)*PatternGrid::visible_rows;
        if(page==first_row_) return;
        const auto screen_row=cursor_.row % PatternGrid::visible_rows;
        ChangePage(page);
        if(!cursor_.header) cursor_.row=std::min(page+screen_row,unsigned(draft_.active_rows)-1);
    }
    unsigned first_row_=0;
    std::uint32_t page_revision_=0;
    bool playing_=false,browse_playing_page_=false;
    // Input interaction only: an empty reached by cycling is not fresh field entry.
    bool collection_supported_=false,collection_known_=false;unsigned collection_count_=0;
    bool instrument_cycle_empty_ = false;
    PatternEditHistory history_;
    bool ready_ = false, locked_ = false;
    BroTracker::DevicePatternSnapshot baseline_;
    BroTracker::RealtimePattern draft_;
    EditCursor cursor_;
};
