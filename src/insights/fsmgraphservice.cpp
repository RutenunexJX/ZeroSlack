#include "fsmgraphservice.h"

#include "fsmprocedure.h"
#include "symboltaxonomy.h"
#include <slang/numeric/SVInt.h>

#include <QMap>
#include <QSet>
#include <algorithm>
#include <stdexcept>

std::unique_ptr<FsmGraphService> FsmGraphService::instance = nullptr;

namespace {
void checkReportCancellation(const std::function<bool()>& isCancelled)
{
    if (isCancelled && isCancelled())
        throw std::runtime_error("FSM report cancelled");
}
struct FsmPairCandidate {
    SemanticSymbolRecord currentState;
    SemanticSymbolRecord nextState;
    QList<SemanticSymbolRecord> states;
};

SemanticSymbolRecord missingFsmRecord()
{
    return {};
}

SemanticSymbolRecord stateRecordByName(
    const QList<SemanticSymbolRecord>& states,
    const QString& stateName)
{
    for (const SemanticSymbolRecord& state : states) {
        if (state.name == stateName)
            return state;
    }
    return missingFsmRecord();
}

RtlInsightCodeLink codeLinkForRecord(const SemanticSymbolRecord& record)
{
    return RtlInsightLink::fromFileLine(record.location.fileName,
                                        record.location.startLine,
                                        record.location.startColumn);
}

QString displayNameForRecord(
    const SemanticSymbolRecord& record,
    const QString& defaultName = QString())
{
    if (!record.name.isEmpty())
        return record.name;
    return defaultName;
}

SymbolTaxonomy::SemanticMetadata metadataForRecord(
    const SemanticSymbolRecord& record)
{
    return semanticMetadataForSymbolRecord(record);
}

QString typeDisplayNameForRecord(const SemanticSymbolRecord& record)
{
    return SymbolTaxonomy::symbolTypeLabel(metadataForRecord(record));
}

QString sourceRoleDisplayNameForRecord(const SemanticSymbolRecord& record)
{
    return SymbolTaxonomy::sourceRoleDisplayName(
        metadataForRecord(record).sourceRole);
}

QString moduleDisplayNameForRecord(const SemanticSymbolRecord& record)
{
    if (!record.owner.name.isEmpty())
        return record.owner.name;
    if (record.owner.kind == SymbolTaxonomy::SymbolOwnerScope::Global)
        return QStringLiteral("global");
    return QStringLiteral("global");
}

QString rawTypeTextForRecord(const SemanticSymbolRecord& record)
{
    return record.type.rawTypeText;
}

bool isInsideModule(const SemanticSymbolRecord& record,
                    const SemanticSymbolRecord& moduleRecord);
bool isStateCarrierRecord(const SemanticSymbolRecord& record);
SemanticSymbolRecord stateCarrierByName(
    const QList<SemanticSymbolRecord>& moduleRecords,
    const QString& name);
SemanticSymbolRecord stateValueRecordByName(
    const QList<SemanticSymbolRecord>& moduleRecords,
    const QList<SemanticSymbolRecord>& allRecords,
    const SemanticSymbolRecord& stateRegister,
    const QString& name);
QString stateDetailDisplayName(const SemanticSymbolRecord& state);
void sortRecords(QList<SemanticSymbolRecord>& records);
SemanticSymbolRecord syntheticStateRecord(const SemanticSymbolRecord&, const QString&);
using FsmProcedure::Model;
using FsmProcedure::Guard;
using FsmProcedure::Write;
using FsmProcedure::Comparison;

bool inequality(Comparison op)
{
    return op == Comparison::NotEqual || op == Comparison::CaseNotEqual || op == Comparison::WildNotEqual;
}

QString stateName(QString name)
{
    const auto parts = name.split(QStringLiteral("::"));
    for (const auto& part : parts) {
        if (part.isEmpty()) return {};
        for (const auto& ch : part)
            if (!ch.isLetterOrNumber() && ch != '_' && ch != '$' && ch != QChar(39)) return {};
    }
    return parts.last();
}

bool resetLevel(const Guard& gate, const Model& model, int process, bool* active)
{
    QString name = gate.expression;
    bool high = gate.positive != gate.logicalNot;
    if (!gate.selector.isEmpty() && !gate.caseItem && gate.values.size() == 1) {
        const QString value = gate.values.first();
        if (value != "1'b0" && value != "1'b1" && value != "0" && value != "1") return false;
        name = gate.selector;
        high = (value.endsWith('1') == high) != inequality(gate.comparison);
    }
    const auto event = model.resetLevels.constFind(qMakePair(process,name));
    if (event != model.resetLevels.cend()) {
        *active = high == event.value();
        return true;
    }
    const auto lower = name.toLower();
    const auto leaf = lower.section('.',-1);
    if (leaf != "rst" && leaf != "reset" && leaf != "rstn" && leaf != "resetn" &&
        leaf != "rst_n" && leaf != "reset_n" && leaf != "arst" && leaf != "arst_n") return false;
    if (name.contains(' ') || name.contains('(') || name.contains('[')) return false;
    const bool activeHigh = !lower.endsWith("_n") && !lower.endsWith("rstn") && !lower.endsWith("resetn");
    *active = high == activeHigh;
    return true;
}

QStringList selectedValues(const Guard& gate, const QString& reg)
{
    if (gate.selector == reg) return gate.values;
    if (!gate.caseItem && gate.values.size() == 1 && gate.values.first() == reg)
        return {gate.selector};
    QStringList values;
    for (const auto& operand : gate.operands) values.append(selectedValues(operand,reg));
    return values;
}

QList<FsmPairCandidate> syntaxCandidates(const Model& model, const SemanticSymbolRecord& module,
    const QList<SemanticSymbolRecord>& records, const QList<SemanticSymbolRecord>& all,
    const std::function<bool()>& cancel, const QString& selectedSignal = {})
{
    QList<FsmPairCandidate> result;
    // A wire copied into a register is a next-state carrier only if a
    // combinational process actually computes it. Runtime input data is a target expression.
    QSet<QString> combinationalTargets;
    QList<QPair<QString,QString>> pairs;
    QSet<QString> pairedRegisters;
    for (const auto& write : model.writes)
        if (!write.clocked) combinationalTargets.insert(write.target);
    for (const auto& write : model.writes) {
        if (!write.clocked || write.target == write.value || !combinationalTargets.contains(write.value)) continue;
        if (!stateCarrierByName(records,write.value).isValid()) continue;
        const auto pair = qMakePair(write.target,write.value);
        if (!pairs.contains(pair)) pairs.append(pair);
        pairedRegisters.insert(write.target);
    }
    for (const auto& write : model.writes) {
        if (!write.clocked || pairedRegisters.contains(write.target)) continue;
        for (const auto& gate : write.guards) {
            if (selectedValues(gate,write.target).isEmpty()) continue;
            const auto pair = qMakePair(write.target,QString());
            if (!pairs.contains(pair)) pairs.append(pair);
        }
    }
    for (const auto& pair : pairs) {
        checkReportCancellation(cancel);
        if (!selectedSignal.isEmpty() && pair.first != selectedSignal && pair.second != selectedSignal) continue;
        auto reg = stateCarrierByName(records,pair.first);
        auto next = stateCarrierByName(records,pair.second);
        if (!reg.isValid()) continue;
        QSet<QString> names;
        bool selectsState = false;
        for (const auto& assign : model.writes) {
            if (assign.target != next.name && assign.target != reg.name) continue;
            auto value = stateName(assign.value);
            if (stateValueRecordByName(records,all,reg,value).isValid()) names.insert(value);
            for (const auto& condition : assign.guards) {
                const auto labels = selectedValues(condition,reg.name);
                if (labels.isEmpty()) continue;
                selectsState = true;
                for (const auto& label : labels) {
                    auto name = stateName(label);
                    if (stateValueRecordByName(records,all,reg,name).isValid()
                        || (condition.caseItem && !name.isEmpty() && name.front().isDigit())) names.insert(name);
                }
            }
        }
        if (!selectsState || names.size() < 2) continue;
        FsmPairCandidate candidate{reg,next,{}};
        for (const auto& name : names) {
            auto state = stateValueRecordByName(records,all,reg,name);
            if (!state.isValid()) state = syntheticStateRecord(module,name);
            candidate.states.append(state);
        }
        sortRecords(candidate.states);
        result.append(candidate);
    }
    return result;
}

struct Path {
    bool possible = true;
    bool selectedState = false;
    QStringList terms;
};

void addTerm(Path& path, const QString& term)
{
    if (term.isEmpty() || path.terms.contains(term)) return;
    if (path.terms.contains(FsmProcedure::negated(term))) path.possible = false;
    else path.terms.append(term);
}

struct ReducedGuard {
    // An empty expression is a known truth value after substituting the source state.
    QString expression;
    slang::logic_t truth{1};
    bool selectedState = false;
};

struct StateDomain {
    QSet<QString> names;
    QHash<QString,slang::SVInt> values;
};

std::optional<slang::SVInt> constantBits(const QString& text, const StateDomain& domain,
                                        const slang::SVInt* context = nullptr)
{
    const auto key = stateName(text);
    const auto found = domain.values.constFind(key);
    if (found != domain.values.cend()) return found.value();
    if (context && text.size() == 2 && text.front() == QChar(39)) {
        slang::SVInt bits(context->getBitWidth(), 0, false);
        const auto fill = text.back().toLower();
        if (fill == '1') bits.setAllOnes();
        else if (fill == 'x') bits.setAllX();
        else if (fill == 'z') bits.setAllZ();
        else if (fill != '0') return {};
        return bits;
    }
    if (text.isEmpty() || !text.front().isDigit()) return {};
    const auto literal = QString(text).remove('_').toLower();
    const auto quote = literal.indexOf(QChar(39));
    if (quote > 0) {
        bool ok = false;
        const auto width = literal.first(quote).toUInt(&ok);
        const auto base = quote + 1 + (literal.mid(quote + 1,1) == "s" ? 1 : 0);
        if (!ok || !width || width > 65536 || base + 1 >= literal.size()) return {};
        const QString bases = QStringLiteral("bodh");
        const int rank = int(bases.indexOf(literal[base]));
        if (rank < 0) return {};
        const int radix[] = {2,8,10,16};
        for (const auto digit : QStringView(literal).sliced(base + 1)) {
            if (digit == 'x' || digit == 'z' || digit == '?') continue;
            const auto value = QStringView(u"0123456789abcdef").indexOf(digit);
            if (value < 0 || value >= radix[rank]) return {};
        }
    } else if (!std::all_of(literal.cbegin(),literal.cend(),[](QChar c){ return c >= '0' && c <= '9'; })) {
        return {};
    }
    try { return slang::SVInt::fromString(literal.toStdString()); }
    catch (const std::invalid_argument&) { return {}; }
}

slang::logic_t compareBits(const slang::SVInt& left, const slang::SVInt& right, Comparison op)
{
    slang::logic_t equal;
    if (op == Comparison::CaseEqual || op == Comparison::CaseNotEqual)
        equal = slang::logic_t(exactlyEqual(left,right));
    else if (op == Comparison::WildEqual || op == Comparison::WildNotEqual)
        equal = condWildcardEqual(left,right);
    else equal = left == right;
    return inequality(op) ? !equal : equal;
}

ReducedGuard evaluateGuard(const Guard& gate, const Write& write, const QString& reg,
                           const QString& source, const Model& model, const StateDomain& domain,
                           bool resetAsserted)
{
    ReducedGuard result;
    bool resetActive = false;
    if (write.clocked && gate.operands.isEmpty() && resetLevel(gate,model,write.process,&resetActive))
        return {{},slang::logic_t(resetActive == resetAsserted),false};
    if (gate.unresolved) {
        result.expression = QStringLiteral("Unresolved condition (%1)").arg(gate.expression);
    } else if (!gate.operands.isEmpty()) {
        QStringList terms;
        result.truth = slang::logic_t(!gate.alternative);
        for (const auto& operand : gate.operands) {
            const auto part = evaluateGuard(operand,write,reg,source,model,domain,resetAsserted);
            result.selectedState |= part.selectedState;
            if (part.expression.isEmpty()) {
                result.truth = gate.alternative ? result.truth | part.truth : result.truth & part.truth;
                if (!result.truth.isUnknown() && bool(result.truth) == gate.alternative) {
                    terms.clear();
                    break;
                }
            } else {
                terms.append(part.expression);
            }
        }
        result.expression = gate.alternative ? terms.join(QStringLiteral(" || ")) : FsmProcedure::conjunction(terms);
        if (!terms.isEmpty() && result.truth.isUnknown())
            result.expression = QStringLiteral("Unresolved condition (%1)").arg(gate.expression);
    } else {
        const auto values = selectedValues(gate,reg);
        if (values.isEmpty()) result.expression = gate.expression;
        else if (gate.comparison != Comparison::None && gate.values.size() == 1) {
            result.selectedState = true;
            const bool regOnLeft = gate.selector == reg;
            const auto from = constantBits(source,domain);
            const auto other = constantBits(regOnLeft ? gate.values.first() : gate.selector,domain,
                                            from ? &*from : nullptr);
            if (from && other)
                result.truth = regOnLeft ? compareBits(*from,*other,gate.comparison)
                                         : compareBits(*other,*from,gate.comparison);
            else
                result.expression = QStringLiteral("Unresolved condition (%1)").arg(gate.expression);
        } else {
            result.selectedState = true;
            bool matched = false, dynamic = false;
            for (const auto& value : values) {
                const auto name = stateName(value);
                matched |= name == source;
                dynamic |= !domain.names.contains(name);
            }
            if (!matched && dynamic) result.expression = QStringLiteral("Unresolved condition (%1)").arg(gate.expression);
            else result.truth = slang::logic_t(matched);
        }
    }
    if (gate.logicalNot) {
        if (result.expression.isEmpty()) result.truth = !result.truth;
        else result.expression = FsmProcedure::negated(result.expression);
    }
    if (!gate.positive) {
        // An if takes its else branch for both zero and X. Logical ! preserves X.
        if (result.expression.isEmpty()) result.truth = slang::logic_t(!bool(result.truth));
        else result.expression = FsmProcedure::negated(result.expression);
    }
    return result;
}

Path pathFor(const Write& write, const QString& reg, const QString& source, const Model& model,
             const StateDomain& domain, bool resetAsserted)
{
    Path path;
    for (const auto& gate : write.guards) {
        const auto reduced = evaluateGuard(gate,write,reg,source,model,domain,resetAsserted);
        path.selectedState |= reduced.selectedState;
        if (reduced.expression.isEmpty()) path.possible &= bool(reduced.truth);
        else addTerm(path,reduced.expression);
        if (!path.possible) break;
    }
    return path;
}

struct Outcome {
    const Write* write;
    Path path;
};

QList<Outcome> outcomes(const QList<const Write*>& writes, const QString& reg, const QString& from,
                        const Model& model, const StateDomain& domain, bool resetAsserted = false)
{
    QList<Outcome> active;
    for (const auto* write : writes) {
        const auto later = pathFor(*write,reg,from,model,domain,resetAsserted);
        if (!later.possible) continue;
        for (auto& earlier : active) {
            if (!earlier.path.possible || earlier.write->process != write->process) continue;
            QStringList difference;
            bool exclusive = false;
            for (const auto& term : later.terms) {
                if (earlier.path.terms.contains(FsmProcedure::negated(term))) { exclusive = true; break; }
                if (!earlier.path.terms.contains(term)) difference.append(term);
            }
            if (exclusive) continue;
            if (difference.isEmpty()) earlier.path.possible = false;
            else addTerm(earlier.path,FsmProcedure::negated(FsmProcedure::conjunction(difference)));
        }
        active.append({write,later});
    }
    return active;
}

struct FsmBehavior {
    QString reset;
    QList<FsmTransition> edges;
};

bool mentionsReset(const Guard& guard, const Model& model, int process)
{
    bool active;
    if (guard.operands.isEmpty()) return resetLevel(guard,model,process,&active);
    return std::any_of(guard.operands.cbegin(),guard.operands.cend(),
                       [&](const Guard& child) { return mentionsReset(child,model,process); });
}

QString uniqueReset(const QList<const Write*>& writes, const QString& reg,
                    const Model& model, const StateDomain& domain)
{
    QMap<int,QList<const Write*>> processes;
    bool hasReset = false;
    for (const auto* write : writes) {
        processes[write->process].append(write);
        for (const auto& guard : write->guards)
            hasReset |= mentionsReset(guard,model,write->process);
    }
    if (!hasReset) return {};
    auto priorStates = domain.names.values();
    priorStates.append(QString()); // Also allow an unused encoding or an unknown power-up value.
    QString unique;
    for (auto it = processes.cbegin(); it != processes.cend(); ++it) {
        // The register retains its previous, unknown value until a write wins.
        Write hold;
        hold.process = it.key();
        hold.clocked = true;
        auto ordered = it.value();
        ordered.prepend(&hold);
        for (const auto& prior : priorStates) {
            for (const auto& outcome : outcomes(ordered,reg,prior,model,domain,true)) {
                if (!outcome.path.possible) continue;
                const auto target = stateName(outcome.write->value);
                if (!domain.names.contains(target) || (!unique.isEmpty() && unique != target)) return {};
                unique = target;
            }
        }
    }
    return unique;
}

FsmBehavior behavior(const Model& model, const FsmPairCandidate& candidate, const QString& instancePath,
                     const std::function<bool()>& cancel)
{
    FsmBehavior result;
    const auto& reg = candidate.currentState.name;
    const auto& next = candidate.nextState.name;
    QStringList sources;
    for (const auto& state : candidate.states) sources.append(state.name);
    StateDomain domain{QSet<QString>(sources.cbegin(),sources.cend()),{}};
    const auto infoForInstance = [&](const SemanticSymbolRecord& symbol) -> const SemanticElaboratedSymbolInfo& {
        const auto& info = symbol.presentation;
        const auto found = info.instanceInfoByPath.constFind(instancePath);
        return found == info.instanceInfoByPath.cend() ? info.defaultInfo : found.value();
    };
    for (const auto& value : infoForInstance(candidate.currentState).enumValues) {
        if (value.available) {
            if (auto bits = constantBits(value.valueText,domain)) domain.values.insert(value.name,*bits);
        }
    }
    for (const auto& state : candidate.states) {
        if (!domain.values.contains(state.name)) {
            if (auto bits = constantBits(infoForInstance(state).valueText,domain))
                domain.values.insert(state.name,*bits);
        }
    }
    QList<const Write*> regWrites, nextWrites;
    bool defaultSource = false;
    for (const auto& write : model.writes) {
        if (write.clocked && write.target == reg) {
            regWrites.append(&write);
        } else if (!write.clocked && write.target == next) {
            nextWrites.append(&write);
        } else continue;
        for (const auto& gate : write.guards)
            if (gate.caseItem && gate.selector == reg && !gate.positive) defaultSource = true;
    }
    result.reset = uniqueReset(regWrites,reg,model,domain);
    if (defaultSource) sources.append(QStringLiteral("default"));
    for (const auto& from : sources) {
        checkReportCancellation(cancel);
        auto append = [&](const Write& write, Path path) {
            if (!path.possible) return;
            QString destination = stateName(write.value);
            if (write.value == reg) {
                if (!path.selectedState || from == "default") return;
                destination = from;
            }
            FsmTransition edge;
            if (!domain.names.contains(destination)) {
                edge.unresolvedTargetExpression = write.value;
                destination = QStringLiteral("Unknown target");
            }
            edge.fromState = from;
            edge.toState = destination;
            edge.condition = FsmProcedure::conjunction(path.terms);
            edge.assignmentTarget = write.target;
            edge.line = write.source.line;
            edge.codeLink = RtlInsightLink::fromFileLine(
                write.source.fileName, write.source.line, write.source.column);
            result.edges.append(std::move(edge));
        };
        const auto updates = outcomes(regWrites,reg,from,model,domain);
        const auto decisions = outcomes(nextWrites,reg,from,model,domain);
        for (const auto& update : updates) {
            if (!update.path.possible) continue;
            if (update.write->value != next) {
                if (from != "default" || update.path.selectedState) append(*update.write,update.path);
                continue;
            }
            for (const auto& decision : decisions) {
                auto path = decision.path;
                if (from == "default" && !path.selectedState) continue;
                for (const auto& term : update.path.terms) addTerm(path,term);
                append(*decision.write,path);
            }
        }
    }
    return result;
}


}

