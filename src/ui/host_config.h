#pragma once

#include <cstddef>
#include "row_number_display.h"
#include "bringup/audio_output_selection.h"
#include "bringup/development_pattern_selection.h"
#include <cstdint>
#include <filesystem>
#include <string_view>

namespace BroTracker {
// Host-only startup settings; unrelated to existing pattern/device dimensions.
enum class HostLogMode { Basic, Debug };
enum class ValueStepDirection { Normal, Reversed };
enum class MidiConnectDestination { H4Midi, Fm1 };
struct HostConfig {
    char language[32]="en_US"; // Optional [btx] language; English fallback.
    DevelopmentPattern startup_pattern;
    bool startup_pattern_invalid=false;
    bool confirm_load_replace=true; // [pattern], strict true/false, default enabled.
    unsigned capture_holdback_frames=0;
    bool capture_holdback_frames_invalid=false;
    bool bridge_audible_test = false;
    bool bridge_audible_test_invalid = false;
    RowNumbering row_numbering = RowNumbering::D1;
    bool row_numbering_invalid = false;
    AudioOutputChoice audio_output = AudioOutputChoice::Default;
    bool audio_output_invalid = false; // Warn, ignore this field, retain other settings.
    bool swap_channels = false;
    bool swap_channels_invalid = false;
    MidiConnectDestination midi_connect_destination = MidiConnectDestination::H4Midi;
    bool midi_connect_destination_invalid = false; // Standalone keeper rejects this field.
    unsigned midi_delay_ms=0;
    bool midi_delay_ms_invalid=false; // Reject playback setup; retain unrelated config.
    std::uint64_t waveform_cache_bytes = 0; // [btx] decimal MB. Zero retains the durable lineage.
    std::uint32_t schema_version = 1;
    std::uint32_t new_pattern_length = 32;
    HostLogMode logging_mode = HostLogMode::Basic;
    unsigned preserve_last = 0;
    ValueStepDirection value_step_direction = ValueStepDirection::Normal;
};
constexpr std::size_t kMaxHostConfigBytes = 8192;
enum class HostConfigStatus { Loaded, Missing, SafeDefaults, Invalid, TooLarge, Unreadable };
// Strict INI subset: [btx], schema_version and new_pattern_length are required
// exactly once. Optional [btx] language=en_US (English), using language_REGION notation.
// Invalid/empty language falls back to en_US. Optional [logging]: mode=basic/debug, preserve_last=0..20.
// Optional [editing]: value_step_direction=normal/reversed; deprecated alias
// note_step_direction is accepted, but supplying both names rejects.
// Optional [pattern]: confirm_load_replace=true/false; absent defaults true.
// Optional [audio]: output=bridge/pt8211/audio_shield. Empty/absent uses firmware default.
// Invalid nonempty audio output warns and uses firmware default. Case-sensitive.
// Optional [audio.bridge]: midi_delay_ms=whole decimal 0..160; absent defaults 0.
// Invalid/empty values reject playback setup visibly, retaining unrelated fields.
// Optional [audio] capture_holdback_frames=0..128; absent/invalid uses 0.
// Linux ALSA capture reserve only; Windows parses but ignores it.
// Optional [midi_connect]: destination=h4midi/fm1, absent defaults h4midi.
// An invalid value is reported to the standalone keeper and ignored by BTX.
// Optional [midi]: output_channel=decimal 1..16; absent/empty uses 12.
// Optional [diagnostics]: bridge_audible_test=yes/on/true/1 or no/off/false/0.
// Missing/empty defaults disabled; invalid warns and disables this field only.
// Linux bridge only; Windows recognizes configuration but does not record.
// Optional [display]: row_numbering=d1/d0/h1/h0; absent/empty uses d1.
// Invalid nonempty display mode warns once and uses d1.
// Optional [development]: startup_pattern is the fallback only if the Teensy boot
// session is absent/invalid. Existing name syntax stays unchanged; none selects
// blank new_pattern_length rows at 125.00 BPM. Valid sessions take precedence.
// No fallback replay on reconnect and no automatic START.
// Whole-line #/; comments and ASCII whitespace are allowed.
// Unknown settings/sections, unsupported versions and nondecimal values reject.
// Every failure preserves output. No allocation; work bounded by 8192 bytes.
HostConfigStatus ParseHostConfig(std::string_view text, HostConfig& output) noexcept;
bool UseSafeConfig(int argc, char* const argv[]) noexcept;
struct HostConfigResolution {
    HostConfig config{};
    HostConfigStatus status = HostConfigStatus::Missing;
};
// Read at most limit+1 bytes; never write/delete config. Safe mode does no I/O.
// This host-only non-realtime loader always returns usable built-in defaults
// when configuration cannot be loaded. Callers supply an absolute path.
// Pass the installed executable directory (SDL_GetBasePath), never argv[0]/CWD.
// Failure to resolve an absolute base yields an unreadable path, with no fallback.
std::filesystem::path ExecutableConfigPath(const std::filesystem::path& directory);
HostConfigResolution LoadHostConfig(const std::filesystem::path& path, bool safe) noexcept;
const char* HostConfigDiagnostic(HostConfigStatus status) noexcept;
} // namespace BroTracker
