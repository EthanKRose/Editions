#include "fuzz/seeds.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// fuzz_seeds <folder>: writes the seeds of each target into a folder of its name, where libFuzzer adds more.
int main(int argc, char** argv) try {
    if (argc != 2) {
        std::puts("usage: fuzz_seeds <folder>");
        return 2;
    }
    const auto write = [&](const char* target, const std::vector<std::string>& seeds) {
        const std::filesystem::path folder = std::filesystem::path(argv[1]) / target;
        std::filesystem::create_directories(folder);
        for (std::size_t i = 0; i < seeds.size(); ++i)
            std::ofstream(folder / ("seed" + std::to_string(i)), std::ios::binary) << seeds[i];
    };
    write("zip", fuzz::zipSeeds());
    write("description", fuzz::descriptionSeeds());
    write("xml", fuzz::xmlSeeds());
    write("docx", fuzz::docxSeeds());
    write("text", fuzz::textSeeds());
    write("markdown", fuzz::markdownSeeds());
    write("rtf", fuzz::rtfSeeds());
    return 0;
} catch (const std::exception& error) {
    std::puts(error.what());
    return 1;
}
