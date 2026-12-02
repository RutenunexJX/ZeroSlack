#include <QPainter>
#include "rtlinsightsgraphscenemapper.h"

#include "fsmgraphlayout.h"
#include "fsmgraphservice.h"
#include "insightgraphview.h"
#include "insightvisualstyle.h"
#include "roundedicons.h"
#include "rtlinsightsgraphcontroller.h"
#include "rtlinsightsgraphconstants.h"
#include <QTextDocument>
#include "rtlinsightspanelviewstate.h"
#include "statetransitiongraphservice.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QGraphicsEllipseItem>
#include <QGraphicsPathItem>
#include <QGraphicsPolygonItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsSceneHoverEvent>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsSimpleTextItem>
#include <QGraphicsTextItem>
#include <QHash>
#include <QHeaderView>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QStyleOptionGraphicsItem>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVariant>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>

namespace {


struct RtlInsightGraphElement {
    QString kind;
    QString primary;
    QString secondary;
    QString detail;
    QString badge;
    RtlInsightCodeLink codeLink;
    QString moduleName;
    QString workspacePath;
    QString activeTopModule;
    QString instancePath;
    quint64 documentRevision = 0;
    QString drillModuleName;
    QString drillFileName;
};

struct RtlInsightGraphEdgePresentation {
    QPointF labelCenter;
    bool hasLabelCenter = false;
    QString routeKind;
    int routeLane = 0;
    QString overlapIds;
    QString routeDecision;
};

void setGraphSelectionActionAvailability(
    RtlInsightsPanelViewState& state,
    bool jumpEnabled,
    bool focusEnabled)
{
    if (state.graphJumpAction)
        state.graphJumpAction->setEnabled(jumpEnabled);
    if (state.graphFocusAction)
        state.graphFocusAction->setEnabled(focusEnabled);
    if (state.graphTemporaryEditorAction) {
        state.graphTemporaryEditorAction->setEnabled(
            jumpEnabled);
    }
    if (state.graphInspectorJumpButton)
        state.graphInspectorJumpButton->setEnabled(jumpEnabled);
    if (state.graphInspectorFocusButton)
        state.graphInspectorFocusButton->setEnabled(focusEnabled);
}

QString graphElidedText(const QString& text, const QFont& font, int width)
{
    return QFontMetrics(font).elidedText(text, Qt::ElideRight, width);
}

QColor fsmStateFillColor(bool initialState,
                         bool terminalState,
                         bool deadState,
                         bool unreachableState,
                         bool aliasState)
{
    if (unreachableState) {
        return InsightVisualStyle::roleFillColor(
            InsightVisualRole::Unknown);
    }
    if (deadState)
        return InsightVisualStyle::theme().statusBar.errorBackground;
    if (terminalState)
        return InsightVisualStyle::theme().statusBar.successBackground;
    if (initialState) {
        return InsightVisualStyle::roleFillColor(
            InsightVisualRole::Kernel);
    }
    if (aliasState) {
        return InsightVisualStyle::roleFillColor(
            InsightVisualRole::Data);
    }
    return InsightVisualStyle::theme().graph.nodeFill;
}

QColor fsmStateStrokeColor(bool initialState,
                           bool terminalState,
                           bool deadState,
                           bool unreachableState,
                           bool aliasState)
{
    if (unreachableState) {
        return InsightVisualStyle::roleColor(
            InsightVisualRole::Unknown);
    }
    if (deadState)
        return InsightVisualStyle::theme().statusBar.errorBorder;
    if (terminalState)
        return InsightVisualStyle::theme().statusBar.successBorder;
    if (initialState) {
        return InsightVisualStyle::roleColor(
            InsightVisualRole::Kernel);
    }
    if (aliasState) {
        return InsightVisualStyle::roleColor(
            InsightVisualRole::Data);
    }
    return InsightVisualStyle::theme().graph.nodeBorder;
}

QFont readableGraphFont(const QFont& base)
{
    QFont font = base;
    static QString bundledFamily;
    if (bundledFamily.isEmpty()) {
        for (const QString& resourcePath :
             {QStringLiteral(":/fonts/resources/fonts/maple-mono/MapleMono-Regular.ttf"),
              QStringLiteral(":/fonts/resources/fonts/iosevka/Iosevka-Regular.ttf"),
              QStringLiteral(":/fonts/resources/fonts/geist-mono/GeistMono-Regular.ttf")}) {
            const int fontId = QFontDatabase::addApplicationFont(resourcePath);
            if (fontId < 0)
                continue;
            const QStringList loadedFamilies =
                QFontDatabase::applicationFontFamilies(fontId);
            if (!loadedFamilies.isEmpty()) {
                bundledFamily = loadedFamilies.first();
                break;
            }
        }
    }
    if (!bundledFamily.isEmpty())
        font.setFamily(bundledFamily);
    const QStringList families = QFontDatabase::families();
    if (bundledFamily.isEmpty()) {
        for (const QString& candidate :
             {QStringLiteral("Microsoft YaHei UI"),
              QStringLiteral("Arial"),
              QStringLiteral("Consolas"),
              QStringLiteral("Segoe UI"),
              QStringLiteral("Tahoma")}) {
            if (families.contains(candidate, Qt::CaseInsensitive)) {
                font.setFamily(candidate);
                break;
            }
        }
    }
    font.setPointSize(qMax(10, font.pointSize()));
    font.setStyleStrategy(QFont::PreferAntialias);
    return font;
}

QString graphElementTooltip(const RtlInsightGraphElement& element)
{
    QStringList lines;
    const auto appendLine = [&lines](const QString& line) {
        if (!line.trimmed().isEmpty())
            lines.append(line);
    };
    if (!element.badge.trimmed().isEmpty())
        appendLine(QStringLiteral("ID: %1").arg(element.badge));
    appendLine(element.primary);
    appendLine(element.secondary);
    appendLine(element.detail);
    if (!element.codeLink.fileDisplayName.isEmpty()
        || !element.codeLink.lineDisplayName.isEmpty()) {
        appendLine(QStringLiteral("%1:%2")
                       .arg(element.codeLink.fileDisplayName,
                            element.codeLink.lineDisplayName));
    }
    return lines.join(QLatin1Char('\n'));
}

QString wrappedFsmConditionToolTip(const QString& label,
                                   const QString& condition)
{
    QString text = QStringLiteral("%1: %2")
                       .arg(label, condition.simplified());
    constexpr int kMaximumCharacters = 640;
    constexpr int kMaximumLineLength = 88;
    if (text.size() > kMaximumCharacters)
        text = text.left(kMaximumCharacters - 3) + QStringLiteral("...");

    QStringList lines;
    while (!text.isEmpty()) {
        if (text.size() <= kMaximumLineLength) {
            lines.append(text);
            break;
        }
        int split = text.lastIndexOf(QLatin1Char(' '),
                                     kMaximumLineLength);
        if (split < kMaximumLineLength / 2)
            split = kMaximumLineLength;
        lines.append(text.left(split).trimmed());
        text = text.mid(split).trimmed();
    }
    return lines.join(QLatin1Char('\n'));
}

void applyGraphElementData(QGraphicsItem* item,
                           const RtlInsightGraphElement& element)
{
    if (!item)
        return;
    item->setData(kGraphKindRole, element.kind);
    item->setData(kGraphPrimaryRole, element.primary);
    item->setData(kGraphSecondaryRole, element.secondary);
    item->setData(kGraphFileRole, element.codeLink.fileName);
    item->setData(kGraphLineRole, element.codeLink.line);
    item->setData(kGraphColumnRole, element.codeLink.column);
    item->setData(kGraphModuleRole, element.moduleName);
    item->setData(kGraphWorkspaceRole, element.workspacePath);
    item->setData(kGraphActiveTopRole, element.activeTopModule);
    item->setData(kGraphInstancePathRole, element.instancePath);
    item->setData(
        kGraphDocumentRevisionRole,
        QVariant::fromValue<qulonglong>(
            element.documentRevision));
    item->setData(kGraphDrillModuleRole, element.drillModuleName);
    item->setData(kGraphDrillFileRole, element.drillFileName);
    item->setData(kGraphDetailRole, element.detail);
    item->setData(kGraphBadgeRole, element.badge);
    item->setToolTip(graphElementTooltip(element));
}

void applyCurrentSourceContext(
    RtlInsightGraphElement& element,
    const RtlInsightsPanelViewState& state)
{
    element.moduleName = state.currentModuleName;
    element.workspacePath =
        state.currentSourceLocation.workspacePath;
    element.activeTopModule =
        state.currentSourceLocation.activeTopModule;
    element.instancePath =
        state.currentSourceLocation.instancePath;
    element.documentRevision =
        state.graphDocumentRevision;
}

RtlInsightSourceLocation sourceLocationForElement(
    const RtlInsightGraphElement& element,
    quint64 graphGeneration)
{
    RtlInsightSourceLocation location;
    location.fileName = element.codeLink.fileName;
    location.line = element.codeLink.line;
    location.column = element.codeLink.column;
    location.moduleName = element.moduleName;
    location.symbolName = element.primary;
    location.workspacePath = element.workspacePath;
    location.activeTopModule = element.activeTopModule;
    location.instancePath = element.instancePath;
    location.elementKind = element.kind;
    location.secondarySymbolName = element.secondary;
    location.graphGeneration = graphGeneration;
    location.documentRevision =
        element.documentRevision;
    return location;
}

bool navigateGraphElement(
    RtlInsightsPanelViewState& state,
    const RtlInsightGraphElement& element)
{
    const RtlInsightSourceLocation location =
        sourceLocationForElement(
            element,
            state.graphBuildGeneration);
    if (location.fileName.isEmpty())
        return false;
    return state.sourceNavigationHandler
        && state.sourceNavigationHandler(location);
}

bool painterPathHasCurve(const QPainterPath& path)
{
    for (int i = 0; i < path.elementCount(); ++i) {
        const QPainterPath::Element element = path.elementAt(i);
        if (element.type == QPainterPath::CurveToElement
            || element.type == QPainterPath::CurveToDataElement) {
            return true;
        }
    }
    return false;
}

QFont moduleTitleFont(const QFont& base)
{
    QFont font = base;
    font.setWeight(QFont::Medium);
    return font;
}

qreal moduleHeaderHeight(const QFont& font)
{
    return 16.0 + QFontMetricsF(moduleTitleFont(font)).height()
        + QFontMetricsF(InsightVisualStyle::compactFont(font)).height();
}

class RtlInsightGraphNodeItem : public QGraphicsRectItem
{
public:
    using NavigateHandler = std::function<void(const RtlInsightGraphElement&)>;
    using SelectHandler = std::function<void(const RtlInsightGraphElement&)>;
    using HoverHandler = std::function<void(QGraphicsItem*, bool)>;