FsmGraphService* FsmGraphService::getInstance()
{
    if (!instance)
        instance = std::make_unique<FsmGraphService>();
    return instance.get();
}

FsmGraphService::FsmGraphService(SemanticIndex* semanticIndex)
    : index(semanticIndex ? semanticIndex : SemanticIndex::getInstance())
{
}

FsmGraphService::~FsmGraphService() = default;

void FsmGraphService::setSemanticIndex(SemanticIndex* semanticIndex)
{
    index = semanticIndex ? semanticIndex : SemanticIndex::getInstance();
}

FsmGraphReport FsmGraphService::buildFsmGraph(const FsmGraphQuery& query) const
{
    checkReportCancellation(query.isCancelled);
    FsmGraphReport report;
    report.groupDisplayName = QStringLiteral("FSM Graphs");
    const SemanticSymbolRecord moduleRecord =
        resolveModule(query, &report.notFoundReason);
    if (moduleRecord.localHandle < 0) {
        report.notFoundReasonDisplayName =
            notFoundReasonDisplayName(report.notFoundReason);
        return report;
    }

    if (!moduleRecord.fsmProcedure) {
        report.notFoundReason = FsmGraphNotFoundReason::NoFsmGraph;
        report.notFoundReasonDisplayName = notFoundReasonDisplayName(report.notFoundReason);
        return report;
    }
    const auto moduleRecords = symbolsInModule(moduleRecord);
    const auto allRecords = semanticIndex()->getSymbolRecords();
    const auto selected = FsmProcedure::forInstance(*moduleRecord.fsmProcedure,query.instancePath);
    if (!selected) {
        report.notFoundReason = FsmGraphNotFoundReason::GenerateConfigurationUnavailable;
        report.notFoundReasonDisplayName = notFoundReasonDisplayName(report.notFoundReason);
        return report;
    }
    const auto& model = *selected;
    const auto candidates = syntaxCandidates(model,moduleRecord,moduleRecords,allRecords,query.isCancelled);
    for (const FsmPairCandidate& candidate : candidates) {
        checkReportCancellation(query.isCancelled);
        FsmGraph graph;
        const SemanticSymbolRecord& stateRegister = candidate.currentState;
        const SemanticSymbolRecord& nextState = candidate.nextState;
        const QList<SemanticSymbolRecord>& states = candidate.states;
        auto flow = behavior(model,candidate,query.instancePath,query.isCancelled);
        if (flow.edges.isEmpty()) continue;
        sortTransitions(flow.edges);
        fillDisplayMetadata(graph,
                            moduleRecord,
                            stateRegister,
                            nextState,
                            states,
                            flow.edges);
        for (const FsmStateRow& row : graph.stateRows) {
            if (row.stateRecord.name == flow.reset) {
                graph.initialStateDisplayName = row.stateDisplayName;
                break;
            }
        }
        report.graphs.append(graph);
    }

    report.found = !report.graphs.isEmpty();
    if (!report.found) {
        report.notFoundReason = FsmGraphNotFoundReason::NoFsmGraph;
        report.notFoundReasonDisplayName =
            notFoundReasonDisplayName(report.notFoundReason);
    } else {
        report.notFoundReason = FsmGraphNotFoundReason::None;
    }
    return report;
}

