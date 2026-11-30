#ifndef EFFECTIVEVALUESERVICE_H
#define EFFECTIVEVALUESERVICE_H

#include <zeroslack/semantic/semanticindex.h>
#include <zeroslack/semantic/symbolpresentationservice.h>

#include <QList>
#include <QHash>
#include <QReadWriteLock>
#include <QString>
#include <QStringList>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>

enum class EffectiveValueStatus {
    Unavailable,
    Current,
    Stale,
    Error
};

struct EffectiveValueQuery {
    SemanticSymbolRecord symbol;
    HierarchyInstanceContext instanceContext;
    QString documentText;
    std::uint64_t documentRevision = 0;
};

struct EffectiveValueResult {
    EffectiveValueStatus status = EffectiveValueStatus::Unavailable;
    // Slang-provided declaration-anchor equivalence. Consumers may suppress
    // a redundant value only when this is true.
    bool sourceTextDisplaysEffectiveValue = false;
    QString symbolIdentity;
    SymbolStableKey semanticSymbolKey;
    SemanticSymbolLocation sourceRange;
    QString stableSourceIdentity;
    QString symbolName;
    QString declarationText;
    QString expressionText;
    // Lossless semantic value from Slang.
    QString valueText;
    // Optional consumer-facing rendering from the same Slang value. For
    // enum members this is plain decimal when fully known, otherwise the
    // exact X / Z-preserving representation.
    QString displayValueText;
    QString resolvedTypeText;
    QString packedDimensionsText;
    QString unpackedDimensionsText;
    QString unpackedElementCountText;
    QString bitWidthText;
    QString signednessText;
    QString interfaceName;
    QString modportName;
    QString enumTypeName;
    QString enumUnderlyingBitWidthText;
    SemanticEffectiveScopeKind effectiveScopeKind =
        SemanticEffectiveScopeKind::Unknown;
    QString qualifiedScopePath;
    QString scopePath;
    QString instancePath;
    QString provenance;
    QString failureReason;
    bool instanceBound = false;
    bool defaultEvaluation = false;
    std::uint64_t computationRevision = 0;
    std::uint64_t requestedDocumentRevision = 0;
    std::uint64_t computedDocumentRevision = 0;
    std::uint64_t workspaceRevision = 0;

    bool available() const
    {
        return status == EffectiveValueStatus::Current
            || status == EffectiveValueStatus::Stale;
    }

    bool current() const
    {
        return status == EffectiveValueStatus::Current;
    }
};

enum class EffectiveValueFactKind {
    ParameterOverride,
    PartSelectWidth,
    GenerateCount,
    ConcatenationWidth
};

struct EffectiveValueFact {
    EffectiveValueFactKind kind =
        EffectiveValueFactKind::ParameterOverride;
    EffectiveValueStatus status = EffectiveValueStatus::Unavailable;
    QString fileName;
    int startPosition = -1;
    int endPosition = -1;
    int line = 0;
    QString expressionText;
    QString valueText;
    QString resolvedTypeText;
    QString packedDimensionsText;
    QString unpackedDimensionsText;
    QString unpackedElementCountText;
    QString bitWidthText;
    QString signednessText;
    // The elaborated object whose value was evaluated. For a parameter
    // override this is the child instance receiving the override.
    QString instancePath;
    // The instance whose source declaration contains the display anchor. It
    // differs from instancePath for an override written in a parent module.
    QString anchorInstancePath;
    SemanticEffectiveScopeKind effectiveScopeKind =
        SemanticEffectiveScopeKind::Unknown;
    QString qualifiedScopePath;
    QString scopePath;
    QString provenance;
    QString failureReason;
    QString stableSourceIdentity;
    // Slang-provided equivalence for the expression at this fact's own
    // source anchor (for example a parameter override expression).
    bool sourceTextDisplaysEffectiveValue = false;
    bool defaultEvaluation = false;
    std::uint64_t computationRevision = 0;
    std::uint64_t documentRevision = 0;

    QString sourceIdentityAtAnchor() const
    {
        return QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8")
            .arg(fileName).arg(startPosition).arg(endPosition).arg(int(kind)).arg(int(effectiveScopeKind))
            .arg(qualifiedScopePath, instancePath, anchorInstancePath);
    }

    bool isValid() const
    {
        return !fileName.isEmpty()
            && startPosition >= 0
            && endPosition >= startPosition;
    }
};

