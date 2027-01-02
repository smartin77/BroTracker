#pragma once
#include "bounded_file_download.h"
#include "mod_source_protocol.h"

namespace BroTracker::ModSource {
struct StandaloneDownloadPolicy {
    static constexpr auto kObject = ModSource::kObject;
    static constexpr auto kMaxFileBytes = ModSource::kMaxBytes;
    static constexpr auto kMaxSelectorBytes = ModSource::kMaxSelectorBytes;
    static constexpr unsigned kPathOffset = 1;

    static bool Accepts(const Bulk::Descriptor& descriptor) {
        return DescriptorValid(descriptor, true);
    }

#if defined(__IMXRT1062__) && defined(__GNUC__)
    // This is reached only from foreground OPEN. Keep the path rules called
    // here in Flash too, including the component and extension checks.
    __attribute__((flatten))
#endif
    static BTT_FLASHMEM("mod_path_policy") bool AllowsPath(Bulk::Bytes selector) {
        return PathValid(Path(selector));
    }
};

template<class Backend>
using Download = Bulk::FileDownload<Backend, StandaloneDownloadPolicy>;
}