FsmSymbolRoleReport FsmGraphService::roleForSymbol(
    const FsmGraphQuery& query,
    const QString& symbolName) const
{
    if (symbolName.isEmpty())
        return roleForSymbol(FsmGraphReport{}, symbolName);
    return roleForSymbol(buildFsmGraph(query), symbolName);
}

FsmSymbolRoleReport FsmGraphService::probeRoleForSymbol(
    const FsmGraphQuery& query, const QString& symbolName) const
{
    if (symbolName.isEmpty())
        return roleForSymbol(FsmGraphReport{}, symbolName);
    checkReportCancellation(query.isCancelled);
    FsmSymbolRoleReport result;
    FsmGraphNotFoundReason reason;
    const auto module = resolveModule(query, &reason);
    if (!module.isValid()) {
        result.reasonDisplayName = notFoundReasonDisplayName(reason);
        return result;
    }
    const auto records = symbolsInModule(module);
    if (!stateCarrierByName(records,symbolName).isValid()) {
        result.reasonDisplayName = QStringLiteral("symbol is not part of a discovered FSM");
        return result;
    }
    if (!module.fsmProcedure) {
        result.reasonDisplayName = notFoundReasonDisplayName(FsmGraphNotFoundReason::NoFsmGraph);
        return result;
    }
    const auto selected = FsmProcedure::forInstance(*module.fsmProcedure,query.instancePath);
    if (!selected) {
        result.reasonDisplayName = notFoundReasonDisplayName(FsmGraphNotFoundReason::GenerateConfigurationUnavailable);
        return result;
    }
    const auto& model = *selected;
    const auto candidates = syntaxCandidates(model,module,records,semanticIndex()->getSymbolRecords(),
                                             query.isCancelled,symbolName);
    for (const auto& candidate : candidates) {
        checkReportCancellation(query.isCancelled);
        const bool next = candidate.nextState.name == symbolName;
        if (!next && candidate.currentState.name != symbolName) continue;
        if (behavior(model,candidate,query.instancePath,query.isCancelled).edges.isEmpty()) continue;
        result.inFsm = true;
        result.role = next ? FsmSymbolRole::NextState : FsmSymbolRole::CurrentState;
        return result;
    }
    result.reasonDisplayName = candidates.isEmpty()
        ? notFoundReasonDisplayName(FsmGraphNotFoundReason::NoFsmGraph)
        : QStringLiteral("symbol is not part of a discovered FSM");
    return result;
}

