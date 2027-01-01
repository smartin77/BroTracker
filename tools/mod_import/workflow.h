#pragma once

#include "convert.h"
#include <filesystem>

namespace mod_import {

enum class ImportError { None, ReadSource, ParseSource, ConvertSource, Collision, Publish };

struct ImportResult {
    ImportError error = ImportError::None;
    std::string detail;
    explicit operator bool() const { return error == ImportError::None; }
};

struct ImportCounts {
    size_t patterns = 0;
    size_t orders = 0;
    unsigned samples = 0;
};

class PreparedImport {
public:
    const Conversion& Converted() const { return conversion_; }
    const ImportCounts& Counts() const { return counts_; }

private:
    friend ImportResult PrepareImport(const std::filesystem::path&, const std::string&, PreparedImport&);
    friend ImportResult PublishImport(const PreparedImport&, const std::filesystem::path&);

    Conversion conversion_;
    ImportCounts counts_;
    std::filesystem::path btt_name_;
};

// Reads a host-local MOD. On failure, output is unchanged. sd_directory is
// the final SD-relative Sample directory; no SD or active Tune is accessed.
ImportResult PrepareImport(const std::filesystem::path& source, const std::string& sd_directory,
                          PreparedImport& output);

// Publishes a new host-local Tune directory. An incomplete staging directory
// is retained for diagnosis. Existing destinations and staging directories are
// collisions, including when a destination appears during publication.
ImportResult PublishImport(const PreparedImport& prepared, const std::filesystem::path& destination);

}
