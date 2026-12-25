#pragma once

#include "app/file_tools.h"

#include <functional>

namespace de {

// Runs the app until it ends, and gives its exit code. `makeTools` is for tests, which work in a folder of
// their own: it is called once Qt knows the name of the app. The program itself gives none.
int runEditions(int argc, char** argv, const std::function<FileTools()>& makeTools = {});

} // namespace de
