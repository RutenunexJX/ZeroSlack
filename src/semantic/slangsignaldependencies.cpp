#include "slangsignaldependencies.h"
#include "slangsignalcapture.h"
#include "semanticanalysisinput.h"
#include "slangrelationshiphelpers.h"

#include <slang/ast/ASTVisitor.h>
#include <slang/ast/Compilation.h>
#include <slang/ast/EvalContext.h>
#include <slang/ast/expressions/AssignmentExpressions.h>
#include <slang/ast/expressions/CallExpression.h>
#include <slang/ast/expressions/ConversionExpression.h>
#include <slang/ast/expressions/MiscExpressions.h>
#include <slang/ast/expressions/OperatorExpressions.h>
#include <slang/ast/expressions/SelectExpressions.h>
#include <slang/ast/statements/ConditionalStatements.h>
#include <slang/ast/statements/MiscStatements.h>
#include <slang/ast/symbols/BlockSymbols.h>
#include <slang/ast/symbols/InstanceSymbols.h>
#include <slang/ast/symbols/MemberSymbols.h>
#include <slang/ast/symbols/PortSymbols.h>
#include <slang/ast/symbols/VariableSymbols.h>
#include <slang/ast/types/AllTypes.h>
#include <QMap>
#include <QSet>
#include <QScopeGuard>
#include <algorithm>
#include <unordered_map>

using namespace slang::ast;
using namespace slang_relationship::detail;

namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
QString instanceOf(const Symbol& symbol) {
    for (auto* scope = symbol.getParentScope(); scope; scope = scope->asSymbol().getParentScope()) {
        if (const auto* body = scope->asSymbol().as_if<InstanceBodySymbol>())
            return body->parentInstance ? QString::fromStdString(body->parentInstance->getHierarchicalPath()) : QString();
    }
    return {};
}
struct Access {
    const ValueSymbol* symbol = nullptr;
    SemanticValueReference binding;
    QString instance, object;
    SignalBitRange bits;
    bool dynamic = false;
    QString key() const { return object + QLatin1Char('|') + bits.key(); }
    bool sameTarget(const Access& other) const {
        return object == other.object && bits.known == other.bits.known
            && (!bits.known || (bits.low == other.bits.low && bits.high == other.bits.high));
    }
};
struct Origin {
    Access access;
    SignalDependencyKind kind = SignalDependencyKind::Data;
    QList<SemanticSourceRange> trail;
    bool aligned = true;
};
struct WrittenValue {
    Access target;
    QList<Origin> origins;
    SemanticSourceRange evidence;
    bool definite = false;
    QStringList limitations;
    bool direct = false;
};
using Flow = QMap<QString, WrittenValue>;

class Collector {
public:
    const slang::SourceManager* sm;
    CompilationValueBindings& bindings;
    std::function<bool()> cancelled;
    QVector<SignalDependencyInfo> facts;
    int steps = 0;
    QStringList processIssues;
    mutable QHash<const ValueSymbol*, Access> valueBindings;
    mutable bool usedHierarchicalName = false;
    std::unordered_map<slang::SourceRange,SemanticSourceRange> sourceRanges;

    SemanticSourceRange evidence(slang::SourceRange range) {
        auto [it,inserted] = sourceRanges.try_emplace(range);
        if (inserted) it->second = relationshipEvidenceRange(sm,range);
        return it->second;
    }

