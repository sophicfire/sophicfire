// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66A (docs/commands/batch66_jewelry_language.md "66A"): the Jewelry window in the main window. JewelryStyle typed
// alone (the Jewelry toolbar's button, Jewelry > Jewelry Types and Styles...) opens it; with options the command
// (core/commands/JewelryStyleCommand.cpp) runs as typed. The window shows; the main window gives it the selected ring
// circle and builds (JewelryStyle Style= Piece=).
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <opennurbs.h>
#include <cmath>
#include <string>
#include <vector>

#include "JewelryStyleWindow.h"
#include "Language.h"
#include "MainWindow.h"
#include "core/Document.h"
#include "core/Jewelry.h"
#include "core/JewelryPiece.h"
#include "core/JewelryStyle.h"

void MainWindow::showJewelryWindow(const std::vector<std::string>& ids)
{
    if (!m_jewelryWindow) {
        JewelryStyleWindow::Hooks h;
        // The ring a preview is made on: a selected closed circle (RingSize's inner circle).
        h.ring = [this] {
            JewelryStyleWindow::Ring r;
            r.scale = dn::mmToDoc(m_doc);
            for (dn::ObjectId id : m_doc.selected()) {
                const dn::Object* o = m_doc.find(id);
                const ON_Curve* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
                ON_Arc arc;
                if (c && c->IsClosed() && c->IsArc(nullptr, &arc, m_doc.absoluteTolerance()) && arc.IsCircle()) {
                    r.circle = ON_Circle(arc.Plane(), arc.Radius());
                    const double dmm = 2 * arc.Radius() / r.scale;
                    const auto us = dn::nearestRingSize("US", dmm);
                    r.what = us && std::fabs(us->diameter - dmm) < 0.1 ? qtr("the selected ring circle (US %1)", QString::fromStdString(us->size))
                                                                         : qtr("the selected ring circle (%1 mm inside)", QString::number(dmm, 'f', 2));
                    return r;
                }
            }
            r.error = qtr("Select a ring circle in the model first (RingSize makes one; its top is the circle's y axis).");
            return r;
        };
        h.build = [this](const std::string& id, const std::string& piece) -> QString {
            if (m_runner.active()) return qtr("%1 is still running: finish it first.", QString::fromStdString(m_runner.runningName()));
            // Card 66B: a type JewelryPiece knows is built whole by it (a selected ring circle gives the ring its size).
            if (const std::string type = dn::jewelry::piece::typeIdOf(id); !type.empty() && dn::jewelry::kindOfEntry(id) == "type") {
                m_runner.start("JewelryPiece", "Type=" + type);
                runZoom(QStringLiteral("view.zoom.zoom_extents_all"));
                return qtr("Built in the model with JewelryPiece Type=%1 (one undo step; select it and JewelryPiece Edit RingSize= Centre= to change it).",
                           QString::fromStdString(type));
            }
            std::string word = piece;
            if (!word.empty()) word[0] = char(std::toupper(static_cast<unsigned char>(word[0])));
            m_runner.start("JewelryStyle", "Style=" + id + " Piece=" + word);
            runZoom(QStringLiteral("view.zoom.zoom_extents_all"));
            return qtr("Built in the model with JewelryStyle Style=%1 Piece=%2 (one undo step; the command line gives its weight, carats and criteria).",
                       QString::fromStdString(id), QString::fromStdString(word));
        };
        m_jewelryWindow = new JewelryStyleWindow(this, std::move(h));
    }
    m_jewelryWindow->show();
    m_jewelryWindow->raise();
    m_jewelryWindow->activateWindow();
    m_jewelryWindow->showEntries(ids);
}

bool MainWindow::runJewelryStyleCommand(const QString& text)
{
    const QStringList words = text.split(u' ', Qt::SkipEmptyParts);
    if (words.size() != 1 || words.first().compare(QStringLiteral("JewelryStyle"), Qt::CaseInsensitive) != 0) return false;
    showJewelryWindow({});
    say(qtr("JewelryStyle: the Jewelry window. Tick types and styles on the left (up to 8) to compare them, then Build in the model "
            "(typed: JewelryStyle Style=art-deco Piece=Ring)."));
    return true;
}
