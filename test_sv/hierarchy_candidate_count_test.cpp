#include <zeroslack/semantic/hierarchyservice.h>
#include <zeroslack/semantic/semanticindexsnapshot.h>
#include "semantic_fixture_records.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QTextStream>

namespace {
using Kind = SymbolTaxonomy::DeclarationKind;

class Fixture {
public:
    void module(const QString& name, const QString& file = QStringLiteral("design.sv"),
                Kind kind = Kind::Module)
    {
        auto record = SemanticFixtureRecordBuilder(name, kind)
            .withFile(QDir::current().absoluteFilePath(file)).withLocalHandle(symbols.size() + 1).record();
        declarations.insert(name, record);
        symbols.append(record);
    }

    void instantiate(const QString& parent, const QString& child, int copies = 1)
    {
        const auto owner = declarations.value(parent);
        const auto target = declarations.value(child);
        for (int i = 0; i < copies; ++i) {
            const int handle = symbols.size() + 1;
            const auto instance = SemanticFixtureRecordBuilder(QStringLiteral("u%1").arg(handle), Kind::Instance)
                .withFile(owner.location.fileName).withLocalHandle(handle).inModule(parent)
                .withType(child, child, target.declarationKind, {}, target.stableKey).record();
            symbols.append(instance);
            edges.append(semanticFixtureRelationship(owner, instance, SymbolRelationshipEngine::INSTANTIATES));
        }
    }

    void repeatedHierarchy(int depth, int fanout)
    {
        module("z_heavy");
        module("a_light");
        module("stage0");
        for (int i = 1; i <= depth; ++i) {
            const QString parent = QStringLiteral("stage%1").arg(i);
            module(parent);
            instantiate(parent, QStringLiteral("stage%1").arg(i - 1), fanout);
        }
        instantiate("z_heavy", QStringLiteral("stage%1").arg(depth));
        instantiate("a_light", QStringLiteral("stage%1").arg(depth - 1));
    }

    void publish(SemanticIndex& index) const
    {
        index.setSnapshot(std::make_shared<SemanticIndexSnapshot>(
            SemanticIndexSnapshot::fromSymbolRecords(symbols, edges)));
    }

private:
    QList<SemanticSymbolRecord> symbols;
    QList<SemanticRelationship> edges;
    QHash<QString, SemanticSymbolRecord> declarations;
};

bool check(const char* label, const QStringList& actual, const QStringList& expected)
{
    if (actual == expected) return true;
    QTextStream(stderr) << label << ": expected " << expected.join(", ")
                        << ", got " << actual.join(", ") << '\n';
    return false;
}

bool repeated(int depth, int fanout, int runs)
{
    Fixture graph;
    graph.repeatedHierarchy(depth, fanout);
    SemanticIndex index;
    graph.publish(index);
    HierarchyService service(&index);
    for (int i = 0; i < runs; ++i) {
        QElapsedTimer timer;
        timer.start();
        const auto candidates = service.inferDesignTopModules();
        const auto elapsed = timer.nsecsElapsed();
        if (!check("reused subtree ranking", candidates, {"z_heavy", "a_light"})) return false;
        if (runs > 1)
            QTextStream(stdout) << "depth=" << depth << " fanout=" << fanout << " query_ns="
                                << elapsed << " candidates=" << candidates.join(',') << '\n';
    }
    return true;
}

bool cycleAndScope()
{
    Fixture graph;
    for (auto name : {"z_a", "z_b", "zz_reference", "a", "b", "r", "s"})
        graph.module(QLatin1String(name));
    graph.module("outside", "other.sv");
    graph.module("iface", "design.sv", Kind::Interface);
    graph.instantiate("a", "b", 2);
    graph.instantiate("b", "a");
    graph.instantiate("z_a", "a");
    graph.instantiate("z_b", "b");
    graph.instantiate("zz_reference", "r");
    graph.instantiate("r", "s");
    graph.instantiate("z_b", "iface", 4);
    graph.instantiate("outside", "z_a");
    SemanticIndex index;
    graph.publish(index);
    HierarchyService service(&index);
    const bool all = check("cycle and excluded interface", service.inferDesignTopModules(),
                           {"outside", "z_b", "zz_reference"});
    const QSet<QString> scope{QDir::current().absoluteFilePath("design.sv")};
    return check("file scope and equal count tie", service.inferDesignTopModules(scope),
                 {"z_a", "z_b", "zz_reference"}) && all;
}

bool cycleOnly()
{
    Fixture graph;
    graph.module("a_top");
    graph.module("z_branch");
    graph.instantiate("a_top", "z_branch");
    graph.instantiate("z_branch", "a_top", 2);
    SemanticIndex index;
    graph.publish(index);
    return check("all modules are instantiated", HierarchyService(&index).inferDesignTopModules(),
                 {"z_branch", "a_top"});
}

bool rankingRules()
{
    Fixture graph;
    for (auto name : {"z_repeat", "a_chain", "z_wide", "a_shallow", "z_top", "alpha", "beta",
                      "level2", "level1", "leaf"})
        graph.module(QLatin1String(name));
    graph.instantiate("level2", "level1");
    graph.instantiate("level1", "leaf");
    graph.instantiate("z_repeat", "leaf", 4);
    graph.instantiate("a_chain", "level2");
    graph.instantiate("z_wide", "leaf", 2);
    graph.instantiate("a_shallow", "level1");
    SemanticIndex index;
    graph.publish(index);
    return check("path multiplicity, child count, top-like name and lexical ties",
                 HierarchyService(&index).inferDesignTopModules(),
                 {"z_repeat", "a_chain", "z_wide", "a_shallow", "z_top", "alpha", "beta"});
}

bool closeLargeCounts()
{
    Fixture graph;
    graph.repeatedHierarchy(130, 2);
    graph.module("a_smaller");
    graph.module("z_larger");
    graph.instantiate("a_smaller", "z_heavy");
    graph.instantiate("a_smaller", "stage0");
    graph.instantiate("z_larger", "z_heavy");
    graph.instantiate("z_larger", "stage1");
    SemanticIndex index;
    graph.publish(index);
    return check("nearby scores above 128 bits", HierarchyService(&index).inferDesignTopModules(),
                 {"z_larger", "a_smaller", "a_light"});
}
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const auto arguments = app.arguments();
    if (arguments.contains("--benchmark"))
        return repeated(12, 3, 5) ? 0 : 1;
    if (!cycleAndScope() || !cycleOnly() || !rankingRules() || !repeated(4, 3, 1)) return 1;
    if (!arguments.contains("--small") && !closeLargeCounts()) return 1;
    return 0;
}
