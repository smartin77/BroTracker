#pragma once
#include "bringup/pattern_telemetry.h"
#include "bringup/pattern_snapshot.h"
#include "bringup/pattern_performance.h"
#include <optional>
#include <array>
#include "bringup/host_channel_gains.h"
#include <string>
#include "pattern_grid.h"

// UI-only snapshot. Freshness never advances or extrapolates musical position.
// Connected legacy devices have no telemetry; stale/pending/error snapshots have
// no valid highlight. Dimensions describe the device, not the host preview tune.
struct LivePlaybackView
{
    bool telemetry_available = false;
    bool fresh = false;
    BroTracker::PatternTelemetry position;
    std::optional<BroTracker::DevicePatternSnapshot> device_pattern = std::nullopt;
    bool pattern_loading = false, pattern_failed = false;
    bool preview_supported = false;
    std::optional<unsigned> mute_mask; std::string mute_status;
    bool gains_supported = false;
    std::optional<BroTracker::HostGainState> channel_gains;
    std::optional<BroTracker::Pcm16ChannelGains> desired_gains;
    std::string gain_status;
    std::optional<BroTracker::PatternPerformance> callback_performance;
    std::uint32_t tempo_hundredths=0,desired_tempo=0; bool tempo_pending=false;
    std::array<float,8> channel_meter_levels{};
    bool device_playing = false;
    std::uint32_t playing_tune_pattern = 0; // Verified stable Tune Pattern ID.
};
constexpr std::uint32_t kLivePositionStaleMs = 500;
constexpr std::uint32_t kCallbackPerformanceStaleMs = 3000;

struct PatternDisplayState
{
    // device_pattern borrows from the optional view; retain that view while drawing.
    bool device_mode = false;
    bool playback_highlight = false;
    std::uint32_t row = 0, rows = 0, channels = 0;
    const BroTracker::DevicePatternSnapshot* device_pattern = nullptr;
    std::uint32_t first_row = 0; // Absolute musical row at screen row zero.
};
inline PatternDisplayState ResolvePatternDisplay(
    const std::optional<LivePlaybackView>& live, bool preview = false, unsigned first_row = ~0u) noexcept
{
    if (!live) { PatternDisplayState unavailable; unavailable.device_mode=!preview; return unavailable; }
    const auto& p = live->position;
    const bool dimensions = live->telemetry_available && p.rows > 0 &&
        p.rows <= BroTracker::kRealtimePatternRowCapacity && p.channels > 0 &&
        p.channels <= BroTracker::kRealtimePatternChannelCapacity;
    const bool highlight = dimensions && live->fresh &&
        BroTracker::ValidPatternTelemetry(p) && p.running && !p.paused && p.valid;
    const auto* snapshot = live->device_pattern ? &*live->device_pattern : nullptr;
    if (!dimensions || !snapshot || snapshot->pattern.active_rows != p.rows ||
        snapshot->pattern.active_channels != p.channels) snapshot = nullptr;
    if(first_row == ~0u) first_row = highlight ? (p.row / PatternGrid::visible_rows) * PatternGrid::visible_rows : 0;
    if(!dimensions || first_row >= p.rows) first_row = 0;
    first_row = (first_row / PatternGrid::visible_rows) * PatternGrid::visible_rows;
    const bool visible = highlight && snapshot && p.row >= first_row && p.row < first_row + PatternGrid::visible_rows;
    return {true, visible, highlight ? static_cast<std::uint32_t>(p.row) : 0,
        dimensions ? p.rows : 0, dimensions ? p.channels : 0, snapshot, first_row};
}
