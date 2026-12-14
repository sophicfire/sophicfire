// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72C (docs/commands/batch72_node_ecosystem.md, "72C 设计空间"): the main window's side of exploring a design space:
// the control channel's `explore` (MCP's explore tool) handed to the node editor's Explore window (ExploreUi.cpp), and the
// hook that saves a solution as an asset of the user's library (71E).
#include <QDir>
#include <QJsonObject>
#include <QStandardPaths>

#include "ExploreUi.h"
#include "Language.h"
#include "MainWindow.h"
#include "NodeEditor.h"
#include "core/Assets.h"

namespace {
QString exploreSettingsBase()
{
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    return !own.isEmpty() ? own : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}
}  // namespace

void MainWindow::installExploreHooks()
{
    exploreHooks().saveAsset = [this](const QString& name, const std::vector<std::shared_ptr<const ON_Geometry>>& geometry, const QStringList& tags,
                                      const QString& description, QString* why) -> QString {
        // The solution's geometry added for a moment (so the asset is saved from objects, as 71E saves), then taken out
        // again: the model is as it was, the asset (a .3dm of copies) stays in the user's library.
        m_doc.beginUndo("Explore: save as asset");
        std::vector<dn::ObjectId> ids;
        for (const auto& g : geometry)
            if (g)
                if (const dn::ObjectId id = m_doc.add(*g)) ids.push_back(id);
        dn::assets::SaveRequest r;
        r.kind = "object";
        r.name = name.toStdString();
        r.category = "Explored";
        r.categoryZh = "探索方案";
        for (const QString& t : tags) r.tags.push_back(t.toStdString());
        r.description = description.toStdString();
        r.author = "Sophicfire Explore";
        r.ids = ids;
        std::string w;
        const auto saved = ids.empty() ? std::nullopt : dn::assets::save(m_doc, r, QDir(exploreSettingsBase()).filePath(QStringLiteral("assets")).toStdString(), &w);
        m_doc.cancelUndo();
        if (!saved) {
            if (why) *why = ids.empty() ? qtr("The solution has no geometry to save.") : QString::fromStdString(w);
            return {};
        }
        return QString::fromStdString(saved->key());
    };
}

QJsonObject MainWindow::exploreControl(const QJsonObject& req)
{
    NodeEditorWindow* ed = nodeEditor(true);
    installExploreHooks();
    return exploreRequest(ed, req);
}
