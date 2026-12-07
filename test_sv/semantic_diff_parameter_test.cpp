#include <zeroslack/semantic/semanticdiffservice.h>
#include <zeroslack/semantic/semanticindexsnapshot.h>
#include <zeroslack/semantic/slangmanager.h>

#include <QTemporaryDir>
#include <QtTest>

namespace {
std::shared_ptr<SemanticIndexSnapshot> compileSnapshot(
    const QString& path, const QString& declaration, const QString& overrideValue)
{
    const QString overrideText = overrideValue.isEmpty()
        ? QString() : QStringLiteral("#(.DEPTH(%1))").arg(overrideValue);
    const QString source = QStringLiteral(
        "module leaf #(parameter %1) (); endmodule\n"
        "module top; leaf %2 u_leaf(); endmodule\n").arg(declaration, overrideText);
    SlangManager slang;
    return std::make_shared<SemanticIndexSnapshot>(SemanticIndexSnapshot::fromSymbolRecords(
        slang.extractSymbolRecords(path, source), {}, {}, {{path, source}}));
}
}

class SemanticDiffParameterTest : public QObject {
    Q_OBJECT
private slots:
    void compareDeclarations_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::addColumn<QString>("oldOverride");
        QTest::addColumn<QString>("newOverride");
        QTest::addColumn<bool>("modified");
        QTest::addColumn<QString>("expectedDefault");
        QTest::newRow("default-only") << "int DEPTH = 16" << "int DEPTH = 32"
                                      << "" << "" << true << "default: 16 -> 32";
        QTest::newRow("same-declaration") << "int DEPTH = 16" << "int DEPTH = 16"
                                          << "" << "" << false << "";
        QTest::newRow("equal-value-different-expression") << "int DEPTH = 16" << "int DEPTH = 8 + 8"
                                                           << "" << "" << true << "default: 16 -> 8 + 8";
        QTest::newRow("expression-spacing") << "int DEPTH = 8 + 8" << "int DEPTH = 8  +  /* term */ 8"
                                             << "" << "" << false << "";
        QTest::newRow("trivia-only") << "int DEPTH=8+8" << "int DEPTH = 8 + 8"
                                     << "" << "" << false << "";
        QTest::newRow("quoted-whitespace") << "string DEPTH = \"a b\"" << "string DEPTH = \"a  b\""
                                            << "" << "" << true << "default: \"a b\" -> \"a  b\"";
        QTest::newRow("all-instances-overridden") << "int DEPTH = 16" << "int DEPTH = 32"
                                                   << "64" << "64" << true << "default: 16 -> 32";
        QTest::newRow("override-only") << "int DEPTH = 16" << "int DEPTH = 16"
                                        << "32" << "64" << false << "";
        QTest::newRow("type-only") << "int DEPTH = 16" << "byte DEPTH = 16"
                                   << "" << "" << true << "byte DEPTH";
    }

    void compareDeclarations()
    {
        QFETCH(QString, before);
        QFETCH(QString, after);
        QFETCH(QString, oldOverride);
        QFETCH(QString, newOverride);
        QFETCH(bool, modified);
        QFETCH(QString, expectedDefault);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = root.filePath("parameter.sv");
        SemanticDiffQuery query;
        query.beforeSnapshot = compileSnapshot(path, before, oldOverride);
        query.afterSnapshot = compileSnapshot(path, after, newOverride);
        query.beforeFileName = query.afterFileName = path;
        query.moduleName = "leaf";
        for (const auto& snapshot : {query.beforeSnapshot, query.afterSnapshot})
            QVERIFY(!snapshot->getSymbolRecordsByName("DEPTH", path).isEmpty());
        const auto report = SemanticDiffService().buildSemanticDiff(query);
        QCOMPARE(report.symbolChanges.size(), modified ? 1 : 0);
        if (modified) {
            const auto& change = report.symbolChanges.front();
            QCOMPARE(change.category, SemanticDiffSymbolCategory::Parameter);
            QCOMPARE(change.kind, SemanticDiffChangeKind::Modified);
            QCOMPARE(change.symbolDisplayName, QStringLiteral("DEPTH"));
            QCOMPARE(change.beforeCodeLink.line, 1);
            QCOMPARE(change.afterCodeLink.line, 1);
            if (!expectedDefault.isEmpty())
                QVERIFY2(change.detailDisplayName.contains(expectedDefault), qPrintable(change.detailDisplayName));
        }
    }
};

QTEST_GUILESS_MAIN(SemanticDiffParameterTest)
#include "semantic_diff_parameter_test.moc"

