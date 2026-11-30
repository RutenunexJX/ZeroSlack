#pragma once
#include "slangmanager.h"
namespace slang::ast { class Compilation; }
namespace slang_relationship::detail { class CompilationValueBindings; }
struct SlangTracePriority;
bool collectRequestedSlangSignal(slang::ast::Compilation& compilation,
    slang_relationship::detail::CompilationValueBindings& bindings,
    const std::function<bool()>& cancelled, const SlangTracePriority* priority);
QHash<QString, QVector<SignalDependencyBatch>> collectSlangSignalDependencies(
    slang::ast::Compilation& compilation, slang_relationship::detail::CompilationValueBindings& bindings,
    const std::function<bool()>& cancelled,
    SlangSignalCaptures* captures = nullptr, const SlangTracePriority* priority = nullptr);
