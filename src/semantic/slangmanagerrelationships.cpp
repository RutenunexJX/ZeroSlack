#include "slangmanager.h"
#include "slangcompilationcollectors.h"
#include "semanticanalysisinput.h"
#include "slangparseoptions.h"
#include "slangrelationshiphelpers.h"
#include "slangsignaldependencies.h"

#include <slang/ast/ASTVisitor.h>
#include <slang/ast/Compilation.h>
#include <slang/ast/expressions/AssignmentExpressions.h>
#include <slang/ast/expressions/CallExpression.h>
#include <slang/ast/statements/ConditionalStatements.h>
#include <slang/ast/statements/LoopStatements.h>
#include <slang/ast/symbols/InstanceSymbols.h>
#include <slang/ast/symbols/MemberSymbols.h>
#include <slang/syntax/AllSyntax.h>
#include <slang/syntax/SyntaxTree.h>
#include <slang/text/SourceManager.h>
#include <slang/util/Bag.h>

#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QSet>

#include <functional>
#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

using namespace slang::ast;
using namespace slang_relationship::detail;

namespace {

AssignmentInfo assignmentInfoFromExpression(const AssignmentExpression& assignment,
                                            CompilationValueBindings& bindings)
{
    const auto* sm = bindings.source;
    AssignmentInfo info;
    info.leftReference = valueReference(assignment.left(), bindings);
    info.leftName = info.leftReference.name;
    info.leftAccessPath = info.leftReference.accessPath;
    info.rightReferences = collectValueReferences(assignment.right(), bindings);
    projectValueReferences(info.rightReferences, info.rightNames, info.rightAccessPaths);
    info.exactValueForward =
        isDirectValueForwardExpression(assignment.right())
        && info.rightNames.size() == 1
        && info.rightAccessPaths.size() == 1;
    size_t line = sm ? sm->getLineNumber(assignment.sourceRange.start()) : 0;
    info.lineNumber = (line == 0) ? 1 : static_cast<int>(line);
    info.sourceRange = relationshipEvidenceRange(sm, assignment.sourceRange);
    return info;
}
bool appendAssignmentInfo(QVector<AssignmentInfo>& result,
                          const AssignmentExpression& assignment,
                          CompilationValueBindings& bindings)
{
    AssignmentInfo info = assignmentInfoFromExpression(assignment, bindings);
    if (info.leftName.isEmpty() || info.rightNames.isEmpty())
        return false;

    result.append(info);
    return true;
}

bool appendContinuousAssignmentInfo(QVector<AssignmentInfo>& result,
                                    const ContinuousAssignSymbol& continuousAssign,
                                    CompilationValueBindings& bindings)
{
    const int before = result.size();
    const Expression& expression = continuousAssign.getAssignment();
    if (const auto* assignment = expression.as_if<AssignmentExpression>())
        appendAssignmentInfo(result, *assignment, bindings);
    return result.size() > before;
}

QString normalizedSourceFileName(const QString& path)
{
    if (path.isEmpty())
        return QString();
    return QDir::cleanPath(QDir::fromNativeSeparators(QFileInfo(path).absoluteFilePath()));
}

bool sameReference(const SemanticValueReference& a, const SemanticValueReference& b)
{
    const auto fields = [](const SemanticValueReference& ref) {
        const auto& l = ref.location;
        const auto& owner = ref.declaringScope;
        return std::tie(ref.name, ref.accessPath, ref.bindingCaptured, l.fileName, l.position, l.length,
                        l.startLine, l.startColumn, l.endLine, l.endColumn, owner.fileName, owner.symbolName,
                        owner.declarationKind, owner.ownerScope, owner.sourcePosition, owner.sourceLength);
    };
    return fields(a) == fields(b);
}

bool sameReferences(const QList<SemanticValueReference>& a, const QList<SemanticValueReference>& b)
{
    return std::equal(a.cbegin(), a.cend(), b.cbegin(), b.cend(), sameReference);
}

bool sameSourceFact(const ModuleInstantiationInfo& a, const ModuleInstantiationInfo& b)
{
    return a.instanceName == b.instanceName && a.moduleName == b.moduleName;
}
bool sameSourceFact(const SubroutineCallInfo& a, const SubroutineCallInfo& b)
{
    return a.subroutineName == b.subroutineName;
}
bool sameSourceFact(const AssignmentInfo& a, const AssignmentInfo& b)
{
    // Name and access-path projections are derived from these same bound references.
    return a.exactValueForward == b.exactValueForward && sameReference(a.leftReference, b.leftReference)
        && sameReferences(a.rightReferences, b.rightReferences);
}
bool sameSourceFact(const ConditionReferenceInfo& a, const ConditionReferenceInfo& b)
{
    return sameReferences(a.references, b.references);
}
bool sameSourceFact(const TimingSignalInfo& a, const TimingSignalInfo& b)
{
    return a.edgeSensitive == b.edgeSensitive && sameReference(a.reference, b.reference);
}

void appendModuleInstantiation(RelationshipExtractionInfo& result,
                               const slang::SourceManager* sm,
                               const InstanceSymbol& inst)
{
    const SemanticSourceRange sourceRange =
        relationshipEvidenceRange(sm, slang::SourceRange(inst.location, inst.location));
    if (sourceRange.line <= 0)
        return;

    ModuleInstantiationInfo info;
    info.instanceName = QString::fromStdString(std::string(inst.name));
    info.moduleName = QString::fromStdString(std::string(inst.getDefinition().name));
    info.lineNumber = sourceRange.line;
    info.sourceRange = sourceRange;
    result.moduleInstantiations.append(info);
}

void appendSubroutineCall(RelationshipExtractionInfo& result,
                          const slang::SourceManager* sm,
                          const CallExpression& call)
{
    if (call.isSystemCall())
        return;

    SubroutineCallInfo info;
    info.subroutineName = QString::fromStdString(std::string(call.getSubroutineName()));
    size_t line = sm ? sm->getLineNumber(call.sourceRange.start()) : 0;
    info.lineNumber = (line == 0) ? 1 : static_cast<int>(line);
    info.sourceRange = relationshipEvidenceRange(sm, call.sourceRange);
    result.subroutineCalls.append(info);
}

auto makeRelationshipVisitor(RelationshipExtractionInfo& result,
                             CompilationValueBindings& bindings,
                             std::function<bool()> isCancelled = nullptr,
                             bool* cancellationReached = nullptr)
{
    auto cancelled = [isCancelled = std::move(isCancelled),
                      cancellationReached]() {
        if (isCancelled && isCancelled()) {
            if (cancellationReached)
                *cancellationReached = true;
            return true;
        }
        return false;
    };
    return makeVisitor(
        [&, cancelled](auto& v, const InstanceSymbol& inst) {
            if (cancelled())
                return;
            if (inst.instanceDepth == 0) {
                inst.body.visit(v);
                return;
            }
            if (bindings.includesOutput(inst.location)) appendModuleInstantiation(result, bindings.source, inst);
            if (cancelled())
                return;
            v.visitDefault(inst);
        },
        [&, cancelled](auto& v, const CallExpression& call) {
            if (cancelled())
                return;
            if (bindings.includesOutput(call.sourceRange.start())) appendSubroutineCall(result, bindings.source, call);
            if (cancelled())
                return;
            v.visitDefault(call);
        },
        [&, cancelled](auto& v, const AssignmentExpression& assignment) {
            if (cancelled())
                return;
            if (bindings.includesOutput(assignment.sourceRange.start())) appendAssignmentInfo(result.assignments, assignment, bindings);
            if (cancelled())
                return;
            v.visitDefault(assignment);
        },
        [&, cancelled](auto& v, const ContinuousAssignSymbol& continuousAssign) {
            if (cancelled())
                return;
            if (!bindings.includesOutput(continuousAssign.getAssignment().sourceRange.start())) return;
            if (appendContinuousAssignmentInfo(result.assignments,
                                               continuousAssign,
                                               bindings)) {
                return;
            }
            if (cancelled())
                return;
            v.visitDefault(continuousAssign);
        },
        [&, cancelled](auto& v, const ConditionalStatement& stmt) {
            if (cancelled())
                return;
            for (const auto& condition : stmt.conditions)
                appendConditionReference(result.conditionReferences, bindings, *condition.expr);
            if (cancelled())
                return;
            v.visitDefault(stmt);
        },
        [&, cancelled](auto& v, const CaseStatement& stmt) {
            if (cancelled())
                return;
            appendConditionReference(result.conditionReferences, bindings, stmt.expr);
            for (const auto& item : stmt.items) {
                if (cancelled())
                    return;
                for (const Expression* expr : item.expressions)
                    appendConditionReference(result.conditionReferences, bindings, *expr);
            }
            if (cancelled())
                return;
            v.visitDefault(stmt);
        },
        [&, cancelled](auto& v, const PatternCaseStatement& stmt) {
            if (cancelled())
                return;
            appendConditionReference(result.conditionReferences, bindings, stmt.expr);
            for (const auto& item : stmt.items) {
                if (cancelled())
                    return;
                if (item.filter)
                    appendConditionReference(result.conditionReferences, bindings, *item.filter);
            }
            if (cancelled())
                return;
            v.visitDefault(stmt);
        },
        [&, cancelled](auto& v, const ForLoopStatement& stmt) {
            if (cancelled())
                return;
            if (stmt.stopExpr)
                appendConditionReference(result.conditionReferences, bindings, *stmt.stopExpr);
            if (cancelled())
                return;
            v.visitDefault(stmt);
        },
        [&, cancelled](auto& v, const RepeatLoopStatement& stmt) {
            if (cancelled())
                return;
            appendConditionReference(result.conditionReferences, bindings, stmt.count);
            if (cancelled())
                return;
            v.visitDefault(stmt);
        },
        [&, cancelled](auto& v, const ForeachLoopStatement& stmt) {
            if (cancelled())
                return;
            appendConditionReference(result.conditionReferences, bindings, stmt.arrayRef);
            if (cancelled())
                return;
            v.visitDefault(stmt);
        },
        [&, cancelled](auto& v, const WhileLoopStatement& stmt) {
            if (cancelled())
                return;
            appendConditionReference(result.conditionReferences, bindings, stmt.cond);
            if (cancelled())
                return;
            v.visitDefault(stmt);
        },
        [&, cancelled](auto& v, const DoWhileLoopStatement& stmt) {
            if (cancelled())
                return;
            appendConditionReference(result.conditionReferences, bindings, stmt.cond);
            if (cancelled())
                return;
            v.visitDefault(stmt);
        },
        [&, cancelled](auto& v, const SignalEventControl& event) {
            if (cancelled())
                return;
            appendTimingSignal(result.timingSignals, bindings, event);
            if (cancelled())
                return;
            v.visitDefault(event);
        });
}

bool collectWorkspaceRelationships(
    Compilation& compilation,
    QHash<QString, RelationshipExtractionInfo>* grouped,
    const std::function<bool()>& isCancelled, SlangSignalCaptures* captures,
    const std::function<void(const QVector<ModuleInstantiationInfo>&)>& instancesReady,
    const SlangTracePriority* tracePriority, const SlangOutputScope* outputScope)
{
    if (!grouped)
        return false;
    auto cancelled = [&]() {
        return isCancelled && isCancelled();
    };
    if (cancelled())
        return false;

    RelationshipExtractionInfo allRelationships;
    const RootSymbol& root = compilation.getRoot();
    const slang::SourceManager* sm = compilation.getSourceManager();
    if (!sm || cancelled())
        return false;

    CompilationValueBindings bindings(sm, outputScope);
    const bool served = collectRequestedSlangSignal(compilation, bindings, isCancelled, tracePriority);
    bool cancellationReached = false;
    auto visitor = makeRelationshipVisitor(allRelationships,
                                           bindings,
                                           isCancelled,
                                           &cancellationReached);
    root.visit(visitor);
    if (instancesReady && !cancellationReached && !cancelled())
        instancesReady(allRelationships.moduleInstantiations);
    if (cancellationReached || cancelled())
        return false;

    QHash<QString, RelationshipExtractionInfo> staged = *grouped;
    QHash<QString,QString> ownerFiles;
    auto group = [&](auto member) {
        auto input = std::move(allRelationships.*member);
        QHash<QString, QHash<QPair<int,int>,qsizetype>> previous;
        for (auto& item : input) {
            if (cancelled()) return false;
            const auto& range = item.sourceRange;
            auto file = ownerFiles.constFind(range.fileName);
            if (file == ownerFiles.cend()) file = ownerFiles.insert(range.fileName, normalizedSourceFileName(range.fileName));
            if (file->isEmpty()) continue;
            auto& rows = staged[*file].*member;
            if (captures) {
                // The index keeps the first occurrence. An elaborated copy of the
                // same source can still bind different declarations or selectors.
                auto last = previous[*file].tryEmplace({range.line, range.column}, -1).iterator;
                if (last.value() >= 0) {
                    const auto& other = rows.at(last.value());
                    const auto& r = other.sourceRange;
                    if (other.lineNumber == item.lineNumber && r.fileName == range.fileName
                        && r.endLine == range.endLine && r.endColumn == range.endColumn
                        && r.position == range.position && r.length == range.length && sameSourceFact(other,item))
                        continue;
                }
                last.value() = rows.size();
            }
            rows.append(std::move(item));
        }
        return true;
    };
    if (!group(&RelationshipExtractionInfo::moduleInstantiations) || !group(&RelationshipExtractionInfo::subroutineCalls)
        || !group(&RelationshipExtractionInfo::assignments) || !group(&RelationshipExtractionInfo::conditionReferences)
        || !group(&RelationshipExtractionInfo::timingSignals))
        return false;
    auto signalBatches = collectSlangSignalDependencies(compilation, bindings, isCancelled, captures, served ? nullptr : tracePriority);
    for (auto it = signalBatches.begin(); it != signalBatches.end(); ++it) {
        if (cancelled()) return false;
        const auto file = normalizedSourceFileName(it.key());
        if (!file.isEmpty()) staged[file].signalBatches += std::move(it.value());
    }
    if (cancelled())
        return false;

    *grouped = std::move(staged);
    return true;
}

} // namespace

