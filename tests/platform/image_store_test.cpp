#include "platform/image_decoder.h"
#include "platform/image_store.h"

#include "support/pictures.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QGuiApplication>

#include <catch2/catch_message.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// Runs under the thread sanitizer too, so all that the threads share is used here.

using namespace de;
using namespace de::test;

namespace {

constexpr std::size_t megabyte = 1'048'576;

// Waits for what the thread brings about. No test needs a pause of a certain length.
bool waitFor(const std::function<bool()>& isTrue) {
    const QDeadlineTimer deadline(60'000);
    while (!isTrue()) {
        if (deadline.hasExpired())
            return false;
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
    }
    return true;
}
void processAll() {
    for (int i = 0; i < 20; ++i)
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 5);
}

// Another picture for each number.
Image numbered(int number, int side = 64) {
    QImage picture = quarters(side, side);
    picture.setPixel(0, 0, qRgb(number, 0, 0));
    return imageOf(picture);
}

struct Watched {
    explicit Watched(std::size_t most = 100 * megabyte) : store(nullptr, most) {
        QObject::connect(&store, &ImageStore::imageReady,
                         [this](const Blob& blob) { ready.push_back(blob); });
    }
    ImageStore store;
    std::vector<Blob> ready;
};

} // namespace

TEST_CASE("images: a picture is decoded in the background") {
    Watched all;
    const Image image = numbered(1);
    CHECK(all.store.find(image, {32, 32}).image.isNull());
    CHECK_FALSE(all.store.find(image, {32, 32}).isDamaged);
    REQUIRE(waitFor([&] { return !all.ready.empty(); }));
    CHECK(all.ready.front() == image.blob);
    const ImageSource::Answer found = all.store.find(image, {32, 32});
    CHECK(found.image.size() == QSize(32, 32));
    CHECK(found.image.pixelColor(30, 30) == QColor(Qt::yellow));
    processAll();
    CHECK(all.ready.size() == 1);
}

TEST_CASE("images: the same bytes are decoded once") {
    Watched all;
    const Image image = numbered(1), twin = numbered(1);
    REQUIRE(image.blob.bytes().data() != twin.blob.bytes().data());
    all.store.find(image, {32, 32});
    all.store.find(twin, {32, 32});
    REQUIRE(waitFor([&] { return !all.ready.empty(); }));
    processAll();
    CHECK(all.ready.size() == 1);
    CHECK_FALSE(all.store.find(twin, {32, 32}).image.isNull());
}

TEST_CASE("images: until another size is there, the old one stands in") {
    Watched all;
    const Image image = numbered(1);
    all.store.find(image, {32, 32});
    REQUIRE(waitFor([&] { return all.ready.size() == 1; }));
    all.store.beginPaint();
    CHECK(all.store.find(image, {48, 48}).image.size() == QSize(32, 32));
    REQUIRE(waitFor([&] { return all.ready.size() == 2; }));
    CHECK(all.store.find(image, {48, 48}).image.size() == QSize(48, 48));
    CHECK(all.store.find(image, {500, 500}).image.size() == QSize(48, 48));
    REQUIRE(waitFor([&] { return all.ready.size() == 3; }));
    CHECK(all.store.find(image, {500, 500}).image.size() == QSize(64, 64)); // it has no more pixels
    CHECK(all.store.find(image, {900, 900}).image.size() == QSize(64, 64));
    processAll();
    CHECK(all.ready.size() == 3);
}

TEST_CASE("images: a damaged picture is known as one") {
    Watched all;
    for (const Image& image : {imageOf(bytesOf("no picture"), 9, 9), Image()}) {
        all.ready.clear();
        CHECK_FALSE(all.store.find(image, {9, 9}).isDamaged);
        REQUIRE(waitFor([&] { return !all.ready.empty(); }));
        const ImageSource::Answer found = all.store.find(image, {9, 9});
        CHECK((found.isDamaged && found.image.isNull()));
        processAll();
        CHECK(all.ready.size() == 1); // and is not tried again
    }
}

TEST_CASE("images: the pictures used last are kept, up to a limit") {
    Watched all(megabyte);
    for (int i = 0; i < 100; ++i) { // of 16 KB each
        all.store.beginPaint();
        all.store.find(numbered(0), {64, 64});
        all.store.find(numbered(i), {64, 64});
        CHECK(all.store.bytes() <= megabyte);
        if (i % 3 == 0)
            processAll();
    }
    REQUIRE(waitFor([&] { return all.ready.size() == 100; }));
    CHECK(all.store.bytes() <= megabyte);
    CHECK_FALSE(all.store.find(numbered(99), {64, 64}).image.isNull());
    CHECK_FALSE(all.store.find(numbered(0), {64, 64}).image.isNull());
    CHECK(all.store.find(numbered(1), {64, 64}).image.isNull());
}

