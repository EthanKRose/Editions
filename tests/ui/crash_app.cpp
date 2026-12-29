// The app itself, for crash_test.cpp, which kills it. It works in the folder DE_CRASH_FOLDER, and without one
// it does not start. It says on its output what it does.
#include "app/application.h"
#include "ui/fake_files.h"

#include <QFileOpenEvent>
#include <QKeyEvent>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>

using namespace de;
using namespace de::test;

namespace {

void say(const QByteArray& line) {
    std::printf("%s\n", line.constData());
    std::fflush(stdout);
}
[[noreturn]] void waitForTheEnd(const char* where) {
    say(QByteArray("held ") + where);
    while (true)
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
}

// Lets the beginning of the file through.
class HoldingSink : public ByteSink {
public:
    explicit HoldingSink(ByteSink& sink) : sink_(sink) {}
    Result<void> write(std::span<const std::byte> bytes) override {
        if (hasBegun_)
            waitForTheEnd("writing");
        hasBegun_ = true;
        return sink_.write(bytes);
    }

private:
    ByteSink& sink_;
    bool hasBegun_ = false;
};

std::size_t lengthOf(const Document& document) {
    std::size_t result = 0;
    for (const Leaf& leaf : Leaves(document).all)
        if (leaf.paragraph)
            result += (*leaf.paragraph)->text.size();
    return result;
}

// One letter after the other at the beginning of the document, the last one of the alphabet first.
void typeForever(bool isFile) {
    auto* timer = new QTimer(qApp);
    QObject::connect(timer, &QTimer::timeout, timer, [isFile, typed = 0]() mutable {
        for (MainWindow* window : MainWindow::all()) {
            if (window->session().file().path.isEmpty() == isFile)
                continue;
            const QString letter = QChar('a' + typed % 26);
            QKeyEvent press(QEvent::KeyPress, Qt::Key_A, {}, letter);
            QCoreApplication::sendEvent(&window->canvas(), &press);
            const auto now = std::chrono::steady_clock::now().time_since_epoch();
            say("typed " + QByteArray::number(++typed) + ' ' +
                QByteArray::number(
                    static_cast<qint64>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count())));
            return;
        }
    });
    timer->start(5);
}

// Opens what is offered, says what it is, and gives it up.
void recover() {
    if (!QApplication::activeModalWidget()) {
        say("nothing is offered");
        QCoreApplication::exit(0); // not std::exit(), which leaves the fonts of Qt as a leak
        return;
    }
    if (const QString file = qEnvironmentVariable("DE_CRASH_OPENS"); !file.isEmpty()) {
        QFileOpenEvent event(file); // as the Finder does while the question is there
        QCoreApplication::sendEvent(qApp, &event);
        QTest::qWait(300); // it would be open by then
    }
    auto* answers = new Answers;
    answers->setParent(qApp); // which frees it
    answers->press("Open").press(QMessageBox(QMessageBox::NoIcon, "", "", QMessageBox::Discard)
                                     .button(QMessageBox::Discard)
                                     ->text()
                                     .remove(QChar('&')));
    auto* timer = new QTimer(qApp);
    QObject::connect(timer, &QTimer::timeout, timer, [timer] {
        if (QApplication::activeModalWidget())
            return;
        for (MainWindow* window : MainWindow::all())
            if (window->session().editor().isModified()) {
                timer->stop();
                say("path " + window->session().file().path.toUtf8());
                say("text " + textOf(*window).toUtf8());
                window->close();
            }
    });
    timer->start(10);
}

FileTools toolsForTheTest() {
    const QString folder = qEnvironmentVariable("DE_CRASH_FOLDER");
    // Nothing of the person at this computer.
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, folder);
    FileTools tools;
    tools.ownFolder = folder + "/writing";
    tools.recoveryFolder = folder + "/recovery";
    tools.autosaveDelay =
        std::chrono::milliseconds{qEnvironmentVariableIntegerValue("DE_CRASH_DELAY").value_or(100)};

    const QString holds = qEnvironmentVariable("DE_CRASH_HOLDS");
    const int at = qEnvironmentVariableIntValue("DE_CRASH_AT"); // in which copy
    const auto number = std::make_shared<std::atomic<int>>(0);
    tools.write = [write = tools.write, number, holds, at](const Document& document,
                                                           const ExportContext& context, ByteSink& sink,
                                                           const CancelToken& cancel) -> Result<LossReport> {
        say("writing " + QByteArray::number(static_cast<qint64>(lengthOf(document))));
        HoldingSink holding(sink);
        const bool isHeld = ++*number == at && holds == "writing";
        return write(document, context, isHeld ? holding : sink, cancel);
    };
    tools.beforeRecoveryRename = [number, holds, at](const QString& path) {
        if (*number == at && !holds.isEmpty() && path.endsWith(holds))
            waitForTheEnd("before the rename");
    };

    const bool saves = qEnvironmentVariable("DE_CRASH_DO") == "save";
    if (saves)
        tools.beforeReplacing = [] { waitForTheEnd("before the file is replaced"); };

    QTimer::singleShot(120'000, qApp, [] { std::_Exit(3); }); // if the test itself has died
    if (qEnvironmentVariable("DE_CRASH_DO") == "recover")
        QTimer::singleShot(0, qApp, recover);
    else
        typeForever(QCoreApplication::arguments().size() > 1);
    if (saves) {
        auto* timer = new QTimer(qApp);
        QObject::connect(timer, &QTimer::timeout, timer, [timer, number] {
            if (*number < 2) // so that there is a copy for recovery
                return;
            timer->stop();
            for (MainWindow* window : MainWindow::all())
                if (!window->session().file().path.isEmpty())
                    press(*window, "save");
        });
        timer->start(5);
    }
    return tools;
}

} // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("DE_CRASH_FOLDER"))
        return 2;
    qtestHandler = qInstallMessageHandler(dropPlatformNotice);
    return runEditions(argc, argv, toolsForTheTest);
}
