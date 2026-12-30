#include "io/pdf/pdf_exporter.h"

#include "layout/page_builder.h"
#include "platform/qt_text_shaper.h"
#include "support/pages.h"
#include "support/pdf.h"
#include "support/pictures.h"

#include <QImage>
#include <QSizeF>
#include <QString>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

// In 20 point Noto Sans. The bodies of the pages begin at 10, 10.
LayoutState laidOut(Document document, const SectionProps& last = section(300, 200)) {
    StyleSheet sheet;
    RunProps run;
    run.fontAscii = run.fontHighAnsi = run.fontEastAsia = u"Noto Sans";
    run.fontComplex = u"Noto Sans Arabic";
    run.size = run.sizeComplex = pt(20);
    sheet.defaultRun = ref(run);
    document.styles = ref(sheet);
    document.finalSection = ref(last);
    const auto shaper = makeQtTextShaper();
    return layoutAll(document, computeDerivedData(document), *shaper);
}

struct Written {
    PdfFile file;
    LossReport report;
};
Written written(const LayoutState& state, const std::u16string& title = {}) {
    MemorySink sink;
    PdfExporter exporter(state);
    const Result<LossReport> report = exporter.write(state.document, {{}, title}, sink, {});
    REQUIRE(report.ok());
    Written result{PdfFile(sink.bytes()), report.value()};
    REQUIRE(result.file.isWhole());
    return result;
}

Paragraph endingSection(Paragraph paragraph, const SectionProps& props) {
    paragraph.mark.sectionBreak = ref(props);
    return paragraph;
}

// Qt names each glyph by the first character that has it: a tab for a space, and a ligature by itself.
std::string textOf(const PdfFile& file, std::size_t page) {
    return file.textOf(page).replace(u'\t', u' ').normalized(QString::NormalizationForm_KC).toStdString();
}

bool isNear(double a, double b) { return std::abs(a - b) <= 0.5; }

// Fails from this number of bytes on.
class FullDisk : public ByteSink {
public:
    explicit FullDisk(std::size_t most) : most_(most) {}
    Result<void> write(std::span<const std::byte> bytes) override {
        CHECK_FALSE(hasFailed);
        taken += bytes.size();
        hasFailed = taken > most_;
        if (hasFailed)
            return Error{ErrorCode::LimitExceeded, "the disk is full", {}};
        return {};
    }
    std::size_t taken = 0;
    bool hasFailed = false;

private:
    std::size_t most_;
};

} // namespace

TEST_CASE("pdf: each page has its size and its text") {
    SectionProps a4 = section(), lying = section(400, 100);
    a4.pageWidth = fromTwips(11906);
    a4.pageHeight = fromTwips(16838);
    const LayoutState state = laidOut(
        doc(endingSection(p(u"first page"), a4), endingSection(p(u"second page"), lying), p(u"third page")));
    REQUIRE(state.pages.size() == 3);
    const PdfFile file = written(state).file;
    REQUIRE(file.pageCount() == 3);
    for (std::size_t i = 0; i < 3; ++i) {
        CAPTURE(i, file.sizeOf(i).width(), file.sizeOf(i).height());
        CHECK(isNear(file.sizeOf(i).width(), toPoints(state.pages[i]->width)));
        CHECK(isNear(file.sizeOf(i).height(), toPoints(state.pages[i]->height)));
    }
    CHECK(textOf(file, 0) == "first page");
    CHECK(textOf(file, 1) == "second page");
    CHECK(textOf(file, 2) == "third page");
}

