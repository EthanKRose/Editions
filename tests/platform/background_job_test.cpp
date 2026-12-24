#include "platform/background_job.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QEventLoop>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdlib>
#include <new>
#include <stop_token>

using namespace de;

namespace {

// Of this thread. The one with this number fails.
thread_local std::size_t allocations = 0, failing = 0;

} // namespace

// For this whole program: nothing else can make a thread fail to start on all systems.
void* operator new(std::size_t size) {
    if (++allocations != failing)
        if (void* memory = std::malloc(size > 0 ? size : 1)) // NOLINT(cppcoreguidelines-no-malloc)
            return memory;
    throw std::bad_alloc();
}
// std::stable_sort of libstdc++ calls this one, and the address sanitizer has its own if it is missing here.
void* operator new(std::size_t size, const std::nothrow_t& /*tag*/) noexcept {
    try {
        return operator new(size);
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
}
void operator delete(void* memory) noexcept { std::free(memory); } // NOLINT(cppcoreguidelines-no-malloc)
void operator delete(void* memory, std::size_t /*size*/) noexcept {
    std::free(memory); // NOLINT(cppcoreguidelines-no-malloc)
}

TEST_CASE("background job: works again after its thread could not start") {
    BackgroundJob job;
    int done = 0;
    const auto start = [&] {
        allocations = 0;
        job.start([](const std::stop_token& /*stop*/) {}, [&done] { ++done; });
    };
    const auto isDone = [&job] {
        const QDeadlineTimer deadline(60'000);
        while (job.isRunning() && !deadline.hasExpired())
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
        QCoreApplication::processEvents();
        return !job.isRunning();
    };
    start();
    REQUIRE(isDone());
    start();
    const std::size_t last = allocations; // that of the thread
    REQUIRE(isDone());
    REQUIRE(done == 2);

    failing = last;
    REQUIRE_THROWS_AS(start(), std::bad_alloc);
    failing = 0;
    CHECK_FALSE(job.isRunning());
    REQUIRE(isDone());
    CHECK(done == 2);
    start();
    REQUIRE(isDone());
    CHECK(done == 3);
}
