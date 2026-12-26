// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40B (docs/commands/node_benchmark.md): the node editor canvas's frame time with thousands of nodes. Only measures.
// DNURBS_CANVAS_BENCH=<file.dnnodes> dnurbs_panel_tests: the graph opened in the editor (offscreen, 1400 x 900), computed,
// then frames drawn while zooming and panning; prints one line "NODEBENCH {...}" and the panel tests' main returns.
// Each frame: the view's transform changed, then the viewport repainted at once (repaint(), so the time is the drawing).
// With DNURBS_CANVAS_DRAG=<id>:<input>:<from>:<to> as well: a value dragged as a slider is (60 edits 16 ms apart) instead,
// printing the edit's cost on the window's thread, the longest event-loop stall, the passes that finished while dragging
// and the time to the result after the last edit. Card NODEDRAG: also every pass that ran to its end while dragging (as
// updates a second), and whether the final value was computed and the document's text kept it after the mouse let go.
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QGraphicsPathItem>
#include <QGraphicsScene>
#include <QPixmap>
#include <QStringList>

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <vector>

#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "core/Document.h"

namespace {

struct Stats {
    double median = 0, p95 = 0, max = 0;
};
Stats stats(std::vector<double> v)
{
    Stats s;
    if (v.empty()) return s;
    std::sort(v.begin(), v.end());
    s.median = v[v.size() / 2];
    s.p95 = v[std::min(v.size() - 1, size_t(v.size() * 0.95))];
    s.max = v.back();
    return s;
}

std::string statsJson(const char* name, const Stats& s)
{
    char b[256];
    std::snprintf(b, sizeof b, "\"%s\": {\"median_ms\": %.2f, \"p95_ms\": %.2f, \"max_ms\": %.2f}", name, s.median, s.p95, s.max);
    return b;
}

}  // namespace