    Access access(const ValueSymbol& symbol) const {
        const auto known = valueBindings.constFind(&symbol);
        if (known != valueBindings.cend()) return *known;
        Access result;
        result.symbol = &symbol;
        result.binding = bindings.declaration(symbol);
        result.binding.accessPath = result.binding.name;
        result.object = QString::fromStdString(symbol.getHierarchicalPath());
        result.instance = instanceOf(symbol);
        const auto& type = symbol.getType();
        if (type.isIntegral() && type.getBitWidth() > 0)
            result.bits = {true, 0, qint64(type.getBitWidth()) - 1};
        valueBindings.insert(&symbol, result);
        return result;
    }
    std::optional<qint64> integer(const Expression& expr, const ValueSymbol* root) const {
        if (!root) return {};
        EvalContext context(*root);
        const auto value = expr.eval(context);
        return value.isInteger() ? value.integer().as<qint64>() : std::nullopt;
    }
    Access access(const Expression& expr) const {
        if (expr.kind == ExpressionKind::HierarchicalValue) usedHierarchicalName = true;
        if (const auto* conversion = expr.as_if<ConversionExpression>()) return access(conversion->operand());
        if (const auto* value = expr.as_if<ValueExpressionBase>()) return access(value->symbol);
        if (const auto* member = expr.as_if<MemberAccessExpression>()) {
            auto value = access(member->value());
            value.binding.accessPath += QLatin1Char('.') + text(member->member.name);
            const auto* field = member->member.as_if<FieldSymbol>();
            if (field && member->value().type->isIntegral() && value.bits.known) {
                value.bits.low += qint64(field->bitOffset);
                value.bits.high = value.bits.low + qint64(member->type->getBitWidth()) - 1;
            } else value.bits.known = false;
            return value;
        }
        if (const auto* select = expr.as_if<ElementSelectExpression>()) {
            auto value = access(select->value());
            const auto index = integer(select->selector(), value.symbol);
            if (index && select->value().type->isIntegral() && value.bits.known) {
                const auto range = select->value().type->getFixedRange();
                if (*index >= range.lower() && *index <= range.upper()) {
                    const qint64 width = select->type->getBitWidth();
                    value.bits.low += qint64(range.translateIndex(int(*index))) * width;
                    value.bits.high = value.bits.low + width - 1;
                    value.binding.accessPath += QStringLiteral("[%1]").arg(*index);
                    return value;
                }
            }
            value.binding.accessPath += QStringLiteral("[?]");
            value.bits.known = false; value.dynamic = true;
            return value;
        }
        if (const auto* select = expr.as_if<RangeSelectExpression>()) {
            auto value = access(select->value());
            auto left = integer(select->left(), value.symbol), right = integer(select->right(), value.symbol);
            if (left && right && select->value().type->isIntegral() && value.bits.known) {
                if (select->getSelectionKind() == RangeSelectionKind::IndexedUp) right = *left + *right - 1;
                else if (select->getSelectionKind() == RangeSelectionKind::IndexedDown) right = *left - *right + 1;
                const auto range = select->value().type->getFixedRange();
                if (qMin(*left,*right) >= range.lower() && qMax(*left,*right) <= range.upper()) {
                    const auto low = qMin(range.translateIndex(int(*left)), range.translateIndex(int(*right)));
                    const auto high = qMax(range.translateIndex(int(*left)), range.translateIndex(int(*right)));
                    value.bits = {true, value.bits.low + low, value.bits.low + high};
                    value.binding.accessPath += QStringLiteral("[%1:%2]").arg(*left).arg(*right);
                    return value;
                }
            }
            value.binding.accessPath += QStringLiteral("[?:?]");
            value.bits.known = false; value.dynamic = true;
            return value;
        }
        return {};
    }
    void append(QList<Origin>& list, Origin origin) const {
        if (!origin.access.symbol || !origin.access.binding.isValid()) return;
        const auto found = std::find_if(list.cbegin(), list.cend(), [&](const Origin& other) {
            return other.kind == origin.kind && other.access.sameTarget(origin.access);
        });
        if (found == list.cend()) list.append(std::move(origin));
        else {
            auto& existing=list[std::distance(list.cbegin(),found)];
            existing.trail.append(origin.trail);existing.aligned &= origin.aligned;
        }
    }
    QList<Origin> read(const Access& value, const Flow& flow, SignalDependencyKind kind) {
        QList<Origin> result;
        if (!value.symbol) return result;
        const auto found = flow.isEmpty() ? flow.cend() : flow.constFind(value.key());
        if (found != flow.cend()) {
            if (found->limitations.contains(QStringLiteral("Nonblocking assignment."))) {
                append(result,{value,kind});
                return result;
            }
            for (auto origin : found->origins) {
                origin.aligned &= found->direct;
                if (kind == SignalDependencyKind::Control) origin.kind = kind;
                origin.trail.append(found->evidence);
                append(result, origin);
            }
            processIssues += found->limitations;
            return result;
        }
        for (const auto& other : flow) {
            if (other.target.object == value.object && other.target.bits.overlaps(value.bits))
                processIssues << QStringLiteral("Partial procedural range substitution is unresolved.");
        }
        append(result, {value,kind});
        return result;
    }
    QList<Origin> reads(const Expression& expr, const Flow& flow,
                        SignalDependencyKind kind = SignalDependencyKind::Data) {
        QList<Origin> result;
        auto consume = [&](auto& visitor, const auto& expression) {
            const auto value = access(expression);
            if (!value.symbol) { visitor.visitDefault(expression); return; }
            if (value.symbol->kind == SymbolKind::Parameter || value.symbol->kind == SymbolKind::EnumValue) return;
            for (const auto& origin : read(value, flow, kind)) append(result, origin);
            if (value.dynamic) processIssues << QStringLiteral("Dynamic or unsupported selection bounds.");
            // Index expressions influence which value is read, rather than becoming another data slice.
            if constexpr (std::is_same_v<std::decay_t<decltype(expression)>, ElementSelectExpression>) {
                for (const auto& origin : reads(expression.selector(), flow, SignalDependencyKind::Control)) append(result, origin);
            }
        };
        auto visitor = makeVisitor(
            [&](auto& v, const NamedValueExpression& value) { consume(v,value); },
            [&](auto& v, const HierarchicalValueExpression& value) { consume(v,value); },
            [&](auto& v, const MemberAccessExpression& value) { consume(v,value); },
            [&](auto& v, const ElementSelectExpression& value) { consume(v,value); },
            [&](auto& v, const RangeSelectExpression& value) { consume(v,value); },
            [&](auto&, const ConditionalExpression& value) {
                for (const auto& condition : value.conditions)
                    for (const auto& origin : reads(*condition.expr,flow,SignalDependencyKind::Control)) append(result,origin);
                for (const auto& origin : reads(value.left(),flow,kind)) append(result,origin);
                for (const auto& origin : reads(value.right(),flow,kind)) append(result,origin);
            },
            [&](auto& v, const CallExpression& call) {
                processIssues << QStringLiteral("Subroutine effects are outside the supported dependency scope.");
                v.visitDefault(call);
            });
        expr.visit(visitor);
        if(!bitwiseExpression(expr))for(auto& origin:result)origin.aligned=false;
        if (result.size() > 512) {
            result = result.mid(0,512);
            processIssues << QStringLiteral("Expression dependency limit reached (512).");
        }
        return result;
    }
    bool bitwiseExpression(const Expression& expr) const {
        if(access(expr).symbol)return true;
        if(const auto* unary=expr.as_if<UnaryExpression>())
            return (unary->op==UnaryOperator::BitwiseNot || unary->op==UnaryOperator::Plus)
                && bitwiseExpression(unary->operand());
        if(const auto* binary=expr.as_if<BinaryExpression>())
            return OpInfo::isBitwise(binary->op) && bitwiseExpression(binary->left()) && bitwiseExpression(binary->right());
        if(const auto* conversion=expr.as_if<ConversionExpression>())
            return conversion->type->getBitWidth()==conversion->operand().type->getBitWidth() && bitwiseExpression(conversion->operand());
        return expr.kind==ExpressionKind::IntegerLiteral || expr.kind==ExpressionKind::UnbasedUnsizedIntegerLiteral;
    }
    void recordReferences(const Expression& expr, SignalTraceRole role) {
        auto consume = [&](auto& v,const auto& expression) {
            const auto value=access(expression);
            if (!value.symbol) { v.visitDefault(expression); return; }
            if (value.symbol->kind==SymbolKind::Parameter || value.symbol->kind==SymbolKind::EnumValue) return;
            const auto range=evidence(expression.sourceRange);
            WrittenValue target{value,{},range,true,{}};
            const auto before=facts.size();
            emitFact(value,target,SignalDependencyKind::Reference,SignalStorageBoundary::Unknown,
                {},QStringLiteral("Reference"),{},{});
            if (facts.size()>before) facts.last().dependency.referenceRole=role;
            auto selectors=makeVisitor(
                [&](auto&,const ElementSelectExpression& select) { recordReferences(select.selector(),SignalTraceRole::Control); },
                [&](auto&,const RangeSelectExpression& select) {
                    recordReferences(select.left(),SignalTraceRole::Control);
                    recordReferences(select.right(),SignalTraceRole::Control);
                });
            expression.visit(selectors);
        };
        auto visitor=makeVisitor(
            [&](auto&,const AssignmentExpression& assignment) {
                recordReferences(assignment.left(),role==SignalTraceRole::Port ? role : SignalTraceRole::Write);
                recordReferences(assignment.right(),role==SignalTraceRole::Port ? role : SignalTraceRole::Read);
                if (assignment.isCompound()) recordReferences(assignment.left(),SignalTraceRole::Read);
            },
            [&](auto& v,const NamedValueExpression& value) { consume(v,value); },
            [&](auto& v,const HierarchicalValueExpression& value) { consume(v,value); },
            [&](auto& v,const MemberAccessExpression& value) { consume(v,value); },
            [&](auto& v,const ElementSelectExpression& value) { consume(v,value); },
            [&](auto& v,const RangeSelectExpression& value) { consume(v,value); },
            [&](auto&,const ConditionalExpression& value) {
                for (const auto& condition:value.conditions) recordReferences(*condition.expr,SignalTraceRole::Control);
                recordReferences(value.left(),role); recordReferences(value.right(),role);
            });
        expr.visit(visitor);
    }
    void recordReferences(const Statement& stmt) {
        auto visitor=makeVisitor(
            [&](auto&,const Expression& expr) { recordReferences(expr,SignalTraceRole::Read); },
            [&](auto& v,const ConditionalStatement& conditional) {
                for (const auto& item:conditional.conditions) recordReferences(*item.expr,SignalTraceRole::Control);
                conditional.ifTrue.visit(v);
                if (conditional.ifFalse) conditional.ifFalse->visit(v);
            },
            [&](auto& v,const CaseStatement& cases) {
                recordReferences(cases.expr,SignalTraceRole::Control);
                for (const auto& item:cases.items) {
                    for (const auto* expr:item.expressions) recordReferences(*expr,SignalTraceRole::Control);
                    item.stmt->visit(v);
                }
                if (cases.defaultCase) cases.defaultCase->visit(v);
            },
            [&](auto&,const SignalEventControl& event) { recordReferences(event.expr,SignalTraceRole::Clock); });
        stmt.visit(visitor);
    }
    void assignment(const AssignmentExpression& expr, Flow& flow, const QList<Origin>& controls) {
        const auto target = access(expr.left());
        if (!target.symbol) {
            processIssues << QStringLiteral("Composite assignment target is unsupported.");
            return;
        }
        auto origins = reads(expr.right(), flow);
        if (expr.isCompound()) for (const auto& origin : read(target,flow,SignalDependencyKind::Data)) append(origins,origin);
        for (const auto& origin : controls) append(origins,origin);
        QStringList limitations;
        if (target.dynamic) limitations << QStringLiteral("Dynamic assignment target.");
        if (expr.timingControl) limitations << QStringLiteral("Intra-assignment timing control.");
        // Deferred assignments read the pre-update value. A later read must not use this substitution.
        if (expr.isNonBlocking()) limitations << QStringLiteral("Nonblocking assignment.");
        const auto targetKey=target.key();
        const auto previous=flow.constFind(targetKey);
        if (previous!=flow.cend() && previous->limitations.contains(QStringLiteral("Nonblocking assignment.")) != expr.isNonBlocking())
            processIssues << QStringLiteral("Mixed blocking and nonblocking updates to one object.");
        // A later slice write replaces precisely that part of an earlier write.
        QList<WrittenValue> remaining;
        for(auto it=flow.begin();it!=flow.end();){
            const auto& priorTarget=it->target;
            if(priorTarget.object!=target.object || !priorTarget.bits.overlaps(target.bits) || it.key()==targetKey){++it;continue;}
            if(!target.bits.known || !priorTarget.bits.known){
                processIssues<<QStringLiteral("Overlapping procedural updates have unresolved bounds.");++it;continue;
            }
            const auto prior=it.value();
            it=flow.erase(it);
            for(const auto range:{SignalBitRange{true,prior.target.bits.low,qMin(prior.target.bits.high,target.bits.low-1)},
                                  SignalBitRange{true,qMax(prior.target.bits.low,target.bits.high+1),prior.target.bits.high}}){
                if(range.low>range.high)continue;
                auto part=prior;part.target.bits=range;
                for(auto& origin:part.origins){
                    if(origin.kind!=SignalDependencyKind::Data)continue;
                    if(prior.direct && origin.aligned && origin.access.bits.known
                        && origin.access.bits.high-origin.access.bits.low==prior.target.bits.high-prior.target.bits.low){
                        const auto offset=origin.access.bits.low-prior.target.bits.low;
                        origin.access.bits={true,range.low+offset,range.high+offset};
                    }else{
                        part.direct=false;
                        part.limitations<<QStringLiteral("Partial overwrite of an expression without exact bit mapping.");
                    }
                }
                remaining.append(part);
            }
        }
        for(const auto& part:remaining)flow.insert(part.target.key(),part);
        const bool aligned=std::all_of(origins.cbegin(),origins.cend(),[](const Origin& origin){return origin.kind!=SignalDependencyKind::Data || origin.aligned;});
        flow.insert(targetKey, {target,origins,evidence(expr.sourceRange),true,limitations,
            bitwiseExpression(expr.right()) && aligned && !expr.isCompound()});
    }
    void statement(const Statement& stmt, Flow& flow, const QList<Origin>& controls = {}) {
        if ((cancelled && cancelled()) || ++steps > 4096) {
            processIssues << QStringLiteral("Process analysis cancelled or statement limit reached (4096).");
            return;
        }
        if (const auto* list = stmt.as_if<StatementList>()) {
            for (const auto* child : list->list) statement(*child,flow,controls);
        } else if (const auto* block = stmt.as_if<BlockStatement>()) {
            if (block->blockKind != StatementBlockKind::Sequential)
                processIssues << QStringLiteral("Parallel process block.");
            statement(block->body,flow,controls);
        } else if (const auto* expr = stmt.as_if<ExpressionStatement>()) {
            if (const auto* assign = expr->expr.as_if<AssignmentExpression>()) assignment(*assign,flow,controls);
            else processIssues << QStringLiteral("Statement effects are unresolved.");
        } else if (const auto* condition = stmt.as_if<ConditionalStatement>()) {
            auto branchesControls = controls;
            for (const auto& item : condition->conditions)
                for (const auto& origin : reads(*item.expr,flow,SignalDependencyKind::Control)) append(branchesControls,origin);
            auto yes=flow, no=flow;
            statement(condition->ifTrue,yes,branchesControls);
            if (condition->ifFalse) statement(*condition->ifFalse,no,branchesControls);
            merge(flow,{yes,no});
        } else if (const auto* cases = stmt.as_if<CaseStatement>()) {
            auto branchControls=controls;
            for (const auto& origin : reads(cases->expr,flow,SignalDependencyKind::Control)) append(branchControls,origin);
            QList<Flow> branches;
            for (const auto& item : cases->items) {
                auto branch=flow;
                statement(*item.stmt,branch,branchControls); branches.append(branch);
            }
            auto fallback=flow;
            if (cases->defaultCase) statement(*cases->defaultCase,fallback,branchControls);
            branches.append(fallback); merge(flow,branches);
        } else if (stmt.kind != StatementKind::Empty) {
            processIssues << QStringLiteral("Unsupported statement/process flow; dependencies are conservative.");
            auto visitor=makeVisitor([&](auto&,const AssignmentExpression& expr) { assignment(expr,flow,controls); });
            stmt.visit(visitor);
        }
    }
    void merge(Flow& base, const QList<Flow>& branches) {
        QSet<QString> keys;
        for (const auto& branch : branches) for (auto it=branch.cbegin();it!=branch.cend();++it) keys.insert(it.key());
        Flow merged;
        for (const auto& key : keys) {
            WrittenValue value; value.definite=true; value.direct=true;
            for (const auto& branch : branches) {
                const auto found=branch.constFind(key);
                if (found==branch.cend()) { value.definite=false; continue; }
                value.target=found->target; value.evidence=found->evidence;
                value.definite &= found->definite; value.limitations += found->limitations;
                value.direct &= found->direct;
                for (const auto& origin : found->origins) append(value.origins,origin);
            }
            if (!value.definite) append(value.origins,{value.target,SignalDependencyKind::Data});
            merged.insert(key,value);
        }
        base=merged;
    }
    void emitFact(const Access& from,const WrittenValue& to,SignalDependencyKind kind,
                  SignalStorageBoundary boundary,const QString& process,const QString& processKind,
                  SemanticSourceRange boundaryRange,QStringList limitations) {
        if (!from.binding.isValid() || !to.target.binding.isValid()) return;
        limitations += to.limitations;
        limitations.removeAll(QStringLiteral("Nonblocking assignment."));
        limitations.removeDuplicates();
        auto& fact=facts.emplaceBack();
        fact.from=from.binding; fact.to=to.target.binding; fact.evidence=to.evidence;
        fact.dependency={kind,boundary,from.instance,to.target.instance,from.object,to.target.object,
                         from.bits,to.target.bits,process,processKind,boundaryRange,limitations,limitations.isEmpty()};
        fact.dependency.bitwiseForward=to.direct && from.bits.known && to.target.bits.known
            && from.bits.high-from.bits.low==to.target.bits.high-to.target.bits.low;
        if (!limitations.isEmpty()) fact.dependency.boundary=SignalStorageBoundary::Unknown;
    }
    void publish(const Flow& flow,SignalStorageBoundary boundary,const QString& process,
                 const QString& kind,const SemanticSourceRange& boundaryRange) {
        for (const auto& value : flow) {
            auto actualBoundary=boundary;
            if (!value.definite && boundary==SignalStorageBoundary::Combinational) actualBoundary=SignalStorageBoundary::Latch;
            auto issues=processIssues;
            if (boundary!=SignalStorageBoundary::EdgeTriggered && value.limitations.contains(QStringLiteral("Nonblocking assignment.")))
                issues << QStringLiteral("Nonblocking assignment without a proven edge-triggered boundary.");
            emitFact(value.target,value,SignalDependencyKind::Coverage,actualBoundary,process,kind,boundaryRange,issues);
            for (const auto& origin : value.origins) {
                const auto before=facts.size();
                emitFact(origin.access,value,origin.kind,actualBoundary,process,kind,boundaryRange,issues);
                if (facts.size()>before) {
                    auto& dependency=facts.last().dependency;
                    dependency.sourceTrail=origin.trail;
                    dependency.bitwiseForward=value.direct && origin.kind==SignalDependencyKind::Data
                        && origin.access.bits.known && value.target.bits.known
                        && origin.access.bits.high-origin.access.bits.low == value.target.bits.high-value.target.bits.low;
                }
            }
        }
    }
};

