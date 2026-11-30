#pragma once

#include "semanticrelationshiprows.h"
#include <zeroslack/semantic/signaltraceselection.h>
#include "slangmanager.h"

// During extraction pattern endpoints refer to declarations in this table.
// Concrete instance wiring is already in the same format used by the index.
struct SlangSignalCapture {
    std::deque<SemanticValueReference> declarations;
    SemanticRelationshipRows rows;
};

struct SlangSignalBindings {
    const SlangSignalCapture& capture;
    QList<int> handles;
    qsizetype insertAt = 0;
};

struct SlangTracePriority {
    std::function<void(SlangWorkspaceAnalysis&)> prepareSymbols;
    std::function<SignalTraceSelection()> takeRequested;
    std::function<void(const SignalTraceSelection&, const SlangSignalCaptures&)> ready;
    std::function<void(const SignalTraceSelection&, const SlangSignalCaptures&, QList<SemanticSymbolRecord>)> declarationsReady;
};
