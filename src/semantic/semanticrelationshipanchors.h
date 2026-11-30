#pragma once

#include "semanticindex.h"

inline QString instanceLocationSuffix(const SemanticSourceRange& range)
{
    return range.line > 0 ? QStringLiteral("@%1:%2").arg(range.line).arg(range.column) : QString();
}

inline void relocateRelationshipEvidence(SemanticRelationship& edge, const SemanticSourceRange& range)
{
    const auto& old = edge.evidenceRange;
    if (!edge.signalDependency && edge.provenance == RelationshipProvenance::SlangExtracted) {
        if (range.line != old.line) {
            const auto suffix = QStringLiteral(" at line %1").arg(old.line);
            if (edge.evidenceText.endsWith(suffix))
                edge.evidenceText = edge.evidenceText.chopped(suffix.size()) + QStringLiteral(" at line %1").arg(range.line);
        }
        if (edge.type == SymbolRelationshipEngine::INSTANTIATES) {
            const auto suffix = instanceLocationSuffix(old);
            if (!suffix.isEmpty() && edge.toAccessPath.endsWith(suffix))
                edge.toAccessPath = edge.toAccessPath.chopped(suffix.size()) + instanceLocationSuffix(range);
        }
    }
    edge.evidenceRange = range;
}