struct MemberRows {
    const slang::syntax::SyntaxNode* syntax = nullptr;
    SymbolKind kind{};
    slang::SourceLocation location;
    QString localPath;
    QVector<SignalDependencyBatch> batches;
};

struct CaptureDeclaration {
    const SemanticValueReference* value;
    auto fields() const {
        const auto& loc = value->location;
        const auto& owner = value->declaringScope;
        return std::tie(value->name, loc.fileName, loc.startLine, loc.startColumn,
            loc.endLine, loc.endColumn, loc.position, loc.length, owner.fileName,
            owner.symbolName, owner.declarationKind, owner.ownerScope, owner.sourcePosition,
            owner.sourceLength, value->bindingCaptured);
    }
    bool operator==(const CaptureDeclaration& other) const { return fields() == other.fields(); }
    friend size_t qHash(CaptureDeclaration key, size_t seed = 0) noexcept {
        // This table is per source shard. Byte/line coordinates discriminate
        // declarations cheaply; equality still checks the full bound identity.
        const auto& location = key.value->location;
        return qHashMulti(seed, location.position, location.startLine, location.startColumn, location.length);
    }
};

class FileSignalCapture {
public:
    std::shared_ptr<SlangSignalCapture> capture = std::make_shared<SlangSignalCapture>();
    void append(const SignalDependencyBatch& batch) {
        for (const auto& row : batch.rows) {
            SemanticRelationship edge;
            edge.fromId = declarationId(row.from);
            edge.toId = declarationId(row.to);
            edge.type = SymbolRelationshipEngine::SIGNAL_DEPENDENCY;
            edge.provenance = RelationshipProvenance::SlangExtracted;
            edge.confidence = 100;
            edge.evidenceText = row.dependency.processKind;
            edge.evidenceRange = row.evidence;
            edge.fromAccessPath = row.from.accessPath;
            edge.toAccessPath = row.to.accessPath;
            edge.exactValueForward = row.dependency.bitwiseForward;
            if (batch.sourceInstance == batch.instance) builder.appendSignal(edge, row.dependency);
            else builder.appendSignal(edge, batch.concrete(row.dependency));
        }
    }
private:
    SemanticRelationshipRowsBuilder builder{capture->rows};
    QHash<CaptureDeclaration,int> declarations;
    int declarationId(const SemanticValueReference& ref) {
        const auto known = declarations.constFind({&ref});
        if (known != declarations.cend()) return *known;
        const int id = int(capture->declarations.size());
        auto& stored = capture->declarations.emplace_back(ref);
        // Selectors belong to the occurrence. Resolution uses the declaration itself.
        stored.accessPath = ref.name;
        declarations.insert({&stored}, id);
        return id;
    }
};