    RtlInsightGraphNodeItem(const RtlInsightGraphElement& graphElement,
                            const QRectF& rect,
                            const QColor& fill,
                            const QColor& stroke,
                            const QFont& font,
                            bool dashed = false,
                            int canonicalNodeId = -1,
                            bool showDetail = true)
        : QGraphicsRectItem(rect),
          element(graphElement)
    {
        setFlag(QGraphicsItem::ItemIsSelectable, true);
        setAcceptHoverEvents(true);
        setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
        normalBrush = QBrush(fill);
        setBrush(normalBrush);
        normalPen = QPen(stroke, 1.6);
        if (dashed)
            normalPen.setStyle(Qt::DashLine);
        hoverPen = InsightVisualStyle::hoverPen();
        setPen(normalPen);
        setBaseZValues(10.0, 40.0);
        applyGraphElementData(this, element);
        setData(kGraphNodePathClearRectRole, rect);
        setData(kGraphFsmCanonicalNodeIdRole, canonicalNodeId);

        QFont titleFont = InsightVisualStyle::titleFont(font);
        QFont detailFont = InsightVisualStyle::compactFont(font);

        titleItem = new QGraphicsSimpleTextItem(
            graphElidedText(element.primary,
                            titleFont,
                            static_cast<int>(rect.width() - 18)),
            this);
        titleItem->setAcceptedMouseButtons(Qt::NoButton);
        titleItem->setFont(titleFont);
        titleItem->setBrush(
            QBrush(InsightVisualStyle::theme().textPrimary));
        titleItem->setPos(rect.left() + 10, rect.top() + 8);

        QString detail = element.secondary;
        if (detail.isEmpty())
            detail = element.detail;
        if (showDetail) {
            detailTextItem = new QGraphicsSimpleTextItem(
                graphElidedText(detail,
                                detailFont,
                                static_cast<int>(rect.width() - 18)),
                this);
            detailTextItem->setAcceptedMouseButtons(Qt::NoButton);
            detailTextItem->setFont(detailFont);
            detailTextItem->setBrush(
                QBrush(InsightVisualStyle::theme().textSecondary));
            detailTextItem->setPos(rect.left() + 10, rect.top() + 32);
        }
    }

    void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        QPen outline = pen();
        if (isSelected()) outline = InsightVisualStyle::selectedPen();
        if (normalPen.style() == Qt::DashLine) outline.setStyle(Qt::DashLine);
        painter->setPen(outline);
        painter->setBrush(brush());
        painter->drawRoundedRect(rect(), 8, 8);
        painter->restore();
    }

    void setModulePresentation(const QString& title, const QString& detail,
                               const QFont& font)
    {
        setCursor(Qt::ArrowCursor);
        normalPen.setWidthF(1.0);
        const qreal left = rect().left() + 10.0;
        const qreal textWidth = rect().right() - left - 10.0;
        titleItem->setFont(moduleTitleFont(font));
        titleItem->setText(graphElidedText(title, titleItem->font(), int(textWidth)));
        titleItem->setPos(left, rect().top() + 7.0);
        detailTextItem->setFont(InsightVisualStyle::compactFont(font));
        detailTextItem->setText(graphElidedText(detail, detailTextItem->font(), int(textWidth)));
        detailTextItem->setPos(left, rect().top() + 9.0 + QFontMetricsF(titleItem->font()).height());
        refreshVisual();
    }

    std::function<void()> enterHandler;
    NavigateHandler navigateHandler;
    SelectHandler selectHandler;
    HoverHandler hoverHandler;

    void setBaseZValues(qreal normalZ, qreal hoverZ)
    {
        normalZValue = normalZ;
        hoverZValue = hoverZ;
        setZValue(hovered ? hoverZValue : normalZValue);
    }

    void setThemeColorResolvers(
        std::function<QColor()> fillResolver,
        std::function<QColor()> strokeResolver)
    {
        themeFillResolver = std::move(fillResolver);
        themeStrokeResolver = std::move(strokeResolver);
    }

    void refreshThemePresentation()
    {
        if (themeFillResolver)
            normalBrush.setColor(themeFillResolver());
        if (themeStrokeResolver)
            normalPen.setColor(themeStrokeResolver());
        hoverPen = InsightVisualStyle::hoverPen();
        if (titleItem) {
            titleItem->setBrush(
                QBrush(InsightVisualStyle::theme().textPrimary));
        }
        if (detailTextItem) {
            detailTextItem->setBrush(
                QBrush(InsightVisualStyle::theme().textSecondary));
        }
        refreshVisual();
    }

    void setHoveredForTest(bool value)
    {
        hovered = value;
        setData(kGraphHoverActiveRole, value);
        refreshVisual();
    }

protected:
    void hoverEnterEvent(QGraphicsSceneHoverEvent* event) override
    {
        if (hoverHandler)
            hoverHandler(this, true);
        else
            setHoveredForTest(true);
        QGraphicsRectItem::hoverEnterEvent(event);
    }

    void hoverLeaveEvent(QGraphicsSceneHoverEvent* event) override
    {
        if (hoverHandler)
            hoverHandler(this, false);
        else
            setHoveredForTest(false);
        QGraphicsRectItem::hoverLeaveEvent(event);
    }

    void mousePressEvent(QGraphicsSceneMouseEvent* event) override
    {
        setSelected(true);
        const int canonicalNodeId =
            data(kGraphFsmCanonicalNodeIdRole).toInt();
        if (scene() && canonicalNodeId >= 0) {
            for (QGraphicsItem* item : scene()->items()) {
                if (item == this)
                    continue;
                const QVariant itemCanonical =
                    item->data(kGraphFsmCanonicalNodeIdRole);
                if (itemCanonical.isValid()
                    && itemCanonical.toInt() == canonicalNodeId) {
                    item->setSelected(true);
                }
            }
        }
        refreshVisual();
        if (selectHandler)
            selectHandler(element);
        QGraphicsRectItem::mousePressEvent(event);
    }

    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* event) override
    {
        if (event && event->button() == Qt::LeftButton && enterHandler) {
            enterHandler();
            event->accept();
            return;
        }
        if (event && event->button() == Qt::LeftButton && navigateHandler
            && !element.codeLink.fileName.isEmpty()) {
            navigateHandler(element);
            event->accept();
            return;
        }
        QGraphicsRectItem::mouseDoubleClickEvent(event);
    }

    QVariant itemChange(GraphicsItemChange change,
                        const QVariant& value) override
    {
        const QVariant result = QGraphicsRectItem::itemChange(change, value);
        if (change == QGraphicsItem::ItemSelectedHasChanged)
            refreshVisual();
        return result;
    }

private:
    void refreshVisual()
    {
        setBrush(normalBrush);
        setZValue(hovered ? hoverZValue : normalZValue);
        if (isSelected()) {
            setPen(InsightVisualStyle::selectedPen());
        } else if (hovered) {
            setPen(hoverPen);
        } else {
            setPen(normalPen);
        }
        if (normalPen.style() == Qt::DashLine) {
            QPen outline = pen();
            outline.setStyle(Qt::DashLine);
            setPen(outline);
        }
    }

    RtlInsightGraphElement element;
    QBrush normalBrush;
    QPen normalPen;
    QPen hoverPen;
    QGraphicsSimpleTextItem* titleItem = nullptr;
    QGraphicsSimpleTextItem* detailTextItem = nullptr;
    std::function<QColor()> themeFillResolver;
    std::function<QColor()> themeStrokeResolver;
    qreal normalZValue = 10.0;
    qreal hoverZValue = 40.0;
    bool hovered = false;
};

class RtlInsightGraphEdgeItem : public QGraphicsPathItem
{
public:
    using NavigateHandler = std::function<void(const RtlInsightGraphElement&)>;
    using SelectHandler = std::function<void(const RtlInsightGraphElement&)>;
    using HoverHandler = std::function<void(QGraphicsItem*, bool)>;

