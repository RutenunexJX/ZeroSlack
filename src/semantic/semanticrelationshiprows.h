#pragma once

#include <zeroslack/semantic/semanticindex.h>
#include <QHash>
#include <algorithm>
#include <deque>
#include <tuple>

// The occurrence holds the actual wiring. The immutable template holds bound
// declarations, both bit ranges, source evidence and all other relationship fields.
class SemanticRelationshipRows {
public:
    struct Occurrence {
        int pattern;
        int fromObject;
        int toObject;
        int process;
        bool operator==(const Occurrence&) const = default;
        friend size_t qHash(const Occurrence& row, size_t seed = 0) noexcept {
            return qHashMulti(seed,row.pattern,row.fromObject,row.toObject,row.process);
        }
    };
    using Object = std::pair<QString, QString>; // instance and full object path

    qsizetype size() const { return occurrences.size(); }
    const SemanticRelationship& pattern(int index) const { return patterns[occurrences.at(index).pattern]; }
    const QString& instance(int index, bool from) const {
        const auto& row = occurrences.at(index);
        return objects.at(from ? row.fromObject : row.toObject).first;
    }
    SemanticRelationship at(int index) const {
        const auto& row = occurrences.at(index);
        auto edge = patterns[row.pattern];
        if (!edge.signalDependency) return edge;
        const auto& from = objects.at(row.fromObject);
        const auto& to = objects.at(row.toObject);
        const auto& process = processes.at(row.process);
        const auto& original = *edge.signalDependency;
        if (original.fromInstance == from.first && original.fromObject == from.second
            && original.toInstance == to.first && original.toObject == to.second && original.processId == process)
            return edge;
        auto detail = std::make_shared<SemanticSignalDependency>(original);
        detail->fromInstance = from.first;
        detail->fromObject = from.second;
        detail->toInstance = to.first;
        detail->toObject = to.second;
        detail->processId = process;
        edge.signalDependency = std::move(detail);
        return edge;
    }
    qsizetype patternCount() const { return qsizetype(patterns.size()); }
private:
    friend class SemanticRelationshipRowsBuilder;
    friend class SemanticIndexSnapshot;
    friend class SemanticWorkspaceCache;
    friend class SemanticRelationshipCacheCodec;
    QList<Occurrence> occurrences;
    std::deque<SemanticRelationship> patterns;
    QList<Object> objects;
    QStringList processes;
};

class SemanticRelationshipRowsBuilder {
    static auto range(const SemanticSourceRange& r) {
        return std::tie(r.fileName,r.line,r.column,r.endLine,r.endColumn,r.position,r.length);
    }
    static auto fields(const SemanticRelationship& e) {
        return std::tie(e.fromId,e.toId,e.type,e.provenance,e.confidence,e.evidenceText,
                        e.fromAccessPath,e.toAccessPath,e.exactValueForward);
    }
    static auto detail(const SemanticSignalDependency& d) {
        return std::tie(d.kind,d.boundary,d.fromBits.known,d.fromBits.low,d.fromBits.high,
                        d.toBits.known,d.toBits.low,d.toBits.high,d.processKind,d.complete,
                        d.referenceRole,d.bitwiseForward);
    }
    template<class Tuple> static size_t hash(size_t seed, const Tuple& tuple) {
        return std::apply([seed](const auto&... v){ return qHashMulti(seed,v...); },tuple);
    }
    struct Pattern {
        const SemanticRelationship* edge;
        const SemanticSignalDependency* signal;
        bool operator==(const Pattern& other) const {
            const auto& a = *edge;
            const auto& b = *other.edge;
            if (fields(a)!=fields(b) || range(a.evidenceRange)!=range(b.evidenceRange)
                || bool(signal)!=bool(other.signal)) return false;
            if (!signal) return true;
            const auto& x = *signal;
            const auto& y = *other.signal;
            return detail(x)==detail(y) && range(x.boundaryEvidence)==range(y.boundaryEvidence)
                && x.limitations==y.limitations && std::equal(x.sourceTrail.cbegin(),x.sourceTrail.cend(),
                    y.sourceTrail.cbegin(),y.sourceTrail.cend(),[](const auto& l,const auto& r){ return range(l)==range(r); });
        }
        size_t hashValue(size_t seed) const {
            if (!signal) return hash(hash(seed, fields(*edge)), range(edge->evidenceRange));
            // A shard normally contains one source file. Source coordinates and
            // bound handles identify a small bucket without hashing path strings
            // and evidence text for every elaborated occurrence.
            const auto& location = edge->evidenceRange;
            const auto& d = *signal;
            seed = qHashMulti(seed, edge->fromId, edge->toId, location.line, location.column,
                              d.kind, d.referenceRole, d.boundary, d.fromBits.low, d.fromBits.high,
                              d.toBits.low, d.toBits.high, d.sourceTrail.size());
            for (const auto& r : d.sourceTrail) seed = qHashMulti(seed, r.line, r.column);
            return seed;
        }
        friend size_t qHash(Pattern p,size_t seed=0) noexcept { return p.hashValue(seed); }
    };
    template<class T> static int intern(const T& value,QHash<T,int>& ids,QList<T>& table) {
        const auto found=ids.tryEmplace(value,int(table.size()));
        if (found.inserted) table.append(value);
        return found.iterator.value();
    }
public:
    explicit SemanticRelationshipRowsBuilder(SemanticRelationshipRows& rows) : rows(rows) {}
    int patternId(const SemanticRelationship& edge) {
        return internPattern(edge, edge.signalDependency.get());
    }
    int objectId(const SemanticRelationshipRows::Object& object) {
        return intern(object, objectIds, rows.objects);
    }
    int processId(const QString& process) {
        return intern(process, processIds, rows.processes);
    }
    void append(const SemanticRelationship& edge) { append(edge, edge.signalDependency.get()); }
    void appendSignal(const SemanticRelationship& edge, const SemanticSignalDependency& fact) { append(edge, &fact); }
private:
    int internPattern(const SemanticRelationship& edge, const SemanticSignalDependency* signal) {
        const auto it = patternIds.constFind({&edge, signal});
        if (it != patternIds.cend()) return *it;
        const int id = int(rows.patterns.size());
        auto& stored = rows.patterns.emplace_back(edge);
        if (signal != edge.signalDependency.get()) stored.signalDependency = std::make_shared<SemanticSignalDependency>(*signal);
        patternIds.insert({&stored, stored.signalDependency.get()}, id);
        return id;
    }
    void append(const SemanticRelationship& edge, const SemanticSignalDependency* signal) {
        SemanticRelationshipRows::Occurrence row{internPattern(edge, signal),-1,-1,-1};
        if (signal) {
            const auto& d=*signal;
            row.fromObject=objectId({d.fromInstance,d.fromObject});
            row.toObject=objectId({d.toInstance,d.toObject});
            row.process=processId(d.processId);
        }
        rows.occurrences.append(row);
    }
    SemanticRelationshipRows& rows;
    QHash<Pattern,int> patternIds;
    QHash<SemanticRelationshipRows::Object,int> objectIds;
    QHash<QString,int> processIds;
};
