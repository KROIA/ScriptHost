#pragma once
#include "ScriptHost_base.h"
#include <QObject>
#include <QPointer>
#include <QSet>

class QWidget;

namespace ScriptHost
{

struct Anchor;

// Tells when anchors may have moved, so that their user calls
// Anchor::place() again - without polling.
//
//   auto* watcher = new ScriptHost::AnchorWatcher(window, this);
//   watcher->watch(anchor);
//   connect(watcher, &ScriptHost::AnchorWatcher::changed, this, [this]() { reposition(); });
//
// What it watches: the moves, resizes, shows and hides of a widget and its
// ancestors up to `root` (not `root` itself: anchors are placed in its
// coordinates), their deletion, and - for items and text - the paints of the
// widget and of a scroll area's viewport: a scroll, a sort, a layout change,
// a new value, typing all repaint them.
//
// Event filters are removed when the watcher goes. GUI thread only.
class SCRIPT_HOST_WIDGETS_API AnchorWatcher : public QObject
{
    Q_OBJECT
public:
    explicit AnchorWatcher(QWidget* root, QObject* parent = nullptr);
    ~AnchorWatcher() override;

    QWidget* root() const { return m_root; }

    // The widget and its ancestors up to root.
    void watch(QWidget* widget);
    // The widget's paints.
    void watchPaints(QWidget* widget);
    // What the anchor needs: its widget; for a ref other than at / rect, also
    // the paints of the widget and of a scroll area's viewport.
    void watch(const Anchor& anchor);
    // Watches nothing any more.
    void clear();

signals:
    // `widget`, a watched widget, moved, was resized, shown or hidden: sent
    // at once. nullptr: a watched widget painted or was deleted; sent later,
    // once for all of them since the last.
    void changed(QWidget* widget);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void queueChanged();

    QPointer<QWidget> m_root;
    QSet<QObject*>    m_watched;            // widgets and their ancestors
    QSet<QObject*>    m_painted;            // widgets and viewports whose paints count
    bool              m_queued = false;
};

} // namespace ScriptHost