    RtlInsightGraphEdgeItem(const RtlInsightGraphElement& graphElement,
                            const QPainterPath& path,
                            const QPointF& arrowTip,
                            qreal arrowAngle,
                            const QString& label,
                            const QFont& font,
                            const QColor& color,
                            qreal labelOffset = 0.0,
                            bool labelBold = false,
                            bool labelBackgroundVisible = true,
                            const QColor& labelColor = QColor(),
                            const RtlInsightGraphEdgePresentation& presentation =
                                RtlInsightGraphEdgePresentation())
        : QGraphicsPathItem(path),
          element(graphElement)
    {
        setFlag(QGraphicsItem::ItemIsSelectable, true);
        setAcceptHoverEvents(true);
        setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
        normalPen = QPen(color, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        hoverPen = InsightVisualStyle::hoverPen(2.3);
        normalColor = color;
        setPen(normalPen);
        setZValue(2);
        applyGraphElementData(this, element);
        setData(kGraphEdgeLabelRole, label);
        setData(kGraphEdgeLabelBoldRole, labelBold);
        setData(kGraphEdgeLabelBackgroundRole, labelBackgroundVisible);
        setData(kGraphEdgeHasCurveRole, painterPathHasCurve(path));
        setData(kGraphEdgeArrowAngleRole, arrowAngle);
        const QColor resolvedLabelColor =
            labelColor.isValid() ? labelColor
                                 : InsightVisualStyle::theme().textSecondary;
        normalLabelColor = resolvedLabelColor;
        setData(kGraphEdgeLabelColorRole, resolvedLabelColor.name());
        setData(kGraphEdgeRouteKindRole, presentation.routeKind);
        setData(kGraphEdgeRouteLaneRole, presentation.routeLane);
        setData(kGraphEdgeHitPriorityRole, 200);
        setData(kGraphEdgeBridgeRole, QStringLiteral("none"));
        setData(kGraphEdgeOverlapRole, presentation.overlapIds);
        setData(kGraphEdgePathLengthRole, path.length());
        setData(kGraphEdgeRouteDecisionRole, presentation.routeDecision);
        if (presentation.hasLabelCenter) {
            setData(kGraphEdgeLabelXRole, presentation.labelCenter.x());
            setData(kGraphEdgeLabelYRole, presentation.labelCenter.y());
        }

        constexpr qreal arrowSize = 10.0;
        const QPointF p1 = arrowTip
            - QPointF(std::cos(arrowAngle - kPi / 6.0) * arrowSize,
                      std::sin(arrowAngle - kPi / 6.0) * arrowSize);
        const QPointF p2 = arrowTip
            - QPointF(std::cos(arrowAngle + kPi / 6.0) * arrowSize,
                      std::sin(arrowAngle + kPi / 6.0) * arrowSize);
        QPolygonF arrow;
        arrow << arrowTip << p1 << p2;
        arrowItem = new QGraphicsPolygonItem(arrow, this);
        arrowItem->setAcceptedMouseButtons(Qt::NoButton);
        arrowItem->setPen(QPen(color, 1.0));
        arrowItem->setBrush(QBrush(color));

        if (!label.isEmpty()) {
            QFont labelFont = font;
            labelFont.setPixelSize(kFsmConditionFontPixels);
            labelFont.setWeight(labelBold ? QFont::DemiBold : QFont::Normal);
            auto* labelItem = new QGraphicsTextItem(label, this);
            labelTextItem = labelItem;
            labelItem->setAcceptedMouseButtons(Qt::NoButton);
            labelItem->setFont(labelFont);
            labelItem->document()->setDocumentMargin(2.0);
            const qreal labelTextWidth = qBound<qreal>(
                28.0,
                QFontMetrics(labelFont).horizontalAdvance(label) + 6.0,
                220.0);
            labelItem->setTextWidth(labelTextWidth);
            labelItem->setDefaultTextColor(resolvedLabelColor);
            labelItem->setToolTip(toolTip());
            const QRectF pathBounds = path.boundingRect();
            const QRectF labelBounds = labelItem->boundingRect();
            if (labelBackgroundVisible) {
                labelBackgroundItem = new QGraphicsRectItem(
                    labelBounds.adjusted(-4.0, -2.0, 4.0, 2.0),
                    labelItem);
                labelBackgroundItem->setAcceptedMouseButtons(Qt::NoButton);
                labelBackgroundItem->setPen(Qt::NoPen);
                QColor labelFill = InsightVisualStyle::theme().canvasBackground;
                labelFill.setAlpha(226);
                labelBackgroundItem->setBrush(labelFill);
                labelBackgroundItem->setFlag(QGraphicsItem::ItemStacksBehindParent);
                labelBackgroundItem->setZValue(-1);
            }
            const QPointF labelCenter = presentation.hasLabelCenter
                ? presentation.labelCenter
                : QPointF(pathBounds.center().x(),
                          pathBounds.center().y() + labelOffset);
            labelItem->setPos(labelCenter.x() - labelBounds.width() / 2.0,
                              labelCenter.y() - labelBounds.height() / 2.0);
            labelHitRect =
                labelBounds.translated(labelItem->pos())
                    .adjusted(-8.0, -6.0, 8.0, 6.0);
            setData(kGraphEdgeLabelRectRole, labelHitRect);
            setData(kGraphEdgeLabelXRole, labelCenter.x());
            setData(kGraphEdgeLabelYRole, labelCenter.y());
        }
    }

    NavigateHandler navigateHandler;
    SelectHandler selectHandler;
    HoverHandler hoverHandler;

    void setHoveredForTest(bool value)
    {
        hovered = value;
        setData(kGraphHoverActiveRole, value);
        setZValue(hovered ? 30.0 : 2.0);
        refreshPen();
    }

    void setLinkedToolTip(const QString& text)
    {
        setToolTip(text);
        if (labelTextItem)
            labelTextItem->setToolTip(text);
    }

    void setThemeColorResolvers(
        std::function<QColor()> colorResolver,
        std::function<QColor()> labelColorResolver)
    {
        themeColorResolver = std::move(colorResolver);
        themeLabelColorResolver =
            std::move(labelColorResolver);
    }

    void refreshThemePresentation()
    {
        if (themeColorResolver)
            normalColor = themeColorResolver();
        normalPen.setColor(normalColor);
        hoverPen = InsightVisualStyle::hoverPen(2.3);
        if (themeLabelColorResolver)
            normalLabelColor = themeLabelColorResolver();
        if (labelBackgroundItem) {
            QColor fill =
                InsightVisualStyle::theme().canvasBackground;
            fill.setAlpha(226);
            labelBackgroundItem->setBrush(fill);
        }
        refreshPen();
    }

    QPainterPath shape() const override
    {
        const auto path = QGraphicsPathItem::shape();
        if (labelHitRect.isNull()) return path;
        QPainterPath label;
        label.addRoundedRect(labelHitRect, 5.0, 5.0);
        return path.united(label);
    }

protected:
    void paint(QPainter* painter,
               const QStyleOptionGraphicsItem* option,
               QWidget* widget = nullptr) override
    {
        QStyleOptionGraphicsItem cleanOption(*option);
        cleanOption.state &= ~QStyle::State_Selected;
        QGraphicsPathItem::paint(painter, &cleanOption, widget);
    }

    void hoverEnterEvent(QGraphicsSceneHoverEvent* event) override
    {
        if (hoverHandler)
            hoverHandler(this, true);
        else
            setHoveredForTest(true);
        QGraphicsPathItem::hoverEnterEvent(event);
    }

    void hoverLeaveEvent(QGraphicsSceneHoverEvent* event) override
    {
        if (hoverHandler)
            hoverHandler(this, false);
        else
            setHoveredForTest(false);
        QGraphicsPathItem::hoverLeaveEvent(event);
    }

    void mousePressEvent(QGraphicsSceneMouseEvent* event) override
    {
        setSelected(true);
        refreshPen();
        if (selectHandler)
            selectHandler(element);
        QGraphicsPathItem::mousePressEvent(event);
    }

    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* event) override
    {
        if (event && event->button() == Qt::LeftButton && navigateHandler
            && !element.codeLink.fileName.isEmpty()) {
            navigateHandler(element);
            event->accept();
            return;
        }
        QGraphicsPathItem::mouseDoubleClickEvent(event);
    }

    QVariant itemChange(GraphicsItemChange change,
                        const QVariant& value) override
    {
        const QVariant result = QGraphicsPathItem::itemChange(change, value);
        if (change == QGraphicsItem::ItemSelectedHasChanged)
            refreshPen();
        return result;
    }

private:
    void refreshPen()
    {
        QColor activeColor = normalColor;
        QColor activeLabelColor = normalLabelColor;
        if (isSelected()) {
            const QPen selected = InsightVisualStyle::selectedPen(2.5);
            setPen(selected);
            activeColor = selected.color();
            activeLabelColor = activeColor;
        } else if (hovered) {
            setPen(hoverPen);
            activeColor = hoverPen.color();
            activeLabelColor = activeColor;
        } else {
            setPen(normalPen);
        }
        if (arrowItem) {
            arrowItem->setPen(QPen(activeColor, 1.0));
            arrowItem->setBrush(QBrush(activeColor));
        }
        if (labelTextItem)
            labelTextItem->setDefaultTextColor(activeLabelColor);
    }

    RtlInsightGraphElement element;
    QPen normalPen;
    QPen hoverPen;
    QColor normalColor;
    QColor normalLabelColor;
    QGraphicsPolygonItem* arrowItem = nullptr;
    QGraphicsTextItem* labelTextItem = nullptr;
    QGraphicsRectItem* labelBackgroundItem = nullptr;
    std::function<QColor()> themeColorResolver;
    std::function<QColor()> themeLabelColorResolver;
    QRectF labelHitRect;
    bool hovered = false;
};

void setGraphItemHoverVisual(QGraphicsItem* item, bool hovered)
{
    if (auto* node = dynamic_cast<RtlInsightGraphNodeItem*>(item)) {
        node->setHoveredForTest(hovered);
    } else if (auto* edge = dynamic_cast<RtlInsightGraphEdgeItem*>(item)) {
        edge->setHoveredForTest(hovered);
    }
}

void applyFsmGraphHover(QGraphicsScene* scene,
                        QGraphicsItem* sourceItem,
                        bool hovered)
{
    if (!scene)
        return;

    const QList<QGraphicsItem*> items = scene->items();
    for (QGraphicsItem* item : items)
        setGraphItemHoverVisual(item, false);
    if (!hovered || !sourceItem)
        return;

    if (dynamic_cast<RtlInsightGraphEdgeItem*>(sourceItem)) {
        setGraphItemHoverVisual(sourceItem, true);
        return;
    }

    const auto* sourceNode =
        dynamic_cast<RtlInsightGraphNodeItem*>(sourceItem);
    if (!sourceNode)
        return;
    const int canonicalNodeId =
        sourceNode->data(kGraphFsmCanonicalNodeIdRole).toInt();
    if (canonicalNodeId < 0) {
        setGraphItemHoverVisual(sourceItem, true);
        return;
    }

    QHash<int, int> canonicalByNodeId;
    for (QGraphicsItem* item : items) {
        if (!dynamic_cast<RtlInsightGraphNodeItem*>(item))
            continue;
        canonicalByNodeId.insert(item->data(kGraphFsmNodeIdRole).toInt(),
                                 item->data(kGraphFsmCanonicalNodeIdRole).toInt());
        if (item->data(kGraphFsmCanonicalNodeIdRole).toInt()
            == canonicalNodeId) {
            setGraphItemHoverVisual(item, true);
        }
    }
    for (QGraphicsItem* item : items) {
        if (!dynamic_cast<RtlInsightGraphEdgeItem*>(item))
            continue;
        const int fromCanonical = canonicalByNodeId.value(
            item->data(kGraphEdgeFromNodeIdRole).toInt(), -1);
        const int toCanonical = canonicalByNodeId.value(
            item->data(kGraphEdgeToNodeIdRole).toInt(), -1);
        if (fromCanonical == canonicalNodeId
            || toCanonical == canonicalNodeId) {
            setGraphItemHoverVisual(item, true);
        }
    }
}