TEST_CASE("pdf: fonts are embedded as subsets") {
    const PdfFile file = written(laidOut(doc(p(u"abc")))).file;
    const std::vector<QByteArray> fonts = file.fonts();
    REQUIRE(fonts.size() == 1);
    CHECK(fonts.front().size() > 500);
    CHECK(fonts.front().size() < 20'000); // all of Noto Sans has over 500,000
}

TEST_CASE("pdf: a large bold that is imitated is no thicker than a small one") {
    const auto timesOf = [](double size) {
        RunProps props = only(&RunProps::size, pt(size));
        props.bold = true; // Noto Sans is bundled without a bold face
        const std::string text = textOf(written(laidOut(doc(p({r(u"ab", props)})))).file, 0);
        std::size_t times = 0;
        for (std::size_t at = text.find("ab"); at != std::string::npos; at = text.find("ab", at + 1))
            ++times;
        return times;
    };
    CHECK(timesOf(80) == timesOf(8)); // letters become outlines in between
}

TEST_CASE("pdf: the title is in the file, and nothing of the person") {
    const PdfFile file = written(laidOut(doc(p(u"abc"))), u"Über uns").file;
    const QByteArray info = file.bytes().mid(file.bytes().indexOf("/Title"));
    CHECK(info.startsWith(QByteArray("/Title (\xFE\xFF\0\xDC\0b\0e\0r", 18)));
    CHECK(file.bytes().contains("/Author ()"));
    const QByteArray home = qgetenv("HOME");
    CHECK((home.isEmpty() || !file.bytes().contains(home)));
}

TEST_CASE("pdf: pictures", "[pictures]") {
    SECTION("a drawing keeps its pixels, and is there once") {
        const QImage drawing = quarters(60, 40);
        const Image image = imageOf(drawing);
        const Written result = written(laidOut(doc(p({obj(image)}), p({obj(image)}))));
        CHECK(result.report.items.empty());
        const std::vector<PdfPicture> pictures = result.file.pictures();
        REQUIRE(pictures.size() == 1);
        CHECK((pictures[0].width == 60 && pictures[0].height == 40));
        const QImage rgb = drawing.convertToFormat(QImage::Format_RGB888);
        QByteArray samples;
        for (int y = 0; y < rgb.height(); ++y)
            samples.append(reinterpret_cast<const char*>(rgb.constScanLine(y)), qsizetype{3} * rgb.width());
        CHECK(pictures[0].samples == samples);
        CHECK(result.file.contentOf(0).count(" Do") == 2);
    }
    SECTION("a photo is a JPEG of at most 300 dots per inch") {
        Image photo = imageOf(quarters(900, 600), "jpeg");
        photo.width = pt(144); // 600 dots
        photo.height = pt(72);
        const std::vector<PdfPicture> pictures = written(laidOut(doc(p({obj(photo)})))).file.pictures();
        REQUIRE(pictures.size() == 1);
        CHECK(pictures[0].filter == "DCTDecode");
        CHECK((pictures[0].width == 600 && pictures[0].height == 300));
    }
    SECTION("what is cropped away is not in the file, and no row of the rest is missing") {
        QImage rows(10, 10, QImage::Format_RGB32);
        for (int y = 0; y < 10; ++y)
            for (int x = 0; x < 10; ++x)
                rows.setPixel(x, y, qRgb(20 * y, 0, 0));
        Image image = imageOf(rows);
        image.crop = {0, 25'000, 0, 25'000}; // of 100,000: a row is cut in its middle
        image.width = pt(48);
        image.height = pt(24); // 100 dots for five rows
        CAPTURE(image.crop.top, image.crop.bottom);
        const std::vector<PdfPicture> pictures = written(laidOut(doc(p({obj(image)})))).file.pictures();
        REQUIRE(pictures.size() == 1);
        const PdfPicture& found = pictures.front();
        REQUIRE((found.width == 200 && found.height == 100));
        REQUIRE(found.samples.size() == 200 * 100 * 3);
        for (const int row : {0, 10, 30, 50, 70, 90, 99}) { // red goes from 40 to 140, but for smoothing
            const int red = static_cast<unsigned char>(found.samples.at(qsizetype{row} * 200 * 3));
            CAPTURE(row, red);
            CHECK(std::abs(red - (40 + row)) <= 12);
        }
    }
    SECTION("one beside the text is in the file, or in the report if it cannot be read") {
        const auto floating = [](Image image) {
            image.layout = FloatLayout();
            return laidOut(doc(p({r(u"ab"), obj(std::move(image))})));
        };
        CHECK(written(floating(imageOf(quarters(20, 20)))).file.pictures().size() == 1);
        const Written result = written(floating(imageOf(bytesOf("no picture"), 60, 40)));
        REQUIRE(result.report.items.size() == 1);
        CHECK(result.report.items.front().code == LossCode::UnreadablePicture);
        CHECK(result.report.items.front().first == Position{{1}, 2});
    }
    SECTION("one that cannot be read is in the report once, wherever it repeats") {
        Image damaged = imageOf(bytesOf("no picture"), 60, 40);
        SectionProps last = section(300, 200);
        last.marginTop = pt(60);
        last.headerDefault = StoryId{2};
        const LayoutState state = laidOut(doc(p({r(u"ab"), obj(damaged)}), p({obj(damaged)}), rows(20),
                                              story(StoryKind::Header, p({obj(damaged)}))),
                                          last);
        REQUIRE(state.pages.size() > 1);
        const Written result = written(state);
        REQUIRE(result.report.items.size() == 1);
        const LossItem& item = result.report.items.front();
        CHECK((item.severity == LossSeverity::Lost && item.code == LossCode::UnreadablePicture));
        CHECK(item.count == 3);
        CHECK(item.first == Position{get<Paragraph>(body(state.document), 0).id, 2});
        CHECK(result.file.pictures().empty());
    }
}

TEST_CASE("pdf: what pages do not show is reported") {
    OpaqueBlock chart = opaque();
    OpaqueXml xml = *chart.xml;
    xml.label = u"Chart";
    chart.xml = ref(xml);
    const LossReport report =
        written(laidOut(doc(p({obj(NoteRef{{2}, false})}), chart, story(StoryKind::Footnote, p(u"a note")))))
            .report;
    REQUIRE(report.items.size() == 1); // and not the note
    CHECK(report.items[0].code == LossCode::UnknownElement);
    CHECK(report.items[0].detail == u"Chart");
    CHECK(report.hasLoss());
}

TEST_CASE("pdf: a sink that fails ends the work with its error") {
    const LayoutState state = laidOut(doc(rows(40)));
    FullDisk enough(100'000'000);
    REQUIRE(PdfExporter(state).write(state.document, {}, enough, {}).ok());
    for (std::size_t part = 0; part < 20; ++part) {
        CAPTURE(part);
        FullDisk disk(enough.taken * part / 20);
        const Result<LossReport> result = PdfExporter(state).write(state.document, {}, disk, {});
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message == "the disk is full");
    }
}