FsmSymbolRoleReport FsmGraphService::roleForSymbol(
    const FsmGraphReport& graphReport, const QString& symbolName)
{
    FsmSymbolRoleReport roleReport;
    if (symbolName.isEmpty()) {
        roleReport.reasonDisplayName =
            QStringLiteral("no selected symbol for state transition graph");
        return roleReport;
    }

    if (!graphReport.found) {
        roleReport.reasonDisplayName =
            graphReport.notFoundReasonDisplayName.isEmpty()
                ? QStringLiteral("symbol is not part of a discovered FSM")
                : graphReport.notFoundReasonDisplayName;
        return roleReport;
    }

    for (const FsmGraph& graph : graphReport.graphs) {
        if (graph.nextStateSignalRecord.isValid()
            && graph.nextStateSignalRecord.name == symbolName) {
            roleReport.inFsm = true;
            roleReport.role = FsmSymbolRole::NextState;
            roleReport.graph = graph;
            return roleReport;
        }
        if (graph.stateRegisterRecord.isValid()
            && graph.stateRegisterRecord.name == symbolName) {
            roleReport.inFsm = true;
            roleReport.role = FsmSymbolRole::CurrentState;
            roleReport.graph = graph;
            return roleReport;
        }
    }

    roleReport.reasonDisplayName =
        QStringLiteral("symbol is not part of a discovered FSM");
    return roleReport;
}

