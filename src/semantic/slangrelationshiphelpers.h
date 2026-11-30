#ifndef SLANGRELATIONSHIPHELPERS_H
#define SLANGRELATIONSHIPHELPERS_H

#include "slangmanager.h"
#include "slangoutputscope.h"

#include <slang/ast/Expression.h>
#include <slang/ast/TimingControl.h>
#include <slang/text/SourceLocation.h>

namespace slang {
class SourceManager;
}

namespace slang_relationship::detail {

class CompilationValueBindings {
public:
    explicit CompilationValueBindings(const slang::SourceManager* source, const SlangOutputScope* scope = nullptr)
        : source(source), outputScope(scope) {}
    const slang::SourceManager* const source;
    bool includesOutput(slang::SourceLocation location) const {
        return !outputScope || outputScope->includes(location);
    }
    SemanticValueReference declaration(const slang::ast::ValueSymbol& symbol);
private:
    const SlangOutputScope* outputScope;
    QHash<const slang::ast::ValueSymbol*, SemanticValueReference> declarations;
};

SemanticValueReference valueReference(const slang::ast::Expression& expr,
                                      CompilationValueBindings& bindings);
QList<SemanticValueReference> collectValueReferences(
    const slang::ast::Expression& expr, CompilationValueBindings& bindings);
void projectValueReferences(const QList<SemanticValueReference>& references,
                            QStringList& names, QStringList& accessPaths);
bool isDirectValueForwardExpression(
    const slang::ast::Expression& expr);

SemanticSourceRange relationshipEvidenceRange(
    const slang::SourceManager* sm,
    slang::SourceRange range);

void appendConditionReference(QVector<ConditionReferenceInfo>& result,
                              CompilationValueBindings& bindings,
                              const slang::ast::Expression& expr);

void appendTimingSignal(QVector<TimingSignalInfo>& result,
                        CompilationValueBindings& bindings,
                        const slang::ast::SignalEventControl& event);

} // namespace slang_relationship::detail

#endif // SLANGRELATIONSHIPHELPERS_H
