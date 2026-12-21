#include "test_framework.h"
#include <algorithm>
int main() {
    auto& tests=test::Registry();
    tests.erase(std::remove_if(tests.begin(),tests.end(),[](const auto& t){return t.name.rfind("SessionRam",0)!=0;}),tests.end());
    return test::RunAll();
}
