// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51B (docs/commands/batch51_light_bim.md, "51B 实时明细表"): the Schedule panel in the window (a page of the
// right-hand panels, its strip button, Window > Panels > Schedule), kept in step with the document, and MCP's
// schedule (cmd "schedule": read, set, export). The table is core/arch/Schedule.h's; the panel src/SchedulePanel.h.
#include "MainWindow.h"

#include <QActionGroup>
#include <QCoreApplication>
#include <QBuffer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QStackedWidget>
#include <QToolBar>

#include "DiagramPaint.h"
#include "Language.h"
#include "McpSchedule.h"
#include "PlaceholderIcon.h"
#include "SchedulePanel.h"
#include "core/arch/ArchObject.h"
#include "core/arch/Schedule.h"
#include "core/StructureLayoutDoc.h"
#include "core/StructureQuick.h"

namespace sc = dn::arch::schedule;

void MainWindow::addSchedulePanel(QStackedWidget* stack, QToolBar* strip, QActionGroup* group)
{
    SchedulePanel::Hooks h;
    h.say = [this](const QString& line) { say(line); };
    h.askSave = [this](const QString& title, const QString& name, const QString& filter) {
        const QString start = m_path.isEmpty() ? name : QFileInfo(m_path).absolutePath() + u'/' + name;
        return QFileDialog::getSaveFileName(this, title, start, filter);
    };
    m_schedulePanel = new SchedulePanel(m_doc, h, stack);
    stack->addWidget(m_schedulePanel);
    const QString art = QStringLiteral("panel.schedule");
    QAction* a = strip->addAction(PlaceholderIcon::hasArtwork(art) ? PlaceholderIcon::forCommand(art, QStringLiteral("Schedule"), true)
                                                                   : PlaceholderIcon::make(QStringLiteral("Schedule"), false),
                                  qtr("Schedule"));
    a->setToolTip(qtr("Schedule: floor areas, GFA, FAR, coverage and uses, live, with targets"));
    a->setCheckable(true);
    group->addAction(a);
    m_schedulePanelAction = a;
    connect(a, &QAction::triggered, this, [this] { showSchedulePanel(); });
}

void MainWindow::addScheduleMenu()
{
    QMenu* panels = m_menus.value(QStringLiteral("menu.window_panels"));
    if (!panels) return;
    panels->addSeparator();
    QAction* a = panels->addAction(qtr("Schedule"), this, [this] { showSchedulePanel(); });
    a->setMenuRole(QAction::NoRole);
    a->setToolTip(qtr("Schedule: floor areas, GFA, FAR, coverage and uses, live, with targets"));
}

void MainWindow::showSchedulePanel()
{
    if (!m_panels || !m_schedulePanel) return;
    if (m_balloonPanel && m_panels->currentWidget() == m_balloonPanel) m_balloonPanelPinned = false;
    m_panels->setCurrentWidget(m_schedulePanel);
    if (m_schedulePanelAction) m_schedulePanelAction->setChecked(true);
    m_schedulePanel->documentChanged(true);
}

void MainWindow::scheduleDocChanged()
{
    if (!m_schedulePanel) return;
    // A file being read: no changes flashed for it.
    if (m_loading) m_schedulePanel->rebase();
    else m_schedulePanel->documentChanged();
}

