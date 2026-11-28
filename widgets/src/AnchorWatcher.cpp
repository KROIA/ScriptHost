#include "AnchorWatcher.h"
#include "Anchor.h"
#include <QAbstractScrollArea>
#include <QEvent>
#include <QMetaObject>
#include <QWidget>

namespace ScriptHost
{

AnchorWatcher::AnchorWatcher(QWidget* root, QObject* parent)
    : QObject(parent)
    , m_root(root)
{
}

AnchorWatcher::~AnchorWatcher()
{
    clear();
}

void AnchorWatcher::watch(QWidget* widget)
{
    for (QWidget* w = widget; w && w != m_root; w = w->parentWidget()) {
        if (m_watched.contains(w))
            break;
        m_watched.insert(w);
        w->installEventFilter(this);
        connect(w, &QObject::destroyed, this, [this, w]() {
            m_watched.remove(w);
            m_painted.remove(w);
            // Later: its parent may be going too.
            queueChanged();
        });
    }
}

void AnchorWatcher::watchPaints(QWidget* widget)
{
    if (!widget || m_painted.contains(widget))
        return;
    m_painted.insert(widget);
    widget->installEventFilter(this);
    if (!m_watched.contains(widget))
        connect(widget, &QObject::destroyed, this, [this, widget]() { m_painted.remove(widget); });
}

void AnchorWatcher::watch(const Anchor& anchor)
{
    QWidget* widget = anchor.widget;
    if (!widget)
        return;
    watch(widget);
    if (anchor.ref.isEmpty() || anchor.ref.contains(QStringLiteral("at")) || anchor.ref.contains(QStringLiteral("rect")))
        return;
    watchPaints(widget);
    if (auto* scrollArea = qobject_cast<QAbstractScrollArea*>(widget))
        watchPaints(scrollArea->viewport());
}

void AnchorWatcher::clear()
{
    for (QObject* watched : std::as_const(m_watched)) {
        watched->removeEventFilter(this);
        disconnect(watched, &QObject::destroyed, this, nullptr);
    }
    for (QObject* painted : std::as_const(m_painted)) {
        painted->removeEventFilter(this);
        disconnect(painted, &QObject::destroyed, this, nullptr);
    }
    m_watched.clear();
    m_painted.clear();
}

bool AnchorWatcher::eventFilter(QObject* watched, QEvent* event)
{
    switch (event->type()) {
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::Show:
    case QEvent::Hide:
        if (m_watched.contains(watched))
            emit changed(static_cast<QWidget*>(watched));
        break;
    case QEvent::Paint:
        // Resolved after the paint, once for all paints until then.
        if (m_painted.contains(watched))
            queueChanged();
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

void AnchorWatcher::queueChanged()
{
    if (m_queued)
        return;
    m_queued = true;
    QMetaObject::invokeMethod(this, [this]() {
        m_queued = false;
        emit changed(nullptr);
    }, Qt::QueuedConnection);
}

} // namespace ScriptHost
