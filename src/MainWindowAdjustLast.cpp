// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71C (docs/commands/batch71_blender_unreal.md, "71C 调整上一步"): the step just done adjusted, on the window's side
// (core/AdjustLast.h does the work):
//   - the panel beside the command line (AdjustLastPanel), shown with the last step's values while it can be adjusted;
//   - MCP's adjust_last (cmd adjust_last): without options the values (Read Only), with options={"Radius": 2, ...} the step
//     run again with them as its one undo step; the answer gives the result's size and its check;
//   - the control channel's adjust_last_ui (tests and pictures only): the panel shown, a value edited in it.
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLineEdit>
#include <QTimer>

#include "AdjustLastPanel.h"
#include "Language.h"
#include "MainWindow.h"
#include "core/Check.h"
#include "core/Measure.h"
#include "core/ObjectInfo.h"

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }

QJsonObject failed(const QString& why) { return {{"ok", false}, {"error", why}}; }  // i18n: as is (for the AI client)

QJsonArray slotsJson(const std::vector<dn::AdjustSlot>& list)
{
    QJsonArray a;
    for (const dn::AdjustSlot& s : list) {
        QJsonObject o{{"key", q(s.key)},
                      {"label", q(s.label)},
                      {"value", q(s.value)},
                      {"kind", s.kind == dn::AdjustSlot::Kind::Answer ? QStringLiteral("typed") : QStringLiteral("option")},
                      {"type", !s.choices.empty() ? QStringLiteral("choice")
                               : s.yesNo          ? QStringLiteral("yes/no")
                               : s.number         ? QStringLiteral("number")
                                                  : QStringLiteral("text")}};
        if (!s.choices.empty()) {  // card 71F
            QJsonArray c;
            for (const std::string& x : s.choices) c.append(q(x));
            o["choices"] = c;
        }
        a.append(o);
    }
    return a;
}

// Each object the step made or changed now: its size and its check.
QJsonArray madeJson(const dn::Document& doc, const std::vector<dn::ObjectId>& ids)
{
    QJsonArray a;
    for (dn::ObjectId id : ids) {
        const dn::Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        // Card 71G (scoring l71_04): the same tight box and exact solid volume get_scene / get_object give, not the
        // loose box of the control points (a filleted 40 box read 43.9) or the check's meshed volume.
        const ON_BoundingBox bb = dn::objectBox(doc, *o);
        dn::CheckResult c = dn::checkGeometry(*o->geometry, doc.absoluteTolerance());
        if (const ON_Brep* b = ON_Brep::Cast(o->geometry.get()); b && b->IsSolid()) c.volume = dn::brepVolumeProperties(*b).size;
        QJsonObject j{{"id", qint64(id)},
                      {"size", QJsonArray{bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y, bb.m_max.z - bb.m_min.z}},
                      {"min", QJsonArray{bb.m_min.x, bb.m_min.y, bb.m_min.z}},
                      {"valid", c.valid},
                      {"check", q(c.summary)}};
        if (c.volume != 0) j["volume"] = c.volume;
        a.append(j);
    }
    return a;
}

}  // namespace

void MainWindow::installAdjustLastHooks()
{
    if (m_adjustLast) return;
    m_adjustLast = std::make_unique<dn::AdjustLast>(m_doc, m_runner);
    // Beside the command line: the command area's row (its history and prompt on the left).
    QWidget* area = m_prompt ? m_prompt->parentWidget() : nullptr;
    auto* row = area ? qobject_cast<QHBoxLayout*>(area->layout()) : nullptr;
    if (!row) return;
    m_adjustLastPanel = new AdjustLastPanel(*m_adjustLast, [this](const QString& s) { say(s); }, area);
    m_adjustLastPanel->setMaximumWidth(520);
    row->addWidget(m_adjustLastPanel, 0, Qt::AlignTop);
    // Shown and hidden as steps come and go (a command ends, an undo, another change supersedes the step).
    auto* timer = new QTimer(this);
    timer->setInterval(300);
    connect(timer, &QTimer::timeout, this, [this] {
        if (m_adjustLastPanel) m_adjustLastPanel->refresh();
    });
    timer->start();
}

QJsonObject MainWindow::mcpAdjustLastRequest(const QJsonObject& req)
{
    if (!m_adjustLast) installAdjustLastHooks();
    dn::AdjustLast& adj = *m_adjustLast;
    const QJsonObject options = req.value(QStringLiteral("options")).toObject();
    if (options.isEmpty()) {
        const dn::RunRecord* r = adj.current();
        if (!r) return failed(q(adj.why()));
        return QJsonObject{{"ok", true}, {"command", q(r->name)}, {"values", slotsJson(adj.values())}, {"made", madeJson(m_doc, r->made)},
                           {"history", r->history}};
    }
    std::vector<std::pair<std::string, std::string>> values;
    for (auto it = options.begin(); it != options.end(); ++it) {
        const QJsonValue v = it.value();
        QString text = v.isDouble() ? QString::number(v.toDouble(), 'g', 12) : v.isBool() ? (v.toBool() ? QStringLiteral("Yes") : QStringLiteral("No")) : v.toString();
        values.emplace_back(it.key().toStdString(), text.toStdString());
    }
    const size_t undoBefore = m_doc.undoCount();
    const dn::AdjustLast::Result r = adj.adjust(values);
    if (m_adjustLastPanel) m_adjustLastPanel->refresh();
    if (!r.ok) return failed(q(r.why));
    QJsonArray changed;
    for (const std::string& c : r.changed) changed.append(q(c));
    if (!r.changed.empty())
        say(QStringLiteral("[AI] adjust_last %1: %2").arg(q(r.command), q(r.changed.front())));  // i18n: as is
    QJsonObject o{{"ok", true},
                  {"command", q(r.command)},
                  {"changed", changed},
                  {"via_history", r.viaHistory},
                  {"undo_steps_added", qint64(m_doc.undoCount()) - qint64(undoBefore)},
                  {"made", madeJson(m_doc, r.made)}};
    if (adj.current()) o["values"] = slotsJson(adj.values());
    return o;
}

QJsonObject MainWindow::adjustLastUiRequest(const QJsonObject& req)
{
    if (!m_adjustLast) installAdjustLastHooks();
    if (!m_adjustLastPanel) return failed(QStringLiteral("no command area to show the panel in"));
    m_adjustLastPanel->refresh();
    const QJsonObject edit = req.value(QStringLiteral("edit")).toObject();
    for (auto it = edit.begin(); it != edit.end(); ++it) {
        const QJsonValue v = it.value();
        const QString text = v.isDouble() ? QString::number(v.toDouble(), 'g', 12) : v.isBool() ? (v.toBool() ? QStringLiteral("Yes") : QStringLiteral("No")) : v.toString();
        if (!m_adjustLastPanel->editValue(it.key(), text)) return failed(QStringLiteral("the panel has no value %1").arg(it.key()));
        m_adjustLastPanel->refresh();
    }
    QJsonObject shown;
    for (const dn::AdjustSlot& s : m_adjustLast->values()) shown[q(s.key)] = m_adjustLastPanel->shownValue(q(s.key));
    return QJsonObject{{"ok", true}, {"visible", m_adjustLastPanel->isVisible()}, {"why", q(m_adjustLast->why())}, {"shown", shown}};
}
