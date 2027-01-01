#include "workflow.h"
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "Usage: BroTrackerModConvert INPUT.mod NEW_OUTPUT_DIRECTORY SD_RELATIVE_DIRECTORY\n";
        return 2;
    }
    try {
        const std::filesystem::path input = argv[1], output = argv[2];
        mod_import::PreparedImport prepared;
        auto result = mod_import::PrepareImport(input, argv[3], prepared);
        if (result) result = mod_import::PublishImport(prepared, output);
        if (!result) {
            std::cerr << "MOD conversion failed: " << result.detail << '\n';
            return 1;
        }

        const auto& counts = prepared.Counts();
        std::cout << input.filename().string() << ": converted partial; " << counts.patterns << " patterns, "
                  << counts.orders << " orders, " << counts.samples << " nonempty samples; native Validate passed; "
                  << output.string() << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "MOD conversion failed: " << e.what() << '\n';
        return 1;
    }
}
