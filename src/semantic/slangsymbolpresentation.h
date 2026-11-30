#ifndef SLANGSYMBOLPRESENTATION_H
#define SLANGSYMBOLPRESENTATION_H

#include "semanticindex.h"
#include "effectivevalueservice.h"

#include <QList>
#include <functional>

namespace slang::ast {
class Compilation;
}
struct SlangOutputScope;

namespace slang_symbols {

bool populateDirectTraceTarget(slang::ast::Compilation& compilation, SemanticSymbolRecord& record,
                               const std::function<bool()>& cancelled);

void populateSymbolPresentations(
    slang::ast::Compilation& compilation,
    QList<SemanticSymbolRecord>& records,
    QList<EffectiveValueFact>* effectiveValueFacts = nullptr,
    const std::function<bool()>& isCancelled = nullptr, const SlangOutputScope* outputScope = nullptr);

void populateSymbolDriverSummaries(
    slang::ast::Compilation& compilation,
    QList<SemanticSymbolRecord>& records,
    const std::function<bool()>& isCancelled = nullptr, const SlangOutputScope* outputScope = nullptr);

} // namespace slang_symbols

#endif // SLANGSYMBOLPRESENTATION_H