struct EffectiveLiteralResult {
    bool available = false;
    bool integral = false;
    int packedRank = 0;
    int unpackedRank = 0;
    QString numericValueText;
    QString valueText;
    QStringList radixRepresentations;
    QString bitWidthText;
    QString signednessText;
    QString failureReason;
};

class EffectiveValueService
{
public:
    struct PreparedFactsState;
    struct RetiredFactsState;
    struct PreparedFactsInstallResult {
        bool accepted = false;
        std::shared_ptr<RetiredFactsState> retired;
    };
    struct DocumentSnapshot;

    static EffectiveValueService* getInstance();

    explicit EffectiveValueService(
        SemanticIndex* semanticIndex = nullptr,
        std::shared_ptr<const DocumentSnapshot> documentSnapshot = {});

    void setSemanticIndex(SemanticIndex* semanticIndex);
    std::uint64_t beginComputation(
        const QStringList& affectedFiles = {});
    bool isComputationCurrent(
        const QString& fileName,
        std::uint64_t computationRevision) const;
    bool isComputationCurrent(
        const QStringList& fileNames,
        std::uint64_t computationRevision) const;
    EffectiveValueResult resolve(const EffectiveValueQuery& query) const;
    void publishDocumentFacts(
        const QString& fileName,
        const QString& documentText,
        QList<EffectiveValueFact> facts,
        std::uint64_t computationRevision,
        std::uint64_t documentRevision = 0,
        const QString& preparedContentFingerprint = QString());
    static std::shared_ptr<PreparedFactsState> prepareDocumentFactsState(
        QHash<QString, QList<EffectiveValueFact>> factsByFile,
        const QHash<QString, QString>& contentsByFile,
        const QHash<QString, QString>& contentFingerprintsByFile,
        const QHash<QString, std::uint64_t>& documentRevisionsByFile,
        std::uint64_t computationRevision);
    static std::shared_ptr<PreparedFactsState> mergedFactsState(
        const std::shared_ptr<PreparedFactsState>& base,
        const std::shared_ptr<PreparedFactsState>& delta);
    std::shared_ptr<PreparedFactsState> capturePublishedFacts() const;
    static QList<EffectiveValueFact> capturedFacts(
        const std::shared_ptr<PreparedFactsState>& state,
        const QString& fileName, const QString& content);
    static qsizetype logicalFactsBytes(const std::shared_ptr<PreparedFactsState>& state);
    bool canInstallPreparedDocumentFacts(
        const std::shared_ptr<PreparedFactsState>& state) const;
    // commit must not emit signals or call back into this service. It runs
    // after facts validation under the same lock as the facts installation.
    PreparedFactsInstallResult installPreparedDocumentFacts(
        std::shared_ptr<PreparedFactsState> state,
        bool replaceAll,
        const std::function<bool()>& commit);
    QList<EffectiveValueFact> factsForDocument(
        const QString& fileName,
        const QString& documentText,
        const HierarchyInstanceContext& instanceContext = {},
        std::uint64_t documentRevision = 0,
        const std::function<bool()>& cancelled = {}) const;
    std::shared_ptr<const DocumentSnapshot> snapshotForDocument(
        const QString& fileName) const;
    void invalidateDocumentFacts(const QString& fileName);
    void clearPublishedFacts();
    static EffectiveLiteralResult evaluateLiteral(
        const QString& expressionText,
        bool stringLiteral = false,
        const QHash<QString, QString>& constants = {});
    static QString documentContentFingerprint(const QString& text);

    static QString stableSourceIdentity(
        const SemanticSymbolRecord& symbol);

private:
    struct PublishedFacts {
        QString contentFingerprint;
        QList<EffectiveValueFact> facts;
        std::uint64_t computationRevision = 0;
        std::uint64_t documentRevision = 0;
    };

    SemanticIndex* index = nullptr;
    mutable QReadWriteLock factsLock;
    QHash<QString, PublishedFacts> factsByFile;
    QHash<QString, std::uint64_t> requestedRevisionByFile;
    std::atomic<std::uint64_t> nextComputationRevision{0};
    std::shared_ptr<const DocumentSnapshot> readSnapshot;

    SemanticIndex* semanticIndex() const;
    bool preparedFactsCurrentLocked(const PreparedFactsState& state) const;
    void registerComputation(
        std::uint64_t computationRevision,
        const QStringList& affectedFiles);
    std::uint64_t requestedRevisionForDocument(
        const QString& fileName) const;
};

#endif // EFFECTIVEVALUESERVICE_H