SemanticIndex* FsmGraphService::semanticIndex() const
{
    return index ? index : SemanticIndex::getInstance();
}

SemanticSymbolRecord FsmGraphService::resolveModule(
    const FsmGraphQuery& query,
    FsmGraphNotFoundReason* reason) const
{
    if (reason)
        *reason = FsmGraphNotFoundReason::None;

    if (query.moduleStableKey.isValid()) {
        const SemanticSymbolRecord record =
            semanticIndex()->getSymbolRecordByStableKey(query.moduleStableKey);
        if (!record.isValid()) {
            if (reason)
                *reason = FsmGraphNotFoundReason::NoMatchingModule;
            return missingFsmRecord();
        }
        if (!SymbolTaxonomy::isModuleDeclaration(metadataForRecord(record))) {
            if (reason)
                *reason = FsmGraphNotFoundReason::UnsupportedSymbolKind;
            return missingFsmRecord();
        }
        return record;
    }

    if (query.moduleName.isEmpty()) {
        if (reason)
            *reason = FsmGraphNotFoundReason::EmptyModuleName;
        return missingFsmRecord();
    }

    SemanticDefinitionQuery definitionQuery;
    definitionQuery.symbolName = query.moduleName;
    definitionQuery.fileName = query.fileName;
    const SemanticDefinitionResult definition =
        semanticIndex()->resolveDefinition(definitionQuery);
    if (!definition.found) {
        if (reason)
            *reason = FsmGraphNotFoundReason::NoMatchingModule;
        return missingFsmRecord();
    }
    if (!SymbolTaxonomy::isModuleDeclaration(
            metadataForRecord(definition.symbolRecord))) {
        if (reason)
            *reason = FsmGraphNotFoundReason::UnsupportedSymbolKind;
        return missingFsmRecord();
    }
    const SemanticSymbolRecord record = definition.symbolRecord;
    if (record.localHandle < 0)
        return missingFsmRecord();
    return record;
}

