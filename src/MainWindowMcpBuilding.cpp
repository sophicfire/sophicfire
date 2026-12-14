// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35C (docs/commands/arch_objects_semantics.md): the window's side of MCP's read_building (control channel cmd
// "building", read only): the building recognised from the model and its semantics (core/ArchSemantics.h), with the
// arguments read by src/McpBuilding.cpp. The eval judge asks the same (tools/eval/evallib_arch.py).
// Card 50D: the components section (every door and window with its type, host and placement, and each type's
// window-to-wall ratio: core/arch/PlacementIntent.h).
#include "MainWindow.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "McpBuilding.h"
#include "core/ArchSemantics.h"
#include "core/DesignOptions.h"  // card OPT-AREA
#include "core/arch/MassBuilding.h"  // card 59G
#include "core/arch/MassRoles.h"     // card 74C1
#include "core/arch/RepeatUnit.h"    // card 74C3
#include "core/arch/PlacementIntent.h"

QJsonObject MainWindow::mcpBuildingRequest(const QJsonObject& req)
{
    QString why;
    dn::arch::BuildingQuery q = dnmcp::building::queryOf(req, why);
    if (!why.isEmpty()) return {{"ok", false}, {"error", why}};  // i18n: as is (for the AI client)
    // Card OPT-AREA: design options. The shared objects and each group's primary option are read (the hidden options were
    // read too before); option= reads that option's scheme.
    std::string readOption;
    if (const QString opt = req.value(QStringLiteral("option")).toString().trimmed(); !opt.isEmpty()) {
        const dn::options::Set set = dn::options::read(m_doc);
        std::string group, option = opt.toStdString();
        if (const qsizetype slash = opt.indexOf(QLatin1Char('/')); slash > 0) group = opt.left(slash).trimmed().toStdString(), option = opt.mid(slash + 1).trimmed().toStdString();
        std::vector<std::pair<std::string, std::string>> found;
        for (const auto& G : set.groups)
            if (group.empty() || set.find(group) == set.find(G.name))
                if (const int oi = G.find(option); oi >= 0) found.push_back({G.name, G.options[size_t(oi)].name});
        if (found.size() != 1)  // i18n: as is (for the AI client)
            return {{"ok", false},
                    {"error", found.empty() ? QStringLiteral("no design option %1 (design_options op=list names them).").arg(opt)
                                            : QStringLiteral("option %1 is in several groups: give \"group/option\".").arg(opt)}};
        q.recognize.counts = dn::options::optionFilter(m_doc, found[0].first, found[0].second);
        readOption = found[0].first + "/" + found[0].second;
    } else {
        q.recognize.counts = dn::options::modelFilter(m_doc);
    }
    QJsonObject r = QJsonDocument::fromJson(QByteArray::fromStdString(dn::arch::readBuilding(m_doc, q).json())).object();
    if (!readOption.empty()) r["design_option"] = QString::fromStdString(readOption);
    else if (q.recognize.counts) r["design_options"] = QStringLiteral("the shared objects and the primary options read (option= reads another)");
    // Card 50D: asked for, or (nothing asked) when the model has placed components.
    const bool want = q.include.count("components") || q.include.count("all") || (q.include.empty() && dn::place::say::anyPlaced(m_doc));
    if (want) {
        const dn::Info c = dn::place::say::reading(m_doc, q.limit);
        if (c.kind == dn::Info::Kind::Map) r["components"] = QJsonDocument::fromJson(QByteArray::fromStdString(c.json())).object();
        else r["components"] = QStringLiteral("none: no doors or windows in the model");  // i18n: as is (for the AI client)
    }
    // Card 59G: buildings BuildingFromMass made (no rooms, walls of the mass's own surface): their storeys, areas,
    // facade (59F's curtain wall and its panels) and roof; read as empty before (scoring 59E-2: 0 levels, 0 rooms).
    const bool massWanted = q.include.empty() || q.include.count("all") || q.include.count("summary") || q.include.count("levels") || q.include.count("facades");
    if (massWanted)
        if (const dn::Info mb = dn::arch::massbuilding::reading(m_doc, q.recognize.counts); mb.kind == dn::Info::Kind::List && !mb.list.empty()) {
            const QJsonArray arr = QJsonDocument::fromJson(QByteArray::fromStdString(mb.json())).array();
            r["mass_buildings"] = arr;
            QJsonObject sum = r.value(QStringLiteral("summary")).toObject();
            if (sum.value(QStringLiteral("levels")).toDouble() == 0 && sum.value(QStringLiteral("floor_area_m2")).toDouble() == 0) {
                double storeys = 0, gfa = 0;
                for (const QJsonValue& v : arr) {
                    storeys += v.toObject().value(QStringLiteral("storeys")).toArray().size();
                    gfa += v.toObject().value(QStringLiteral("gfa_m2")).toDouble();
                }
                sum["levels"] = storeys;
                sum["floor_area_m2"] = gfa;
                sum["buildings_from_mass"] = arr.size();
                r["summary"] = sum;
            }
        }
    // Card 74C1: the old and new parts (masses tagged existing / new, the pieces by role, existing_share, the joint).
    if (q.include.empty() || q.include.count("all") || q.include.count("summary"))
        if (const dn::json::Value on = dn::arch::roles::reading(m_doc); on.isObject())
            r["old_new"] = QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(on))).object();
    // Card 74C3: the repeated units (each set's arrangement, every unit's middle, foot, size and turn, the spacing).
    if (q.include.empty() || q.include.count("all") || q.include.count("summary"))
        if (const dn::json::Value us = dn::arch::repeat::reading(m_doc); us.isArray())
            r["repeated_units"] = QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(us))).array();
    r["ok"] = true;
    return r;
}