class BodyCapture {
public:
    BodyCapture(Collector& collector, SlangSignalCaptures* compact) : collector(collector), compact(compact) {}
    QSet<const InstanceBodySymbol*> repeated;
    QHash<QString, QVector<SignalDependencyBatch>> files;
    struct Scope {
        const InstanceBodySymbol* body = nullptr;
        QString path;
        int member = 0;
    } scope;

    Scope enter(const InstanceSymbol& instance) {
        auto previous = std::move(scope);
        const auto* key = instance.getCanonicalBody();
        if (!key) key = &instance.body;
        scope = {};
        if (repeated.contains(key)) scope = {key, QString::fromStdString(instance.getHierarchicalPath()), 0};
        return previous;
    }

    void flush() {
        for (auto& batch : partition({})) append(std::move(batch));
    }
    void finish() {
        flush();
        if (compact) {
            for (auto it = writers.cbegin(); it != writers.cend(); ++it)
                compact->insert(it.key(), it.value()->capture);
        }
    }

    template<class T, class Extract>
    auto visitor(Extract extract) {
        return [this,extract](auto&, const T& symbol) {
            if (!collector.bindings.includesOutput(symbol.location)) return;
            member(symbol,[&]{ extract(symbol); });
        };
    }

private:
    template<class Extract>
    void member(const Symbol& symbol, Extract extract) {
        if (!scope.body || !symbol.getSyntax()) {
            if (collector.facts.size() >= 512) flush();
            extract();
            return;
        }
        const int ordinal = scope.member++;
        auto& members = recipes[scope.body];
        const auto path = QString::fromStdString(symbol.getHierarchicalPath());
        if (!path.startsWith(scope.path + '.') && path != scope.path) {
            extract();
            return;
        }
        const auto suffix = path.mid(scope.path.size());
        if (ordinal < members.size()) {
            const auto& saved = members.at(ordinal);
            if (saved.syntax == symbol.getSyntax() && saved.kind == symbol.kind
                && saved.location == symbol.location && saved.localPath == suffix) {
                flush();
                for (auto batch : saved.batches) {
                    batch.instance = scope.path;
                    append(std::move(batch));
                }
                return;
            }
            extract();
            return;
        }
        flush();
        collector.usedHierarchicalName = false;
        extract();
        // A declaration bound outside this body, even through an interface or
        // absolute name that happened to resolve locally, depends on context.
        const auto prefix = scope.path + '.';
        bool local = !collector.usedHierarchicalName;
        for (const auto& row : std::as_const(collector.facts)) {
            const auto& d = row.dependency;
            if (d.fromInstance != scope.path || d.toInstance != scope.path
                || !d.fromObject.startsWith(prefix) || !d.toObject.startsWith(prefix)
                || (!d.processId.isEmpty() && !d.processId.startsWith(scope.path + '|'))) {
                local = false;
                break;
            }
        }
        if (members.size() <= ordinal) members.resize(ordinal + 1);
        auto rows = partition(local ? scope.path : QString());
        if (local) members[ordinal] = {symbol.getSyntax(),symbol.kind,symbol.location,suffix,rows};
        for (auto& batch : rows) append(std::move(batch));
    }
    Collector& collector;
    SlangSignalCaptures* compact;
    QHash<QString,QString> ownerPaths;
    QHash<QString,std::shared_ptr<FileSignalCapture>> writers;
    QHash<const InstanceBodySymbol*, QVector<MemberRows>> recipes;
    QVector<SignalDependencyBatch> partition(const QString& instance) {
        QVector<SignalDependencyBatch> batches;
        auto source = std::move(collector.facts);
        for (qsizetype first = 0; first < source.size();) {
            qsizetype end = first + 1;
            while (end < source.size() && source.at(end).evidence.fileName == source.at(first).evidence.fileName) ++end;
            if (first == 0 && end == source.size()) {
                batches.append({std::move(source), instance, instance});
                break;
            }
            auto& batch = batches.emplaceBack();
            batch.sourceInstance = batch.instance = instance;
            batch.rows.reserve(end - first);
            for (; first < end; ++first) batch.rows.append(std::move(source[first]));
        }
        return batches;
    }
    void append(SignalDependencyBatch batch) {
        const auto file = batch.rows.constFirst().evidence.fileName;
        if (!compact) {
            files[file].append(std::move(batch));
            return;
        }
        auto owner = ownerPaths.constFind(file);
        if (owner == ownerPaths.cend()) owner = ownerPaths.insert(file, SemanticInputCapture::pathKey(file));
        if (owner->isEmpty()) return;
        auto& writer = writers[*owner];
        if (!writer) writer = std::make_shared<FileSignalCapture>();
        writer->append(batch);
    }
};
// A fact can mention a value through a bound expression, its declaration or a
// formal port. Scan those same inputs over the whole elaboration, including
// hierarchical names in other instances. Evaluate a matching process in full
// so its control flow, slice updates and evidence have normal trace semantics.
class SelectedSignal {
public:
    SelectedSignal(const SignalTraceSelection& selection, CompilationValueBindings& bindings)
        : name(selection.name.toUtf8().toStdString()), file(selection.fileName), bindings(bindings) {}

