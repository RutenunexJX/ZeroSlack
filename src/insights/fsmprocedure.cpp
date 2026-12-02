#include "fsmprocedure.h"
#include "slangsymbolcollectorhelpers.h"
#include <slang/ast/ASTVisitor.h>
#include <slang/ast/Compilation.h>
#include <slang/syntax/SyntaxPrinter.h>
#include <slang/syntax/AllSyntax.h>
#include <slang/text/SourceManager.h>
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace FsmProcedure {
using namespace slang;
using namespace slang::syntax;

namespace {
bool simple(const QString& text)
{
    for (const QChar ch : text)
        if (!ch.isLetterOrNumber() && ch != '_' && ch != '$' && ch != '.') return false;
    return !text.isEmpty();
}

class Reader {
public:
    Reader(const ModuleDeclarationSyntax& module, const SourceManager& manager,
           const std::function<bool()>& cancel)
        : manager(manager), cancel(cancel)
    {
        for (const auto* member : module.members)
            findProcess(*member);
        if (!hasClockedProcess) return;
        for (const auto& block : std::as_const(blocks)) {
            ++process;
            if (block.generated) generated.insert(block.syntax,process);
            clocked = block.clocked;
            if (block.edges.size() > 1) {
                for (auto it = block.edges.cbegin(); it != block.edges.cend(); ++it)
                    model.resetLevels.insert(qMakePair(process,it.key()),it.value());
            }
            walk(*block.statement, {});
        }
    }
    Model model;
    QHash<const SyntaxNode*,int> generated;
private:
    const SourceManager& manager;
    const std::function<bool()>& cancel;
    int process = 0;
    bool clocked = false;
    struct Block {
        const SyntaxNode* syntax;
        const SyntaxNode* statement;
        QHash<QString,bool> edges;
        bool clocked;
        bool generated;
    };
    QList<Block> blocks;
    bool hasClockedProcess = false;

    void check() const
    {
        if (cancel && cancel()) throw std::runtime_error("FSM report cancelled");
    }
    QString text(const SyntaxNode& node) const
    {
        SyntaxPrinter printer(manager);
        printer.setExpandIncludes(true).setExpandMacros(true).setIncludeComments(false);
        return QString::fromStdString(printer.print(node).str()).trimmed();
    }
    template<class Fun> void children(const SyntaxNode& node, Fun visit)
    {
        for (size_t i = 0; i < node.getChildCount(); ++i)
            if (const auto* child = node.childNode(i)) visit(*child);
    }
    void event(const SyntaxNode& node, QHash<QString,bool>& edges)
    {
        if (const auto* signal = node.as_if<SignalEventExpressionSyntax>()) {
            const auto edge = signal->edge.rawText();
            if (edge == "posedge" || edge == "negedge") {
                clocked = true;
                edges.insert(text(*signal->expr),edge == "posedge");
            }
            return;
        }
        children(node,[this,&edges](const auto& child) { event(child,edges); });
    }
    void findProcess(const SyntaxNode& node, bool inGenerate = false)
    {
        check();
        if (const auto* proc = node.as_if<ProceduralBlockSyntax>()) {
            if (node.kind != SyntaxKind::AlwaysFFBlock && node.kind != SyntaxKind::AlwaysBlock
                && node.kind != SyntaxKind::AlwaysCombBlock && node.kind != SyntaxKind::AlwaysLatchBlock) return;
            clocked = node.kind == SyntaxKind::AlwaysFFBlock;
            const SyntaxNode* body = proc->statement;
            QHash<QString,bool> edges;
            if (const auto* timed = body->as_if<TimingControlStatementSyntax>()) {
                event(*timed->timingControl,edges);
                body = timed->statement;
            }
            blocks.append({proc, body, std::move(edges), clocked, inGenerate});
            hasClockedProcess |= clocked;
            return;
        }
        if (!node.as_if<ModuleDeclarationSyntax>()) {
            const bool generatedScope = inGenerate || node.kind == SyntaxKind::IfGenerate
                || node.kind == SyntaxKind::CaseGenerate || node.kind == SyntaxKind::LoopGenerate;
            children(node,[&](const auto& child) { findProcess(child,generatedScope); });
        }
    }
    Guard expressionGuard(const ExpressionSyntax& expr) const
    {
        if (const auto* paren = expr.as_if<ParenthesizedExpressionSyntax>())
            return expressionGuard(*paren->expression);
        if (expr.kind == SyntaxKind::UnaryLogicalNotExpression) {
            auto guard = expressionGuard(*expr.as<PrefixUnaryExpressionSyntax>().operand);
            guard.logicalNot = !guard.logicalNot;
            return guard;
        }
        Guard guard;
        guard.expression = text(expr);
        if (const auto* binary = expr.as_if<BinaryExpressionSyntax>()) {
            if (expr.kind == SyntaxKind::LogicalAndExpression || expr.kind == SyntaxKind::LogicalOrExpression) {
                guard.alternative = expr.kind == SyntaxKind::LogicalOrExpression;
                guard.operands = {expressionGuard(*binary->left),expressionGuard(*binary->right)};
            } else {
                switch (expr.kind) {
                case SyntaxKind::EqualityExpression: guard.comparison = Comparison::Equal; break;
                case SyntaxKind::InequalityExpression: guard.comparison = Comparison::NotEqual; break;
                case SyntaxKind::CaseEqualityExpression: guard.comparison = Comparison::CaseEqual; break;
                case SyntaxKind::CaseInequalityExpression: guard.comparison = Comparison::CaseNotEqual; break;
                case SyntaxKind::WildcardEqualityExpression: guard.comparison = Comparison::WildEqual; break;
                case SyntaxKind::WildcardInequalityExpression: guard.comparison = Comparison::WildNotEqual; break;
                default: return guard;
                }
                guard.selector = text(*binary->left);
                guard.values = {text(*binary->right)};
            }
        }
        return guard;
    }

    Guard predicate(const ConditionalPredicateSyntax& node) const
    {
        if (node.conditions.size() == 1 && !node.conditions[0]->matchesClause)
            return expressionGuard(*node.conditions[0]->expr);
        Guard unresolved;
        unresolved.expression = text(node);
        unresolved.unresolved = true;
        return unresolved;
    }
    static QList<Guard> with(QList<Guard> guards, Guard next, bool alternate = false)
    {
        if (alternate) next.positive = !next.positive;
        guards.append(std::move(next));
        return guards;
    }
    void caseStatement(const CaseStatementSyntax& stmt, const QList<Guard>& guards)
    {
        const QString selector = text(*stmt.expr);
        const bool exact = stmt.caseKeyword.rawText() == "case" && !stmt.matchesOrInside;
        QStringList all;
        for (const auto* item : stmt.items) {
            if (const auto* arm = item->as_if<StandardCaseItemSyntax>())
                for (const auto* expr : arm->expressions) all.append(text(*expr));
        }
        for (const auto* item : stmt.items) {
            const SyntaxNode* body = nullptr;
            Guard gate;
            gate.selector = selector;
            gate.caseItem = true;
            gate.unresolved = !exact;
            if (const auto* arm = item->as_if<StandardCaseItemSyntax>()) {
                for (const auto* expr : arm->expressions) gate.values.append(text(*expr));
                body = arm->clause;
            } else if (const auto* arm = item->as_if<DefaultCaseItemSyntax>()) {
                gate.values = all;
                gate.positive = false;
                body = arm->clause;
            } else {
                gate.unresolved = true;
                body = item;
            }
            QStringList matches;
            for (const auto& value : gate.values) matches.append(selector + " == " + value);
            gate.expression = matches.join(" || ");
            if (!exact) gate.expression = QStringLiteral("%1 (%2), %3")
                .arg(QString::fromStdString(std::string(stmt.caseKeyword.rawText())),selector,gate.values.join(", "));
            walk(*body,with(guards,gate));
        }
    }
    void assign(const ExpressionSyntax& value, const QList<Guard>& guards, Write write)
    {
        if (const auto* timed = value.as_if<TimingControlExpressionSyntax>()) {
            assign(*timed->expr,guards,write);
        } else if (const auto* paren = value.as_if<ParenthesizedExpressionSyntax>()) {
            assign(*paren->expression,guards,write);
        } else if (const auto* choice = value.as_if<ConditionalExpressionSyntax>()) {
            auto gate = predicate(*choice->predicate);
            assign(*choice->left,with(guards,gate),write);
            assign(*choice->right,with(guards,gate,true),write);
        } else {
            write.guards = guards;
            write.value = text(value);
            model.writes.append(std::move(write));
        }
    }
    void walk(const SyntaxNode& node, const QList<Guard>& guards)
    {
        check();
        if (node.kind == SyntaxKind::SequentialBlockStatement) {
            for (const auto* item : node.as<BlockStatementSyntax>().items) walk(*item,guards);
        } else if (const auto* stmt = node.as_if<ConditionalStatementSyntax>()) {
            auto gate = predicate(*stmt->predicate);
            walk(*stmt->statement,with(guards,gate));
            if (stmt->elseClause) walk(*stmt->elseClause->clause,with(guards,gate,true));
        } else if (const auto* stmt = node.as_if<CaseStatementSyntax>()) {
            caseStatement(*stmt,guards);
        } else if (const auto* stmt = node.as_if<ExpressionStatementSyntax>()) {
            const auto& expr = *stmt->expr;
            if (expr.kind != SyntaxKind::AssignmentExpression && expr.kind != SyntaxKind::NonblockingAssignmentExpression) return;
            const auto& assignment = expr.as<BinaryExpressionSyntax>();
            const auto anchor = slang_symbols::detail::qTextDocumentSourcePosition(
                &manager, assignment.left->getFirstToken().location());
            if (!anchor.isValid()) return;
            Write write;
            write.process = process;
            write.clocked = clocked;
            write.target = text(*assignment.left);
            write.source.fileName = anchor.fileName;
            write.source.line = write.source.endLine = anchor.line;
            write.source.column = write.source.endColumn = anchor.column;
            write.source.position = anchor.position;
            assign(*assignment.right,guards,write);
        } else {
            Guard unknown;
            unknown.unresolved = true;
            unknown.expression = QString::fromStdString(std::string(node.getFirstToken().valueText()));
            const auto inner = with(guards,unknown);
            children(node,[this,&inner](const auto& child) { walk(child,inner); });
        }
    }
};
}

QHash<const ast::DefinitionSymbol*,std::shared_ptr<const Model>>
collect(ast::Compilation& compilation, const std::function<bool()>& cancelled)
{
    using namespace slang::ast;
    struct Pending {
        std::shared_ptr<Model> model;
        QHash<const SyntaxNode*,int> generated;
        QHash<const InstanceBodySymbol*,int> knownBodies;
    };
    QHash<const DefinitionSymbol*,std::shared_ptr<const Model>> result;
    QHash<const DefinitionSymbol*,Pending> pending;
    for (const auto* symbol : compilation.getDefinitions()) {
        const auto* def = symbol->as_if<DefinitionSymbol>();
        if (!def || !def->getSyntax()) continue;
        const auto* module = def->getSyntax()->as_if<ModuleDeclarationSyntax>();
        if (!module) continue;
        Reader reader(*module,*compilation.getSourceManager(),cancelled);
        if (std::none_of(reader.model.writes.cbegin(),reader.model.writes.cend(),
                         [](const Write& w){ return w.clocked; })) continue;
        auto model = std::make_shared<Model>(std::move(reader.model));
        model->requiresElaboration = !reader.generated.isEmpty();
        result.insert(def,model);
        if (model->requiresElaboration) pending.insert(def,{model,std::move(reader.generated),{}});
    }
    if (pending.isEmpty()) return result;
    auto instances = makeVisitor([&](auto& visitor,const InstanceSymbol& instance) {
        if (cancelled && cancelled()) throw std::runtime_error("FSM report cancelled");
        auto it = pending.find(&instance.getDefinition());
        if (it != pending.end()) {
            const auto* body = instance.getCanonicalBody();
            if (!body) body = &instance.body;
            auto known = it->knownBodies.constFind(body);
            int variant;
            if (known != it->knownBodies.cend()) variant = known.value();
            else {
                auto inactive = it->generated;
                auto processes = makeVisitor(
                    [&](auto&,const InstanceSymbol&) {},
                    [&](auto& v,const GenerateBlockSymbol& block) { if (!block.isUninstantiated) v.visitDefault(block); },
                    [&](auto&,const ProceduralBlockSymbol& proc) { inactive.remove(proc.getSyntax()); });
                body->visit(processes);
                auto excluded = inactive.values();
                std::sort(excluded.begin(),excluded.end());
                variant = it->model->excludedProcesses.indexOf(excluded);
                if (variant < 0) {
                    variant = it->model->excludedProcesses.size();
                    it->model->excludedProcesses.append(excluded);
                }
                it->knownBodies.insert(body,variant);
            }
            it->model->instanceConfigurations.insert(QString::fromStdString(instance.getHierarchicalPath()),variant);
        }
        visitor.visitDefault(instance);
    }, [&](auto& v,const GenerateBlockSymbol& block) { if (!block.isUninstantiated) v.visitDefault(block); });
    compilation.getRoot().visit(instances);
    return result;
}

std::optional<Model> forInstance(const Model& model, const QString& instancePath)
{
    if (!model.requiresElaboration) return model;
    const int variant = instancePath.isEmpty()
        ? (model.excludedProcesses.size() == 1 ? 0 : -1)
        : model.instanceConfigurations.value(instancePath,-1);
    if (variant < 0 || variant >= model.excludedProcesses.size()) return {};
    Model selected = model;
    const auto& excluded = model.excludedProcesses.at(variant);
    if (!excluded.isEmpty()) {
        selected.writes.removeIf([&](const Write& w) {
            return std::binary_search(excluded.cbegin(),excluded.cend(),w.process);
        });
    }
    return selected;
}

QString negated(const QString& expression)
{
    if (expression.startsWith('!') && simple(expression.mid(1))) return expression.mid(1);
    if (expression.startsWith("!(") && expression.endsWith(')')) {
        int depth = 0;
        for (qsizetype i = 1; i < expression.size(); ++i) {
            if (expression[i] == '(') ++depth;
            if (expression[i] == ')' && --depth == 0) {
                if (i == expression.size() - 1) return expression.mid(2,i-2);
                break;
            }
        }
    }
    return simple(expression) ? "!" + expression : "!(" + expression + ")";
}

QString conjunction(const QStringList& terms)
{
    if (terms.size() < 2) return terms.value(0);
    QStringList grouped;
    for (const auto& term : terms)
        grouped.append((term.contains("||") || term.contains('?')) ? "(" + term + ")" : term);
    return grouped.join(" && ");
}
}
