#pragma once
#include "mod.h"
#include "../btt/foundation.h"
#include <memory>

namespace mod_import {
struct Conversion {
    std::shared_ptr<const btt::Reader> btt;
    std::array<std::vector<uint8_t>,31> waves;
    std::string report;
};
// sd_directory has no leading slash, e.g. BroTracker/Mod/Joes04.
// Converts partial semantics; diagnostics are a required part of the output.
bool Convert(const Module&,const std::string& sd_directory,Conversion&,std::string& error);
}
