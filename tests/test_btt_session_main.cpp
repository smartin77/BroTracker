#include "test_framework.h"
#include <algorithm>
int main() {
    auto& tests=test::Registry();
    tests.erase(std::remove_if(tests.begin(), tests.end(), [](const auto& t) {
#ifdef BROTRACKER_BTX_BINARY_ONLY
        return t.name.rfind("SessionRam_Binary", 0) != 0 &&
               t.name.rfind("SessionRam_binary", 0) != 0 &&
               t.name.rfind("BinaryPattern", 0) != 0 &&
               t.name != "SessionRam_normal_BTX_STOP_uses_binary_CDC_and_retires_once";
#else
        return t.name.rfind("SessionRam", 0) != 0;
#endif
    }), tests.end());
    return test::RunAll();
}