QPainterPath fsmLayoutEdgePath(const FsmLayoutEdge& edge)
{
    QPainterPath path;
    if (edge.points.isEmpty())
        return path;
    path.moveTo(edge.points.first());
    if (edge.selfLoop && edge.points.size() >= 4) {
        path.cubicTo(edge.points.at(1), edge.points.at(2), edge.points.at(3));
        return path;
    }
    if (edge.curved && edge.points.size() == 7) {
        path.cubicTo(edge.points.at(1),
                     edge.points.at(2),
                     edge.points.at(3));
        path.cubicTo(edge.points.at(4),
                     edge.points.at(5),
                     edge.points.at(6));
        return path;
    }
    if (edge.curved && edge.points.size() == 4) {
        path.cubicTo(edge.points.at(1),
                     edge.points.at(2),
                     edge.points.at(3));
        return path;
    }
    if (edge.curved && edge.points.size() >= 3) {
        path.quadTo(edge.points.at(1), edge.points.at(2));
        return path;
    }
    if (edge.points.size() <= 2) {
        for (int i = 1; i < edge.points.size(); ++i)
            path.lineTo(edge.points.at(i));
        return path;
    }
    constexpr qreal cornerRadius = 12.0;
    for (int i = 1; i < edge.points.size() - 1; ++i) {
        const QPointF previous = edge.points.at(i - 1);
        const QPointF corner = edge.points.at(i);
        const QPointF next = edge.points.at(i + 1);
        const QLineF inLine(corner, previous);
        const QLineF outLine(corner, next);
        const qreal inRadius = qMin(cornerRadius, inLine.length() / 2.0);
        const qreal outRadius = qMin(cornerRadius, outLine.length() / 2.0);
        const QPointF before =
            inLine.pointAt(inLine.length() > 0.1
                               ? inRadius / inLine.length()
                               : 0.0);
        const QPointF after =
            outLine.pointAt(outLine.length() > 0.1
                                ? outRadius / outLine.length()
                                : 0.0);
        path.lineTo(before);
        path.quadTo(corner, after);
    }
    path.lineTo(edge.points.last());
    return path;
}

QSet<QString> deadFsmStateNames(const FsmGraph& graph)
{
    QSet<QString> names;
    for (const FsmStateRow& row : graph.stateRows) {
        if (row.deadEndState)
            names.insert(row.stateDisplayName);
    }
    return names;
}

QGraphicsItem* graphItemByData(QGraphicsScene* scene,
                               const QString& kind,
                               const QString& primary,
                               const QString& secondary)
{
    if (!scene)
        return nullptr;
    for (QGraphicsItem* item : scene->items()) {
        if (item->data(kGraphKindRole).toString() != kind)
            continue;
        if (item->data(kGraphPrimaryRole).toString() != primary)
            continue;
        if (!secondary.isEmpty()
            && item->data(kGraphSecondaryRole).toString() != secondary) {
            continue;
        }
        return item;
    }
    return nullptr;
}

struct GraphElementIdentity {
    QString kind;
    QString primary;
    QString secondary;
    QString instancePath;
};

struct GraphRefreshPresentation {
    bool preserve = false;
    QTransform transform;
    QPointF center;
    int horizontalScroll = 0;
    int verticalScroll = 0;
    QList<GraphElementIdentity> selected;
    QList<GraphElementIdentity> hovered;
};

GraphElementIdentity graphElementIdentity(const QGraphicsItem* item)
{
    GraphElementIdentity identity;
    if (!item)
        return identity;
    identity.kind = item->data(kGraphKindRole).toString();
    identity.primary = item->data(kGraphPrimaryRole).toString();
    identity.secondary = item->data(kGraphSecondaryRole).toString();
    if (identity.kind == QStringLiteral("module"))
        identity.instancePath = item->data(kGraphInstancePathRole).toString();
    return identity;
}

GraphRefreshPresentation captureGraphRefreshPresentation(
    const RtlInsightsPanelViewState& state,
    const QString& nextMode)
{
    GraphRefreshPresentation presentation;
    if (!state.insightsGraphScene || !state.insightsGraphView
        || state.currentGraphMode != nextMode
        || state.insightsGraphScene->items().isEmpty()) {
        return presentation;
    }

    presentation.preserve = true;
    presentation.transform = state.insightsGraphView->transform();
    presentation.center = state.insightsGraphView->mapToScene(
        state.insightsGraphView->viewport()->rect().center());
    presentation.horizontalScroll =
        state.insightsGraphView->horizontalScrollBar()->value();
    presentation.verticalScroll =
        state.insightsGraphView->verticalScrollBar()->value();
    for (QGraphicsItem* item : state.insightsGraphScene->items()) {
        const GraphElementIdentity identity = graphElementIdentity(item);
        if (identity.kind.isEmpty())
            continue;
        if (item->isSelected())
            presentation.selected.append(identity);
        if (item->data(kGraphHoverActiveRole).toBool())
            presentation.hovered.append(identity);
    }
    return presentation;
}

QGraphicsItem* graphItemByIdentity(
    QGraphicsScene* scene,
    const GraphElementIdentity& identity)
{
    if (!scene)
        return nullptr;
    for (QGraphicsItem* item : scene->items()) {
        if (item->data(kGraphKindRole).toString() == identity.kind
            && item->data(kGraphPrimaryRole).toString() == identity.primary
            && item->data(kGraphSecondaryRole).toString() == identity.secondary
            && (identity.instancePath.isEmpty()
                || item->data(kGraphInstancePathRole).toString() == identity.instancePath)) {
            return item;
        }
    }
    return nullptr;
}

void restoreGraphRefreshPresentation(
    RtlInsightsPanelViewState& state,
    const GraphRefreshPresentation& presentation)
{
    if (!presentation.preserve
        || !state.insightsGraphScene
        || !state.insightsGraphView) {
        return;
    }

    state.insightsGraphView->setTransform(presentation.transform);
    state.insightsGraphView->centerOn(presentation.center);
    state.insightsGraphView->horizontalScrollBar()->setValue(
        presentation.horizontalScroll);
    state.insightsGraphView->verticalScrollBar()->setValue(
        presentation.verticalScroll);

    QList<QGraphicsItem*> selectedItems;
    for (const GraphElementIdentity& identity : presentation.selected) {
        if (QGraphicsItem* item =
                graphItemByIdentity(state.insightsGraphScene, identity)) {
            selectedItems.append(item);
        }
    }
    if (!selectedItems.isEmpty()) {
        state.insightsGraphScene->clearSelection();
        for (QGraphicsItem* item : selectedItems)
            item->setSelected(true);
    }
    for (const GraphElementIdentity& identity : presentation.hovered) {
        setGraphItemHoverVisual(
            graphItemByIdentity(state.insightsGraphScene, identity), true);
    }
}

QString normalizedInsightSourcePath(const QString& path)
{
    if (path.trimmed().isEmpty())
        return {};
    return QDir::cleanPath(
        QDir::fromNativeSeparators(
            QFileInfo(path).absoluteFilePath()));
}

bool sameInsightSourcePath(
    const QString& first,
    const QString& second)
{
    return QString::compare(
               normalizedInsightSourcePath(first),
               normalizedInsightSourcePath(second),
               Qt::CaseInsensitive)
        == 0;
}

RtlInsightSourceLocation sourceLocationForItem(
    const QGraphicsItem* item,
    quint64 graphGeneration)
{
    RtlInsightSourceLocation location;
    if (!item)
        return location;
    location.fileName =
        item->data(kGraphFileRole).toString();
    location.line =
        item->data(kGraphLineRole).toInt();
    location.column =
        item->data(kGraphColumnRole).toInt();
    location.moduleName =
        item->data(kGraphModuleRole).toString();
    location.symbolName =
        item->data(kGraphPrimaryRole).toString();
    location.workspacePath =
        item->data(kGraphWorkspaceRole).toString();
    location.activeTopModule =
        item->data(kGraphActiveTopRole).toString();
    location.instancePath =
        item->data(kGraphInstancePathRole).toString();
    location.documentRevision =
        item->data(kGraphDocumentRevisionRole)
            .toULongLong();
    location.elementKind =
        item->data(kGraphKindRole).toString();
    location.secondarySymbolName =
        item->data(kGraphSecondaryRole).toString();
    location.graphGeneration = graphGeneration;
    return location;
}

bool edgeLabelContainsScenePoint(const QGraphicsItem* item,
                                 const QPointF& scenePoint)
{
    if (!dynamic_cast<const RtlInsightGraphEdgeItem*>(item))
        return false;
    const QRectF labelRect =
        item->data(kGraphEdgeLabelRectRole).toRectF();
    return !labelRect.isNull()
        && labelRect.contains(item->mapFromScene(scenePoint));
}

QGraphicsItem* graphItemAtScenePoint(QGraphicsScene* scene,
                                     const QPointF& scenePoint)
{
    if (!scene)
        return nullptr;

    struct Candidate {
        QGraphicsItem* item = nullptr;
        int priority = -1;
        qreal z = 0.0;
    };

    Candidate best;
    for (QGraphicsItem* item : scene->items()) {
        if (!item)
            continue;
        const QString kind = item->data(kGraphKindRole).toString();
        const bool isEdge = dynamic_cast<RtlInsightGraphEdgeItem*>(item);
        const bool isNode = dynamic_cast<RtlInsightGraphNodeItem*>(item);
        if (!isEdge && !isNode)
            continue;
        const QPointF localPoint = item->mapFromScene(scenePoint);
        if (!item->shape().contains(localPoint))
            continue;

        int priority = isNode ? 100 : 200;
        if (isEdge && edgeLabelContainsScenePoint(item, scenePoint))
            priority = 300;
        if (kind == QStringLiteral("transition"))
            priority += 20;

        if (!best.item
            || priority > best.priority
            || (priority == best.priority && item->zValue() > best.z)) {
            best = Candidate{item, priority, item->zValue()};
        }
    }
    return best.item;
}