    bool includes(const ValueSymbol& symbol) {
        if (symbol.name != name) return false;
        auto it = values.constFind(&symbol);
        if (it == values.cend())
            it = values.insert(&symbol, SemanticInputCapture::pathKey(bindings.declaration(symbol).location.fileName) == file);
        return *it;
    }
    template<class Node>
    bool referencedIn(const Node& node) {
        bool found = false;
        auto visitor = makeVisitor([&](auto&, const ValueExpressionBase& expression) {
            if (!found) found = includes(expression.symbol);
        });
        node.visit(visitor);
        return found;
    }
private:
    std::string name;
    QString file;
    CompilationValueBindings& bindings;
    QHash<const ValueSymbol*,bool> values;
};

QHash<QString, QVector<SignalDependencyBatch>> collectSignalRows(
    Compilation& compilation, CompilationValueBindings& bindings,
    const std::function<bool()>& cancelled, SlangSignalCaptures* captures,
    SelectedSignal* selection, const std::function<void()>& serviceRequest) {
    Collector c{compilation.getSourceManager(),bindings,cancelled};
    BodyCapture capture(c, captures);
    auto instances = makeVisitor(
        [&](auto& v,const GenerateBlockSymbol& block) { if (!block.isUninstantiated) v.visitDefault(block); },
        [&](auto& v,const InstanceSymbol& instance) {
            if (cancelled && cancelled()) return;
            if (const auto* canonical = instance.getCanonicalBody()) capture.repeated.insert(canonical);
            v.visitDefault(instance);
        });
    if (!selection) compilation.getRoot().visit(instances);
    QHash<const Symbol*,QString> processIds;
    auto processKey=[&](const Symbol& symbol) {
        auto found = processIds.constFind(&symbol);
        if (found != processIds.cend()) return *found;
        const auto range=c.evidence({symbol.location,symbol.location});
        const auto scope=symbol.kind==SymbolKind::Instance
            ? QString::fromStdString(symbol.getHierarchicalPath()) : instanceOf(symbol);
        return *processIds.insert(&symbol,scope+QStringLiteral("|%1:%2:%3").arg(range.fileName).arg(range.line).arg(range.column));
    };
    unsigned membersVisited = 0;
    const auto pollSelection = [&] {
        if (serviceRequest && (++membersVisited % 256 == 0)) serviceRequest();
    };
    auto visitor=makeVisitor(
        [&](auto& v,const GenerateBlockSymbol& block) { if (!block.isUninstantiated && !(cancelled && cancelled())) v.visitDefault(block); },
        capture.visitor<ValueSymbol>([&](const ValueSymbol& symbol) {
            pollSelection();
            if (symbol.kind==SymbolKind::Parameter || symbol.kind==SymbolKind::EnumValue) return;
            if (selection && !selection->includes(symbol)) return;
            const auto value=c.access(symbol);
            const auto range=c.evidence({symbol.location,symbol.location});
            c.emitFact(value,{value,{},range,true,{}},SignalDependencyKind::Identity,
                SignalStorageBoundary::Unknown,{},QStringLiteral("Declaration"),{},{});
        }),
        [&](auto&,const UninstantiatedDefSymbol& instance) {
            auto unknown=makeVisitor([&](auto&,const Expression& expr) {
                if (!bindings.includesOutput(expr.sourceRange.start())) return;
                if (selection && !selection->referencedIn(expr)) return;
                c.recordReferences(expr,SignalTraceRole::Unknown);
                c.processIssues.clear();
                for (const auto& origin:c.reads(expr,{})) {
                    const auto range=c.evidence(expr.sourceRange);
                    c.emitFact(origin.access,{origin.access,{},range,true,{}},SignalDependencyKind::Coverage,
                        SignalStorageBoundary::Unknown,processKey(instance),QStringLiteral("Unresolved instance"),range,
                        {QStringLiteral("Unresolved instance or black box; port direction is unknown.")});
                }
            });
            for (const auto* expr:instance.getPortConnections()) expr->visit(unknown);
        },
        [&](auto&,const NetAliasSymbol& alias) {
            for(const auto* expr:alias.getNetReferences()){
                if (!bindings.includesOutput(expr->sourceRange.start())) continue;
                if (selection && !selection->referencedIn(*expr)) continue;
                c.recordReferences(*expr,SignalTraceRole::Unknown);c.processIssues.clear();
                for(const auto& origin:c.reads(*expr,{})){
                    const auto range=c.evidence(expr->sourceRange);
                    c.emitFact(origin.access,{origin.access,{},range,true,{}},SignalDependencyKind::Coverage,
                        SignalStorageBoundary::Unknown,processKey(alias),QStringLiteral("Net alias"),range,
                        {QStringLiteral("Net alias equivalence is not canonicalized; no directional edge is inferred.")});
                }
            }
        },
        [&](auto& v,const InstanceSymbol& instance) {
            if (cancelled && cancelled()) return;
            if (serviceRequest) serviceRequest();
            if (instance.instanceDepth>0) for (const auto* symbol : instance.body.getPortList()) {
                const auto* port=symbol->as_if<PortSymbol>();
                if (!port || !port->internalSymbol || !ValueSymbol::isKind(port->internalSymbol->kind)) continue;
                const auto* connection=instance.getPortConnection(*port);
                const auto* expression=connection ? connection->getExpression() : nullptr;
                if (!expression) continue;
                if (!bindings.includesOutput(expression->sourceRange.start())
                    && !bindings.includesOutput(instance.getDefinition().location)
                    && !bindings.includesOutput(instance.location)) continue;
                if (selection && !selection->includes(port->internalSymbol->as<ValueSymbol>())
                    && !selection->referencedIn(*expression)) continue;
                const auto internal=c.access(port->internalSymbol->as<ValueSymbol>());
                c.processIssues.clear();
                const auto evidence=c.evidence(expression->sourceRange);
                c.recordReferences(*expression,SignalTraceRole::Port);
                if (port->direction==ArgumentDirection::In) {
                    auto origins=c.reads(*expression,{});
                    WrittenValue target{internal,origins,evidence,true,{},c.access(*expression).symbol!=nullptr};
                    for (const auto& origin:origins) c.emitFact(origin.access,target,SignalDependencyKind::Port,
                        SignalStorageBoundary::Combinational,processKey(instance),QStringLiteral("Input port"),evidence,c.processIssues);
                } else if(port->direction==ArgumentDirection::Out) {
                    const Expression* destination=expression;
                    if (const auto* assignment=expression->as_if<AssignmentExpression>()) destination=&assignment->left();
                    const auto external=c.access(*destination);
                    WrittenValue target{external,{},evidence,true,{},true};
                    c.emitFact(internal,target,SignalDependencyKind::Port,SignalStorageBoundary::Combinational,
                        processKey(instance),QStringLiteral("Output port"),evidence,c.processIssues);
                } else {
                    auto endpoints=c.reads(*expression,{});
                    endpoints.append({internal,SignalDependencyKind::Data});
                    for(const auto& endpoint:endpoints)c.emitFact(endpoint.access,{endpoint.access,{},evidence,true,{}},
                        SignalDependencyKind::Coverage,SignalStorageBoundary::Unknown,processKey(instance),QStringLiteral("Bidirectional/ref port"),evidence,
                        {QStringLiteral("Bidirectional/ref port connectivity is unresolved; no directional edge is inferred.")});
                }
            }
            auto previous = capture.enter(instance);
            const auto restore = qScopeGuard([&] { capture.scope = std::move(previous); });
            v.visitDefault(instance);
        },
        capture.visitor<ContinuousAssignSymbol>([&](const ContinuousAssignSymbol& symbol) {
            pollSelection();
            if (cancelled && cancelled()) return;
            if (selection && !selection->referencedIn(symbol.getAssignment())) return;
            c.processIssues.clear(); c.steps=0;
            Flow flow;
            c.recordReferences(symbol.getAssignment(),SignalTraceRole::Read);
            if (const auto* assignment=symbol.getAssignment().as_if<AssignmentExpression>()) c.assignment(*assignment,flow,{});
            c.publish(flow,SignalStorageBoundary::Combinational,processKey(symbol),QStringLiteral("Continuous assignment"),
                c.evidence(symbol.getAssignment().sourceRange));
        }),
        capture.visitor<ProceduralBlockSymbol>([&](const ProceduralBlockSymbol& symbol) {
            pollSelection();
            if (cancelled && cancelled()) return;
            c.processIssues.clear(); c.steps=0;
            const Statement* body=&symbol.getBody();
            if (selection && !selection->referencedIn(*body)) return;
            c.recordReferences(*body);
            auto boundary=SignalStorageBoundary::Unknown;
            if (symbol.procedureKind==ProceduralBlockKind::AlwaysComb) boundary=SignalStorageBoundary::Combinational;
            else if (symbol.procedureKind==ProceduralBlockKind::AlwaysLatch) boundary=SignalStorageBoundary::Latch;
            if (const auto* timed=body->as_if<TimedStatement>()) {
                int edgeEvents=0,levelEvents=0;
                auto events=makeVisitor([&](auto&,const SignalEventControl& event) { event.edge==EdgeKind::None ? ++levelEvents : ++edgeEvents; });
                timed->timing.visit(events);
                const bool recurring=symbol.procedureKind==ProceduralBlockKind::Always || symbol.procedureKind==ProceduralBlockKind::AlwaysFF;
                if(recurring){
                    if (edgeEvents>0 && !levelEvents) boundary=SignalStorageBoundary::EdgeTriggered;
                    else if (!edgeEvents && (levelEvents>0 || timed->timing.kind==TimingControlKind::ImplicitEvent)) boundary=SignalStorageBoundary::Combinational;
                }else c.processIssues<<QStringLiteral("One-time or unsupported timed process.");
                body=&timed->stmt;
            }
            Flow flow; c.statement(*body,flow);
            c.publish(flow,boundary,processKey(symbol),text(toString(symbol.procedureKind)),
                c.evidence(symbol.getBody().sourceRange));
            if (const auto* timed=symbol.getBody().as_if<TimedStatement>()) {
                auto events=makeVisitor([&](auto&,const SignalEventControl& event) {
                    for (const auto& origin:c.reads(event.expr,{})) for (const auto& target:flow)
                        c.emitFact(origin.access,target,SignalDependencyKind::Clock,boundary,processKey(symbol),
                            QStringLiteral("Event control"),c.evidence(event.expr.sourceRange),{});
                });
                timed->timing.visit(events);
            }
        }));
    compilation.getRoot().visit(visitor);
    if (cancelled && cancelled()) return {};
    capture.finish();
    return std::move(capture.files);
}
}

bool collectRequestedSlangSignal(Compilation& compilation, CompilationValueBindings& bindings,
    const std::function<bool()>& cancelled, const SlangTracePriority* priority) {
    if (!priority || !priority->takeRequested || !priority->ready || (cancelled && cancelled())) return false;
    const auto requested = priority->takeRequested();
    if (!requested.isValid()) return false;
    SelectedSignal selection(requested,bindings);
    SlangSignalCaptures captured;
    collectSignalRows(compilation,bindings,cancelled,&captured,&selection,{});
    if (!cancelled || !cancelled()) priority->ready(requested,captured);
    return true;
}

QHash<QString, QVector<SignalDependencyBatch>> collectSlangSignalDependencies(
    Compilation& compilation, CompilationValueBindings& bindings,
    const std::function<bool()>& cancelled, SlangSignalCaptures* captures, const SlangTracePriority* priority) {
    std::function<void()> serviceRequest;
    bool served = false;
    if (priority && priority->takeRequested && priority->ready) {
        serviceRequest = [&] {
            if (!served) served = collectRequestedSlangSignal(compilation,bindings,cancelled,priority);
        };
        serviceRequest();
    }
    return collectSignalRows(compilation,bindings,cancelled,captures,nullptr,serviceRequest);
}
