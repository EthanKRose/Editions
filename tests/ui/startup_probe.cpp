#include <QGenericPlugin>
#include <QGuiApplication>
#include <QLocale>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QWindow>
#include <QtEnvironmentVariables>

// Test code that Qt itself loads into the built app (QT_QPA_GENERIC_PLUGINS), so the app needs none. Waits
// for a window on screen, reports it and closes it. The caller of create() owns the returned timer.
class StartupProbe : public QGenericPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QGenericPluginFactoryInterface_iid FILE "startup_probe.json")

public:
    QObject* create(const QString& /*key*/, const QString& /*specification*/) override {
        // The app begins after this. It must not see the settings and folders of the person at this computer.
        QStandardPaths::setTestModeEnabled(true);
        static const QTemporaryDir settings;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        auto* timer = new QTimer;
        QObject::connect(timer, &QTimer::timeout, timer, [timer] {
            for (QWindow* window : QGuiApplication::topLevelWindows()) {
                if (!window->isExposed() ||
                    !window->title().startsWith(qEnvironmentVariable("DE_PROBE_TITLE", "Untitled")))
                    continue;
                timer->stop();
                qInfo("startup probe: locale %s, images on one thread: %s, window shown: %s",
                      qUtf8Printable(QLocale().name()),
                      qEnvironmentVariableIsSet("QT_NO_GUI_THREADPOOL") ? "yes" : "no",
                      qUtf8Printable(window->title()));
                window->close();
                return;
            }
        });
        timer->start(20);
        return timer;
    }
};

#include "startup_probe.moc"
