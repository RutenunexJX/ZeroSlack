#include "analyzer.h"
#include <QRegularExpression>
#include <QSet>
#include <tree_sitter/api.h>
#include <cstdlib>
#include <cstring>
#include <utility>

extern "C" const TSLanguage* tree_sitter_systemverilog();

namespace simdock {
namespace {
bool kind(TSNode n, const char* type) { return !ts_node_is_null(n) && std::strcmp(ts_node_type(n), type) == 0; }
QString text(TSNode n, const QByteArray& source)
{
    if (ts_node_is_null(n)) return {};
    const auto start = ts_node_start_byte(n);
    return QString::fromUtf8(source.constData() + start, ts_node_end_byte(n) - start).trimmed();
}
QList<TSNode> children(TSNode n)
{
    QList<TSNode> out;
    if (ts_node_is_null(n)) return out;
    TSTreeCursor cursor = ts_tree_cursor_new(n);
    if (ts_tree_cursor_goto_first_child(&cursor)) {
        do {
            const auto current = ts_tree_cursor_current_node(&cursor);
            if (ts_node_is_named(current)) out.append(current);
        } while (ts_tree_cursor_goto_next_sibling(&cursor));
    }
    ts_tree_cursor_delete(&cursor);
    return out;
}
TSNode child(TSNode n, const char* type)
{
    for (auto c : children(n)) if (kind(c, type)) return c;
    return {};
}
QString withoutComments(QString s)
{
    s.remove(QRegularExpression(QStringLiteral("/\\*.*?\\*/"), QRegularExpression::DotMatchesEverythingOption));
    s.remove(QRegularExpression(QStringLiteral("//[^\\r\\n]*")));
    return s.simplified();
}
QString firstIdentifier(TSNode node, const QByteArray& source)
{
    if (kind(node, "simple_identifier") || kind(node, "escaped_identifier")) return text(node, source);
    for (auto c : children(node)) {
        const auto name = firstIdentifier(c, source);
        if (!name.isEmpty()) return name;
    }
    return {};
}
bool hasScopeResolution(TSNode node)
{
    for (uint32_t i = 0; i < ts_node_child_count(node); ++i) {
        const auto c = ts_node_child(node, i);
        if (kind(c, "::")) return true;
    }
    return false;
}
struct SourceNodes {
    QList<TSNode> modules;
    QList<TSNode> includes;
};

// Collect dependencies and source-order declarations during the same tree walk.
void dependencyFacts(TSTreeCursor& cursor, const QByteArray& source, SourceFile& file,
                     SourceNodes& nodes, bool insideModule = false, bool insideInclude = false)
{
    const TSNode node = ts_tree_cursor_current_node(&cursor);
    const bool isModule = kind(node, "module_declaration");
    if (!insideModule && isModule) {
        nodes.modules.append(node);
        insideModule = true;
    }
    if (!insideInclude && kind(node, "include_compiler_directive")) {
        nodes.includes.append(node);
        insideInclude = true;
    }
    if (isModule || kind(node, "interface_declaration") || kind(node, "program_declaration")) {
        auto name = ts_node_child_by_field_name(node, "name", 4);
        if (ts_node_is_null(name)) {
            for (auto c : children(node)) {
                name = ts_node_child_by_field_name(c, "name", 4);
                if (!ts_node_is_null(name)) break;
            }
        }
        const auto id = firstIdentifier(ts_node_is_null(name) ? node : name, source);
        if (!id.isEmpty()) file.declaredUnits << id;
    } else if (kind(node, "package_declaration")) {
        auto name = ts_node_child_by_field_name(node, "name", 4);
        const auto id = firstIdentifier(ts_node_is_null(name) ? node : name, source);
        if (!id.isEmpty()) file.declaredPackages << id;
    } else if (kind(node, "module_instantiation") || kind(node, "interface_instantiation") || kind(node, "program_instantiation")) {
        const auto name = ts_node_child_by_field_name(node, "instance_type", 13);
        const auto id = firstIdentifier(name, source);
        if (!id.isEmpty()) file.instantiatedUnits << id;
    } else if (kind(node, "interface_port_header")) {
        const auto id = firstIdentifier(node, source);
        if (!id.isEmpty()) file.instantiatedUnits << id;
    } else if (kind(node, "package_import_item") || hasScopeResolution(node)) {
        const auto id = firstIdentifier(node, source);
        if (!id.isEmpty()) file.referencedPackages << id;
    }
    if (ts_tree_cursor_goto_first_child(&cursor)) {
        do {
            if (ts_node_is_named(ts_tree_cursor_current_node(&cursor)))
                dependencyFacts(cursor, source, file, nodes, insideModule, insideInclude);
        } while (ts_tree_cursor_goto_next_sibling(&cursor));
        ts_tree_cursor_goto_parent(&cursor);
    }
}
Module moduleFrom(TSNode node, const QByteArray& source, const QString& file, const QStringList& imports)
{
    Module module;
    module.file = file;
    module.imports = imports;
    module.line = int(ts_node_start_point(node).row) + 1;
    TSNode header = child(node, "module_ansi_header");
    if (ts_node_is_null(header)) header = child(node, "module_nonansi_header");
    TSNode name = ts_node_is_null(header) ? TSNode{} : ts_node_child_by_field_name(header, "name", 4);
    if (ts_node_is_null(name)) name = ts_node_child_by_field_name(node, "name", 4);
    module.name = text(name, source);
    return module;
}
}

SourceFile analyzeSource(const QByteArray& source, const QString& path)
{
    SourceFile out;
    out.path = path;
    out.content = source;
    TSParser* parser = ts_parser_new();
    ts_parser_set_language(parser, tree_sitter_systemverilog());
    TSTree* tree = ts_parser_parse_string(parser, nullptr, source.constData(), uint32_t(source.size()));
    const TSNode root = ts_tree_root_node(tree);
    out.syntaxError = ts_node_has_error(root);
    auto cursor = ts_tree_cursor_new(root);
    SourceNodes nodes;
    dependencyFacts(cursor, source, out, nodes);
    ts_tree_cursor_delete(&cursor);
    out.declaredUnits.removeDuplicates();
    out.instantiatedUnits.removeDuplicates();
    out.declaredPackages.removeDuplicates();
    out.referencedPackages.removeDuplicates();
    const auto topLevel = children(root);
    qsizetype nextChild = 0;
    QStringList imports;
    for (auto module : std::as_const(nodes.modules)) {
        while (nextChild < topLevel.size()
               && ts_node_start_byte(topLevel.at(nextChild)) < ts_node_start_byte(module)) {
            const auto c = topLevel.at(nextChild++);
            if (kind(c, "package_import_declaration")) imports << withoutComments(text(c, source));
        }
        out.modules << moduleFrom(module, source, path, imports);
    }
    for (auto include : std::as_const(nodes.includes)) {
        const auto match = QRegularExpression(QStringLiteral("\"([^\"]+)\"")).match(text(include, source));
        if (match.hasMatch()) out.includes << match.captured(1);
        else out.dynamicInclude = true;
    }
    ts_tree_delete(tree);
    ts_parser_delete(parser);
    return out;
}

QString syntaxTree(const QByteArray& source)
{
    TSParser* parser = ts_parser_new();
    ts_parser_set_language(parser, tree_sitter_systemverilog());
    TSTree* tree = ts_parser_parse_string(parser, nullptr, source.constData(), uint32_t(source.size()));
    char* dump = ts_node_string(ts_tree_root_node(tree));
    const QString result = QString::fromUtf8(dump);
    std::free(dump);
    ts_tree_delete(tree);
    ts_parser_delete(parser);
    return result;
}
}