bool isGraphShapeItem(const QGraphicsItem* item)
{
    return dynamic_cast<const RtlInsightGraphNodeItem*>(item)
        || dynamic_cast<const RtlInsightGraphEdgeItem*>(item);
}

bool isGraphNodeShapeItem(const QGraphicsItem* item)
{
    return dynamic_cast<const RtlInsightGraphNodeItem*>(item);
}

QColor graphItemFillColor(const QGraphicsItem* item)
{
    if (const auto* rect = dynamic_cast<const QGraphicsRectItem*>(item))
        return rect->brush().color();
    if (const auto* ellipse = dynamic_cast<const QGraphicsEllipseItem*>(item))
        return ellipse->brush().color();
    return InsightVisualStyle::theme().canvasBackground;
}

QColor graphItemPenColor(const QGraphicsItem* item)
{
    if (const auto* rect = dynamic_cast<const QGraphicsRectItem*>(item))
        return rect->pen().color();
    if (const auto* ellipse = dynamic_cast<const QGraphicsEllipseItem*>(item))
        return ellipse->pen().color();
    if (const auto* path = dynamic_cast<const QGraphicsPathItem*>(item))
        return path->pen().color();
    return QColor();
}

bool colorsTooSimilar(const QColor& lhs, const QColor& rhs)
{
    if (!lhs.isValid() || !rhs.isValid())
        return false;
    return std::abs(lhs.red() - rhs.red()) < 8
        && std::abs(lhs.green() - rhs.green()) < 8
        && std::abs(lhs.blue() - rhs.blue()) < 8;
}

bool graphItemReadable(const QGraphicsItem* item)
{
    const QColor fill = graphItemFillColor(item);
    if (fill.isValid() && fill.alpha() == 0)
        return false;
    const QColor pen = graphItemPenColor(item);
    if (pen.isValid() && pen.alpha() == 0)
        return false;
    for (const QGraphicsItem* child : item->childItems()) {
        QColor textColor;
        if (const auto* simpleText =
                dynamic_cast<const QGraphicsSimpleTextItem*>(child)) {
            textColor = simpleText->brush().color();
        } else if (const auto* text =
                       dynamic_cast<const QGraphicsTextItem*>(child)) {
            textColor = text->defaultTextColor();
        } else {
            continue;
        }
        if (!textColor.isValid() || textColor.alpha() == 0
            || colorsTooSimilar(textColor, fill)) {
            return false;
        }
    }
    return true;
}

QString fsmTransitionConditionId(int transitionIndex)
{
    return QStringLiteral("C%1").arg(transitionIndex);
}

} // namespace

RtlInsightsGraphSceneMapper::RtlInsightsGraphSceneMapper(
    RtlInsightsPanelViewState& viewState,
    RtlInsightsGraphController& graphController)
    : state(viewState),
      controller(graphController)
{
}

QGraphicsItem*
RtlInsightsGraphSceneMapper::itemAtScenePoint(
    const QPointF& scenePoint) const
{
    return graphItemAtScenePoint(
        state.insightsGraphScene,
        scenePoint);
}
void RtlInsightsGraphSceneMapper::renderFsmGraphLayoutScene(
    const FsmGraph& graph,
    const QString& title,
    const QString& mode)
{
    controller.showGraphSurface();
    if (!state.insightsGraphScene || !state.insightsGraphView)
        return;
    const GraphRefreshPresentation presentation =
        captureGraphRefreshPresentation(state, mode);
    controller.configureToolbarForMode(mode);
    clearDetails();
    state.insightsGraphScene->clear();
    state.insightsGraphView->resetView();
    state.lastGraphFitRect = QRectF();

    const InsightTheme theme = InsightVisualStyle::theme();
    const QFont font = readableGraphFont(state.insightsGraphView->font());
    QFont titleMeasureFont = InsightVisualStyle::titleFont(font);

    FsmLayoutOptions options;
    options.direction = FsmLayoutDirection::TopDown;
    options.minNodeWidth = 2 * options.nodeHorizontalPadding
        + QFontMetrics(titleMeasureFont).horizontalAdvance(QStringLiteral("initial"));
    if (state.insightsGraphView->viewport()->width() < 28 * state.insightsGraphView->fontMetrics().height()) {
        options.nodeSpacing = 36;
        options.labelEdgeDistance = 16;
    }
    options.textWidth = [titleMeasureFont](const QString& text) {
        return static_cast<qreal>(
            QFontMetrics(titleMeasureFont).horizontalAdvance(text));
    };
    const FsmGraphLayout layout = layoutFsmGraph(graph, options);
    if (layout.nodes.isEmpty()) {
        controller.renderUnavailable(title,
                               QStringLiteral("No FSM states are available."));
        return;
    }

    QSet<int> aliasCanonicalIds;
    QHash<int, int> canonicalByNodeId;
    for (const FsmLayoutNode& node : layout.nodes) {
        if (node.alias)
            aliasCanonicalIds.insert(node.canonicalNodeId);
        canonicalByNodeId.insert(node.nodeId, node.canonicalNodeId);
    }
    QHash<int, int> outgoingCount;
    QHash<int, QSet<int>> outgoingNodes;
    for (const FsmLayoutEdge& edge : layout.edges) {
        const int fromCanonical =
            canonicalByNodeId.value(edge.fromNodeId, edge.fromNodeId);
        const int toCanonical =
            canonicalByNodeId.value(edge.toNodeId, edge.toNodeId);
        ++outgoingCount[fromCanonical];
        outgoingNodes[fromCanonical].insert(toCanonical);
    }
    QSet<int> initialCanonicalIds;
    state.initialStateCenter = layout.nodes.constFirst().rect.center();
    for (const FsmLayoutNode& node : layout.nodes) {
        if (node.initialState) {
            if (initialCanonicalIds.isEmpty()) state.initialStateCenter = node.rect.center();
            initialCanonicalIds.insert(node.canonicalNodeId);
        }
    }
    QSet<int> reachableCanonicalIds = initialCanonicalIds;
    QList<int> reachabilityQueue = initialCanonicalIds.values();
    while (!reachabilityQueue.isEmpty()) {
        const int current = reachabilityQueue.takeFirst();
        for (int next : outgoingNodes.value(current)) {
            if (reachableCanonicalIds.contains(next))
                continue;
            reachableCanonicalIds.insert(next);
            reachabilityQueue.append(next);
        }
    }
    const auto navigate = [this](const RtlInsightGraphElement& element) {
        if (!navigateGraphElement(state, element)
            && state.statusMessageHandler) {
            state.statusMessageHandler(QStringLiteral("RTL graph jump failed"),
                                  4000);
        }
    };
    const auto select = [this](const RtlInsightGraphElement& element) {
        renderGenericInspector(
            element.primary,
            {QStringLiteral("Kind=%1").arg(element.kind),
             element.badge.isEmpty()
                 ? QString()
                 : QStringLiteral("ID=%1").arg(element.badge),
             element.secondary.isEmpty()
                 ? QString()
                 : QStringLiteral("To=%1").arg(element.secondary),
             QStringLiteral("%1=%2")
                 .arg(element.kind == QStringLiteral("transition")
                          ? QStringLiteral("Condition")
                          : QStringLiteral("Detail"),
                      element.detail),
             QStringLiteral("Location=%1:%2")
                 .arg(element.codeLink.fileDisplayName,
                      element.codeLink.lineDisplayName)});
        if (state.statusMessageHandler)
            state.statusMessageHandler(QStringLiteral("%1: %2")
                                     .arg(element.kind, element.primary),
                                 1200);
    };
    const auto hover = [scene = state.insightsGraphScene](QGraphicsItem* item,
                                                    bool hovered) {
        applyFsmGraphHover(scene, item, hovered);
    };

    for (const FsmLayoutEdge& edge : layout.edges) {
        const QPainterPath path = fsmLayoutEdgePath(edge);
        if (path.isEmpty())
            continue;
        RtlInsightGraphElement element;
        element.kind = QStringLiteral("transition");
        element.primary = edge.fromState;
        element.secondary = edge.toState;
        element.detail = edge.condition;
        element.badge = fsmTransitionConditionId(edge.transitionIndex);
        element.codeLink = edge.codeLink;
        applyCurrentSourceContext(element, state);

        RtlInsightGraphEdgePresentation presentation;
        presentation.hasLabelCenter = true;
        presentation.labelCenter = edge.labelAnchor;
        presentation.routeKind = edge.selfLoop
            ? QStringLiteral("self-loop")
            : QStringLiteral("sugiyama");
        presentation.routeLane = edge.layoutFromRank;
        presentation.routeDecision = edge.reversedForLayout
            ? QStringLiteral("dfs-back-edge-reversed")
            : QStringLiteral("dag-edge");

        auto* item = new RtlInsightGraphEdgeItem(
            element,
            path,
            edge.arrowTip,
            edge.arrowAngle,
            edge.label,
            font,
            theme.graph.edge,
            0.0,
            false,
            true,
            theme.textPrimary,
            presentation);
        item->setThemeColorResolvers(
            []() {
                return InsightVisualStyle::theme().graph.edge;
            },
            []() {
                return InsightVisualStyle::theme().textPrimary;
            });
        item->navigateHandler = navigate;
        item->selectHandler = select;
        item->hoverHandler = hover;
        item->setLinkedToolTip(
            wrappedFsmConditionToolTip(element.badge, edge.condition));
        item->setData(kGraphFsmNodeIdRole, edge.transitionIndex);
        item->setData(kGraphEdgeFromNodeIdRole, edge.fromNodeId);
        item->setData(kGraphEdgeToNodeIdRole, edge.toNodeId);
        state.insightsGraphScene->addItem(item);
    }

    for (const FsmLayoutNode& node : layout.nodes) {
        const bool initialState = node.initialState;
        const bool terminalState = !node.implicitState
            && outgoingCount.value(node.canonicalNodeId) == 0;
        const bool deadState = node.deadEndState;
        const bool unreachableState = !initialCanonicalIds.isEmpty()
            && !reachableCanonicalIds.contains(node.canonicalNodeId);
        const bool aliasState =
            aliasCanonicalIds.contains(node.canonicalNodeId);
        RtlInsightGraphElement element;
        element.kind = QStringLiteral("state");
        element.primary = node.displayName;
        QStringList semanticStates;
        if (initialState)
            semanticStates.append(QStringLiteral("initial"));
        if (terminalState)
            semanticStates.append(QStringLiteral("terminal"));
        if (deadState)
            semanticStates.append(QStringLiteral("dead"));
        if (unreachableState)
            semanticStates.append(QStringLiteral("unreachable"));
        if (node.alias)
            semanticStates.append(QStringLiteral("alias"));
        if (node.implicitState)
            semanticStates.append(QStringLiteral("implicit"));
        element.secondary = semanticStates.isEmpty()
            ? graph.stateRegisterDisplayName
            : semanticStates.join(QStringLiteral(" · "));
        element.detail = node.detail;
        element.badge = semanticStates.join(QLatin1Char('/'));
        element.codeLink = node.codeLink;
        applyCurrentSourceContext(element, state);

        const QColor fill = fsmStateFillColor(initialState,
                                              terminalState,
                                              deadState,
                                              unreachableState,
                                              aliasState);
        const QColor stroke = fsmStateStrokeColor(initialState,
                                                  terminalState,
                                                  deadState,
                                                  unreachableState,
                                                  aliasState);
        auto* item = new RtlInsightGraphNodeItem(element,
                                                node.rect,
                                                fill,
                                                stroke,
                                                font,
                                                node.alias || node.implicitState
                                                    || unreachableState,
                                                node.canonicalNodeId,
                                                node.showDetail);
        item->setThemeColorResolvers(
            [initialState,
             terminalState,
             deadState,
             unreachableState,
             aliasState]() {
                return fsmStateFillColor(
                    initialState,
                    terminalState,
                    deadState,
                    unreachableState,
                    aliasState);
            },
            [initialState,
             terminalState,
             deadState,
             unreachableState,
             aliasState]() {
                return fsmStateStrokeColor(
                    initialState,
                    terminalState,
                    deadState,
                    unreachableState,
                    aliasState);
            });
        item->setData(kGraphFsmNodeIdRole, node.nodeId);
        item->setData(kGraphFsmCanonicalNodeIdRole, node.canonicalNodeId);
        item->navigateHandler = navigate;
        item->selectHandler = select;
        item->hoverHandler = hover;
        state.insightsGraphScene->addItem(item);
    }

    state.insightsGraphScene->setSceneRect(layout.sceneBounds);
    state.lastGraphFitRect = layout.sceneBounds;
    controller.fitInitialView();
    populateFsmTransitionsTable(graph);
    applySearchHighlight();
    restoreGraphRefreshPresentation(state, presentation);
}

