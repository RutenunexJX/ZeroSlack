#ifndef SLANGCOMPILATIONCOLLECTORS_H
#define SLANGCOMPILATIONCOLLECTORS_H

#include "slangmanager.h"
namespace slang::ast { class Compilation; }
namespace slang::syntax { class SyntaxTree; }
struct SlangOutputScope;

namespace slang_collectors {
bool hasBlockingErrors(slang::ast::Compilation& compilation);
QList<SemanticDiagnostic> diagnostics(slang::ast::Compilation& compilation,
                                     slang::syntax::SyntaxTree& tree,
                                     const SemanticInputCapture& input,
                                     const std::function<bool()>& cancelled);
QHash<QString, RelationshipExtractionInfo> relationships(
    slang::ast::Compilation& compilation, const std::function<bool()>& cancelled,
    SlangSignalCaptures* captures = nullptr,
    const std::function<void(const QVector<ModuleInstantiationInfo>&)>& instancesReady = {},
    const SlangTracePriority* tracePriority = nullptr, const SlangOutputScope* outputScope = nullptr);
}

#endif
