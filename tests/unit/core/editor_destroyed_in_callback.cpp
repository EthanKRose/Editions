// Must die with an assertion: an observer destroys the Editor that is calling it.
#include "core/edit/editor.h"

#include "support/build.h"

#include <csignal>
#include <cstdlib>
#include <memory>

// NOLINTNEXTLINE(bugprone-exception-escape): dying is the point
int main() {
    std::signal(SIGABRT, [](int) { std::_Exit(3); }); // keeps Windows from opening a crash dialog
    auto editor = std::make_unique<de::Editor>(de::test::doc(de::test::p(u"a")));
    const de::Subscription watch = editor->onChange([&editor](const de::Change&) { editor.reset(); });
    return editor->run({{de::ReplaceText{{1}, 0, 0, {}}}, {}}).ok() ? 0 : 1;
}
