// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 44E (docs/commands/nodes_wedge.md): the Wedge window of a Wedge node. The parameters with their values (typed
// as lists or ranges), the metrics with their summaries and goals, all combinations or a seeded random sample with a cap
// and a time estimate before running; Run computes each variant on a copy of the graph in the background (progress,
// Stop), reading the cache first; the results as a sortable table (a thumbnail drawn from one fixed view, the values,
// the metrics, the best of each highlighted); Apply writes the chosen variant's values into the graph (one undo step);
// the comparison sheet (PNG / SVG / PDF, the diagram grammar with a text band) and CSV. MCP's `nodes op=wedge` works it.

#include <QDialog>
#include <QImage>
#include <QJsonObject>
#include <QString>
#include <atomic>
#include <thread>
#include <vector>

#include "core/nodes/Wedge.h"

class NodeEditorWindow;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTableWidget;

class WedgeWindow : public QDialog {
public:
    WedgeWindow(NodeEditorWindow* editor, dn::nodes::NodeId wedge);
    ~WedgeWindow() override;

    dn::nodes::NodeId wedge() const { return m_id; }
    // The definition read from the node again (the tables filled from it).
    void reload();
    // The tables' edits written into the node's props (one undo step, "Wedge Settings"); false when nothing changed.
    bool commitEdits();
    const dn::nodes::wedge::Spec& spec() const { return m_spec; }
    QString estimateText() const;
    // Starts a run in the background; false (and the status says why) when it cannot.
    bool start();
    void stop() { m_stop = true; }
    bool running() const { return m_running; }
    const std::vector<dn::nodes::wedge::Variant>& results() const { return m_results; }
    const dn::nodes::wedge::RunStats& lastStats() const { return m_stats; }
    // Writes the values of results()[i] into the graph: one undo step.
    bool applyResult(int i);
    // Card 51C: results()[i] for each of `indices` baked as an option of the design option group `group` (named V03 ...,
    // its values as the note); how many, or -1 (and the status says why).
    int saveAsOptions(const std::vector<int>& indices, const QString& group);
    // The comparison sheet (.png .svg .pdf by the extension) and the table as .csv.
    bool exportSheet(const QString& path, QString* why = nullptr);
    bool exportCsv(const QString& path, QString* why = nullptr);
    // Forgets the computed variants of this wedge (a new salt; the next run computes all again).
    void clearCache();
    QString status() const;
    // The results table (tests): rows in the order shown, the row holding the best of metric m.
    QTableWidget* table() const { return m_results_table; }
    int bestRow(int metric) const;
    QImage thumbnail(int i) const { return i >= 0 && i < int(m_thumbs.size()) ? m_thumbs[size_t(i)] : QImage(); }
    // The mode, sample, seed and cap as the window shows them (MCP sets them before a run).
    void setMode(bool random, int sample, unsigned seed, int cap);
    void setValuesText(int param, const QString& text);
    void setMetric(int metric, const QString& summary, const QString& goal);

private:
    void buildUi();
    void fillTables();
    void updateEstimate();
    void say(const QString& s);
    void variantDone(const dn::nodes::wedge::Variant& v, int done, int total);
    void finished(const dn::nodes::wedge::RunStats& st);
    void rebuildResults();
    void rebuildThumbs();
    dn::nodes::wedge::Spec specFromUi() const;

    NodeEditorWindow* m_editor;
    dn::nodes::NodeId m_id;
    dn::nodes::wedge::Spec m_spec;
    std::vector<dn::nodes::wedge::Variant> m_results;
    std::vector<QImage> m_thumbs;
    dn::nodes::wedge::RunStats m_stats;
    QTableWidget *m_params = nullptr, *m_metrics = nullptr, *m_results_table = nullptr;
    QComboBox* m_mode = nullptr;
    QSpinBox *m_sample = nullptr, *m_seed = nullptr, *m_cap = nullptr;
    QLabel *m_estimate = nullptr, *m_status = nullptr, *m_head = nullptr;
    QProgressBar* m_progress = nullptr;
    QPushButton *m_run = nullptr, *m_stopBtn = nullptr, *m_apply = nullptr;
    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    bool m_running = false;
    bool m_filling = false;
    qint64 m_lastThumbs = 0;
};

// The window of a Wedge node (made once per editor and node). `show` false: made without showing it (MCP).
WedgeWindow* showWedgeWindow(NodeEditorWindow* editor, dn::nodes::NodeId wedge, bool show = true);
// MCP `nodes op=wedge`: define, estimate, run (waits), results, apply, export, clear, window. {"ok": false, "error"} when
// it cannot. `exportDir` is where export writes (a folder of the app's own).
QJsonObject wedgeRequest(NodeEditorWindow* editor, const QJsonObject& req, const QString& exportDir);
