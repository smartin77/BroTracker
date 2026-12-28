#pragma once
#include "foundation.h"

namespace btt {
struct MigrationMap {
    struct PatternIds { uint32_t original=0, second=0; };
    std::array<PatternIds,32> patterns{};
    unsigned count=0;
};

// Host-only. Writes a disposable candidate after validating the conversion
// plan. Mapping is published only on success. A zero second ID means no split.
Result MigrateFixed32(const Document&,Writer&,Workspace&,MigrationMap&,const char*& reason);
Result VerifyFixed32Migration(const Document&,ReaderOwner,Workspace&,MigrationMap&,const char*& reason);
}
