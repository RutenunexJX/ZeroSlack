#include "../src/integrations/simdock/simdockcontextprovider.h"
#include "../src/integrations/simdock/simdockcontextview.h"
#include "testuistyle.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QSettings>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

class NativeComponentIntegrationTest : public QObject
{
    Q_OBJECT
    QTemporaryDir settings;
private slots:
    void initTestCase()
    {
        qputenv("ZEROSLACK_SIMDOCK_LEGACY_SETTINGS_PATH", settings.filePath("legacy.ini").toUtf8());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        QVERIFY(initializeUiStyleForTest());
    }
    void realChildrenPreserveHostAndSurviveRepeatedContexts()
    {
        QTemporaryDir fixture;
        const QString a = fixture.filePath("a"), b = fixture.filePath("b");
        QVERIFY(QDir().mkpath(a) && QDir().mkpath(b));
        const QByteArray previousPath = qgetenv("PATH");
        const QString previousDirectory = QDir::currentPath();
        const auto restoreProcess = qScopeGuard([previousPath, previousDirectory] {
            qputenv("PATH", previousPath);
            QDir::setCurrent(previousDirectory);
        });
        for (int i = 0; i < 4 && !qEnvironmentVariableIsEmpty("PATH"); ++i)
            QVERIFY(qunsetenv("PATH"));
        QVERIFY(qEnvironmentVariableIsEmpty("PATH"));
        QVERIFY(QDir::setCurrent(fixture.path()));
        QFile source(a + "/uart.sv");
        QVERIFY(source.open(QIODevice::WriteOnly));
        source.write("module uart(input logic clk); endmodule\n");
        source.close();
        const auto font = QApplication::font();
        const auto palette = QApplication::palette();
        const auto appName = QCoreApplication::applicationName();
        const auto organization = QCoreApplication::organizationName();
        SimDockContextProvider simdock;
        QWidget parent;
        std::unique_ptr<QWidget> view(simdock.createView(simdock.activationResource(a), &parent));
        auto *host = qobject_cast<SimDockContextView *>(view.get());
        QVERIFY(host);
        QVERIFY2(host->property("nativeComponentReady").toBool(), qPrintable(host->property("nativeComponentError").toString()));
        QVERIFY(host->component() && host->component()->parentWidget() == host && !host->component()->isWindow());
        QCOMPARE(QApplication::font(), font);
        QCOMPARE(QApplication::palette(), palette);
        QCOMPARE(QCoreApplication::applicationName(), appName);
        QCOMPARE(QCoreApplication::organizationName(), organization);
        QTRY_VERIFY_WITH_TIMEOUT(simdock.canCloseView(view.get(), nullptr), 30000);
        const auto state = simdock.saveViewState(view.get());
        for (const QString &path : {b, a, b, a}) {
            auto resource = simdock.activationResource(path);
            resource.state = state;
            QVERIFY(simdock.activateView(host, resource));
            QVERIFY2(host->property("nativeComponentReady").toBool(), qPrintable(host->property("nativeComponentError").toString()));
            QTRY_VERIFY_WITH_TIMEOUT(simdock.canCloseView(view.get(), nullptr), 30000);
        }
        QVERIFY(simdock.activateView(host, simdock.activationResource(QString())));
        QVERIFY(host->property("nativeComponentReady").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(simdock.canCloseView(view.get(), nullptr), 30000);
        view.reset();
        view.reset(simdock.createView(simdock.activationResource(a), &parent));
        QVERIFY(view->property("nativeComponentReady").toBool());
        QCOMPARE(QApplication::font(), font);
        QCOMPARE(QApplication::palette(), palette);
        QCOMPARE(qgetenv("PATH"), QByteArray());
        QCOMPARE(QDir::currentPath(), fixture.path());
    }
};
QTEST_MAIN(NativeComponentIntegrationTest)
#include "native_component_integration_test.moc"
