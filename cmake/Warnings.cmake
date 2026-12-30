# Warnings are errors for our own targets only, so this is per target, never global.
function(de_set_warnings target)
    if(MSVC)
        # /bigobj: some test files with many templates have more sections than an object file holds without it.
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /WX /bigobj)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)
    endif()
endfunction()

# Sanitizers are global on purpose: third-party code must be instrumented too.
option(DE_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(DE_SANITIZE)
    if(MSVC)
        message(FATAL_ERROR "DE_SANITIZE needs GCC or Clang")
    endif()
    # -fno-sanitize-recover makes undefined behaviour fail the test instead of only printing.
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

# ThreadSanitizer cannot be combined with the others. Qt itself is not instrumented.
option(DE_SANITIZE_THREADS "Build with ThreadSanitizer" OFF)
if(DE_SANITIZE_THREADS)
    if(MSVC OR DE_SANITIZE)
        message(FATAL_ERROR "DE_SANITIZE_THREADS needs GCC or Clang, and DE_SANITIZE off")
    endif()
    add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
    add_link_options(-fsanitize=thread)
endif()

# libFuzzer, which comes with LLVM but not with Apple's Clang: set CC and CXX to the compilers of an LLVM. Global
# for the same reason, as it needs to see which code an input reaches. Then
#   cmake --workflow --preset fuzz
# runs each target for a minute, and what one fails on is in build/fuzz/fuzz/failures.
option(DE_FUZZ "Build the fuzz targets" OFF)
if(DE_FUZZ)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "DE_FUZZ needs Clang from LLVM")
    endif()
    add_compile_options(-fsanitize=fuzzer-no-link)
endif()