int nodeCanvasBench(const char* file)
{
    QFile f(QString::fromUtf8(file));
    if (!f.open(QIODevice::ReadOnly)) {
        std::printf("NODEBENCH {\"error\": \"cannot read the graph\"}\n");
        return 1;
    }
    const std::string text = f.readAll().toStdString();
    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    // Card NODEDRAG: as the main window keeps it (the text in the document; while a value is dragged it waits).
    h.graphChanged = [&](const std::string& json) { doc.setNodeGraph(json); };
    h.graphTextPending = [&](std::function<void()> flush) { doc.setNodeGraphPending(std::move(flush)); };
    h.previewChanged = [] {};
    NodeEditorWindow ed(h);
    ed.resize(1400, 900);
    ed.show();
    QApplication::processEvents();
    auto* canvas = ed.findChild<NodeCanvas*>();
    if (!canvas) return 1;

    // Card 40H: DNURBS_CANVAS_DETAIL=full draws every zoom in full detail (as before 40H), to tell what the levels save.
    if (const char* d = std::getenv("DNURBS_CANVAS_DETAIL"); d && std::string(d) == "full") setNodeDetailThresholds(1e-9, 1e-10);
    if (const char* lean = std::getenv("DNURBS_CANVAS_LEAN"); lean && std::string(lean) == "off") setNodeCanvasLean(false);
    QElapsedTimer t;
    t.start();
    ed.loadDocumentGraph(text);
    QApplication::processEvents();
    const double loadMs = double(t.nsecsElapsed()) / 1e6;
    t.restart();
    while (ed.computing() && t.elapsed() < 240000) QApplication::processEvents(QEventLoop::AllEvents, 10);
    const double computeMs = double(t.nsecsElapsed()) / 1e6;
    // Card NODEDRAG: the slowest node of the first pass, by its own time (DNURBS_CANVAS_SLOWEST=1 prints it).
    if (const char* sl = std::getenv("DNURBS_CANVAS_SLOWEST"); sl && *sl) {
        std::string kind;
        double ms = 0, all = 0;
        for (const dn::nodes::Node& n : ed.graph().nodes())
            if (const dn::nodes::NodeState* s = ed.graph().state(n.id)) {
                all += s->ms;
                if (s->ms > ms) ms = s->ms, kind = n.kind;
            }
        std::printf("NODESLOWEST {\"kind\": \"%s\", \"ms\": %.1f, \"nodes_ms\": %.1f, \"pass_ms\": %.1f}\n", kind.c_str(), ms, all, computeMs);
    }
    QWidget* vp = canvas->viewport();
    // Node editor review (2026-12-10): DNURBS_CANVAS_DRAG=<id>:<input>:<from>:<to> drags that value as a person drags a
    // slider: 60 edits 16 ms apart (no undo step, as the canvas does), then waits for the graph to settle. Prints how long
    // each edit held the window's thread, how many passes finished while dragging, and how long after the last edit the
    // result was there.
    if (const char* d = std::getenv("DNURBS_CANVAS_DRAG"); d && *d) {
        const QStringList parts = QString::fromUtf8(d).split(QLatin1Char(':'));
        if (parts.size() < 4) return 1;
        const dn::nodes::NodeId id = parts[0].toULongLong();
        const std::string port = parts[1].toStdString();
        const double from = parts[2].toDouble(), to = parts[3].toDouble();
        int passes = 0, finished = 0;
        QObject::connect(&ed, &NodeEditorWindow::passDone, [&] { ++passes; });
        // Card NODEDRAG: every pass that ran to its end (passDone is only the last of a run of passes).
        QObject::connect(&ed, &NodeEditorWindow::passFinished, [&] { ++finished; });
        std::vector<double> editMs;
        double stallMs = 0;  // the longest the window's event loop was held between edits
        constexpr int kEdits = 60;
        if (const char* shot = std::getenv("DNURBS_CANVAS_DRAGSHOT"); shot && *shot) {
            canvas->resetZoom();
            canvas->scale(0.62, 0.62);  // the whole graph in view, node bodies still drawn
            canvas->centerOn(canvas->scene()->itemsBoundingRect().center());
            QApplication::processEvents();
        }
        QElapsedTimer all;
        all.start();
        for (int i = 0; i < kEdits; ++i) {
            const double v = from + (to - from) * double(i + 1) / kEdits;
            QElapsedTimer et;
            et.start();
            ed.edit(QString(), [&] { ed.graph().setValue(id, port, {dn::nodes::Value::number(v)}); });
            editMs.push_back(double(et.nsecsElapsed()) / 1e6);
            QElapsedTimer gap;
            gap.start();
            while (gap.elapsed() < 16) {
                QElapsedTimer st;
                st.start();
                QApplication::processEvents(QEventLoop::AllEvents, 2);
                stallMs = std::max(stallMs, double(st.nsecsElapsed()) / 1e6);
            }
            // Card NODEDRAG: DNURBS_CANVAS_DRAGSHOT=<path prefix>: the editor as it looks two thirds of the way through the drag.
            if (const char* shot = std::getenv("DNURBS_CANVAS_DRAGSHOT"); shot && *shot && i == 2 * kEdits / 3)
                ed.grab().save(QString::fromUtf8(shot) + QStringLiteral("_mid.png"));
        }
        const int passesWhileDragging = passes, finishedWhileDragging = finished;
        const double dragMs = double(all.nsecsElapsed()) / 1e6;
        ed.liveEditDone();  // card NODEDRAG: the mouse let go, as the canvas does
        QElapsedTimer settle;
        settle.start();
        while ((ed.computing() || ed.graph().anyDirty()) && settle.elapsed() < 240000) QApplication::processEvents(QEventLoop::AllEvents, 5);
        if (const char* shot = std::getenv("DNURBS_CANVAS_DRAGSHOT"); shot && *shot) {  // and once it settled
            QApplication::processEvents();
            ed.grab().save(QString::fromUtf8(shot) + QStringLiteral("_end.png"));
        }
        const double settleMs = double(settle.nsecsElapsed()) / 1e6;
        // Card NODEDRAG: the final value is what was computed, and the document's text says it.
        const dn::nodes::Node* dragged = ed.graph().node(id);
        const auto vit = dragged ? dragged->values.find(port) : decltype(dragged->values)::const_iterator{};
        const bool finalKept = dragged && vit != dragged->values.end() && vit->second.size() == 1 && vit->second[0].asNumber() &&
                               *vit->second[0].asNumber() == to && !ed.graph().anyDirty();
        const bool textKept = doc.nodeGraph() == ed.graphText(0);
        std::printf("NODEBENCH {\"nodes\": %zu, \"compute_ms\": %.1f, \"drag_edits\": %d, \"drag_ms\": %.1f, %s, \"passes_while_dragging\": %d, "
                    "\"passes_finished_while_dragging\": %d, \"updates_per_s\": %.1f, "
                    "\"max_ui_stall_ms\": %.1f, \"settle_after_last_edit_ms\": %.1f, \"final_value_computed\": %s, \"document_text_current\": %s}\n",
                    ed.graph().nodes().size(), computeMs, kEdits, dragMs, statsJson("edit_call", stats(editMs)).c_str(), passesWhileDragging,
                    finishedWhileDragging, 1000.0 * finishedWhileDragging / std::max(1.0, dragMs), stallMs, settleMs, finalKept ? "true" : "false",
                    textKept ? "true" : "false");
        return 0;
    }
    // Card 40H: DNURBS_CANVAS_SHOTS=<folder>: the canvas drawn at a few zooms, centred on everything, saved as PNGs
    // (zoom100.png ...) to compare renders before and after a change; no timing then.
    if (const char* shots = std::getenv("DNURBS_CANVAS_SHOTS"); shots && *shots) {
        // The time each node took (its footer) differs run to run: shown as 0 so two runs compare pixel for pixel.
        for (const dn::nodes::Node& n : ed.graph().nodes())
            if (dn::nodes::NodeState* s = ed.graph().state(n.id)) s->ms = 0;
        canvas->refreshNodes();
        const QPointF centre = canvas->scene()->itemsBoundingRect().center();
        for (int z : {100, 75, 45, 20}) {
            canvas->resetZoom();
            canvas->scale(z / 100.0, z / 100.0);
            canvas->centerOn(centre);
            QApplication::processEvents();
            vp->grab().save(QStringLiteral("%1/zoom%2.png").arg(QString::fromUtf8(shots)).arg(z));
        }
        std::printf("NODEBENCH {\"shots\": \"%s\"}\n", shots);
        return 0;
    }
    auto frame = [&] {
        QElapsedTimer ft;
        ft.start();
        vp->repaint();
        return double(ft.nsecsElapsed()) / 1e6;
    };
    std::vector<double> v;
    std::string out;
    auto add = [&](const char* name) {
        out += (out.empty() ? "" : ", ") + statsJson(name, stats(v));
        v.clear();
    };

    // Everything in view (zoomed far out), still frames.
    canvas->fitAll();
    QApplication::processEvents();
    for (int i = 0; i < 10; ++i) v.push_back(frame());
    add("fit_all_still");
    // Panning while everything is in view.
    for (int i = 0; i < 30; ++i) {
        canvas->translate(i % 2 ? -40 : 40, 25);
        v.push_back(frame());
    }
    add("fit_all_pan");
    // Zooming in from everything to 100 %, then out again, 1.1 a step.
    for (int i = 0; i < 40; ++i) {
        const double s = canvas->transform().m11();
        if (s >= 1.0) break;
        canvas->scale(1.1, 1.1);
        v.push_back(frame());
    }
    for (int i = 0; i < 40; ++i) {
        canvas->scale(1 / 1.1, 1 / 1.1);
        v.push_back(frame());
    }
    add("zoom_in_out");
    // At 100 % (a few dozen nodes in view), panning.
    canvas->resetZoom();
    QApplication::processEvents();
    for (int i = 0; i < 30; ++i) {
        canvas->translate(i % 2 ? -60 : 60, 30);
        v.push_back(frame());
    }
    add("zoom100_pan");
    // Card 40H: one node dragged at 100 % (what the viewport update mode and item caching decide): moved, then the
    // events processed (the repaint the move asked for).
    auto drag = [&](const char* name) {
        NodeItem* moved = nullptr;
        for (QGraphicsItem* i : canvas->items(vp->rect()))
            if ((moved = dynamic_cast<NodeItem*>(i))) break;
        if (!moved) return;
        QApplication::processEvents();
        for (int i = 0; i < 30; ++i) {
            QElapsedTimer ft;
            ft.start();
            moved->moveBy(i % 2 ? -8 : 8, 0);
            QApplication::processEvents();
            v.push_back(double(ft.nsecsElapsed()) / 1e6);
        }
        add(name);
    };
    drag("zoom100_drag");
    // At 30 % (a few hundred nodes in view), panning.
    canvas->resetZoom();
    canvas->scale(0.3, 0.3);
    QApplication::processEvents();
    for (int i = 0; i < 30; ++i) {
        canvas->translate(i % 2 ? -60 : 60, 30);
        v.push_back(frame());
    }
    add("zoom30_pan");
    canvas->fitAll();
    QApplication::processEvents();
    drag("fit_all_drag");
    // 2026-12-25 (roadmap 16, item 5): what a pass's results cost on the window's thread, apart from computing them:
    // refreshNodes() alone (every node told to work out what it draws again), then the frame after it, at 62 % (node
    // bodies drawn in full), at 30 % and with everything in view.
    for (int i = 0; i < 20; ++i) {
        QElapsedTimer ft;
        ft.start();
        canvas->refreshNodes();
        v.push_back(double(ft.nsecsElapsed()) / 1e6);
    }
    add("refresh_nodes");
    auto refreshed = [&](const char* name) {
        QApplication::processEvents();
        for (int i = 0; i < 20; ++i) v.push_back(frame());  // the same view with nothing new, to compare
        add((std::string("still_frame_") + name).c_str());
        for (int i = 0; i < 20; ++i) {
            canvas->refreshNodes();
            v.push_back(frame());
        }
        add((std::string("refreshed_frame_") + name).c_str());
    };
    canvas->resetZoom();
    canvas->scale(0.62, 0.62);
    canvas->centerOn(canvas->scene()->itemsBoundingRect().center());
    refreshed("62");
    canvas->resetZoom();
    canvas->scale(0.3, 0.3);
    canvas->centerOn(canvas->scene()->itemsBoundingRect().center());
    refreshed("30");
    canvas->fitAll();
    refreshed("fit_all");
    // 2026-12-25: DNURBS_CANVAS_PARTS=1: where a frame's time goes, by taking kinds of items out of the picture one after
    // the other (the wires' ends, the wires, the nodes; what is left is the background, the minimap and the view's own
    // work), at 100 % and with everything in view.
    if (const char* parts = std::getenv("DNURBS_CANVAS_PARTS"); parts && *parts) {
        std::vector<QGraphicsItem*> nodes, wires, others;
        for (QGraphicsItem* i : canvas->scene()->items()) {
            if (dynamic_cast<NodeItem*>(i)) nodes.push_back(i);
            else if (dynamic_cast<QGraphicsPathItem*>(i)) wires.push_back(i);
            else others.push_back(i);
        }
        auto show = [](const std::vector<QGraphicsItem*>& v, bool on) {
            for (QGraphicsItem* i : v) i->setVisible(on);
        };
        auto timed = [&](const char* name) {
            QApplication::processEvents();
            for (int i = 0; i < 20; ++i) v.push_back(frame());
            add(name);
        };
        for (int pass = 0; pass < 2; ++pass) {
            const std::string at = pass ? "fit_all" : "100";
            if (pass) canvas->fitAll();
            else {
                canvas->resetZoom();
                canvas->centerOn(canvas->scene()->itemsBoundingRect().center());
            }
            show(nodes, true), show(wires, true), show(others, true);
            timed(("parts_" + at + "_all").c_str());
            show(others, false);
            timed(("parts_" + at + "_no_others").c_str());
            show(wires, false);
            timed(("parts_" + at + "_nodes_only").c_str());
            show(nodes, false);
            timed(("parts_" + at + "_nothing").c_str());
        }
        show(nodes, true), show(wires, true), show(others, true);
        out += ", \"items\": {\"nodes\": " + std::to_string(nodes.size()) + ", \"wires\": " + std::to_string(wires.size()) + ", \"others\": " +
               std::to_string(others.size()) + "}";
    }
    std::printf("NODEBENCH {\"nodes\": %zu, \"links\": %zu, \"load_ms\": %.1f, \"compute_ms\": %.1f, %s}\n", ed.graph().nodes().size(),
                ed.graph().links().size(), loadMs, computeMs, out.c_str());
    return 0;
}
