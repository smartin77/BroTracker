#include "workflow.h"

#include <cerrno>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace mod_import {
namespace {
namespace fs = std::filesystem;
constexpr size_t kMaxSourceBytes = 8 * 1024 * 1024;
constexpr char kCollision[] = "output collision (destination or .partial exists)";

std::vector<uint8_t> Read(const fs::path& path, size_t max_bytes) {
    if (!fs::is_regular_file(path)) throw std::runtime_error("not a regular file: " + path.u8string());
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) throw std::runtime_error("cannot open input: " + path.u8string());
    const auto size = in.tellg();
    if (size < 0 || static_cast<uintmax_t>(size) > max_bytes)
        throw std::runtime_error("invalid/oversize input: " + path.u8string());
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    in.seekg(0);
    if (!in || (size && !in.read(reinterpret_cast<char*>(bytes.data()), size)) ||
        in.peek() != std::char_traits<char>::eof() || in.bad())
        throw std::runtime_error("input read failed or size changed: " + path.u8string());
    return bytes;
}

bool Exists(const fs::path& path) {
    // Include dangling symlinks in collision checks.
    return fs::exists(fs::symlink_status(path));
}

void Write(const fs::path& path, const std::vector<uint8_t>& bytes) {
#ifdef _WIN32
    auto* out = _wfopen(path.c_str(), L"wbx");
#else
    auto* out = std::fopen(path.c_str(), "wbx");
#endif
    if (!out) {
        const auto error = errno;
        throw std::system_error(error, std::generic_category(), "cannot create " + path.u8string());
    }
    const auto written = std::fwrite(bytes.data(), 1, bytes.size(), out);
    const auto closed = std::fclose(out);
    if (written != bytes.size()) throw std::runtime_error("output write failed: " + path.u8string());
    if (closed != 0) throw std::runtime_error("output close failed: " + path.u8string());
    if (Read(path, bytes.size()) != bytes)
        throw std::runtime_error("output reopen comparison failed: " + path.u8string());
}

std::error_code Promote(const fs::path& staging, const fs::path& destination) {
#ifdef _WIN32
    if (MoveFileExW(staging.c_str(), destination.c_str(), 0)) return {};
    return {static_cast<int>(GetLastError()), std::system_category()};
#elif defined(__linux__) && defined(SYS_renameat2)
    if (::syscall(SYS_renameat2, AT_FDCWD, staging.c_str(), AT_FDCWD, destination.c_str(), RENAME_NOREPLACE) == 0)
        return {};
    return {errno, std::generic_category()};
#elif defined(__APPLE__)
    if (::renamex_np(staging.c_str(), destination.c_str(), RENAME_EXCL) == 0) return {};
    return {errno, std::generic_category()};
#else
    return std::make_error_code(std::errc::operation_not_supported);
#endif
}
}

ImportResult PrepareImport(const fs::path& source, const std::string& sd_directory, PreparedImport& output) {
    auto stage = ImportError::ReadSource;
    try {
        const auto bytes = Read(source, kMaxSourceBytes);
        stage = ImportError::ParseSource;
        Module mod;
        std::string error;
        if (!Parse(bytes, mod, error)) return {stage, std::move(error)};

        stage = ImportError::ConvertSource;
        PreparedImport candidate;
        if (!Convert(mod, sd_directory, candidate.conversion_, error)) return {stage, std::move(error)};
        candidate.counts_.patterns = mod.patterns.size();
        candidate.counts_.orders = mod.orders.size();
        for (const auto& wave : candidate.conversion_.waves) candidate.counts_.samples += !wave.empty();
        candidate.btt_name_ = source.stem();
        candidate.btt_name_ += ".btt";
        candidate.conversion_.report = "Source: " + source.u8string() +
            "\nSource bytes: " + std::to_string(bytes.size()) + "\n\n" + candidate.conversion_.report;
        output = std::move(candidate);
        return {};
    } catch (const std::exception& e) {
        return {stage, e.what()};
    }
}

ImportResult PublishImport(const PreparedImport& prepared, const fs::path& destination) {
    const auto& conversion = prepared.conversion_;
    if (!conversion.btt) return {ImportError::Publish, "no prepared MOD candidate"};
    try {
        // A trailing separator can name the same output directory. Reserve its
        // sibling, rather than accidentally staging inside the destination.
        auto output = destination;
        while (!output.empty() && !output.has_filename() && output != output.root_path())
            output = output.parent_path();
        if (!output.has_filename() || output.filename() == "." || output.filename() == "..")
            return {ImportError::Publish, "invalid output directory: " + destination.u8string()};
        auto staging = output;
        staging += ".partial";
        if (Exists(output) || Exists(staging)) return {ImportError::Collision, kCollision};

        std::vector<uint8_t> bytes(conversion.btt->size());
        if (conversion.btt->read(0, bytes.data(), static_cast<unsigned>(bytes.size())) != bytes.size())
            return {ImportError::Publish, "BTT read failed"};

        if (!output.parent_path().empty()) fs::create_directories(output.parent_path());
        std::error_code create_error;
        if (!fs::create_directory(staging, create_error)) {
            if (!create_error || create_error == std::errc::file_exists)
                return {ImportError::Collision, kCollision};
            throw fs::filesystem_error("cannot reserve temporary directory", staging, create_error);
        }
        for (size_t i = 0; i < conversion.waves.size(); ++i) {
            if (!conversion.waves[i].empty())
                Write(staging / ("sample" + std::to_string(i + 1) + ".wav"), conversion.waves[i]);
        }
        Write(staging / prepared.btt_name_, bytes);
        Write(staging / "IMPORT.md", {conversion.report.begin(), conversion.report.end()});
        if (const auto error = Promote(staging, output)) {
            if (error == std::errc::file_exists || Exists(output)) return {ImportError::Collision, kCollision};
            throw fs::filesystem_error("output directory promotion failed", staging, output, error);
        }
        return {};
    } catch (const std::exception& e) {
        return {ImportError::Publish, e.what()};
    }
}

}
