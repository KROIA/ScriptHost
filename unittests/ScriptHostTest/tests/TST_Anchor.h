#pragma once

// Anchor and AnchorWatcher (T-030): a place on a cell, cut at the viewport,
// hidden when scrolled away and gone with its widget; points and rects in a
// scroll area's content; an item followed across sorting, filtering and
// removal; the JSON form; what the watcher reports; an application's own
// provider.

#include "UnitTest.h"
#include "TestSupport.h"
#include "Anchor.h"
#include "AnchorWatcher.h"
#include "ItemGeometry.h"
#include <QHeaderView>
#include <QScrollArea>
#include <QScrollBar>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QTableView>
#include <QTableWidget>
#include <QWidget>

class TST_Anchor : public UnitTest::Test
{
    TEST_CLASS(TST_Anchor)
public:
    TST_Anchor()
        : Test("TST_Anchor")
    {
        ADD_TEST(TST_Anchor::testCellPlaceAndClip);
        ADD_TEST(TST_Anchor::testPointAndRectScrollWithContent);
        ADD_TEST(TST_Anchor::testFollowItem);
        ADD_TEST(TST_Anchor::testJson);
        ADD_TEST(TST_Anchor::testWatcher);
        ADD_TEST(TST_Anchor::testRegisteredProvider);
    }

private:
    using Anchor = ScriptHost::Anchor;
    using State = ScriptHost::AnchorPlace::State;

    // A window not on screen; children are shown with it.
    struct Root
    {
        QWidget window;
        Root()
        {
            window.setAttribute(Qt::WA_DontShowOnScreen);
            window.resize(320, 240);
            window.show();
        }
    };

    // 30 rows of 24 px, 3 columns of 70 px, no row header, scrolled by pixels.
    static QTableWidget* table(QWidget* parent)
    {
        auto* t = new QTableWidget(30, 3, parent);
        t->setGeometry(10, 10, 260, 200);
        t->verticalHeader()->hide();
        t->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        for (int row = 0; row < 30; ++row)
            t->setRowHeight(row, 24);
        for (int column = 0; column < 3; ++column)
            t->setColumnWidth(column, 70);
        t->show();
        return t;
    }

    static QRect inRoot(const QAbstractItemView* view, const QModelIndex& index, const QWidget* root)
    {
        const QRect r = view->visualRect(index);
        return QRect(view->viewport()->mapTo(root, r.topLeft()), r.size());
    }

    TEST_FUNCTION(testCellPlaceAndClip)
    {
        TEST_START;

        Root r;
        QTableWidget* t = table(&r.window);
        Anchor cell(t, QJsonObject{{"row", 2}, {"column", 1}});
        ScriptHost::AnchorPlace place = cell.place(&r.window);
        TEST_ASSERT(place.isShown());
        TEST_COMPARE(place.rect, inRoot(t, t->model()->index(2, 1), &r.window));
        const QRect viewport(t->viewport()->mapTo(&r.window, QPoint()), t->viewport()->size());
        TEST_COMPARE(place.clip, viewport);

        // Half under the header: the rect is whole, the clip cuts it.
        t->verticalScrollBar()->setValue(2 * 24 + 10);
        place = cell.place(&r.window);
        TEST_ASSERT(place.isShown());
        TEST_COMPARE(place.rect.top(), viewport.top() - 10);
        TEST_ASSERT(!place.clip.contains(place.rect));
        // Scrolled away: hidden.
        t->verticalScrollBar()->setValue(20 * 24);
        TEST_ASSERT(cell.place(&r.window).state == State::Hidden);
        t->verticalScrollBar()->setValue(0);
        // No such row: hidden; another window as root: hidden.
        Anchor none(t, QJsonObject{{"row", 99}, {"column", 0}});
        TEST_ASSERT(none.place(&r.window).state == State::Hidden);
        QWidget other;
        TEST_ASSERT(cell.place(&other).state == State::Hidden);
        // Its widget hidden, then deleted: hidden, then gone.
        t->hide();
        TEST_ASSERT(cell.place(&r.window).state == State::Hidden);
        delete t;
        TEST_ASSERT(cell.place(&r.window).state == State::Gone);
    }

