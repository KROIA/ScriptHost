#include "Anchor.h"
#include "ItemGeometry.h"
#include <QAbstractItemView>
#include <QAbstractProxyModel>
#include <QAbstractScrollArea>
#include <QJsonValue>
#include <QList>
#include <optional>

namespace ScriptHost
{

namespace
{

bool fail(QString* error, const QString& message)
{
    if (error)
        *error = message;
    return false;
}

bool numbers(const QJsonObject& object, std::initializer_list<const char*> keys)
{
    for (const char* key : keys) {
        if (!object.value(QLatin1String(key)).isDouble())
            return false;
    }
    return true;
}

// The index in the model under every proxy model.
QModelIndex toSource(QModelIndex index)
{
    while (const auto* proxy = qobject_cast<const QAbstractProxyModel*>(index.model()))
        index = proxy->mapToSource(index);
    return index;
}

// `source` (an index of the model under the proxies) in `model`, through the
// proxy models between them; invalid when filtered out or `model` is not
// over the source's model.
QModelIndex fromSource(const QAbstractItemModel* model, const QModelIndex& source)
{
    QList<const QAbstractProxyModel*> proxies;
    while (model && model != source.model()) {
        const auto* proxy = qobject_cast<const QAbstractProxyModel*>(model);
        if (!proxy)
            return QModelIndex();
        proxies.prepend(proxy);
        model = proxy->sourceModel();
    }
    if (!model)
        return QModelIndex();
    QModelIndex index = source;
    for (const QAbstractProxyModel* proxy : proxies)
        index = proxy->mapFromSource(index);
    return index;
}

} // namespace

Anchor::Anchor(QWidget* widget, const QJsonObject& ref)
    : widget(widget)
    , ref(ref)
{
}

bool Anchor::setFromJson(const QJsonObject& json, QString* error)
{
    QJsonObject r = json;
    r.remove(QStringLiteral("widget"));
    const QJsonValue clipValue = r.take(QStringLiteral("clip"));
    if (!clipValue.isUndefined() && !clipValue.isBool())
        return fail(error, QStringLiteral("clip: expected true or false"));
    const QJsonValue followValue = r.take(QStringLiteral("follow"));
    const QString followName = followValue.toString();
    if (!followValue.isUndefined() && followName != QLatin1String("position") && followName != QLatin1String("item"))
        return fail(error, QStringLiteral("follow: expected \"position\" or \"item\""));
    if (r.contains(QStringLiteral("at")) && !numbers(r.value(QStringLiteral("at")).toObject(), {"x", "y"}))
        return fail(error, QStringLiteral("at: expected {x, y} numbers"));
    if (r.contains(QStringLiteral("rect"))) {
        const QJsonObject rect = r.value(QStringLiteral("rect")).toObject();
        if (!numbers(rect, {"x", "y", "width", "height"}) || rect.value(QStringLiteral("width")).toDouble() <= 0
            || rect.value(QStringLiteral("height")).toDouble() <= 0)
            return fail(error, QStringLiteral("rect: expected {x, y, width, height} numbers, width and height above 0"));
    }
    if (r.contains(QStringLiteral("text")) && !numbers(r.value(QStringLiteral("text")).toObject(), {"from", "to"}))
        return fail(error, QStringLiteral("text: expected {from, to} numbers"));

    ref = r;
    clip = clipValue.toBool(true);
    follow = followName == QLatin1String("item") ? Follow::Item : Follow::Position;
    pinned = QPersistentModelIndex();
    isPinned = false;
    return true;
}

QJsonObject Anchor::toJson() const
{
    QJsonObject json = ref;
    if (!clip)
        json.insert(QStringLiteral("clip"), false);
    if (follow == Follow::Item)
        json.insert(QStringLiteral("follow"), QStringLiteral("item"));
    return json;
}

AnchorPlace Anchor::place(const QWidget* root)
{
    AnchorPlace result;
    QWidget* w = widget;
    if (!w) {
        result.state = AnchorPlace::State::Gone;
        return result;
    }
    if (!root || (w != root && !root->isAncestorOf(w)) || !w->isVisibleTo(root))
        return result;

    // A scroll area's items live in its viewport; the parts the style draws
    // (its scroll bars) and points in its own coordinates do not.
    QWidget* area = w;
    auto* scrollArea = qobject_cast<QAbstractScrollArea*>(w);
    if (scrollArea && !ref.isEmpty() && !ref.contains(QStringLiteral("part")) && !ref.contains(QStringLiteral("at"))
        && !ref.contains(QStringLiteral("rect")))
        area = scrollArea->viewport();

    std::optional<QRect> local;     // in w's coordinates
    auto* view = qobject_cast<QAbstractItemView*>(w);
    if (ref.isEmpty()) {
        local = w->rect();
    } else if (ref.contains(QStringLiteral("text"))) {
        const QJsonObject range = ref.value(QStringLiteral("text")).toObject();
        const QList<QRect> lines = ItemGeometry::hasTextPositions(w)
            ? ItemGeometry::textRects(w, range.value(QStringLiteral("from")).toInt(),
                                      range.value(QStringLiteral("to")).toInt())
            : QList<QRect>();
        // ponytail: one rect over the range's lines; a rect per line if callers need it.
        for (const QRect& line : lines)
            local = local ? *local | line : line;
    } else if (ref.contains(QStringLiteral("at"))) {
        const QJsonObject at = ref.value(QStringLiteral("at")).toObject();
        local = QRect(qRound(at.value(QStringLiteral("x")).toDouble()), qRound(at.value(QStringLiteral("y")).toDouble()),
                      1, 1);
    } else if (ref.contains(QStringLiteral("rect"))) {
        const QJsonObject r = ref.value(QStringLiteral("rect")).toObject();
        const QRect rect(qRound(r.value(QStringLiteral("x")).toDouble()), qRound(r.value(QStringLiteral("y")).toDouble()),
                         qRound(r.value(QStringLiteral("width")).toDouble()),
                         qRound(r.value(QStringLiteral("height")).toDouble()));
        if (rect.isValid())
            local = rect;
    } else if (follow == Follow::Item && view && (isPinned || ItemGeometry::modelIndex(view, ref).isValid())) {
        // The item, once pinned, wherever it is now. Not there yet: the
        // branch below finds nothing, and the next place() tries again.
        if (!isPinned) {
            pinned = toSource(ItemGeometry::modelIndex(view, ref));
            isPinned = true;
        }
        if (!pinned.isValid()) {
            result.state = AnchorPlace::State::Gone;
            return result;
        }
        const QModelIndex index = fromSource(view->model(), pinned);
        const QRect rect = index.isValid() ? view->visualRect(index) : QRect();
        if (!rect.isEmpty())
            local = rect.translated(view->viewport()->mapTo(view, QPoint()));
    } else {
        local = ItemGeometry::itemRect(w, ref);
    }
    if (!local)
        return result;

    const QRect inArea = local->translated(area->mapFrom(w, QPoint()));
    if (ItemGeometry::visiblePart(area, inArea).isEmpty())
        return result;
    const QPoint offset = area->mapTo(root, QPoint());
    result.state = AnchorPlace::State::Shown;
    result.rect = inArea.translated(offset);
    result.clip = ItemGeometry::visiblePart(area, area->rect()).translated(offset);
    return result;
}

} // namespace ScriptHost
