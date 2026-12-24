#include "fuzz/fuzz_entries.h"

#include <cstddef>
#include <cstdint>
#include <span>

// libFuzzer calls it. The build says which entry it is for.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::DE_FUZZ_ENTRY(std::as_bytes(std::span(data, size)));
    return 0;
}
