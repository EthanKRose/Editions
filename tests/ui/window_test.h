#pragma once

#include "app/layout_controller.h"
#include "app/main_window.h"
#include "support/fake_shaper.h"
#include "support/pages.h"

#include <QApplication>
#include <QFont>
#include <QLatin1String>
#include <QObject>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QString>
#include <QTemporaryDir>
#include <QTest>
#include <QtEnvironmentVariables>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

// What the tests of the window share.
namespace de::test {

inline QtMessageHandler qtestHandler = nullptr;

// The offscreen platform prints these whenever a window has a minimum size and when a menu opens, and macOS
// when a font is not installed. Everything else passes through.
inline void dropPlatformNotice(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    if (message != QLatin1String("This plugin does not support propagateSizeHints()") &&
        message != QLatin1String("This plugin does not support raise()") &&
        message != QLatin1String("This plugin does not support grabbing the keyboard") &&
        !message.startsWith(QLatin1String("Populating font family aliases took")))
        qtestHandler(type, context, message);
}

class WindowTest : public QObject {
    Q_OBJECT

public:
    // Qt calls it before there is an application, however the program is started: a test never opens windows
    // on the screen of the person at this computer, nor uses the clipboard there.
    static void initMain() { qputenv("QT_QPA_PLATFORM", "offscreen"); }

private slots:
    void initTestCase() {
        QCOMPARE(QGuiApplication::platformName(), QString("offscreen"));
        // Nor the settings and folders of that person.
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(settings_.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
        qtestHandler = qInstallMessageHandler(dropPlatformNotice);
#ifdef Q_OS_MACOS
        // The offscreen theme asks for "Sans Serif", which macOS lacks, and Qt warns about the lookup.
        QApplication::setFont(QFont(QStringLiteral("Helvetica")));
#endif
    }

    // Qt reports broken connections and shortcuts only as warnings, which otherwise pass unnoticed.
    void init() { QTest::failOnWarning(QRegularExpression(QStringLiteral(".*"))); }

    void cleanupTestCase() { qInstallMessageHandler(qtestHandler); }

private:
    QTemporaryDir settings_;
};

// Layout with FakeShaper: at 10 points, a letter is 5 points wide and a line 10 points high.
inline LayoutTools fakeTools() {
    LayoutTools tools;
    tools.makeShaper = [] { return std::make_unique<FakeShaper>(); };
    tools.workerDelay = std::chrono::milliseconds{0};
    return tools;
}

// With it no paragraph can be laid out.
class BrokenShaper final : public TextShaper {
public:
    Ref<ShapedText> shape(std::u16string_view /*text*/, std::span<const StyledSpan> /*spans*/,
                          Direction /*base*/) override {
        throw std::runtime_error("no shape");
    }
    std::span<const Cluster> clusters(const ShapedText& /*text*/) const override { return {}; }
    LineGlyphs line(const ShapedText& /*text*/, std::uint32_t /*begin*/, std::uint32_t /*end*/) override {
        return {};
    }
    FontMetrics metrics(const FontRequest& /*font*/) override { return {}; }
};

// Pages of five lines, each a paragraph of one word.
inline Document manyPages(std::size_t count) {
    std::vector<Block> list;
    for (std::size_t i = 0; i < 5 * count; ++i) {
        Paragraph each = p(u"line");
        each.id = {i + 1};
        list.push_back(block(std::move(each)));
    }
    return withBody(pages(p()), BlockList(list));
}

// The window on screen, with all pages laid out and the focus. False if that does not come about.
inline bool isReady(MainWindow& window) {
    window.show();
    window.activateWindow();
    return QTest::qWaitForWindowActive(&window) &&
           QTest::qWaitFor([&window] { return window.session().layout().state().isComplete(); });
}

} // namespace de::test
