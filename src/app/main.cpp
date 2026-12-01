#include <zeroslack/ui/applicationwindow.h>

#include "applicationthememanager.h"
#include "symbolrelationshipengine.h"
#include "version.h"
#ifdef Q_OS_WIN
#include "../integrations/deskgrid/deskgridsession.h"
#include <QTemporaryDir>
#endif
#ifdef ZEROSLACK_AUTOMATION_TRANSPORT
#include "automationhost.h"
#endif

#ifdef ZEROSLACK_HAS_SUITEAPP
#include "suiteappintegration.h"
#endif

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QSettings>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
#if defined(ZEROSLACK_ELA_BUILD)
    // Keep the storage identity so existing settings and sessions remain in place.
    QCoreApplication::setApplicationName(QStringLiteral("ZeroSlack-Ela"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("ZeroSlack"));
#else
    QCoreApplication::setApplicationName(QStringLiteral("ZeroSlack"));
#endif
    QCoreApplication::setOrganizationName(QStringLiteral("ZeroSlack"));
    QCoreApplication::setApplicationVersion(QString::fromLatin1(APP_VERSION));
    QCommandLineParser parser;
    parser.addHelpOption();
#if defined(ZEROSLACK_ELA_BUILD)
    const QCommandLineOption versionOption({QStringLiteral("v"), QStringLiteral("version")},
        QStringLiteral("Displays version information."));
    parser.addOption(versionOption);
#else
    parser.addVersionOption();
#endif
    parser.addPositionalArgument(QStringLiteral("files"),
        QStringLiteral("Open source files without adding a workspace."), QStringLiteral("[files…]"));
    const QCommandLineOption isolatedProfileOption(QStringLiteral("isolated-profile"),
        QStringLiteral("Use an independent local profile and do not register SuiteApp IPC."), QStringLiteral("directory"));
    parser.addOption(isolatedProfileOption);
#ifdef Q_OS_WIN
    const QCommandLineOption sessionOption("deskgrid-session", "Open a dedicated DeskGrid workspace session.", "endpoint");
    const QCommandLineOption locatorOption("deskgrid-locator", "Initial source location in the workspace (JSON).", "json");
    parser.addOptions({sessionOption, locatorOption});
#endif
    parser.addOption({QStringLiteral("no-ui-animations"), QStringLiteral("Disable supported application animations; some Ela control animations remain.")});
    parser.process(a);
    QString isolatedProfile;
    if (parser.isSet(isolatedProfileOption)) {
        if (parser.value(isolatedProfileOption).isEmpty()) return 2;
        isolatedProfile = QFileInfo(parser.value(isolatedProfileOption)).absoluteFilePath();
        if (!QDir().mkpath(isolatedProfile)) return 2;
    }
#ifdef Q_OS_WIN
    const bool hosted = parser.isSet(sessionOption);
    const QString endpoint = parser.value(sessionOption);
    std::unique_ptr<QTemporaryDir> sessionProfile;
    if (hosted) {
        if (endpoint.isEmpty() || parser.positionalArguments().size() != 1)
            return ZeroSlack::reportDeskGridStartupError(endpoint, QObject::tr("Choose one workspace directory and retry."));
        if (parser.isSet(locatorOption) && parser.value(locatorOption).trimmed().isEmpty())
            return ZeroSlack::reportDeskGridStartupError(endpoint, QObject::tr("The source locator is empty. Update it and retry."));
        const QDir base(isolatedProfile.isEmpty() ? QDir::tempPath() : isolatedProfile);
        sessionProfile = std::make_unique<QTemporaryDir>(base.filePath("ZeroSlack-DeskGrid-XXXXXX"));
        if (!sessionProfile->isValid())
            return ZeroSlack::reportDeskGridStartupError(endpoint, QObject::tr("Could not create the independent node profile."));
        isolatedProfile = sessionProfile->path();
    } else if (parser.isSet(locatorOption)) {
        QTextStream(stderr) << "--deskgrid-locator requires --deskgrid-session." << Qt::endl;
        return 2;
    }
#endif
    const bool isolated = !isolatedProfile.isEmpty();
    if (isolated) {
        qputenv("ZEROSLACK_PROFILE_ROOT", isolatedProfile.toUtf8());
        qputenv("ZEROSLACK_EDITING_TIME_STORAGE_PATH", (isolatedProfile + "/editing-time.json").toUtf8());
        qputenv("ZEROSLACK_SIMULATION_CACHE_ROOT", (isolatedProfile + "/simulation").toUtf8());
        qputenv("ZEROSLACK_SIMDOCK_LEGACY_SETTINGS_PATH", (isolatedProfile + "/legacy.ini").toUtf8());
    }
#if defined(ZEROSLACK_ELA_BUILD)
    const bool iniProfile = true;
#else
    const bool iniProfile = isolated;
#endif
    if (iniProfile) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        const auto settings = isolated ? isolatedProfile : QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings);
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, settings + "/system");
        qputenv("ZEROSLACK_SESSION_STORAGE_PATH", (settings + "/workspace-sessions.ini").toUtf8());
    }
#if defined(ZEROSLACK_ELA_BUILD)
    if (parser.isSet(versionOption)) {
        QTextStream(stdout) << QGuiApplication::applicationDisplayName() << ' '
                            << QCoreApplication::applicationVersion() << Qt::endl;
        return 0;
    }
#endif
    auto& theme = ApplicationThemeManager::instance();
    theme.setAnimationsEnabled(!parser.isSet(QStringLiteral("no-ui-animations")));
    theme.applyToApplication();
    a.setWindowIcon(QIcon(QStringLiteral(":/images/zeroslack_app.png")));

    qRegisterMetaType<SymbolRelationshipEngine::RelationType>();

    auto applicationWindow = ZeroSlack::createApplicationWindow();
    QMainWindow& w = *applicationWindow;
#if defined(ZEROSLACK_ELA_BUILD)
    w.setWindowTitle(QStringLiteral("ZeroSlack — %1").arg(QString::fromLatin1(APP_VERSION)));
#endif
#ifdef ZEROSLACK_AUTOMATION_TRANSPORT
    ZeroSlackAutomationHost automation(&w);
    QString automationError;
    if (!automation.start(&automationError)) qWarning().noquote() << automationError;
#endif
#ifdef Q_OS_WIN
    if (hosted)
        return ZeroSlack::runDeskGridSession(w, endpoint, parser.positionalArguments().first(), parser.value(locatorOption));
#endif
    w.show();
    if (isolated) w.setWindowTitle(QStringLiteral("ZeroSlack — isolated profile: %1").arg(QFileInfo(isolatedProfile).fileName()));
    const QStringList files = parser.positionalArguments();
    QTimer::singleShot(0, &w, [&w, files] {
        for (const QString& file : files)
            ZeroSlack::openApplicationDocument(w, QFileInfo(file).absoluteFilePath());
    });
#ifdef ZEROSLACK_HAS_SUITEAPP
    ZeroSlackSuiteIntegration suiteIntegration(&w);
    QTimer::singleShot(0, &a, [&suiteIntegration, isolated]() {
        if (!isolated) suiteIntegration.start();
    });
#endif
    return a.exec();
}
