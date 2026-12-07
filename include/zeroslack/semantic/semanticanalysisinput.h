#ifndef SEMANTICANALYSISINPUT_H
#define SEMANTICANALYSISINPUT_H

#include <zeroslack/semantic/semanticanalysisrequest.h>
#include <QByteArray>
#include <QSet>
#include <memory>
#include <functional>

// Value-only input envelope. It also records unsuccessful include candidates:
// a newly created, higher-priority header invalidates the old result.
struct SemanticCapturedSource {
    QString text;
    bool readable = false;
    bool overridden = false;
    QByteArray rawSha256; // Present only for disk captures, from the same read.
    bool operator==(const SemanticCapturedSource&) const = default;
};

// Persistent caches retain the same positive and negative lookup evidence as
// the worker input, without retaining source text or relying on mtimes.
struct SemanticSourceFingerprint {
    bool readable = false;
    QByteArray sha256;
    bool operator==(const SemanticSourceFingerprint&) const = default;
};

struct SemanticInputFingerprint {
    QString projectIdentity;
    QHash<QString, SemanticSourceFingerprint> sources;
};

struct SemanticAnalysisInput {
    QString projectIdentity;
    std::uint64_t generation = 0;
    QHash<QString, SemanticCapturedSource> sources;
    QHash<QString, std::uint64_t> documentRevisions;
    QStringList watchFiles;
    QStringList watchDirectories;
    bool equivalentTo(const SemanticAnalysisInput& other) const;
    qsizetype logicalBytes() const;
    SemanticInputFingerprint fingerprint() const;
};

// Worker-owned capture builder, sealed into a shared const envelope on return.
// No Slang objects and no QObject / document pointers cross the worker boundary.
class SemanticInputCapture {
public:
    explicit SemanticInputCapture(const SemanticAnalysisRequest& request);
    // Virtual source stores can supply their own filename comparison policy.
    SemanticInputCapture(const SemanticAnalysisRequest& request, std::function<QString(const QString&)> sourceKey);
    QString sourceKey(const QString& path) const { return resolveSourceKey(path); }
    static QString pathKey(const QString& path);
    static bool containsPath(const QStringList& paths, const QString& path);
    static bool matchesFingerprint(const SemanticInputFingerprint& fingerprint,
                                   const ProjectSnapshot& project);
    const SemanticCapturedSource& source(const QString& path);
    bool capture(const QStringList& paths, const std::function<bool()>& cancelled);
    QHash<QString, QString> contents() const;
    bool stillMatchesDisk(const std::function<bool()>& cancelled) const;
    void beginCompilationObservation() { compilationObservation = true; observedPaths.clear(); }
    std::shared_ptr<const SemanticAnalysisInput> seal() const;
    const SemanticAnalysisInput& input() const { return captured; }
private:
    std::function<QString(const QString&)> resolveSourceKey;
    SemanticAnalysisInput captured;
    QSet<QString> observedPaths;
    bool compilationObservation = false;
    static SemanticCapturedSource read(const QString& path);
};

#endif
