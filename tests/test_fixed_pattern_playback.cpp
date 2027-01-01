#include "core/playback/variable_rate_pattern_player.h"
#include "test_framework.h"
#include <algorithm>

using namespace BroTracker;

TEST_CASE(FixedPatternPlaybackWrapsAndHandoffsOnTheAbsoluteTimeline)
{
    using Status = VariableRatePatternPlayerStatus;
    VariableRatePatternPlayer player;
    RealtimePattern pattern;
    pattern.active_rows = kFixedPatternRows;
    std::int16_t pcm[128]{};
    VariableRateSampleBindings bindings{};
    bindings.count = 1;
    bindings.bindings[0] = {7, 60, {pcm, 128, 100}};
    pattern.cells[31][0] = {60, 7};
    auto target = pattern;
    target.cells[1][0] = {60, kNoInstrumentUpdate};
    auto invalid = pattern;
    invalid.active_rows = 64;
    CHECK_EQ(player.Configure(12000, 100, invalid, bindings), Status::InvalidDimensions);
    CHECK_EQ(player.Configure(12000, 100, pattern, bindings), Status::Success);
    CHECK_EQ(player.Start(), Status::Success);

    MusicalTickCursor clock;
    CHECK_EQ(clock.Configure(12000, 100), TickCursorStatus::Success);
    const auto render_row = [&](unsigned row) {
        std::uint64_t sample = 0;
        CHECK_EQ(clock.SampleAtTick(row * kTicksPerRow, sample), TickCursorStatus::Success);
        std::int16_t output[32]{};
        while (player.GetNextSamplePosition() <= sample) {
            const auto count = std::min<std::uint64_t>(32, sample + 1 - player.GetNextSamplePosition());
            const auto result = player.Render(output, count);
            CHECK_EQ(result, Status::Success);
            if (result != Status::Success) break;
        }
        return player.GetPlaybackPosition();
    };

    CHECK_EQ(render_row(31).pattern_row, 31u);
    auto position = render_row(32);
    CHECK_EQ(position.pattern_row, 0u);
    CHECK_EQ(position.loop_index, 1u);
    position = render_row(67);
    CHECK_EQ(position.pattern_row, 3u);
    CHECK_EQ(position.loop_index, 2u);
    CHECK_EQ(player.Pause(), Status::Success);
    CHECK_EQ(player.RequestPatternTransition(invalid, 0), Status::InvalidDimensions);
    CHECK_EQ(player.RequestPatternTransition(target, 1), Status::InvalidDimensions);
    CHECK_EQ(player.RequestPatternTransition(target, 0), Status::Success);
    CHECK_EQ(player.PrepareWorkingPattern(pattern), Status::Success);
    CHECK_EQ(player.Continue(), Status::Success);
    std::int16_t output{};
    CHECK_EQ(player.Render(&output, 1), Status::Success);
    CHECK_EQ(player.GetPlaybackPosition().absolute_tick, position.absolute_tick);
    CHECK_EQ(render_row(95).pattern_row, 31u);
    position = render_row(96);
    // At 100 Hz more than one musical tick can share the rendered sample.
    VariableRatePatternTransition occurrence;
    CHECK(player.TakePatternTransition(occurrence));
    CHECK_EQ(occurrence.absolute_tick, 96u * kTicksPerRow);
    CHECK_EQ(occurrence.entry_row, 0u);
    CHECK(position.absolute_tick >= occurrence.absolute_tick);
    CHECK_EQ(position.pattern_row, 0u);
    CHECK_EQ(position.loop_index, 0u);
    CHECK(!player.HasPendingPatternTransition());
    CHECK(player.SampleVoice(0)->IsActive());
    CHECK(player.SampleVoice(0)->GetFramePosition() > 1u);
    CHECK_EQ(render_row(97).pattern_row, 1u);
    CHECK(player.SampleVoice(0)->IsActive());
    CHECK(player.SampleVoice(0)->GetFramePosition() <= 1u);
    CHECK_EQ(render_row(128).loop_index, 1u);
}
