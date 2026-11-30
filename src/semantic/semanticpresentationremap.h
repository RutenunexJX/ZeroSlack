#pragma once

#include "semanticindex.h"
#include "triviapositionmap.h"
#include <algorithm>

// Slang type and constant facts refer to a declaration by its normalized
// physical file, UTF-16 position, name and kind. Derived IDs embed that key.
class SemanticPresentationRemap {
public:
    SemanticPresentationRemap(const QString& file, const TriviaPositionMap& positions)
        : prefix(file + QLatin1Char('|')), positions(positions) {}

    bool referencesMovedAnchor(const SemanticSymbolPresentation& p) const
    {
        return hasAnchor(p.defaultDeclaredTypeFacts) || any(p.declaredTypeFactsByPath, [&](const auto& f) { return hasAnchor(f); })
            || hasAnchor(p.defaultInfo) || any(p.instanceInfoByPath, [&](const auto& i) { return hasAnchor(i); })
            || any(p.objectInfoByPath, [&](const auto& i) { return hasAnchor(i); });
    }

    void apply(SemanticSymbolPresentation& p) const
    {
        if (hasAnchor(p.defaultDeclaredTypeFacts)) update(p.defaultDeclaredTypeFacts);
        updateValues(p.declaredTypeFactsByPath);
        if (hasAnchor(p.defaultInfo)) update(p.defaultInfo);
        updateValues(p.instanceInfoByPath);
        updateValues(p.objectInfoByPath);
    }
private:
    QString prefix;
    const TriviaPositionMap& positions;
    template<class Range, class Predicate> static bool any(const Range& range, Predicate pred) {
        return std::any_of(range.cbegin(), range.cend(), pred);
    }
    QString mapped(QString value) const {
        for (qsizetype pos = 0; (pos = value.indexOf(prefix, pos)) >= 0;) {
            const auto begin = pos + prefix.size();
            const bool boundary = !pos || value.at(pos - 1) == QLatin1Char(':') || value.at(pos - 1).isSpace()
                || value.at(pos - 1) == QChar(0x1f);
            pos = begin;
            if (!boundary) continue;
            const auto end = value.indexOf(QLatin1Char('|'), begin);
            if (end <= begin) continue;
            bool ok = false;
            const int old = QStringView(value).sliced(begin, end - begin).toInt(&ok);
            if (!ok || old < 0) continue;
            const int next = positions.map(old, false);
            if (next != old) value.replace(begin, end - begin, QString::number(next));
        }
        return value;
    }
    bool moved(const QString& id) const { return mapped(id) != id; }
    bool hasAnchor(const SemanticElaboratedSymbolInfo& info) const {
        return any(info.structuredLeaves, [&](const auto& leaf) { return moved(leaf.canonicalTypeId); });
    }
    bool hasAnchor(const SemanticDeclaredTypeFacts& f) const {
        return moved(f.evidenceId) || moved(f.canonicalTypeId) || moved(f.rootTypeId)
            || any(f.typedefChain, [&](const auto& t) { return moved(t.declarationIdentity) || moved(t.targetTypeId); })
            || any(f.constants.parameters, [&](const auto& p) { return moved(p.identity); });
    }
    template<class T> void updateValues(QMap<QString,T>& values) const {
        const auto original = values;
        for (auto it = original.cbegin(); it != original.cend(); ++it)
            if (hasAnchor(it.value())) update(values[it.key()]);
    }
    void ids(QStringList& values) const {
        for (auto& id : values) id = mapped(id);
    }
    void update(SemanticElaboratedSymbolInfo& info) const {
        for (auto& leaf : info.structuredLeaves) leaf.canonicalTypeId = mapped(leaf.canonicalTypeId);
    }
    void update(SemanticDeclaredTypeFacts& f) const {
        for (auto* id : {&f.evidenceId, &f.rootTypeId, &f.canonicalTypeId, &f.declarationShapeId,
                         &f.constants.evidenceId, &f.constants.failureReason, &f.failureReason}) *id = mapped(*id);
        for (auto& d : f.dimensions) {
            d.evidenceId = mapped(d.evidenceId);
            d.leftEvaluationNodeId = mapped(d.leftEvaluationNodeId);
            d.rightEvaluationNodeId = mapped(d.rightEvaluationNodeId);
        }
        for (auto& t : f.typedefChain)
            for (auto* id : {&t.sourceTypeId, &t.targetTypeId, &t.declarationIdentity, &t.evidenceId}) *id = mapped(*id);
        for (auto& node : f.constants.evaluationNodes) {
            node.id = mapped(node.id);
            node.evidenceId = mapped(node.evidenceId);
            ids(node.operandIds);
            ids(node.parameterDependencyIds);
        }
        for (auto& p : f.constants.parameters) {
            p.identity = mapped(p.identity);
            p.rootEvaluationNodeId = mapped(p.rootEvaluationNodeId);
            p.evidenceId = mapped(p.evidenceId);
            ids(p.dependencyIds);
        }
    }
};