TEST_CASE("pdf: the work can be cancelled") {
    const LayoutState state = laidOut(doc(rows(40)));
    REQUIRE(state.pages.size() > 3);
    class Stopping : public MemorySink { // as soon as something of the first page is there
    public:
        Result<void> write(std::span<const std::byte> bytes) override {
            source.request_stop();
            return MemorySink::write(bytes);
        }
        std::stop_source source;
    } sink;
    const Result<LossReport> result =
        PdfExporter(state).write(state.document, {}, sink, sink.source.get_token());
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().message == cancelledError().message);
    const PdfFile file(sink.bytes()); // has neither other pages nor the fonts
    CHECK_FALSE(file.isWhole());
    CHECK(file.fonts().empty());
}

TEST_CASE("pdf: only a complete layout of the document is written") {
    LayoutState state = laidOut(doc(rows(40)));
    MemorySink sink;
    CHECK_FALSE(PdfExporter(state).write(doc(p(u"another")), {}, sink, {}).ok());
    state.pages.pop_back();
    CHECK_FALSE(PdfExporter(state).write(state.document, {}, sink, {}).ok());
    CHECK_FALSE(PdfExporter(LayoutState()).write(Document(), {}, sink, {}).ok());
    CHECK(sink.bytes().empty());
}

TEST_CASE("pdf: written on a worker") {
    const LayoutState state = laidOut(doc(p(u"on a worker")));
    MemorySink sink;
    bool isDone = false;
    std::jthread([&] { isDone = PdfExporter(state).write(state.document, {}, sink, {}).ok(); }).join();
    REQUIRE(isDone);
    CHECK(textOf(PdfFile(sink.bytes()), 0) == "on a worker");
}
