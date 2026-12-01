#include "fsmprocedure.h"
#include <slang/syntax/SyntaxTree.h>
#include <slang/syntax/AllSyntax.h>
#include <slang/text/SourceManager.h>
#include <stdexcept>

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
    Reader(const QString& source, const QString& module, const std::function<bool()>& cancel)
        : module(module), cancel(cancel)
    {
        const auto bytes = source.toUtf8();
        const auto tree = SyntaxTree::fromFileInMemory(
            std::string_view(bytes.constData(), bytes.size()), manager);
        findModule(tree->root());
    }
    Model model;
private:
    SourceManager manager;
    const QString& module;
    const std::function<bool()>& cancel;
    int process = 0;
    bool clocked = false;

    void check() const
    {
        if (cancel && cancel()) throw std::runtime_error("FSM report cancelled");
    }
    QString text(const SyntaxNode& node) const
    {
        const auto range = node.sourceRange();
        const auto start = range.start(), end = range.end();
        if (start && end && start.buffer() == end.buffer() && end.offset() >= start.offset()) {
            const auto bytes = manager.getSourceText(start.buffer()).substr(start.offset(),end.offset()-start.offset());
            return QString::fromUtf8(bytes.data(), bytes.size()).trimmed();
        }
        return QString::fromStdString(node.toString()).trimmed();
    }
    template<class Fun> void children(const SyntaxNode& node, Fun visit)
    {
        for (size_t i = 0; i < node.getChildCount(); ++i)
            if (const auto* child = node.childNode(i)) visit(*child);
    }
    void findModule(const SyntaxNode& node)
    {
        check();
        if (const auto* decl = node.as_if<ModuleDeclarationSyntax>()) {
            if (QString::fromStdString(std::string(decl->header->name.valueText())) == module)
                for (const auto* member : decl->members) findProcess(*member);
            return;
        }
        children(node, [this](const auto& child) { findModule(child); });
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
    void findProcess(const SyntaxNode& node)
    {
        if (const auto* proc = node.as_if<ProceduralBlockSyntax>()) {
            if (node.kind != SyntaxKind::AlwaysFFBlock && node.kind != SyntaxKind::AlwaysBlock
                && node.kind != SyntaxKind::AlwaysCombBlock && node.kind != SyntaxKind::AlwaysLatchBlock) return;
            ++process;
            clocked = node.kind == SyntaxKind::AlwaysFFBlock;
            const auto& body = *proc->statement;
            if (const auto* timed = body.as_if<TimingControlStatementSyntax>()) {
                QHash<QString,bool> edges;
                event(*timed->timingControl,edges);
                if (edges.size() > 1) {
                    for (auto it = edges.cbegin(); it != edges.cend(); ++it)
                        model.resetLevels.insert(qMakePair(process,it.key()),it.value());
                }
                walk(*timed->statement, {});
            } else walk(body, {});
            return;
        }
        if (!node.as_if<ModuleDeclarationSyntax>())
            children(node,[this](const auto& child) { findProcess(child); });
    }
    Guard expressionGuard(const ExpressionSyntax& expr) const
    {
        if (const auto* paren = expr.as_if<ParenthesizedExpressionSyntax>())
            return expressionGuard(*paren->expression);
        if (expr.kind == SyntaxKind::UnaryLogicalNotExpression) {
            auto guard = expressionGuard(*expr.as<PrefixUnaryExpressionSyntax>().operand);
            guard.positive = !guard.positive;
            return guard;
        }
        Guard guard;
        guard.expression = text(expr);
        if (const auto* binary = expr.as_if<BinaryExpressionSyntax>()) {
            if (expr.kind == SyntaxKind::LogicalAndExpression || expr.kind == SyntaxKind::LogicalOrExpression) {
                guard.alternative = expr.kind == SyntaxKind::LogicalOrExpression;
                guard.operands = {expressionGuard(*binary->left),expressionGuard(*binary->right)};
            } else if (expr.kind == SyntaxKind::EqualityExpression || expr.kind == SyntaxKind::CaseEqualityExpression) {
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
            const auto loc = manager.getFullyExpandedLoc(assignment.left->getFirstToken().location());
            if (!loc) return;
            Write write;
            write.process = process;
            write.clocked = clocked;
            write.target = text(*assignment.left);
            write.line = int(manager.getLineNumber(loc));
            const auto column = manager.getColumnNumber(loc);
            const auto bytes = manager.getSourceText(loc.buffer()).substr(loc.offset()+1-column,column-1);
            write.column = int(QString::fromUtf8(bytes.data(),bytes.size()).size())+1;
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

Model read(const QString& source, const QString& module, const std::function<bool()>& cancel)
{
    return Reader(source,module,cancel).model;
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