QList<SemanticSymbolRecord> FsmGraphService::symbolsInModule(
    const SemanticSymbolRecord& moduleRecord) const
{
    QList<SemanticSymbolRecord> result;
    const QList<SemanticSymbolRecord> records =
        semanticIndex()->getSymbolRecords(moduleRecord.location.fileName);
    for (const SemanticSymbolRecord& record : records) {
        if (isInsideModule(record, moduleRecord))
            result.append(record);
    }
    const auto owned = semanticIndex()->getSymbolRecordsByOwner(moduleRecord.name);
    for (const auto& record : owned) {
        if (record.location.fileName != moduleRecord.location.fileName
            && record.owner.stableKey == moduleRecord.stableKey)
            result.append(record);
    }
    sortRecords(result);
    return result;
}

namespace {

bool isInsideModule(
    const SemanticSymbolRecord& record,
    const SemanticSymbolRecord& moduleRecord)
{
    if (record.localHandle == moduleRecord.localHandle) {
        return false;
    }
    if (!moduleRecord.name.isEmpty()
        && record.owner.name == moduleRecord.name) {
        return true;
    }
    if (record.location.fileName != moduleRecord.location.fileName)
        return false;
    if (moduleRecord.location.startLine <= 0
        || record.location.startLine <= 0)
        return false;
    if (record.location.startLine < moduleRecord.location.startLine)
        return false;
    return moduleRecord.location.endLine <= 0
        || record.location.startLine <= moduleRecord.location.endLine;
}

bool isStateCarrierRecord(const SemanticSymbolRecord& record)
{
    return SymbolTaxonomy::isFsmStateRegisterDeclaration(
        metadataForRecord(record));
}

SemanticSymbolRecord stateCarrierByName(
    const QList<SemanticSymbolRecord>& moduleRecords,
    const QString& name)
{
    for (const SemanticSymbolRecord& record : moduleRecords) {
        if (record.name == name && isStateCarrierRecord(record))
            return record;
    }
    return missingFsmRecord();
}

bool isStateValueLikeRecord(const SemanticSymbolRecord& record)
{
    const SymbolTaxonomy::SemanticMetadata metadata = metadataForRecord(record);
    return SymbolTaxonomy::isFsmStateValueDeclaration(metadata)
        || metadata.collectorKind == SymbolTaxonomy::CollectorKind::Parameter
        || metadata.collectorKind == SymbolTaxonomy::CollectorKind::Localparam
        || metadata.declarationKind == SymbolTaxonomy::DeclarationKind::Parameter
        || metadata.declarationKind == SymbolTaxonomy::DeclarationKind::Localparam;
}

SemanticSymbolRecord syntheticStateRecord(const SemanticSymbolRecord& moduleRecord,
                                          const QString& name)
{
    SemanticSymbolRecord record;
    record.name = name;
    record.location.fileName = moduleRecord.location.fileName;
    record.location.startLine = moduleRecord.location.startLine;
    record.location.startColumn = moduleRecord.location.startColumn;
    record.declarationKind = SymbolTaxonomy::DeclarationKind::User;
    record.usageRole = SymbolTaxonomy::SymbolUsageRole::Declaration;
    record.sourceRole =
        SymbolTaxonomy::sourceRoleForFileName(record.location.fileName);
    record.owner.kind = SymbolTaxonomy::SymbolOwnerScope::Module;
    record.owner.name = moduleRecord.name;
    record.owner.stableKey = moduleRecord.stableKey;
    record.stableKey.fileName = record.location.fileName;
    record.stableKey.symbolName = record.name;
    record.stableKey.declarationKind = record.declarationKind;
    record.stableKey.ownerScope = moduleRecord.name;
    record.stableKey.sourcePosition = record.location.position;
    record.stableKey.sourceLength = record.location.length;
    return record;
}

SemanticSymbolRecord stateValueRecordByName(
    const QList<SemanticSymbolRecord>& moduleRecords,
    const QList<SemanticSymbolRecord>& allRecords,
    const SemanticSymbolRecord& stateRegister,
    const QString& name)
{
    if (name.isEmpty()) return missingFsmRecord();
    const QString stateRegisterType = rawTypeTextForRecord(stateRegister);
    for (const SemanticSymbolRecord& record : moduleRecords) {
        if (record.name == name && isStateValueLikeRecord(record))
            return record;
    }
    if (!stateRegisterType.isEmpty()) {
        for (const SemanticSymbolRecord& record : allRecords) {
            if (record.name == name
                && rawTypeTextForRecord(record) == stateRegisterType
                && isStateValueLikeRecord(record)) {
                return record;
            }
        }
    }
    for (const SemanticSymbolRecord& record : allRecords) {
        if (record.name == name
            && isStateValueLikeRecord(record)
            && !isStateCarrierRecord(record)) {
            return record;
        }
    }
    return missingFsmRecord();
}

}

