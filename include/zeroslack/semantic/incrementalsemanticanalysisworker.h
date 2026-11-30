#ifndef INCREMENTALSEMANTICANALYSISWORKER_H
#define INCREMENTALSEMANTICANALYSISWORKER_H

#include <zeroslack/semantic/semanticanalysisresult.h>
#include <zeroslack/semantic/signaltraceselection.h>

#include <functional>
#include <memory>

class SemanticIndexSnapshot;
class WorkspaceSignalTracePreview;
struct WorkspaceSignalTraceCallbacks {
    std::shared_ptr<WorkspaceSignalTracePreview> requests;
    std::function<void(const SignalTraceSelection&, std::shared_ptr<const SemanticIndexSnapshot>)> ready;
};

class IncrementalSemanticAnalysisWorker
{
public:
    static WorkspaceAnalysisResult analyze(
        const SemanticAnalysisRequest& request,
        std::shared_ptr<const SemanticIndexSnapshot> baseSnapshot,
        const SemanticDependencyGraph& dependencyGraph,
        const std::function<bool()>& isCancelled,
        std::shared_ptr<const SemanticAnalysisInput> baseInput = {},
        std::shared_ptr<const PublishedWorkspaceSemanticState> retainedState = {});
    static WorkspaceAnalysisResult analyze(
        const SemanticAnalysisRequest& request, std::shared_ptr<const SemanticIndexSnapshot> baseSnapshot,
        const SemanticDependencyGraph& dependencyGraph, const std::function<bool()>& isCancelled,
        std::shared_ptr<const SemanticAnalysisInput> baseInput,
        std::shared_ptr<const PublishedWorkspaceSemanticState> retainedState,
        const std::function<void(std::shared_ptr<const SemanticIndexSnapshot>)>& designReady);
    static WorkspaceAnalysisResult analyze(
        const SemanticAnalysisRequest& request, std::shared_ptr<const SemanticIndexSnapshot> baseSnapshot,
        const SemanticDependencyGraph& dependencyGraph, const std::function<bool()>& isCancelled,
        std::shared_ptr<const SemanticAnalysisInput> baseInput,
        std::shared_ptr<const PublishedWorkspaceSemanticState> retainedState,
        const std::function<void(std::shared_ptr<const SemanticIndexSnapshot>)>& designReady,
        const WorkspaceSignalTraceCallbacks& trace);
    static WorkspaceAnalysisResult analyze(
        const SemanticAnalysisRequest& request, std::shared_ptr<const SemanticIndexSnapshot> baseSnapshot,
        const SemanticDependencyGraph& dependencyGraph, const std::function<bool()>& isCancelled,
        std::shared_ptr<const SemanticAnalysisInput> baseInput,
        std::shared_ptr<const PublishedWorkspaceSemanticState> retainedState,
        const std::function<void(std::shared_ptr<const SemanticIndexSnapshot>)>& designReady,
        const WorkspaceSignalTraceCallbacks& trace, const std::function<void(int, int)>& fileProgress);
};

#endif // INCREMENTALSEMANTICANALYSISWORKER_H
