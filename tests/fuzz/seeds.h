#pragma once

#include <string>
#include <vector>

// Good input for each entry of fuzz_entries.h: what the normal tests change and libFuzzer starts from.
namespace fuzz {

std::vector<std::string> zipSeeds();
std::vector<std::string> descriptionSeeds();
std::vector<std::string> xmlSeeds();

} // namespace fuzz