QJsonObject MainWindow::mcpScheduleRequest(const QJsonObject& req)
{
    auto failed = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };  // i18n: as is (for the AI client)
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("read"));
    const bool ai = req.value(QStringLiteral("via")).toString() == u"mcp";
    QJsonObject out{{"ok", true}};
    if (op == u"set") {
        sc::Settings s = sc::settingsOf(m_doc);
        QStringList said;
        if (req.contains(QStringLiteral("site"))) {
            const QJsonValue v = req.value(QStringLiteral("site"));
            if (v.isNull()) {
                s.site.clear();
                said << QStringLiteral("site: none picked (the lot or the object named Site is found again)");
            } else {
                const dn::ObjectId id = dn::ObjectId(v.toDouble(-1));
                const dn::Object* o = m_doc.find(id);
                if (!o) return failed(QStringLiteral("schedule: no object %1 (get_scene lists them)").arg(v.toDouble(-1)));
                const auto a = sc::siteArea(m_doc, id);
                if (!a) return failed(QStringLiteral("schedule: object %1 is not a closed curve or a flat plate; the site must be one").arg(qint64(id)));
                s.site = dn::arch::key(o->uuid);
                said << QStringLiteral("site: object %1 (%2 m2)").arg(qint64(id)).arg(QString::fromStdString(sc::areaText(*a)));
            }
        }
        if (req.contains(QStringLiteral("targets"))) {
            const QJsonValue tv = req.value(QStringLiteral("targets"));
            if (!tv.isObject()) return failed(QStringLiteral("schedule: targets is an object, e.g. {\"far\": {\"max\": 2.5}}"));
            QJsonObject given = tv.toObject();
            // Merged with those kept (null removes one), unless replace=true.
            sc::Settings kept = s;
            if (req.value(QStringLiteral("replace")).toBool()) kept.targets = sc::Targets{};
            QJsonObject merged = QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(sc::settingsJson(kept)))).object()
                                     .value(QStringLiteral("targets")).toObject();
            for (auto it = given.begin(); it != given.end(); ++it) {
                if (it.key() == u"uses" && it.value().isObject()) {
                    QJsonObject uses = merged.value(QStringLiteral("uses")).toObject();
                    const QJsonObject gu = it.value().toObject();
                    for (auto u = gu.begin(); u != gu.end(); ++u) {
                        const QString key = QString::fromStdString(sc::useKey(u.key().toStdString()));
                        if (u.value().isNull()) uses.remove(key);
                        else uses[key] = u.value();
                    }
                    if (uses.isEmpty()) merged.remove(QStringLiteral("uses"));
                    else merged[QStringLiteral("uses")] = uses;
                } else if (it.value().isNull()) {
                    merged.remove(it.key());
                } else {
                    merged[it.key()] = it.value();
                }
            }
            const QByteArray text = QJsonDocument(QJsonObject{{"targets", merged}}).toJson(QJsonDocument::Compact);
            const auto parsed = dn::json::parse(text.toStdString());
            sc::Settings next;
            std::string why;
            if (!parsed || !sc::parseSettings(*parsed, next, &why)) return failed(QStringLiteral("schedule: ") + QString::fromStdString(why));
            s.targets = next.targets;
            said << QStringLiteral("targets kept in the file");
        }
        if (said.isEmpty()) return failed(QStringLiteral("schedule op=set: give targets={...} and / or site=<id> (null: none)"));
        if (!(s == sc::settingsOf(m_doc))) sc::setSettings(m_doc, s, ai ? "[AI] schedule" : "schedule");
        if (ai) say(QStringLiteral("[AI] schedule set: ") + said.join(QStringLiteral("; ")));  // i18n: as is (the channel's own lines are English)
        out["said"] = said.join(QStringLiteral("; "));
    } else if (op != u"read" && op != u"export") {
        return failed(QStringLiteral("schedule: op is read, set or export"));
    }
    const sc::Table t = sc::compute(m_doc);
    // Card 52D: the structure cards (one per StructureLayout run) instead of the area card.
    const bool structureCard = req.value(QStringLiteral("card")).toString() == u"structure";
    const bool dark = req.value(QStringLiteral("dark")).toBool();
    const dn::DiagramStyle darkStyle = dn::structure::darkCardStyle(dn::diagramStyle());
    std::vector<dn::structure::Quick> quicks;
    if (structureCard) {
        quicks = dn::structure::layoutQuicks(m_doc, req.value(QStringLiteral("system")).toString().toStdString());
        if (quicks.empty())
            return failed(req.value(QStringLiteral("system")).toString().isEmpty()
                              ? QStringLiteral("schedule card=structure: no structure laid out yet (select a form, run StructureLayout)")
                              : QStringLiteral("schedule card=structure: no StructureLayout run of %1").arg(req.value(QStringLiteral("system")).toString()));
        QString said;
        for (const auto& q : quicks)
            said += QString::fromStdString(q.name + " (" + q.system + "):\n" + dn::structure::quickReport(q, false));
        out["structure_quick"] = said;
    }
    auto sheetOf = [&](const dn::DiagramStyle& style) {
        if (structureCard) {
            dn::structure::QuickCardOptions qo;
            qo.width = 300;
            qo.zh = dn::currentLanguage() == u"zh_CN";
            return dn::structure::cardSheet(quicks, style, qo);
        }
        sc::CardOptions o;
        o.width = 340;
        return sc::cardSheet(t, style, o);
    };
    const dn::DiagramStyle& cardStyle = dark ? darkStyle : dn::diagramStyle();
    if (op == u"export") {
        const QString path = req.value(QStringLiteral("path")).toString();
        const QString ext = QFileInfo(path).suffix().toLower();
        if (path.isEmpty() || (ext != u"csv" && ext != u"png" && ext != u"svg" && ext != u"pdf"))
            return failed(QStringLiteral("schedule op=export: the path ends in .csv, .png, .svg or .pdf"));
        if (ext == u"csv") {
            QFile f(path);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return failed(QStringLiteral("schedule: %1 could not be written (%2)").arg(path, f.errorString()));
            const std::string text = sc::csv(t);
            f.write(text.data(), qint64(text.size()));
        } else {
            QString why;
            if (!writeDiagramFile(sheetOf(cardStyle), path, &why))
                return failed(QStringLiteral("schedule: %1 could not be written (%2)").arg(path, why));
        }
        out["path"] = path;
        if (ai) say(QStringLiteral("[AI] schedule export %1").arg(path));  // i18n: as is
    }
    if (req.value(QStringLiteral("image")).toBool()) {
        const QImage img = diagramImage(sheetOf(cardStyle), 2);
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        out["png"] = QString::fromLatin1(png.toBase64());
    }
    out["table"] = QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(sc::toJson(t)))).object();
    if (m_schedulePanel) m_schedulePanel->documentChanged(true);
    return out;
}

QJsonObject MainWindow::scheduleUiRequest(const QJsonObject& req)
{
    showSchedulePanel();
    if (!m_schedulePanel) return {{"ok", false}, {"error", "no schedule panel"}};  // i18n: as is
    if (req.contains(QStringLiteral("all"))) m_schedulePanel->setShowingAll(req.value(QStringLiteral("all")).toBool());
    if (req.value(QStringLiteral("rebase")).toBool()) m_schedulePanel->rebase();
    m_schedulePanel->documentChanged(true);
    QJsonObject o{{"ok", true}};
    if (const QString path = req.value(QStringLiteral("grab")).toString(); !path.isEmpty()) {
        QCoreApplication::processEvents();
        o["saved"] = m_schedulePanel->grab().save(path);
    }
    if (const QString path = req.value(QStringLiteral("picture")).toString(); !path.isEmpty())
        o["saved"] = m_schedulePanel->picture(req.value(QStringLiteral("width")).toInt(300)).save(path);
    o["failing"] = m_schedulePanel->table().failing;
    o["gfa_m2"] = m_schedulePanel->table().gfa;
    return o;
}
