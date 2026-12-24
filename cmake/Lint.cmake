# format-check and tidy cover our files in src/ and tests/. A missing tool fails the target.
file(GLOB_RECURSE de_sources CONFIGURE_DEPENDS src/*.cpp tests/*.cpp)
file(GLOB_RECURSE de_headers CONFIGURE_DEPENDS src/*.h tests/*.h)
# The build_rules cases break the rules on purpose.
list(FILTER de_sources EXCLUDE REGEX "/tests/build_rules/cases/")
list(FILTER de_headers EXCLUDE REGEX "/tests/build_rules/cases/")
# The sanitizer probes are wrong on purpose and built only in sanitizer builds: formatted, not analysed.
set(de_tidy_sources ${de_sources})
list(FILTER de_tidy_sources EXCLUDE REGEX "/tests/sanitizers/")
# So is this: only the fuzz targets say which entry it is for.
list(FILTER de_tidy_sources EXCLUDE REGEX "/tests/fuzz/fuzz_main\\.cpp$")

set(de_llvm_dirs "")
if(APPLE)
    set(de_llvm_dirs /opt/homebrew/opt/llvm/bin)  # Homebrew keeps LLVM off PATH
endif()
find_program(DE_CLANG_FORMAT clang-format PATHS ${de_llvm_dirs})
find_program(DE_CLANG_TIDY clang-tidy PATHS ${de_llvm_dirs})

function(de_add_lint_target name tool toolName)
    if(tool)
        add_custom_target(${name}
            COMMAND ${tool} ${ARGN}
            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
            VERBATIM)
    else()
        add_custom_target(${name}
            COMMAND ${CMAKE_COMMAND} -E echo "${name}: ${toolName} not found. Install it and configure again."
            COMMAND ${CMAKE_COMMAND} -E false
            VERBATIM)
    endif()
endfunction()

de_add_lint_target(format-check "${DE_CLANG_FORMAT}" clang-format
    --dry-run --Werror ${de_sources} ${de_headers})
de_add_lint_target(tidy "${DE_CLANG_TIDY}" clang-tidy
    -p ${PROJECT_BINARY_DIR} --quiet ${de_tidy_sources})