void RtlInsightsGraphSceneMapper::renderStateTransitionGraphScene(
    const StateTransitionGraphReport& report)
{
    controller.showGraphSurface();
    if (!state.insightsGraphScene || !state.insightsGraphView)
        return;

    if (!report.found) {
        controller.renderUnavailable(
            report.groupDisplayName.isEmpty()
                ? QStringLiteral("State Transition Graph")
                : report.groupDisplayName,
            report.notFoundReasonDisplayName);
        return;
    }
    if (state.stateTransitionSignalCombo) {
        QSignalBlocker blocker(state.stateTransitionSignalCombo);
        state.stateTransitionSignalCombo->clear();
        state.stateTransitionSignalCombo->addItem(report.selectedSignalDisplayName);
    }
    if (state.stateTransitionCurrentCombo) {
        QSignalBlocker blocker(state.stateTransitionCurrentCombo);
        state.stateTransitionCurrentCombo->clear();
        state.stateTransitionCurrentCombo->addItem(
            report.graph.stateRegisterDisplayName);
    }
    if (state.stateTransitionNextCombo) {
        QSignalBlocker blocker(state.stateTransitionNextCombo);
        state.stateTransitionNextCombo->clear();
        state.stateTransitionNextCombo->addItem(
            report.graph.nextStateSignalDisplayName);
    }

    renderFsmGraphLayoutScene(
        report.graph,
        report.groupDisplayName.isEmpty()
            ? QStringLiteral("State Transition Graph")
            : report.groupDisplayName,
        QStringLiteral("state-transition"));
}

void RtlInsightsGraphSceneMapper::renderFsmGraphScene(
    const FsmGraphReport& report,
    const QString& title)
{
    controller.showGraphSurface();
    if (!state.insightsGraphScene || !state.insightsGraphView)
        return;

    if (!report.found || report.graphs.isEmpty()) {
        controller.renderUnavailable(
            title.isEmpty() ? QStringLiteral("FSM Graph") : title,
            report.notFoundReasonDisplayName.isEmpty()
                ? QStringLiteral("No FSM graph")
                : report.notFoundReasonDisplayName);
        return;
    }

    if (!report.graphs.isEmpty()) {
        const FsmGraph& firstGraph = report.graphs.first();
        if (state.stateTransitionSignalCombo) {
            QSignalBlocker blocker(state.stateTransitionSignalCombo);
            state.stateTransitionSignalCombo->clear();
            state.stateTransitionSignalCombo->addItem(
                firstGraph.nextStateSignalDisplayName);
        }
        if (state.stateTransitionCurrentCombo) {
            QSignalBlocker blocker(state.stateTransitionCurrentCombo);
            state.stateTransitionCurrentCombo->clear();
            state.stateTransitionCurrentCombo->addItem(
                firstGraph.stateRegisterDisplayName);
        }
        if (state.stateTransitionNextCombo) {
            QSignalBlocker blocker(state.stateTransitionNextCombo);
            state.stateTransitionNextCombo->clear();
            state.stateTransitionNextCombo->addItem(
                firstGraph.nextStateSignalDisplayName);
        }
        renderFsmGraphLayoutScene(
            firstGraph,
            title.isEmpty() ? QStringLiteral("FSM Graph") : title,
            QStringLiteral("fsm"));
    }
}


void RtlInsightsGraphSceneMapper::applySearchHighlight()
{
    if (!state.insightsGraphScene)
        return;

    const QString needle = state.graphSearchText.trimmed();
    const bool active = !needle.isEmpty();
    int firstMatchCount = 0;
    QPointF firstMatchCenter;
    for (QGraphicsItem* item : state.insightsGraphScene->items()) {
        if (!item->isVisible()) continue;
        if (!dynamic_cast<RtlInsightGraphNodeItem*>(item)
            && !dynamic_cast<RtlInsightGraphEdgeItem*>(item)) {
            continue;
        }
        const QString haystack =
            QStringList{item->data(kGraphKindRole).toString(),
                        item->data(kGraphPrimaryRole).toString(),
                        item->data(kGraphSecondaryRole).toString(),
                        item->data(kGraphDetailRole).toString(),
                        item->data(kGraphBadgeRole).toString()}
                .join(QLatin1Char(' '));
        const bool match =
            active && haystack.contains(needle, Qt::CaseInsensitive);
        item->setSelected(match);
        if (match) {
            ++firstMatchCount;
            if (firstMatchCount == 1)
                firstMatchCenter = item->sceneBoundingRect().center();
        }
    }
    if (firstMatchCount > 0
        && state.insightsGraphView) {
        state.insightsGraphView->centerOnPoint(
            firstMatchCenter);
    }
    if (state.statusMessageHandler && active) {
        state.statusMessageHandler(
            QStringLiteral("%1 graph match(es)")
                .arg(firstMatchCount),
            1200);
    }
}
void RtlInsightsGraphSceneMapper::clearDetails()
{
    if (state.graphInspector)
        state.graphInspector->clear();
    if (state.graphTable) {
        state.graphTable->clear();
        state.graphTable->setRowCount(0);
        state.graphTable->setColumnCount(0);
    }
    setGraphSelectionActionAvailability(
        state, false, false);
    if (state.graphInspectorRevealButton)
        state.graphInspectorRevealButton->setEnabled(false);
}

void RtlInsightsGraphSceneMapper::renderGenericInspector(
    const QString& title,
    const QStringList& rows)
{
    if (!state.graphInspector)
        return;
    state.graphInspector->clear();
    auto* titleItem = new QTreeWidgetItem(state.graphInspector);
    titleItem->setText(0, QStringLiteral("Selected"));
    titleItem->setText(1, title);
    QFont font = titleItem->font(0);
    font.setBold(true);
    titleItem->setFont(0, font);
    titleItem->setFont(1, font);
    for (const QString& row : rows) {
        const int split = row.indexOf(QLatin1Char('='));
        auto* item = new QTreeWidgetItem(state.graphInspector);
        item->setText(0, split > 0 ? row.left(split) : row);
        item->setText(1, split > 0 ? row.mid(split + 1) : QString());
    }
    setGraphSelectionActionAvailability(
        state, true, true);
}


void RtlInsightsGraphSceneMapper::populateFsmTransitionsTable(
    const FsmGraph& graph)
{
    if (!state.graphTable)
        return;
    state.graphTable->clear();
    state.graphTable->setColumnCount(7);
    state.graphTable->setHorizontalHeaderLabels({QStringLiteral("ID"),
                                           QStringLiteral("From"),
                                           QStringLiteral("To"),
                                           QStringLiteral("Condition"),
                                           QStringLiteral("Type"),
                                           QStringLiteral("Source"),
                                           QStringLiteral("Notes")});
    const QSet<QString> deadStates = deadFsmStateNames(graph);
    state.graphTable->setRowCount(graph.transitionRows.size());
    for (int row = 0; row < graph.transitionRows.size(); ++row) {
        const FsmTransitionRow& transition = graph.transitionRows.at(row);
        const bool deadSelfLoop =
            transition.fromStateDisplayName == transition.toStateDisplayName
            && deadStates.contains(transition.fromStateDisplayName);
        const QStringList values{
            fsmTransitionConditionId(row),
            transition.fromStateDisplayName,
            transition.toStateDisplayName,
            transition.conditionDisplayName,
            transition.assignmentTargetDisplayName,
            transition.sourceLineDisplayName,
            deadSelfLoop ? QStringLiteral("dead/end state") : QString()
        };
        for (int column = 0; column < values.size(); ++column) {
            auto* item = new QTableWidgetItem(values.at(column));
            item->setData(kGraphTablePrimaryRole,
                          transition.fromStateDisplayName);
            item->setData(kGraphTableSecondaryRole,
                          transition.toStateDisplayName);
            item->setData(kGraphTableKindRole, QStringLiteral("transition"));
            state.graphTable->setItem(row, column, item);
        }
    }
    state.graphTable->resizeColumnsToContents();
    state.graphTable->horizontalHeader()->setStretchLastSection(true);
}





