#pragma once
#include "ScriptHost_base.h"
#include <QJsonObject>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QWidget>

namespace ScriptHost
{

// Where an anchor is now, in the coordinates of the root place() was given.
struct SCRIPT_HOST_WIDGETS_API AnchorPlace
{
    enum class State
    {
        Shown,      // rect and clip are set
        Hidden,     // not to be seen now: out of view, collapsed, filtered out,
                    // the widget or an ancestor hidden, no such item (yet)
        Gone        // for good: the widget was deleted, or the pinned item removed
    };

    State state = State::Hidden;
    QRect rect;                     // the item, not cut
    QRect clip;                     // what the views around the item leave of them

    bool isShown() const { return state == State::Shown; }
};

// A place on screen that moves with what it is on: a widget, a part of it
// as an ItemGeometry ref names it (a cell, a tree item, a header section, a
// tab, an action, a style part, a graphics item, an application's own item),
// a range of its text, or a point or rect in its coordinates. Shared by the
// gfx canvas and by whatever else an application lays over its widgets
// (QtLLM's speech bubbles and overlay).
//
//   ScriptHost::Anchor cell(table, QJsonObject{{"row", 4}, {"column", 1}});
//   const ScriptHost::AnchorPlace place = cell.place(window);
//   if (place.isShown())
//       paintFrameAround(place.rect, place.clip);
//
// The ref, besides an ItemGeometry ref:
//   {}                               the whole widget
//   {text: {from, to}}               a range of its text, one rect around all
//                                    its lines
//   {at: {x, y}}                     a point in the widget's coordinates (1x1)
//   {rect: {x, y, width, height}}    a rect in the widget's coordinates
// A point or rect inside a scroll area's content widget scrolls with it.
//
// The item is found anew at each place(): it follows scrolling, resizing,
// sorting and zooming. AnchorWatcher tells when to call place() again.
//
// Follow::Item: an item of an item view is pinned at the first place() that
// finds it - in the model under every proxy model - and followed from then
// on. A row sorted elsewhere takes the anchor along, a row filtered out hides
// it until it is back, a removed row makes it Gone. Follow::Position (the
// default) finds whatever item is at the ref each time.
//
// GUI thread only.
struct SCRIPT_HOST_WIDGETS_API Anchor
{
    enum class Follow { Position, Item };

    QPointer<QWidget>     widget;
    QJsonObject           ref;                          // see above; empty: the whole widget
    bool                  clip = true;                  // for its user: cut the drawing at place().clip
    Follow                follow = Follow::Position;
    QPersistentModelIndex pinned;                       // Follow::Item: set by place()
    bool                  isPinned = false;             // pinned was set once (it may be invalid now)

    Anchor() = default;
    Anchor(QWidget* widget, const QJsonObject& ref = QJsonObject());

    // Reads the anchor keys of `json` - clip (bool), follow ("position" |
    // "item") - and keeps the rest as the ref. `widget` is not read: callers
    // name widgets their own way. False with *error on a wrong value or a
    // malformed at / rect / text.
    bool setFromJson(const QJsonObject& json, QString* error = nullptr);
    // The ref with clip and follow, as setFromJson() reads it.
    QJsonObject toJson() const;

    // Where it is now in `root`'s coordinates. Hidden unless the widget is
    // `root` or inside it (same window), shown, and something of the item is
    // in view: inside the widget and every ancestor up to the window. A
    // scroll area's items are in its viewport, so they are cut at the
    // viewport; its parts (scroll bars), `at` and `rect` are cut at the
    // widget. clip is that area's visible part. Pins a Follow::Item anchor.
    AnchorPlace place(const QWidget* root);
};

} // namespace ScriptHost
