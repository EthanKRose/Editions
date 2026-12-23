#include "platform/shaping_locale.h"

#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QString>
#include <QStringList>

#include <catch2/catch_session.hpp>

#include <cstdio>

// Runs the tests with a QGuiApplication and the bundled fonts, loaded from their files. Text that a requested
// font lacks goes to a bundled font as well, so that no result depends on the fonts of the machine.
int main(int argc, char** argv) {
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen"); // also while CTest only asks for the names of the tests
    const QGuiApplication app(argc, argv);
    de::useSameShapingEverywhere();

    for (const char* file :
         {"NotoSans-Regular", "NotoSans-Italic", "NotoSerif-Regular", "NotoSansArabic-Regular",
          "NotoSansHebrew-Regular", "NotoSansHebrew-Bold", "NotoEmoji-Regular"}) {
        const QString path = QStringLiteral(DE_FIXTURE_DIR "/fonts/%1.ttf").arg(QLatin1StringView(file));
        if (QFontDatabase::addApplicationFont(path) < 0) {
            std::fprintf(stderr, "cannot load %s\n", qPrintable(path));
            return 1;
        }
    }
    for (const QChar::Script script : {QChar::Script_Latin, QChar::Script_Common})
        QFontDatabase::setApplicationFallbackFontFamilies(
            script, {QStringLiteral("Noto Sans"), QStringLiteral("Noto Emoji")});
    QFontDatabase::setApplicationFallbackFontFamilies(QChar::Script_Hebrew,
                                                      {QStringLiteral("Noto Sans Hebrew")});
    QFontDatabase::setApplicationFallbackFontFamilies(QChar::Script_Arabic,
                                                      {QStringLiteral("Noto Sans Arabic")});
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    // Counts only where no color font is installed.
    QFontDatabase::setApplicationEmojiFontFamilies({QStringLiteral("Noto Emoji")});
#endif
    QFont::insertSubstitution(QStringLiteral("Editions Missing Font"), QStringLiteral("Noto Serif"));

    return Catch::Session().run(argc, argv);
}