bool RtlInsightsGraphSceneMapper::navigateItem(QGraphicsItem* item)
{
    if (!item)
        return false;
    const RtlInsightSourceLocation location =
        sourceLocationForItem(
            item,
            state.graphBuildGeneration);
    if (location.fileName.isEmpty())
        return false;
    const bool navigated =
        state.sourceNavigationHandler
        && state.sourceNavigationHandler(location);
    if (!navigated) {
        if (state.statusMessageHandler)
            state.statusMessageHandler(QStringLiteral("RTL graph jump failed"),
                                  4000);
        return false;
    }
    return true;
}

bool RtlInsightsGraphSceneMapper::selectSourceLocation(
    const RtlInsightSourceLocation& location,
    bool centerGraph)
{
    if (!state.insightsGraphScene
        || state.currentGraphMode.isEmpty()) {
        return false;
    }
    if (location.graphGeneration != 0
        && location.graphGeneration
               != state.graphBuildGeneration) {
        return false;
    }

    QGraphicsItem* bestItem = nullptr;
    int bestScore = -1;
    for (QGraphicsItem* item :
         state.insightsGraphScene->items()) {
        if (!item
            || item->data(kGraphKindRole)
                   .toString()
                   .isEmpty()) {
            continue;
        }

        const RtlInsightSourceLocation candidate =
            sourceLocationForItem(
                item,
                state.graphBuildGeneration);
        if (!location.elementKind.isEmpty()
            && candidate.elementKind
                   != location.elementKind) {
            continue;
        }
        if (!location.fileName.isEmpty()
            && !sameInsightSourcePath(
                candidate.fileName,
                location.fileName)) {
            continue;
        }
        if (!location.instancePath.isEmpty()
            && !candidate.instancePath.isEmpty()
            && candidate.instancePath
                   != location.instancePath) {
            continue;
        }
        if (!location.moduleName.isEmpty()
            && !candidate.moduleName.isEmpty()
            && candidate.moduleName
                   != location.moduleName) {
            continue;
        }

        const bool lineMatch =
            location.line > 0
            && candidate.line == location.line;
        const bool primaryMatch =
            !location.symbolName.isEmpty()
            && candidate.symbolName
                   == location.symbolName;
        const bool secondaryMatch =
            !location.symbolName.isEmpty()
            && candidate.secondarySymbolName
                   == location.symbolName;
        if (!lineMatch
            && !primaryMatch
            && !secondaryMatch) {
            continue;
        }

        int score = 0;
        if (lineMatch)
            score += 1000;
        if (location.column > 0
            && candidate.column == location.column) {
            score += 80;
        }
        if (primaryMatch)
            score += 400;
        if (secondaryMatch)
            score += 250;
        if (!location.moduleName.isEmpty()
            && candidate.moduleName
                   == location.moduleName) {
            score += 180;
        }
        if (!location.instancePath.isEmpty()
            && candidate.instancePath
                   == location.instancePath) {
            score += 300;
        }
        if (dynamic_cast<RtlInsightGraphNodeItem*>(item))
            score += 20;
        if (score <= bestScore)
            continue;
        bestScore = score;
        bestItem = item;
    }

    if (!bestItem)
        return false;
    if (!selectItemForInspector(bestItem))
        return false;
    if (centerGraph && state.insightsGraphView) {
        state.insightsGraphView->centerOnRect(
            bestItem->sceneBoundingRect());
    }
    return true;
}

bool RtlInsightsGraphSceneMapper::navigateSelectedItem()
{
    if (!state.insightsGraphScene)
        return false;
    const QList<QGraphicsItem*> selected = state.insightsGraphScene->selectedItems();
    if (selected.isEmpty())
        return false;
    return navigateItem(selected.first());
}

RtlInsightSourceLocation
RtlInsightsGraphSceneMapper::selectedSourceLocation() const
{
    if (!state.insightsGraphScene)
        return {};
    const QList<QGraphicsItem*> selected =
        state.insightsGraphScene->selectedItems();
    if (selected.isEmpty())
        return {};
    return sourceLocationForItem(
        selected.first(),
        state.graphBuildGeneration);
}








int RtlInsightsGraphSceneMapper::nodeItemCountForTest() const
{
    if (!state.insightsGraphScene)
        return 0;
    int count = 0;
    for (QGraphicsItem* item : state.insightsGraphScene->items()) {
        if (dynamic_cast<RtlInsightGraphNodeItem*>(item))
            ++count;
    }
    return count;
}

int RtlInsightsGraphSceneMapper::edgeItemCountForTest() const
{
    if (!state.insightsGraphScene)
        return 0;
    int count = 0;
    for (QGraphicsItem* item : state.insightsGraphScene->items()) {
        if (dynamic_cast<RtlInsightGraphEdgeItem*>(item))
            ++count;
    }
    return count;
}

QStringList RtlInsightsGraphSceneMapper::textItemsForTest() const
{
    QStringList texts;
    if (!state.insightsGraphScene)
        return texts;
    for (QGraphicsItem* item : state.insightsGraphScene->items()) {
        if (auto* simpleText = dynamic_cast<QGraphicsSimpleTextItem*>(item)) {
            texts.append(simpleText->text());
        } else if (auto* text = dynamic_cast<QGraphicsTextItem*>(item)) {
            texts.append(text->toPlainText());
        }
    }
    return texts;
}

QStringList RtlInsightsGraphSceneMapper::elementSummariesForTest() const
{
    QStringList summaries;
    if (!state.insightsGraphScene)
        return summaries;
    for (QGraphicsItem* item : state.insightsGraphScene->items()) {
        if (!dynamic_cast<RtlInsightGraphNodeItem*>(item)
            && !dynamic_cast<RtlInsightGraphEdgeItem*>(item)) {
            continue;
        }
        const QRectF rect = item->sceneBoundingRect();
        summaries.append(
            QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8")
                .arg(item->data(kGraphKindRole).toString(),
                     item->data(kGraphPrimaryRole).toString(),
                     item->data(kGraphSecondaryRole).toString(),
                     item->data(kGraphDetailRole).toString(),
                     QString::number(qRound(rect.center().x())),
                     QString::number(qRound(rect.center().y())),
                     QString::number(qRound(rect.width())),
                     QString::number(qRound(rect.height()))));
    }
    summaries.sort(Qt::CaseInsensitive);
    return summaries;
}

QStringList RtlInsightsGraphSceneMapper::elementVisualSummariesForTest() const
{
    QStringList summaries;
    if (!state.insightsGraphScene)
        return summaries;
    auto penStyleName = [](Qt::PenStyle style) {
        switch (style) {
        case Qt::NoPen:
            return QStringLiteral("none");
        case Qt::DashLine:
            return QStringLiteral("dash");
        case Qt::DotLine:
            return QStringLiteral("dot");
        default:
            return QStringLiteral("solid");
        }
    };
    for (QGraphicsItem* item : state.insightsGraphScene->items()) {
        if (!isGraphShapeItem(item))
            continue;
        QColor fill = graphItemFillColor(item);
        QColor stroke = graphItemPenColor(item);
        Qt::PenStyle style = Qt::SolidLine;
        if (const auto* rect = dynamic_cast<const QGraphicsRectItem*>(item))
            style = rect->pen().style();
        else if (const auto* ellipse =
                     dynamic_cast<const QGraphicsEllipseItem*>(item))
            style = ellipse->pen().style();
        else if (const auto* path =
                     dynamic_cast<const QGraphicsPathItem*>(item))
            style = path->pen().style();
        summaries.append(
            QStringLiteral("%1|%2|%3|%4|%5|%6|%7")
                .arg(item->data(kGraphKindRole).toString(),
                     item->data(kGraphPrimaryRole).toString(),
                     item->data(kGraphSecondaryRole).toString(),
                     item->data(kGraphDetailRole).toString(),
                     fill.isValid() ? fill.name() : QString(),
                     stroke.isValid() ? stroke.name() : QString(),
                     penStyleName(style)));
    }
    summaries.sort(Qt::CaseInsensitive);
    return summaries;
}

QStringList RtlInsightsGraphSceneMapper::hoveredElementSummariesForTest() const
{
    QStringList summaries;
    if (!state.insightsGraphScene)
        return summaries;
    for (QGraphicsItem* item : state.insightsGraphScene->items()) {
        if (!isGraphShapeItem(item)
            || !item->data(kGraphHoverActiveRole).toBool()) {
            continue;
        }
        summaries.append(
            QStringLiteral("%1|%2|%3")
                .arg(item->data(kGraphKindRole).toString(),
                     item->data(kGraphPrimaryRole).toString(),
                     item->data(kGraphSecondaryRole).toString()));
    }
    summaries.sort(Qt::CaseInsensitive);
    return summaries;
}

QString RtlInsightsGraphSceneMapper::itemToolTipForTest(
    const QString& elementKind,
    const QString& primaryText,
    const QString& secondaryText) const
{
    QGraphicsItem* item = graphItemByData(state.insightsGraphScene,
                                          elementKind,
                                          primaryText,
                                          secondaryText);
    return item ? item->toolTip() : QString();
}

QRectF RtlInsightsGraphSceneMapper::lastFitRectForTest() const
{
    return state.lastGraphFitRect;
}

int RtlInsightsGraphSceneMapper::selectedItemCountForTest() const
{
    if (!state.insightsGraphScene)
        return 0;
    int count = 0;
    for (QGraphicsItem* item : state.insightsGraphScene->items()) {
        if ((dynamic_cast<RtlInsightGraphNodeItem*>(item)
             || dynamic_cast<RtlInsightGraphEdgeItem*>(item))
            && item->isSelected()) {
            ++count;
        }
    }
    return count;
}