QList<FsmStateRow> FsmGraphService::stateRows(
    const QList<SemanticSymbolRecord>& states,
    const QList<FsmTransition>& transitions)
{
    QList<FsmStateRow> rows;
    rows.reserve(states.size());
    QSet<QString> selfLoopStates;
    QSet<QString> statesWithExternalExit;
    QSet<QString> knownStateNames;
    for (const SemanticSymbolRecord& state : states)
        knownStateNames.insert(state.name);
    for (const FsmTransition& transition : transitions) {
        if (!knownStateNames.contains(transition.fromState))
            continue;
        if (transition.fromState == transition.toState) {
            selfLoopStates.insert(transition.fromState);
        } else {
            statesWithExternalExit.insert(transition.fromState);
        }
    }
    for (const SemanticSymbolRecord& state : states) {
        FsmStateRow row;
        row.stateRecord = state;
        row.stateStableKey = row.stateRecord.stableKey;
        row.codeLink = codeLinkForRecord(row.stateRecord);
        row.sectionDisplayName = QStringLiteral("State");
        row.stateDisplayName =
            displayNameForRecord(row.stateRecord, state.name);
        row.detailDisplayName = stateDetailDisplayName(state);
        row.typeDisplayName = typeDisplayNameForRecord(row.stateRecord);
        row.sourceRoleDisplayName =
            sourceRoleDisplayNameForRecord(row.stateRecord);
        row.moduleDisplayName = moduleDisplayNameForRecord(row.stateRecord);
        row.deadEndState = selfLoopStates.contains(state.name)
            && !statesWithExternalExit.contains(state.name);
        row.statusDisplayName = row.deadEndState
            ? QStringLiteral("dead/end state")
            : QString();
        rows.append(row);
    }
    return rows;
}

QList<FsmTransitionRow> FsmGraphService::transitionRows(
    const SemanticSymbolRecord& moduleRecord,
    const QList<FsmTransition>& transitions,
    const QList<SemanticSymbolRecord>& states)
{
    QList<FsmTransitionRow> rows;
    rows.reserve(transitions.size());
    for (const FsmTransition& transition : transitions) {
        FsmTransitionRow row;
        const SemanticSymbolRecord fromStateRecord =
            stateRecordByName(states, transition.fromState);
        const SemanticSymbolRecord toStateRecord =
            stateRecordByName(states, transition.toState);
        row.moduleSymbolRecord = moduleRecord;
        row.fromStateRecord = fromStateRecord;
        row.toStateRecord = toStateRecord;
        row.fromStateStableKey = row.fromStateRecord.stableKey;
        row.toStateStableKey = row.toStateRecord.stableKey;
        row.codeLink = transition.codeLink;
        row.fromStateCodeLink = codeLinkForRecord(row.fromStateRecord);
        row.toStateCodeLink = codeLinkForRecord(row.toStateRecord);
        row.assignmentTargetDisplayName = transition.unresolvedTargetExpression.isEmpty()
            ? transition.assignmentTarget
            : QStringLiteral("%1 = %2").arg(transition.assignmentTarget,transition.unresolvedTargetExpression);
        row.sectionDisplayName = transition.sectionDisplayName;
        row.fromStateDisplayName =
            displayNameForRecord(row.fromStateRecord,
                                 transition.fromState);
        row.toStateDisplayName =
            displayNameForRecord(row.toStateRecord,
                                 transition.toState);
        row.conditionDisplayName = transitionConditionDisplayName(transition);
        row.detailDisplayName = transition.detailDisplayName;
        row.sourceLineDisplayName = transitionSourceLineDisplayName(transition);
        row.sourceRoleDisplayName =
            sourceRoleDisplayNameForRecord(row.moduleSymbolRecord);
        rows.append(row);
    }
    return rows;
}

namespace {

QString stateDetailDisplayName(const SemanticSymbolRecord& state)
{
    return rawTypeTextForRecord(state);
}

}

QString FsmGraphService::stateRegisterDetailDisplayName(
    bool hasNextStateSignal,
    const QString& nextStateSignalDisplayName)
{
    if (hasNextStateSignal) {
        return QStringLiteral("next %1")
            .arg(nextStateSignalDisplayName);
    }
    return QStringLiteral("state register");
}

QString FsmGraphService::transitionDetailDisplayName(
    const FsmTransition& transition)
{
    if (transition.condition.isEmpty())
        return transition.assignmentTarget;
    return QStringLiteral("%1 when %2")
        .arg(transition.assignmentTarget, transition.condition);
}

QString FsmGraphService::transitionConditionDisplayName(
    const FsmTransition& transition)
{
    return transition.condition.isEmpty()
        ? QStringLiteral("unconditional")
        : transition.condition;
}

QString FsmGraphService::transitionSourceLineDisplayName(
    const FsmTransition& transition)
{
    return transition.line > 0
        ? QStringLiteral("line %1").arg(transition.line)
        : QStringLiteral("line unknown");
}