    TEST_FUNCTION(testPointAndRectScrollWithContent)
    {
        TEST_START;

        Root r;
        auto* area = new QScrollArea(&r.window);
        area->setGeometry(10, 10, 200, 150);
        auto* content = new QWidget;
        content->resize(600, 600);
        area->setWidget(content);
        area->show();
        Anchor point(content, QJsonObject{{"at", QJsonObject{{"x", 100}, {"y", 80}}}});
        Anchor box(content, QJsonObject{{"rect", QJsonObject{{"x", 20}, {"y", 30}, {"width", 40}, {"height", 10}}}});
        const QPoint origin = content->mapTo(&r.window, QPoint());
        TEST_COMPARE(point.place(&r.window).rect, QRect(origin + QPoint(100, 80), QSize(1, 1)));
        TEST_COMPARE(box.place(&r.window).rect, QRect(origin + QPoint(20, 30), QSize(40, 10)));
        // Cut at the scroll area's viewport, the content's visible part.
        const QRect viewport(area->viewport()->mapTo(&r.window, QPoint()), area->viewport()->size());
        TEST_COMPARE(point.place(&r.window).clip, viewport);

        // Scrolled down by 25: both move up by 25; by 50 the rect is out of view.
        area->verticalScrollBar()->setValue(25);
        TEST_COMPARE(point.place(&r.window).rect.topLeft(), origin + QPoint(100, 55));
        TEST_COMPARE(box.place(&r.window).rect.topLeft(), origin + QPoint(20, 5));
        area->verticalScrollBar()->setValue(50);
        TEST_ASSERT(box.place(&r.window).state == State::Hidden);
        TEST_COMPARE(point.place(&r.window).rect.topLeft(), origin + QPoint(100, 30));
    }

    TEST_FUNCTION(testFollowItem)
    {
        TEST_START;

        Root r;
        QStandardItemModel model(10, 1);
        for (int row = 0; row < 10; ++row)
            model.setItem(row, 0, new QStandardItem(QString("item %1").arg(row)));
        QSortFilterProxyModel proxy;
        proxy.setSourceModel(&model);
        auto* view = new QTableView(&r.window);
        view->setModel(&proxy);
        view->setGeometry(10, 10, 260, 220);
        view->verticalHeader()->setDefaultSectionSize(20);
        view->show();

        Anchor item(view, QJsonObject{{"row", 2}, {"column", 0}});
        item.follow = Anchor::Follow::Item;
        Anchor position(view, QJsonObject{{"row", 2}, {"column", 0}});
        TEST_COMPARE(item.place(&r.window).rect, inRoot(view, proxy.index(2, 0), &r.window));
        TEST_ASSERT(item.isPinned);

        // Sorted the other way: "item 2" is row 7 now. The item anchor goes
        // along, the position anchor stays on row 2.
        proxy.sort(0, Qt::DescendingOrder);
        TEST_COMPARE(proxy.index(7, 0).data().toString(), QString("item 2"));
        TEST_COMPARE(item.place(&r.window).rect, inRoot(view, proxy.index(7, 0), &r.window));
        TEST_COMPARE(position.place(&r.window).rect, inRoot(view, proxy.index(2, 0), &r.window));

        // Filtered out: hidden, and back with the filter gone.
        proxy.setFilterFixedString("item 5");
        TEST_ASSERT(item.place(&r.window).state == State::Hidden);
        proxy.setFilterFixedString(QString());
        TEST_ASSERT(item.place(&r.window).isShown());
        // Its row removed: gone.
        model.removeRow(2);
        TEST_ASSERT(item.place(&r.window).state == State::Gone);
        TEST_ASSERT(position.place(&r.window).isShown());
    }

    TEST_FUNCTION(testJson)
    {
        TEST_START;

        Anchor a;
        QString error;
        TEST_ASSERT(a.setFromJson(QJsonObject{{"widget", "w"}, {"row", 1}, {"column", 2}, {"clip", false},
                                              {"follow", "item"}}, &error));
        TEST_COMPARE(a.ref, (QJsonObject{{"row", 1}, {"column", 2}}));
        TEST_ASSERT(!a.clip);
        TEST_ASSERT(a.follow == Anchor::Follow::Item);
        TEST_COMPARE(a.toJson(), (QJsonObject{{"row", 1}, {"column", 2}, {"clip", false}, {"follow", "item"}}));
        TEST_ASSERT(a.setFromJson(QJsonObject{{"at", QJsonObject{{"x", 1}, {"y", 2}}}}));
        TEST_ASSERT(a.clip && a.follow == Anchor::Follow::Position);
        TEST_COMPARE(a.toJson(), (QJsonObject{{"at", QJsonObject{{"x", 1}, {"y", 2}}}}));

        const struct { QJsonObject json; const char* message; } wrong[] = {
            {QJsonObject{{"clip", "yes"}}, "clip: expected true or false"},
            {QJsonObject{{"follow", "row"}}, "follow: expected \"position\" or \"item\""},
            {QJsonObject{{"at", QJsonObject{{"x", 1}}}}, "at: expected {x, y} numbers"},
            {QJsonObject{{"rect", QJsonObject{{"x", 0}, {"y", 0}, {"width", 0}, {"height", 4}}}},
             "rect: expected {x, y, width, height} numbers, width and height above 0"},
            {QJsonObject{{"text", QJsonObject{{"from", 1}}}}, "text: expected {from, to} numbers"},
        };
        for (const auto& w : wrong) {
            Anchor b(nullptr, QJsonObject{{"row", 7}});
            TEST_ASSERT(!b.setFromJson(w.json, &error));
            TEST_COMPARE(error, QString(w.message));
            TEST_COMPARE(b.ref, (QJsonObject{{"row", 7}}));     // untouched
        }
    }