QStringList RtlInsightsGraphSceneMapper::
    selectedElementSummariesForTest() const
{
    QStringList summaries;
    if (!state.insightsGraphScene)
        return summaries;
    for (QGraphicsItem* item :
         state.insightsGraphScene->selectedItems()) {
        if (!item
            || item->data(kGraphKindRole)
                   .toString()
                   .isEmpty()) {
            continue;
        }
        summaries.append(
            QStringLiteral("%1|%2|%3")
                .arg(
                    item->data(kGraphKindRole)
                        .toString(),
                    item->data(kGraphPrimaryRole)
                        .toString(),
                    item->data(kGraphSecondaryRole)
                        .toString()));
    }
    summaries.sort(Qt::CaseInsensitive);
    return summaries;
}

void RtlInsightsGraphSceneMapper::refreshThemePresentation()
{
    if (!state.insightsGraphScene)
        return;

    const InsightTheme theme = InsightVisualStyle::theme();
    for (QGraphicsItem* item : state.insightsGraphScene->items()) {
        if (auto* node =
                dynamic_cast<RtlInsightGraphNodeItem*>(item)) {
            node->refreshThemePresentation();
            continue;
        }
        if (auto* edge =
                dynamic_cast<RtlInsightGraphEdgeItem*>(item)) {
            edge->refreshThemePresentation();
            continue;
        }

        const int visualRole =
            item->data(kGraphThemeVisualRole).toInt();
        QColor color;
        switch (visualRole) {
        case kGraphThemeTextPrimary:
            color = theme.textPrimary;
            break;
        case kGraphThemeTextSecondary:
            color = theme.textSecondary;
            break;
        case kGraphThemeWarning:
            color = theme.warning;
            break;
        case kGraphThemePanel:
            if (auto* panel =
                    dynamic_cast<QGraphicsRectItem*>(item)) {
                panel->setPen(
                    InsightVisualStyle::panelBorderPen());
                panel->setBrush(
                    InsightVisualStyle::panelBrush());
            }
            continue;
        default:
            continue;
        }

        if (auto* simpleText =
                dynamic_cast<QGraphicsSimpleTextItem*>(item)) {
            simpleText->setBrush(QBrush(color));
        } else if (auto* text =
                       dynamic_cast<QGraphicsTextItem*>(item)) {
            text->setDefaultTextColor(color);
        }
    }

    state.insightsGraphScene->update();
    if (state.insightsGraphView->viewport())
        state.insightsGraphView->viewport()->update();
}

QStringList RtlInsightsGraphSceneMapper::inspectorRowsForTest() const
{
    QStringList rows;
    if (!state.graphInspector)
        return rows;
    for (int i = 0; i < state.graphInspector->topLevelItemCount(); ++i) {
        const QTreeWidgetItem* item = state.graphInspector->topLevelItem(i);
        if (!item)
            continue;
        rows.append(QStringLiteral("%1=%2")
                        .arg(item->text(0), item->text(1)));
    }
    return rows;
}

QStringList RtlInsightsGraphSceneMapper::tableRowsForTest() const
{
    QStringList rows;
    if (!state.graphTable)
        return rows;
    for (int row = 0; row < state.graphTable->rowCount(); ++row) {
        QStringList cells;
        for (int column = 0; column < state.graphTable->columnCount(); ++column) {
            const QTableWidgetItem* item = state.graphTable->item(row, column);
            cells.append(item ? item->text() : QString());
        }
        rows.append(cells.join(QLatin1Char('|')));
    }
    return rows;
}

bool RtlInsightsGraphSceneMapper::itemsReadableForTest() const
{
    if (!state.insightsGraphScene)
        return true;
    for (QGraphicsItem* item : state.insightsGraphScene->items()) {
        if (!isGraphShapeItem(item))
            continue;
        if (!graphItemReadable(item))
            return false;
    }
    return true;
}

bool RtlInsightsGraphSceneMapper::nestedNodeStackingReadableForTest() const
{
    if (!state.insightsGraphScene)
        return true;
    QList<QGraphicsItem*> nodes;
    for (QGraphicsItem* item : state.insightsGraphScene->items()) {
        if (isGraphNodeShapeItem(item))
            nodes.append(item);
    }
    for (QGraphicsItem* outer : std::as_const(nodes)) {
        const QRectF outerRect = outer->sceneBoundingRect();
        for (QGraphicsItem* inner : std::as_const(nodes)) {
            if (outer == inner)
                continue;
            const QRectF innerRect = inner->sceneBoundingRect();
            if (outerRect.width() <= innerRect.width() + 8.0
                || outerRect.height() <= innerRect.height() + 8.0) {
                continue;
            }
            if (!outerRect.adjusted(4.0, 4.0, -4.0, -4.0)
                     .contains(innerRect.center())) {
                continue;
            }
            if (outer->zValue() >= inner->zValue())
                return false;
        }
    }
    return true;
}

bool RtlInsightsGraphSceneMapper::setItemHoveredForTest(
    const QString& elementKind,
    const QString& primaryText,
    const QString& secondaryText,
    bool hovered)
{
    QGraphicsItem* item = graphItemByData(state.insightsGraphScene,
                                          elementKind,
                                          primaryText,
                                          secondaryText);
    if (!item)
        return false;
    if (!isGraphShapeItem(item))
        return false;
    applyFsmGraphHover(state.insightsGraphScene, item, hovered);
    return true;
}

bool RtlInsightsGraphSceneMapper::selectItemForTest(
    const QString& elementKind,
    const QString& primaryText,
    const QString& secondaryText)
{
    QGraphicsItem* item = graphItemByData(state.insightsGraphScene,
                                          elementKind,
                                          primaryText,
                                          secondaryText);
    if (!item)
        return false;
    if (state.insightsGraphScene)
        state.insightsGraphScene->clearSelection();
    item->setSelected(true);
    if (dynamic_cast<RtlInsightGraphNodeItem*>(item)) {
        const QVariant canonicalData =
            item->data(kGraphFsmCanonicalNodeIdRole);
        if (canonicalData.isValid() && state.insightsGraphScene) {
            const int canonicalNodeId = canonicalData.toInt();
            for (QGraphicsItem* candidate : state.insightsGraphScene->items()) {
                const QVariant candidateCanonicalData =
                    candidate->data(kGraphFsmCanonicalNodeIdRole);
                if (dynamic_cast<RtlInsightGraphNodeItem*>(candidate)
                    && candidateCanonicalData.isValid()
                    && candidateCanonicalData.toInt() == canonicalNodeId) {
                    candidate->setSelected(true);
                }
            }
        }
    }
    QStringList rows{
        QStringLiteral("Kind=%1").arg(item->data(kGraphKindRole).toString())};
    const QString badge = item->data(kGraphBadgeRole).toString();
    if (!badge.isEmpty())
        rows.append(QStringLiteral("ID=%1").arg(badge));
    rows.append(QStringLiteral("To=%1")
                    .arg(item->data(kGraphSecondaryRole).toString()));
    const QString detailLabel =
        item->data(kGraphKindRole).toString() == QStringLiteral("transition")
            ? QStringLiteral("Condition")
            : QStringLiteral("Detail");
    rows.append(QStringLiteral("%1=%2")
                    .arg(detailLabel,
                         item->data(kGraphDetailRole).toString()));
    rows.append(QStringLiteral("Location=%1:%2")
                    .arg(item->data(kGraphFileRole).toString(),
                         item->data(kGraphLineRole).toString()));
    renderGenericInspector(primaryText, rows);
    return true;
}

bool RtlInsightsGraphSceneMapper::selectItemForInspector(QGraphicsItem* item)
{
    if (!item || !state.insightsGraphScene)
        return false;
    state.insightsGraphScene->clearSelection();
    item->setSelected(true);
    const QString kind = item->data(kGraphKindRole).toString();
    const QString primary = item->data(kGraphPrimaryRole).toString();
    QStringList rows{QStringLiteral("Kind=%1").arg(kind)};
    const QString badge = item->data(kGraphBadgeRole).toString();
    if (!badge.isEmpty())
        rows.append(QStringLiteral("ID=%1").arg(badge));
    rows.append(QStringLiteral("To=%1")
                    .arg(item->data(kGraphSecondaryRole).toString()));
    const QString detailLabel =
        kind == QStringLiteral("transition")
            ? QStringLiteral("Condition")
            : QStringLiteral("Detail");
    rows.append(QStringLiteral("%1=%2")
                    .arg(detailLabel,
                         item->data(kGraphDetailRole).toString()));
    rows.append(QStringLiteral("Location=%1:%2")
                    .arg(item->data(kGraphFileRole).toString(),
                         item->data(kGraphLineRole).toString()));
    renderGenericInspector(primary, rows);
    if (state.statusMessageHandler)
        state.statusMessageHandler(QStringLiteral("%1: %2").arg(kind, primary),
                             1200);
    return true;
}

bool RtlInsightsGraphSceneMapper::selectItemAtScenePoint(
    const QPointF& scenePoint)
{
    return selectItemForInspector(
        graphItemAtScenePoint(state.insightsGraphScene, scenePoint));
}

bool RtlInsightsGraphSceneMapper::selectTableRowForTest(
    const QString& primaryText,
    const QString& secondaryText)
{
    if (!state.graphTable)
        return false;
    for (int row = 0; row < state.graphTable->rowCount(); ++row) {
        const QTableWidgetItem* item = state.graphTable->item(row, 0);
        if (!item)
            continue;
        if (item->data(kGraphTablePrimaryRole).toString() != primaryText)
            continue;
        if (!secondaryText.isEmpty()
            && item->data(kGraphTableSecondaryRole).toString()
                   != secondaryText) {
            continue;
        }
        state.graphTable->selectRow(row);
        return true;
    }
    return false;
}

bool RtlInsightsGraphSceneMapper::triggerNavigationForTest(
    const QString& elementKind,
    const QString& primaryText,
    const QString& secondaryText)
{
    QGraphicsItem* item = graphItemByData(state.insightsGraphScene,
                                          elementKind,
                                          primaryText,
                                          secondaryText);
    if (!item)
        return false;
    item->setSelected(true);
    return navigateItem(item);
}
