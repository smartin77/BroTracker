/*
 * BroTracker
 *
 * Description: Main pattern screen UI renderer.
 *
 * Copyright (C) smARTin and BroTracker contributors
 * License: GPL-3.0
 */

#pragma once

#include "document_title.h"

#include "text_entry.h"
#include "core/tune.h"
#include "core/sample_tuning.h"
#include "row_number_display.h"
#include "renderer/framebuffer.h"
#include "live_playback_view.h"
#include "local_pattern_editor.h"
#include "file_list.h"
#include "warning_text.h"
#include "document_title.h"

namespace BroTracker { class SampleWaveformCache; }

// Caller-owned presentation data; no transport/input work in rendering.
struct HostPanelInformation
{
    std::string connection_status;
    std::string transport_hints;
    std::string publication_status{};
    std::string diagnostic_status{};
    std::string midi_status{};
    BroTracker::RowNumbering row_numbering=BroTracker::RowNumbering::D1;
    std::string volume_status{};
    std::string midi_route_status{},midi_usb_status{};
    WarningText text{};
    unsigned instrument_number=0,instrument_original_number=0;
    bool instrument_modified=false;
    std::string instrument_identity="Unknown (identity unavailable)";
    std::string instrument_availability="Unknown",instrument_resource="Unknown";
    std::string instrument_name;
    unsigned instrument_midi_channel=0;
    BroTracker::SampleTuning instrument_tuning{};
    bool instrument_tuning_editable=false;
    int instrument_focus=-1;std::string instrument_load_warning,instrument_candidate,instrument_status,instrument_transport;
    std::string browser_directory;
    unsigned load_save_action=4;
    std::array<bool,8> load_save_enabled{};
    bool load_save_name_visible=false;
    LoadSaveSection load_save_focus=LoadSaveSection::Actions;
    bool load_save_show_all=false;
    std::string load_save_name;
    bool tune_save_confirmation=false,tune_save_ok_selected=false;
    const TextEntry* text_entry=nullptr;
    bool sample_browser_confirmation=false;
    bool load_save_screen=false,sample_picker=false,instrument_load_available=false;
    std::string pattern_browser_text{};
    FileListView pattern_browser_list{};
    const BroTracker::SampleWaveformCache* sample_waveform = nullptr;
    bool waveform_deferred = false;
    uint32_t btt_pattern_id=0;
    uint32_t btt_displayed_pattern=0; // Stable Tune Pattern ID, independent of display ordinal.
    unsigned btt_pattern_digits=2;
    const BroTracker::DevicePatternSnapshot* browsed_pattern=nullptr;
    unsigned browsed_page=0;
    uint32_t btt_tempo_hundredths=0;
    std::string_view project_name{},btt_destination{};
    BroTracker::TuneTitleState tune_title_state=BroTracker::TuneTitleState::Normal;
};

void RenderMainScreen(
    Framebuffer& framebuffer,
    const Tune& tune,
    const Pattern& pattern,
    const std::optional<LivePlaybackView>& live = std::nullopt,
    const LocalPatternEditor* editor = nullptr,
    const HostPanelInformation& host = {});

// Explicit standalone mockup only; main applications always use RenderMainScreen.
void RenderPreviewScreen(Framebuffer& framebuffer, const Tune& tune, const Pattern& pattern);
