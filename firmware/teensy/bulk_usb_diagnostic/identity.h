#pragma once
#include "../BroTracker/device_identity.h"
namespace BroTracker::BulkDiagnostic {
// Reuse board extraction, hardware source and startup policy without copies.
class Identity : public BroTracker::DeviceIdentity {
public:
    bool Service(){DeviceIdentity::Service();return !Pending();}
};
}
