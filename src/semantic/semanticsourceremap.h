#ifndef SEMANTICSOURCEREMAP_H
#define SEMANTICSOURCEREMAP_H

#include "effectivevalueservice.h"
#include "semanticanalysisrequest.h"

#include <QList>
#include <QString>
#include <memory>

class SemanticIndexSnapshot;
class TriviaPositionMap;

class SemanticSourceRemapper
{
public:
    static bool canRemapSnapshot(const SemanticIndexSnapshot& snapshot,
                                 const QString& fileName);
    static std::shared_ptr<const SemanticIndexSnapshot> remapSnapshot(
        std::shared_ptr<const SemanticIndexSnapshot> snapshot,
        const QString& fileName,
        const QString& oldText,
        const QString& newText,
        const SourceTextDelta& delta,
        std::uint64_t documentRevision = 0,
        std::uint64_t computationRevision = 0);

    static QList<EffectiveValueFact> remapEffectiveFacts(
        QList<EffectiveValueFact> facts,
        const QString& fileName,
        const QString& oldText,
        const QString& newText,
        const SourceTextDelta& delta,
        std::uint64_t documentRevision = 0);
private:
    friend class IncrementalSemanticAnalysisWorker;
    static std::shared_ptr<const SemanticIndexSnapshot> remapCompatibleSnapshot(
        std::shared_ptr<const SemanticIndexSnapshot> snapshot, const QString& fileName,
        const QString& oldText, const QString& newText, const TriviaPositionMap& positions,
        std::uint64_t documentRevision, std::uint64_t computationRevision, QList<EffectiveValueFact>& facts);
};

#endif // SEMANTICSOURCEREMAP_H