// As a window does: when a picture is ready, only its place is painted again, and with it the edges of those
// that touch it. That goes on with the paint before, and is no new one.
TEST_CASE("images: if not all fit, each is still shown once, and then there is rest") {
    struct Grid {
        int across, down, fit;
    };
    for (const Grid& grid : {Grid{1, 8, 3}, Grid{3, 3, 4}, Grid{4, 4, 6}, Grid{4, 4, 12}, Grid{3, 3, 9}}) {
        CAPTURE(grid.across, grid.down, grid.fit);
        constexpr std::size_t cost = 64 * 64 * 4 + 4096;
        Watched all(cost * static_cast<std::size_t>(grid.fit) + 100);
        std::vector<Image> many;
        many.reserve(static_cast<std::size_t>(grid.across) * static_cast<std::size_t>(grid.down));
        for (int i = 0; i < grid.across * grid.down; ++i)
            many.push_back(numbered(i));
        std::vector<bool> wasShown(many.size());
        const auto find = [&](std::size_t i) {
            if (!all.store.find(many[i], {64, 64}).image.isNull())
                wasShown[i] = true;
        };
        const auto touch = [&](std::size_t a, std::size_t b) {
            const auto across = static_cast<std::size_t>(grid.across);
            const auto isNear = [](std::size_t one, std::size_t other) {
                return std::max(one, other) - std::min(one, other) <= 1;
            };
            return isNear(a % across, b % across) && isNear(a / across, b / across);
        };
        const auto painting = QObject::connect(&all.store, &ImageStore::imageReady, [&](const Blob& blob) {
            for (std::size_t i = 0; i < many.size(); ++i)
                if (many[i].blob == blob)
                    for (std::size_t other = 0; other < many.size(); ++other)
                        if (touch(i, other))
                            find(other);
        });
        all.store.beginPaint();
        for (std::size_t i = 0; i < many.size(); ++i)
            find(i);
        const auto areAllShown = [&] {
            return std::ranges::all_of(wasShown, [](bool each) { return each; });
        };
        REQUIRE(waitFor(areAllShown));
        std::size_t before = 0;
        do { // until it stands still, or not
            before = all.ready.size();
            processAll();
        } while (all.ready.size() != before && all.ready.size() < 10 * many.size());
        CHECK(all.ready.size() <= 2 * many.size());
        CHECK(all.store.bytes() <= cost * static_cast<std::size_t>(grid.fit) + 100);
        // Somewhere else there is room again.
        QObject::disconnect(painting);
        all.store.beginPaint();
        all.store.find(many.front(), {64, 64});
        CHECK(waitFor([&] { return !all.store.find(many.front(), {64, 64}).image.isNull(); }));
    }
}

TEST_CASE("images: what no page needs any more is not decoded") {
    Watched all;
    for (int i = 1; i <= 5; ++i)
        all.store.find(numbered(i), {64, 64});
    all.store.dropWaiting([](const Blob& blob) { return blob == numbered(4).blob; });
    REQUIRE(waitFor([&] { return !all.ready.empty(); }));
    processAll();
    CHECK(all.ready.size() == 1); // not even the one that was begun
    CHECK(all.ready.front() == numbered(4).blob);
}

TEST_CASE("images: a picture that is too large for the memory is smaller") {
    Watched all(megabyte);
    const Image image = numbered(1, 1000);
    all.store.find(image, {1000, 1000});
    REQUIRE(waitFor([&] { return !all.ready.empty(); }));
    const QImage found = all.store.find(image, {1000, 1000}).image;
    CHECK(found.width() > 300);
    CHECK(found.width() == found.height());
    CHECK(static_cast<std::size_t>(found.sizeInBytes()) <= megabyte / 2);
}

TEST_CASE("images: what is seen comes first") {
    Watched all;
    all.store.beginPaint();
    all.store.find(numbered(1), {64, 64}); // starts at once
    all.store.beginPaint();
    all.store.find(numbered(2), {64, 64}); // then the user scrolls on
    all.store.beginPaint();
    all.store.find(numbered(3), {64, 64});
    all.store.find(numbered(4), {64, 64});
    all.store.beginPaint(true);
    all.store.find(numbered(5), {64, 64});
    REQUIRE(waitFor([&] { return all.ready.size() == 5; }));
    std::string order;
    for (const Blob& blob : all.ready)
        for (int i = 1; i <= 5; ++i)
            if (blob == numbered(i).blob)
                order += std::to_string(i);
    CHECK(order == "13425");
}

TEST_CASE("images: a store can go while it decodes") {
    QImage large(3000, 2000, QImage::Format_RGB32);
    for (int y = 0; y < large.height(); ++y)
        for (int x = 0; x < large.width(); ++x)
            large.setPixel(x, y, qRgb(x / 12, y / 8, 0));
    const Image png = imageOf(large), jpeg = imageOf(large, "jpeg");
    for (int i = 0; i < 12; ++i) {
        auto all = std::make_unique<Watched>();
        all->store.find(i % 2 == 0 ? png : jpeg, {1500, 1000});
        all->store.find(numbered(i), {64, 64});
        for (int j = 0; j < i / 4; ++j)
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 2);
    }
    processAll(); // nothing comes for one that is gone
}

int main(int argc, char** argv) {
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv(noImageThreads, "1"); // as in main.cpp
    const QGuiApplication app(argc, argv);
    return Catch::Session().run(argc, argv);
}
