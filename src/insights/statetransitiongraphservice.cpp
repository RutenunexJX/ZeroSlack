#include "statetransitiongraphservice.h"

std::unique_ptr<StateTransitionGraphService>
    StateTransitionGraphService::instance = nullptr;

namespace {
QString stateTransitionNotFoundReasonDisplayName(
    StateTransitionGraphNotFoundReason reason,
    const QString& detail = QString())
{
    switch (reason) {
    case StateTransitionGraphNotFoundReason::None:
        return QString();
    case StateTransitionGraphNotFoundReason::TriggerRejected:
        return detail.isEmpty()
            ? QStringLiteral("state transition trigger rejected")
            : detail;
    case StateTransitionGraphNotFoundReason::NoFsmGraph:
        return detail.isEmpty()
            ? QStringLiteral("no FSM graph")
            : detail;
    case StateTransitionGraphNotFoundReason::NoMatchingNextStateSignal:
        return detail.isEmpty()
            ? QStringLiteral("no matching next-state signal")
            : detail;
    }
    return QStringLiteral("state transition graph unavailable");
}

bool graphMatchesTrigger(const FsmGraph& graph, const QString& symbolName)
{
    return !symbolName.isEmpty()
        && (graph.stateRegisterRecord.name == symbolName || graph.nextStateSignalRecord.name == symbolName);
}
}

StateTransitionGraphService* StateTransitionGraphService::getInstance()
{
    if (!instance)
        instance = std::make_unique<StateTransitionGraphService>();
    return instance.get();
}

StateTransitionGraphService::StateTransitionGraphService(
    SemanticIndex* semanticIndex,
    StateTransitionTriggerService* triggerService)
    : fsmGraphService(semanticIndex)
    , ownedTrigger(semanticIndex)
    , trigger(triggerService ? triggerService : &ownedTrigger)
{
    this->triggerService()->setSemanticIndex(semanticIndex);
}

StateTransitionGraphService::~StateTransitionGraphService() = default;

void StateTransitionGraphService::setSemanticIndex(SemanticIndex* semanticIndex)
{
    fsmGraphService.setSemanticIndex(semanticIndex);
    triggerService()->setSemanticIndex(semanticIndex);
}

StateTransitionGraphReport
StateTransitionGraphService::buildStateTransitionGraph(
    const StateTransitionGraphQuery& query) const
{
    StateTransitionGraphReport report;
    report.groupDisplayName = QStringLiteral("State Transition Graph");

    FsmGraphQuery fsmQuery;
    fsmQuery.isCancelled = query.isCancelled;
    fsmQuery.fileName = query.fileName;
    fsmQuery.moduleName = query.moduleName;
    fsmQuery.instancePath = query.instancePath;
    const FsmGraphReport fsmReport = fsmGraphService.buildFsmGraph(fsmQuery);

    StateTransitionTriggerQuery triggerQuery;
    triggerQuery.isCancelled = query.isCancelled;
    triggerQuery.symbolName = query.symbolName;
    triggerQuery.fileName = query.fileName;
    triggerQuery.moduleName = query.moduleName;
    triggerQuery.instancePath = query.instancePath;
    report.trigger = triggerService()->triggerForSymbol(triggerQuery, &fsmReport);
    if (!report.trigger.available) {
        report.notFoundReason =
            StateTransitionGraphNotFoundReason::TriggerRejected;
        report.notFoundReasonDisplayName =
            stateTransitionNotFoundReasonDisplayName(
                report.notFoundReason,
                report.trigger.reasonDisplayName);
        return report;
    }

    if (!fsmReport.found) {
        report.notFoundReason = StateTransitionGraphNotFoundReason::NoFsmGraph;
        report.notFoundReasonDisplayName =
            stateTransitionNotFoundReasonDisplayName(
                report.notFoundReason,
                fsmReport.notFoundReasonDisplayName);
        return report;
    }

    for (const FsmGraph& graph : fsmReport.graphs) {
        if (!graphMatchesTrigger(graph, report.trigger.symbolName))
            continue;
        report.found = true;
        report.notFoundReason = StateTransitionGraphNotFoundReason::None;
        report.graph = graph;
        report.selectedSignalDisplayName = report.trigger.symbolName;
        report.moduleDisplayName = graph.moduleDisplayName;
        report.stateCount = graph.stateCount;
        report.transitionCount = graph.transitionCount;
        return report;
    }

    report.notFoundReason =
        StateTransitionGraphNotFoundReason::NoMatchingNextStateSignal;
    report.notFoundReasonDisplayName =
        stateTransitionNotFoundReasonDisplayName(
            report.notFoundReason,
            QStringLiteral("no state transition graph for %1")
                .arg(report.trigger.symbolName));
    return report;
}

StateTransitionTriggerService*
StateTransitionGraphService::triggerService() const
{
    return trigger;
}

StateTransitionGraphService::StateTransitionGraphService(SemanticSnapshotToken snapshot)
    : StateTransitionGraphService(std::make_shared<SemanticIndex>(std::move(snapshot))) {}

StateTransitionGraphService::StateTransitionGraphService(std::shared_ptr<SemanticIndex> owner)
    : StateTransitionGraphService(owner.get())
{
    ownedIndex = std::move(owner);
}