QHash<QString, RelationshipExtractionInfo> slang_collectors::relationships(
    Compilation& compilation, const std::function<bool()>& cancelled, SlangSignalCaptures* captures,
    const std::function<void(const QVector<ModuleInstantiationInfo>&)>& instancesReady,
    const SlangTracePriority* tracePriority, const SlangOutputScope* outputScope)
{
    QHash<QString, RelationshipExtractionInfo> grouped;
    if (!collectWorkspaceRelationships(compilation, &grouped, cancelled, captures, instancesReady, tracePriority, outputScope))
        return {};
    return grouped;
}

QHash<QString, RelationshipExtractionInfo> SlangManager::extractWorkspaceRelationshipInfo(
    const QStringList& filePaths, const QStringList& includeDirs,
    const QHash<QString, QString>& defines, std::function<bool()> isCancelled)
{
    SemanticInputCapture input(SemanticAnalysisRequest{});
    auto result = analyzeCapturedWorkspace(input, filePaths, includeDirs, defines, {},
                                           isCancelled, {false, false, true}).relationships;
    for (const auto& file : filePaths) {
        const auto key = SemanticInputCapture::pathKey(file);
        const auto display = normalizedSourceFileName(file);
        if (key != display && result.contains(key))
            result.insert(display, result.take(key));
    }
    return result;
}

QHash<QString, RelationshipExtractionInfo> SlangManager::extractOverlayWorkspaceRelationshipInfo(
    const QHash<QString, QString>& contents, const QStringList& includeDirs,
    const QHash<QString, QString>& defines, std::function<bool()> isCancelled,
    const QStringList& orderedFilePaths)
{
    auto result = analyzeOverlayWorkspace(contents, orderedFilePaths, includeDirs, defines,
                                          isCancelled, {false, false, true}).relationships;
    for (auto it = contents.cbegin(); it != contents.cend(); ++it) {
        const auto key = SemanticInputCapture::pathKey(it.key());
        const auto display = normalizedSourceFileName(it.key());
        if (key != display && result.contains(key))
            result.insert(display, result.take(key));
    }
    return result;
}
