// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67E (docs/commands/batch67_vehicles.md "67E"): the Vehicle window in the main window (VehicleDesign, the Vehicle
// tab's button, Tools > Vehicle Design...) and reference_image op=vehicle (cmd vehicle_image): a side view, and a front
// view when given, read back into the package (core/VehicleRead.h) and the Vehicle line it comes to.
#include <QFileInfo>
#include <QImage>
#include <QJsonObject>
#include <QStringList>
#include <opennurbs.h>

#include "Language.h"
#include "MainWindow.h"
#include "VehicleWindow.h"
#include "core/Document.h"
#include "core/VehicleRead.h"

namespace {

QJsonObject fail(const QString& why) { return {{"ok", false}, {"error", why}}; }  // i18n: as is (for the AI client)

double unitsPerMetreOf(const dn::Document& doc) { return ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units()); }

bool loadRgb(const QString& path, dn::RgbImage& out, QString& why)
{
    QImage img(path);
    if (img.isNull()) {
        why = QStringLiteral("could not read the image %1.").arg(path);
        return false;
    }
    img = img.convertToFormat(QImage::Format_RGB32);
    out.width = img.width(), out.height = img.height();
    out.pixels.resize(size_t(out.width) * size_t(out.height));
    for (int y = 0; y < out.height; ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < out.width; ++x) out.pixels[size_t(y) * size_t(out.width) + size_t(x)] = row[x] & 0xffffffu;
    }
    return true;
}

}  // namespace

void MainWindow::showVehicleWindow()
{
    if (!m_vehicleWindow) {
        VehicleWindow::Hooks h;
        h.unitsPerMetre = [this] { return unitsPerMetreOf(m_doc); };
        h.build = [this](const QString& line) -> QString {
            if (m_runner.active()) return qtr("%1 is still running: finish it first.", QString::fromStdString(m_runner.runningName()));
            const QString rest = line.section(QLatin1Char(' '), 1);
            m_runner.start("Vehicle", rest.toStdString());
            runZoom(QStringLiteral("view.zoom.zoom_extents_all"));
            return qtr("Built in the model with %1 (one undo step; select it and Vehicle Edit to change it).", line);
        };
        m_vehicleWindow = new VehicleWindow(this, std::move(h));
    }
    m_vehicleWindow->show();
    m_vehicleWindow->raise();
    m_vehicleWindow->activateWindow();
}

bool MainWindow::runVehicleDesignCommand(const QString& text)
{
    const QStringList words = text.split(u' ', Qt::SkipEmptyParts);
    if (words.size() != 1 || words.first().compare(QStringLiteral("VehicleDesign"), Qt::CaseInsensitive) != 0) return false;
    showVehicleWindow();
    say(qtr("VehicleDesign: the Vehicle window. Pick the category and its form language, drag the proportions, tick languages to compare, "
            "then Build in the model (typed: Vehicle Type=sedan Language=wedge Wheelbase=...)."));
    return true;
}

QJsonObject MainWindow::vehicleImageRequest(const QJsonObject& req)
{
    namespace vh = dn::vehicle;
    const QString path = req.value(QStringLiteral("path")).toString().trimmed();
    if (path.isEmpty()) return fail(QStringLiteral("op=vehicle needs path= (a side view of the vehicle on a plain background: a whole path)."));
    dn::RgbImage side;
    QString why;
    if (!loadRgb(path, side, why)) return fail(why);
    vh::ReadOptions o;
    o.wheelD = req.value(QStringLiteral("wheel_d")).toDouble(0);
    o.length = req.value(QStringLiteral("length")).toDouble(0);
    o.category = req.value(QStringLiteral("category")).toString().toStdString();
    if (!o.category.empty() && vh::idOf(o.category).empty()) return fail(QStringLiteral("op=vehicle: no category \"%1\" (Vehicle List names them).").arg(QString::fromStdString(o.category)));
    const QString facing = req.value(QStringLiteral("facing")).toString();
    o.facing = facing == u"right" ? 1 : facing == u"left" ? -1 : 0;
    vh::SideReading r = vh::readSideView(side, o);
    if (!r.ok) return fail(QStringLiteral("op=vehicle: could not read %1: %2").arg(QFileInfo(path).fileName(), QString::fromStdString(r.why)));
    if (const QString front = req.value(QStringLiteral("front")).toString().trimmed(); !front.isEmpty()) {
        dn::RgbImage fr;
        if (!loadRgb(front, fr, why)) return fail(why);
        vh::readFrontView(fr, r.values["roof"], r.values, r.notes);
    }
    const std::string language = req.value(QStringLiteral("language")).toString().toStdString();
    const QString line = QString::fromStdString(vh::readingCommand(r, unitsPerMetreOf(m_doc), language));
    QString t = QStringLiteral("Read in the modeling logic's order. Relations: %1 wheels on the ground, facing %2. Masses:\n")
                    .arg(r.wheels.size())
                    .arg(r.facingRight ? QStringLiteral("right") : QStringLiteral("left"));
    t += QString::fromStdString(r.text());
    t += QStringLiteral("\nThe command the numbers come to (the 67B body is grown on the package; lengths in the model's units):\n  %1").arg(line);
    t += QStringLiteral("\nThen: build=true (or run_command the line), screenshot from the side, reference_image op=place view=Right path=... and op=overlay to "
                        "compare; details last (VehicleStyle Language= for a form language, VehiclePart for parts).");
    return {{"ok", true}, {"text", t}, {"line", line}};
}