QString FsmGraphService::notFoundReasonDisplayName(
    FsmGraphNotFoundReason reason)
{
    switch (reason) {
    case FsmGraphNotFoundReason::None:
        return QString();
    case FsmGraphNotFoundReason::EmptyModuleName:
        return QStringLiteral("empty module name");
    case FsmGraphNotFoundReason::GenerateConfigurationUnavailable:
        return QStringLiteral("Generate configuration is undetermined. Select an elaborated instance in Design.");
    case FsmGraphNotFoundReason::NoMatchingModule:
        return QStringLiteral("no matching module");
    case FsmGraphNotFoundReason::UnsupportedSymbolKind:
        return QStringLiteral("unsupported symbol kind");
    case FsmGraphNotFoundReason::NoFsmGraph:
        return QStringLiteral("no FSM graph");
    }
    return QStringLiteral("FSM graph unavailable");
}

void FsmGraphService::fillDisplayMetadata(
    FsmGraph& graph,
    const SemanticSymbolRecord& moduleRecord,
    const SemanticSymbolRecord& stateRegister,
    const SemanticSymbolRecord& nextStateSignal,
    const QList<SemanticSymbolRecord>& states,
    QList<FsmTransition>& transitions)
{
    graph.moduleSymbolRecord = moduleRecord;
    graph.stateRegisterRecord = stateRegister;
    graph.nextStateSignalRecord = nextStateSignal;
    graph.moduleStableKey = graph.moduleSymbolRecord.stableKey;
    graph.stateRegisterStableKey = graph.stateRegisterRecord.stableKey;
    graph.nextStateSignalStableKey = graph.nextStateSignalRecord.stableKey;
    graph.stateRegisterCodeLink =
        codeLinkForRecord(graph.stateRegisterRecord);
    graph.nextStateSignalCodeLink =
        codeLinkForRecord(graph.nextStateSignalRecord);
    graph.moduleDisplayName =
        displayNameForRecord(graph.moduleSymbolRecord,
                             QStringLiteral("<unknown>"));
    graph.stateCount = states.size();
    graph.transitionCount = transitions.size();
    graph.stateRegisterSectionDisplayName = QStringLiteral("State Register");
    graph.stateRegisterDisplayName =
        displayNameForRecord(graph.stateRegisterRecord,
                             QStringLiteral("<unknown>"));
    graph.stateRegisterTypeDisplayName =
        typeDisplayNameForRecord(graph.stateRegisterRecord);
    graph.stateRegisterSourceRoleDisplayName =
        sourceRoleDisplayNameForRecord(graph.stateRegisterRecord);
    const bool hasNextStateSignal =
        nextStateSignal.localHandle >= 0;
    graph.nextStateSignalDisplayName = hasNextStateSignal
        ? displayNameForRecord(graph.nextStateSignalRecord)
        : QString();
    graph.stateRegisterDetailDisplayName =
        stateRegisterDetailDisplayName(hasNextStateSignal,
                                       graph.nextStateSignalDisplayName);
    graph.nextStateSignalTypeDisplayName = hasNextStateSignal
        ? typeDisplayNameForRecord(graph.nextStateSignalRecord)
        : QString();
    graph.nextStateSignalSourceRoleDisplayName = hasNextStateSignal
        ? sourceRoleDisplayNameForRecord(graph.nextStateSignalRecord)
        : QString();
    graph.statesGroupDisplayName = QStringLiteral("States");
    graph.transitionsGroupDisplayName = QStringLiteral("Transitions");
    for (FsmTransition& transition : transitions)
        fillDisplayMetadata(transition);
    graph.stateRows = stateRows(states, transitions);
    graph.transitionRows = transitionRows(
        moduleRecord,
        transitions,
        states);
}

void FsmGraphService::fillDisplayMetadata(FsmTransition& transition)
{
    transition.sectionDisplayName = transition.fromState;
    transition.detailDisplayName = transitionDetailDisplayName(transition);
}

namespace {

void sortRecords(QList<SemanticSymbolRecord>& records)
{
    std::sort(records.begin(), records.end(),
              [](const SemanticSymbolRecord& lhs,
                 const SemanticSymbolRecord& rhs) {
                  if (lhs.location.fileName != rhs.location.fileName)
                      return lhs.location.fileName < rhs.location.fileName;
                  if (lhs.location.startLine != rhs.location.startLine)
                      return lhs.location.startLine < rhs.location.startLine;
                  if (lhs.location.startColumn != rhs.location.startColumn)
                      return lhs.location.startColumn < rhs.location.startColumn;
                  if (lhs.name != rhs.name)
                      return lhs.name < rhs.name;
                  return lhs.localHandle < rhs.localHandle;
              });
}

}

void FsmGraphService::sortTransitions(QList<FsmTransition>& transitions)
{
    std::sort(transitions.begin(), transitions.end(),
              [](const FsmTransition& lhs, const FsmTransition& rhs) {
                  if (lhs.line != rhs.line)
                      return lhs.line < rhs.line;
                  if (lhs.fromState != rhs.fromState)
                      return lhs.fromState < rhs.fromState;
                  if (lhs.toState != rhs.toState)
                      return lhs.toState < rhs.toState;
                  return lhs.assignmentTarget < rhs.assignmentTarget;
              });
}

FsmGraphService::FsmGraphService(SemanticSnapshotToken snapshot)
    : FsmGraphService(std::make_shared<SemanticIndex>(std::move(snapshot))) {}

FsmGraphService::FsmGraphService(std::shared_ptr<SemanticIndex> owner)
    : FsmGraphService(owner.get())
{
    ownedIndex = std::move(owner);
}