    TEST_FUNCTION(testWatcher)
    {
        TEST_START;

        Root r;
        auto* container = new QWidget(&r.window);
        container->setGeometry(0, 0, 300, 230);
        QTableWidget* t = table(container);
        container->show();
        ScriptHost::AnchorWatcher watcher(&r.window);
        QList<QWidget*> changes;
        QObject::connect(&watcher, &ScriptHost::AnchorWatcher::changed, [&](QWidget* w) { changes << w; });
        watcher.watch(Anchor(t, QJsonObject{{"row", 2}, {"column", 1}}));

        // A parent moved: at once, with that widget.
        container->move(5, 5);
        TEST_COMPARE(changes.size(), 1);
        TEST_ASSERT(changes.first() == container);
        // A scroll repaints the viewport: later, nullptr, once for many.
        changes.clear();
        t->verticalScrollBar()->setValue(24);
        t->verticalScrollBar()->setValue(48);
        TEST_ASSERT(TestSupport::spin([&]() { return changes.contains(nullptr); }));
        TestSupport::spin([]() { return false; }, 100);
        TEST_COMPARE(int(changes.count(nullptr)), 1);
        // The root itself is not watched.
        changes.clear();
        r.window.move(40, 40);
        TestSupport::spin([]() { return false; }, 50);
        TEST_ASSERT(!changes.contains(&r.window));
        // Deleted: later, nullptr. Cleared: nothing more.
        changes.clear();
        delete t;
        TEST_ASSERT(TestSupport::spin([&]() { return changes.contains(nullptr); }));
        watcher.clear();
        changes.clear();
        container->move(0, 0);
        TestSupport::spin([]() { return false; }, 50);
        TEST_ASSERT(changes.isEmpty());
    }

    // An application's widget with markers 10 px apart, found by its objectName.
    static bool acceptsMarkers(const QWidget* widget)
    {
        return widget->objectName() == QLatin1String("anchorTestMarkers");
    }
    static std::optional<QRect> resolveMarker(QWidget*, const QJsonObject& ref)
    {
        if (!ref.value("marker").isDouble())
            return std::nullopt;
        return QRect(ref.value("marker").toInt() * 10, 5, 8, 8);
    }

public:
    // Registered once for the whole run; TST_ScriptCanvas uses it too.
    static void registerMarkers()
    {
        static bool done = false;
        if (done)
            return;
        done = true;
        ScriptHost::ItemGeometry::Provider markers{"markers", acceptsMarkers, nullptr, resolveMarker, nullptr};
        markers.refKeys = QStringList{"marker"};
        ScriptHost::ItemGeometry::registerProvider(markers);
    }

private:
    TEST_FUNCTION(testRegisteredProvider)
    {
        TEST_START;

        registerMarkers();
        Root r;
        auto* markers = new QWidget(&r.window);
        markers->setObjectName("anchorTestMarkers");
        markers->setGeometry(20, 30, 200, 20);
        markers->show();
        TEST_ASSERT(ScriptHost::ItemGeometry::providerFor(markers) != nullptr);
        TEST_COMPARE(QString(ScriptHost::ItemGeometry::providerFor(markers)->kind), QString("markers"));
        Anchor third(markers, QJsonObject{{"marker", 3}});
        TEST_COMPARE(third.place(&r.window).rect, QRect(50, 35, 8, 8));
        // Other widgets keep their providers.
        QTableWidget* t = table(&r.window);
        TEST_COMPARE(QString(ScriptHost::ItemGeometry::providerFor(t)->kind), QString("table"));
    }
};

TEST_INSTANTIATE(TST_Anchor);
