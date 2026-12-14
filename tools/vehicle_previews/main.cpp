// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67A (docs/commands/batch67_vehicles.md "67A"): the vehicle categories' reference pictures without a window. Each
// category's package at its test size (core/Vehicle.h) drawn in the house line drawing (src/JewelrySheetPaint.h paints a
// diagram sheet into a square), from the side and three-quarters from the front.
//   dnurbs_vehicle_previews --sheet OUTDIR [id ...]   one reference sheet a category, <id>.png: its name, the two views,
//                                                    its criteria and its check under them (for people; never committed)
//   dnurbs_vehicle_previews --tiles OUTDIR [id ...]   for the blind test: each view alone, in greys and with no name,
//                                                    <id>__side.png and <id>__three_quarter.png
//   dnurbs_vehicle_previews --contact OUT.png [id ...] every category on one sheet, four a row, each with its id
//   dnurbs_vehicle_previews --zebra OUT.png [id ...]   card 67B: the body surfaces under strip lights along the vehicle
//                                                    (black and white stripes every 8 degrees of the normal round x),
//                                                    three-quarters from the front, three a row
//   dnurbs_vehicle_previews --parts OUT.png           card 67C: every part kind on one sheet (the face kinds on a box)
//   (--detail=basic|none before the mode: the packages with fewer parts)
// Card 67D: an id may be CATEGORY@LANGUAGE (sedan@wedge): the category shaped by a form language.
//   dnurbs_vehicle_previews --lang-contact OUT.png ID ...  each id from the side and three-quarters, two a row
//   dnurbs_vehicle_previews --calibrate                   each language on its test categories: the measures, its own fit
//                                                        and its close relatives' criteria on it (for setting criteria)
//   dnurbs_vehicle_previews --moves                       each move alone on its test category: its check before / after
// Card 67F: shaded pictures (shaded.h) where the car's anatomy reads (glass dark, pillars and body light, lamps, grille,
// wipers, mirrors, handles each in their colour).
//   dnurbs_vehicle_previews --anatomy OUTDIR [id ...]     one sheet an id: the side, three-quarters front and rear, a
//                                                        close-up of the front, and check vehicle_anatomy under them
//   dnurbs_vehicle_previews --anatomy-tiles OUTDIR [id ...] each of those views alone with no name
//   dnurbs_vehicle_previews --anatomy-blind OUTDIR [id ...] the sheet with no name and no check (the blind test)
//   dnurbs_vehicle_previews --anatomy-check id ...          check vehicle_anatomy as text
#include <QDir>
#include <QFont>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QPolygonF>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "DiagramPaint.h"
#include "JewelrySheetPaint.h"
#include "core/Diagram.h"
#include "core/MoreIntersect.h"
#include "core/Vehicle.h"
#include "core/VehicleLanguage.h"
#include "core/VehicleParts.h"
#include "core/VehicleRead.h"
#include "core/VehicleSheet.h"
#include "core/VehicleAnatomy.h"
#include "shaded.h"

namespace vh = dn::vehicle;

namespace {

// Card 67D: the form languages' pictures leave out what sits inside a closed body (people, power, luggage).
bool& outsideOnly()
{
    static bool b = false;
    return b;
}

// Card 67E: the drawing is core/VehicleSheet.h's (shared with the Vehicle window).
dn::DiagramSheet sheetOf(const vh::Package& pk, const ON_3dVector& from) { return vh::vehicleSheet(pk, from, outsideOnly()); }

const ON_3dVector kSide(0.0, -1.0, 0.04), kThreeQuarter(0.85, -1.0, 0.55);

std::vector<std::string> idsFrom(int argc, char** argv, int first)
{
    std::vector<std::string> ids;
    for (int i = first; i < argc; ++i) ids.push_back(argv[i]);
    if (ids.empty()) ids = vh::ids();
    return ids;
}

std::string& detailWanted()
{
    static std::string d = "full";
    return d;
}

// "sedan" a category; card 67D: "sedan@wedge" a category shaped by a form language.
bool buildOf(const std::string& id, vh::Package& pk)
{
    vh::Params p;
    p.category = id;
    if (const size_t at = id.find('@'); at != std::string::npos) p.category = id.substr(0, at), p.language = id.substr(at + 1);
    p.detail = detailWanted();
    std::string why;
    if (!vh::build(p, pk, why)) {
        std::fprintf(stderr, "%s: %s\n", id.c_str(), why.c_str());
        return false;
    }
    return true;
}

}  // namespace

// The body surfaces as zebra stripes: each shell meshed, its triangles painted far to near in a stripe's colour.
QImage zebraImage(const vh::Package& pk, int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(233, 233, 229));
    const ON_3dVector from(0.85, -1.0, 0.45);
    ON_3dVector f = -from;
    f.Unitize();
    ON_3dVector r = ON_CrossProduct(f, ON_3dVector::ZAxis);
    r.Unitize();
    const ON_3dVector u = ON_CrossProduct(r, f);
    struct Tri {
        QPolygonF poly;
        double depth;
        QColor colour;
    };
    std::vector<Tri> tris;
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const vh::Part& part : pk.parts) {
        const bool shell = part.role == "shell", other = part.role == "wheel" || part.role == "window";
        if (!part.geometry || part.hidden || !(shell || other)) continue;
        const ON_Brep* b = ON_Brep::Cast(part.geometry.get());
        if (!b) continue;
        std::unique_ptr<ON_Mesh> owned = dn::meshOfBrep(*b, 0.002);
        for (int mi = 0; mi < 1; ++mi) {
            ON_Mesh* m = owned.get();
            if (!m) continue;
            m->ConvertQuadsToTriangles();
            if (!m->HasVertexNormals()) m->ComputeVertexNormals();
            for (int fi = 0; fi < m->FaceCount(); ++fi) {
                const ON_MeshFace& fc = m->m_F[fi];
                ON_3dPoint c(0, 0, 0);
                ON_3dVector n(0, 0, 0);
                QPolygonF poly;
                for (int k = 0; k < 3; ++k) {
                    const ON_3dPoint q(m->m_V[fc.vi[k]]);
                    c += q / 3.0;
                    n += ON_3dVector(m->m_N[fc.vi[k]]);
                    const double px = q * r, py = q * u;
                    poly << QPointF(px, py);
                    x0 = std::min(x0, px), x1 = std::max(x1, px), y0 = std::min(y0, py), y1 = std::max(y1, py);
                }
                n.Unitize();
                QColor col;
                if (!shell) {
                    col = part.role == "window" ? QColor(70, 90, 105) : QColor(45, 47, 52);
                } else {
                    const double hdeg = std::atan2(n.y, n.z) * 180.0 / ON_PI;
                    const int stripe = int(std::floor(hdeg / 8.0));
                    const double shade = 0.7 + 0.3 * std::fabs(n * f);
                    col = (stripe & 1) ? QColor(int(30 * shade), int(30 * shade), int(34 * shade)) : QColor(int(250 * shade), int(250 * shade), int(246 * shade));
                }
                tris.push_back({poly, c * f, col});
            }
        }
    }
    std::sort(tris.begin(), tris.end(), [](const Tri& a, const Tri& b) { return a.depth > b.depth; });
    const double sc = 0.9 * std::min(w / std::max(1e-9, x1 - x0), h / std::max(1e-9, y1 - y0));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(Qt::NoPen);
    for (Tri& t : tris) {
        QPolygonF q;
        for (const QPointF& a : t.poly) q << QPointF(w / 2.0 + (a.x() - (x0 + x1) / 2) * sc, h / 2.0 - (a.y() - (y0 + y1) / 2) * sc);
        p.setBrush(t.colour);
        p.drawPolygon(q);
    }
    p.end();
    return img;
}

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    loadDiagramFonts();
    if (argc > 1 && std::strncmp(argv[1], "--detail=", 9) == 0) {
        detailWanted() = argv[1] + 9;
        ++argv;
        --argc;
    }
    if (argc < 3) {
        std::fprintf(stderr, "usage: dnurbs_vehicle_previews --sheet OUTDIR [id ...] | --tiles OUTDIR [id ...] | --contact OUT.png [id ...]\n");
        return 2;
    }
    const std::string mode = argv[1];
    const int px = 420;
    if (mode == "--anatomy-check") {
        // check vehicle_anatomy as text, one id after another (argv[2] on).
        for (int i = 2; i < argc; ++i) {
            vh::Package pk;
            if (!buildOf(argv[i], pk)) continue;
            std::printf("%s\n%s\n%s\n", argv[i], vh::checkText(vh::checkAnatomy(pk), "vehicle_anatomy").c_str(), vh::checkText(vh::checkSurface(pk), "vehicle_surface").c_str());
        }
        return 0;
    }
    if (mode == "--anatomy" || mode == "--anatomy-tiles" || mode == "--anatomy-blind") {
        const bool blind = mode == "--anatomy-blind";
        QDir().mkpath(argv[2]);
        const ON_3dVector side(0, -1, 0.03), front(0.9, -1, 0.42), rear(-0.9, -1, 0.42), close(1, -0.6, 0.5);
        for (const std::string& id : idsFrom(argc, argv, 3)) {
            vh::Package pk;
            if (!buildOf(id, pk)) continue;
            const double xClose = pk.family == "car" ? pk.n("wheelbase") - pk.n("cowl") - 0.45 : -1e300;
            const QImage a = shadedVehicle(pk, side, 1400, 470), b = shadedVehicle(pk, front, 700, 520), c = shadedVehicle(pk, rear, 700, 520),
                         d = shadedVehicle(pk, close, 700, 520, xClose);
            if (mode == "--anatomy-tiles") {
                const std::string base = std::string(argv[2]) + "/" + id;
                a.save(QString::fromStdString(base + "__side.png"));
                b.save(QString::fromStdString(base + "__front34.png"));
                c.save(QString::fromStdString(base + "__rear34.png"));
                d.save(QString::fromStdString(base + "__front_close.png"));
                std::printf("%s\n", id.c_str());
                continue;
            }
            std::string text;
            if (!blind) text = vh::checkText(vh::checkAnatomy(pk), "vehicle_anatomy");
            QImage img(1400, 40 + 470 + 520 + 520, QImage::Format_RGB32);
            img.fill(QColor(236, 236, 232));
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing);
            p.drawImage(QPoint(0, 40), a);
            p.drawImage(QPoint(0, 510), b);
            p.drawImage(QPoint(700, 510), c);
            p.drawImage(QPoint(0, 1030), d);
            QFont f;
            f.setPixelSize(20);
            p.setFont(f);
            p.setPen(QColor(23, 25, 28));
            char head[300];
            std::snprintf(head, sizeof head, "%s  %s  (%s, length %.2f m)", pk.name.c_str(), pk.nameZh.c_str(), id.c_str(), pk.n("length"));
            if (!blind) p.drawText(QRect(12, 6, 1376, 30), Qt::AlignLeft | Qt::AlignVCenter, QString::fromUtf8(head));
            f.setPixelSize(12);
            p.setFont(f);
            p.setPen(QColor(60, 60, 60));
            p.drawText(QRect(712, 1036, 680, 510), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, QString::fromStdString(text));
            p.end();
            img.save(QString::fromStdString(std::string(argv[2]) + "/" + id + ".png"));
            std::printf("%s\n", id.c_str());
        }
        return 0;
    }
    if (mode == "--tiles") {
        QDir().mkpath(argv[2]);
        for (const std::string& id : idsFrom(argc, argv, 3)) {
            vh::Package pk;
            if (!buildOf(id, pk)) continue;
            for (const auto& [name, from] : {std::pair{"side", kSide}, {"three_quarter", kThreeQuarter}}) {
                QImage img = jewelryTileImage(sheetOf(pk, from), px).convertToFormat(QImage::Format_Grayscale8);
                img.save(QString::fromStdString(std::string(argv[2]) + "/" + id + "__" + name + ".png"));
            }
            std::printf("%s\n", id.c_str());
        }
        return 0;
    }
    if (mode == "--sheet") {
        QDir().mkpath(argv[2]);
        for (const std::string& id : idsFrom(argc, argv, 3)) {
            vh::Package pk;
            if (!buildOf(id, pk)) continue;
            const auto fit = vh::fitId(pk, id);
            const auto items = vh::check(pk);
            std::string text = fit.text() + "\n" + vh::checkText(items);
            const int textH = 18 * int(std::count(text.begin(), text.end(), '\n') + 2);
            QImage img(2 * px, 40 + px + textH, QImage::Format_RGB32);
            img.fill(QColor(233, 233, 229));
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing);
            p.drawImage(QPoint(0, 40), jewelryTileImage(sheetOf(pk, kSide), px));
            p.drawImage(QPoint(px, 40), jewelryTileImage(sheetOf(pk, kThreeQuarter), px));
            QFont f;
            f.setPixelSize(20);
            p.setFont(f);
            p.setPen(QColor(23, 25, 28));
            char head[300];
            std::snprintf(head, sizeof head, "%s  %s  (%s, length %.2f m)", pk.name.c_str(), pk.nameZh.c_str(), id.c_str(), pk.n("length"));
            p.drawText(QRect(12, 6, 2 * px - 24, 30), Qt::AlignLeft | Qt::AlignVCenter, QString::fromUtf8(head));
            f.setPixelSize(13);
            p.setFont(f);
            p.setPen(QColor(70, 70, 70));
            p.drawText(QRect(12, 44 + px, 2 * px - 24, textH), Qt::AlignLeft | Qt::AlignTop, QString::fromStdString(text));
            p.end();
            img.save(QString::fromStdString(std::string(argv[2]) + "/" + id + ".png"));
            std::printf("%s: criteria %d of %d, check %d items\n", id.c_str(), fit.passed, fit.total(), int(items.size()));
        }
        return 0;
    }
    if (mode == "--zebra") {
        const auto ids = idsFrom(argc, argv, 3);
        const int cols = 3, tw = 420, th = 280, label = 22;
        const int rows = (int(ids.size()) + cols - 1) / cols;
        QImage img(cols * tw, rows * (th + label), QImage::Format_RGB32);
        img.fill(QColor(233, 233, 229));
        QPainter p(&img);
        QFont f;
        f.setPixelSize(14);
        p.setFont(f);
        for (size_t i = 0; i < ids.size(); ++i) {
            vh::Package pk;
            if (!buildOf(ids[i], pk)) continue;
            const int x = int(i % cols) * tw, y = int(i / cols) * (th + label);
            p.drawImage(QPoint(x, y), zebraImage(pk, tw, th));
            p.setPen(QColor(90, 90, 90));
            p.drawText(QRect(x, y + th, tw, label), Qt::AlignCenter, QString::fromStdString(ids[i]));
        }
        p.end();
        img.save(QString::fromUtf8(argv[2]));
        return 0;
    }
    // Card 67D: the form languages.
    if (mode == "--calibrate") {
        // Each language on its test categories: its measures and its own fit; each close relative's criteria on it.
        using Json = vh::Json;
        std::set<std::string> names;
        for (const std::string& id : vh::languageIds()) {
            Json e;
            std::string why;
            vh::library().resolve(id, e, why);
            if (const Json* r = e.get("recognition"))
                if (const Json* c = r->get("criteria"))
                    for (const Json& x : c->items) names.insert(x.str("measure"));
        }
        std::vector<std::string> base;
        for (const std::string& id : vh::languageIds())
            for (const std::string& c : vh::languageTests(id)) base.push_back(c);
        std::sort(base.begin(), base.end());
        base.erase(std::unique(base.begin(), base.end()), base.end());
        std::map<std::string, double> m;
        auto row = [&](const std::string& label, const vh::Package& pk) {
            m = vh::measure(pk);
            std::printf("%-34s", label.c_str());
            for (const std::string& n : names)
                if (auto it = m.find(n); it != m.end()) std::printf(" %s=%.3g", n.c_str(), it->second);
            std::printf("\n");
            std::fflush(stdout);
        };
        // A language's criteria on the measures just taken.
        auto fitOn = [&](const std::string& id) {
            Json e;
            std::string why;
            vh::library().resolve(id, e, why);
            int pass = 0, total = 0;
            std::string misses;
            if (const Json* r = e.get("recognition"))
                if (const Json* c = r->get("criteria"))
                    for (const Json& x : c->items) {
                        ++total;
                        const std::string n = x.str("measure");
                        auto it = m.find(n);
                        bool ok = it != m.end();
                        if (ok && x.get("min")) ok = it->second >= x.get("min")->n - 1e-9;
                        if (ok && x.get("max")) ok = it->second <= x.get("max")->n + 1e-9;
                        pass += ok;
                        if (!ok) misses += "  [" + n + " " + (it == m.end() ? std::string("-") : std::to_string(it->second)) + "]";
                    }
            std::printf("    fit %-20s %d/%d%s\n", id.c_str(), pass, total, misses.c_str());
        };
        for (const std::string& c : base) {
            vh::Package pk;
            if (buildOf(c, pk)) row(c + " (no language)", pk);
        }
        for (const std::string& g : vh::languageGroups())
            for (const std::string& id : vh::languageGroupMembers(g))
                for (const std::string& c : vh::languageTests(id)) {
                    vh::Package pk;
                    if (!buildOf(c + "@" + id, pk)) continue;
                    row(c + "@" + id, pk);
                    for (const std::string& other : vh::languageGroupMembers(g)) fitOn(other);
                }
        return 0;
    }
    if (mode == "--measure") {
        vh::Package pk;
        if (!buildOf(argv[2], pk)) return 1;
        std::fprintf(stderr, "built\n");
        for (const auto& [k, v] : vh::measure(pk)) std::printf("%s=%.4g\n", k.c_str(), v);
        return 0;
    }
    if (mode == "--parts-of") {
        // The parts of one id with their boxes (for checking a measure).
        vh::Package pk;
        if (!buildOf(argv[2], pk)) return 1;
        for (const vh::Part& x : pk.parts) {
            if (!x.geometry) continue;
            const ON_BoundingBox b = x.geometry->BoundingBox();
            std::printf("%-10s %-28s x %.3f..%.3f y %.3f..%.3f z %.3f..%.3f%s\n", x.role.c_str(), x.name.c_str(), b.m_min.x, b.m_max.x, b.m_min.y, b.m_max.y, b.m_min.z,
                        b.m_max.z, x.hidden ? " hidden" : "");
            if (const ON_Brep* br = ON_Brep::Cast(x.geometry.get()); br && x.name == "headlamps")
                for (int i = 0; i < br->m_F.Count(); ++i) {
                    const ON_BoundingBox fb = br->m_F[i].BoundingBox();
                    std::printf("     face %d y %.3f..%.3f z %.3f..%.3f x %.3f..%.3f\n", i, fb.m_min.y, fb.m_max.y, fb.m_min.z, fb.m_max.z, fb.m_min.x, fb.m_max.x);
                }
        }
        for (const std::string& n : pk.notes) std::printf("note: %s\n", n.c_str());
        return 0;
    }
    if (mode == "--score") {
        // Card 67E: the final scoring: every category, and every language on each of its test categories: criteria passed,
        // check vehicle_package and check vehicle_surface items failed.
        std::vector<std::string> all = vh::ids();
        for (const std::string& l : vh::languageIds())
            for (const std::string& c : vh::languageTests(l)) all.push_back(c + "@" + l);
        int crit = 0, critOf = 0, pkOk = 0, sfOk = 0, n = 0;
        for (const std::string& id : all) {
            vh::Package pk;
            if (!buildOf(id, pk)) continue;
            const size_t at = id.find('@');
            const auto f = vh::fitId(pk, at == std::string::npos ? id : id.substr(at + 1));
            int pf = 0, sf = 0;
            std::string sfails;
            for (const auto& it : vh::check(pk))
                if (it.level == "fail") ++pf, sfails += " " + it.item;
            for (const auto& it : vh::checkSurface(pk))
                if (it.level == "fail") ++sf, sfails += " " + it.item;
            crit += f.passed, critOf += f.total(), pkOk += pf == 0, sfOk += sf == 0, ++n;
            std::printf("%-34s criteria %d/%d  package fails %d  surface fails %d%s\n", id.c_str(), f.passed, f.total(), pf, sf, sfails.c_str());
        }
        std::printf("TOTAL %d builds: criteria %d/%d, package checks clean %d/%d, reflection checks clean %d/%d\n", n, crit, critOf, pkOk, n, sfOk, n);
        return 0;
    }
    if (mode == "--moves") {
        // Each move alone on its test category: its check's measure before and after.
        int bad = 0;
        for (const vh::LanguageMove& mv : vh::languageMoves()) {
            vh::Params p;
            p.category = mv.test;
            vh::Package a, b;
            std::string why;
            if (!vh::build(p, a, why)) continue;
            std::map<std::string, double> num = a.num, pv;
            vh::Params q = p;
            if (!vh::applyMove(mv.name, 1, 0, p, a.family, num, pv, why)) {
                std::printf("%-20s %s\n", mv.name.c_str(), why.c_str());
                continue;
            }
            for (const auto& [k, v] : num)
                if (!a.num.count(k) || std::fabs(a.num.at(k) - v) > 1e-12) q.values[k] = v;
            q.values.erase("length");
            q.partValues = pv;
            if (!vh::build(q, b, why)) {
                std::printf("%-20s not built: %s\n", mv.name.c_str(), why.c_str());
                continue;
            }
            const auto ma = vh::measure(a), mb = vh::measure(b);
            const double va = ma.count(mv.measure) ? ma.at(mv.measure) : NAN, vb = mb.count(mv.measure) ? mb.at(mv.measure) : NAN;
            const bool ok = mv.change > 0 ? vb - va >= mv.change - 1e-9 : vb - va <= mv.change + 1e-9;
            bad += !ok;
            std::printf("%-20s %-18s %8.3f -> %8.3f (change %+.3f, needs %+.3f) %s\n", mv.name.c_str(), mv.measure.c_str(), va, vb, vb - va, mv.change, ok ? "ok" : "MISS");
        }
        std::printf("%d moves miss their check\n", bad);
        return 0;
    }
    if (mode == "--lang-contact" || mode == "--lang-tiles") {
        outsideOnly() = true;
        if (mode == "--lang-tiles") {
            // For the blind test: each id's two views alone in greys, no name: <id>__side.png, <id>__three_quarter.png.
            QDir().mkpath(argv[2]);
            for (const std::string& id : idsFrom(argc, argv, 3)) {
                vh::Package pk;
                if (!buildOf(id, pk)) continue;
                for (const auto& [name, from] : {std::pair<const char*, ON_3dVector>{"side", kSide}, {"three_quarter", kThreeQuarter}}) {
                    QImage img = jewelryTileImage(sheetOf(pk, from), 420).convertToFormat(QImage::Format_Grayscale8);
                    img.save(QString::fromStdString(std::string(argv[2]) + "/" + id + "__" + name + ".png"));
                }
            }
            return 0;
        }
        // Each id (category@language) from the side and three-quarters from the front, labelled.
        const auto ids = idsFrom(argc, argv, 3);
        const int cols = 2, t = 300, label = 22;
        const int rows = (int(ids.size()) + cols - 1) / cols;
        QImage img(cols * 2 * t, rows * (t + label), QImage::Format_RGB32);
        img.fill(QColor(233, 233, 229));
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        QFont f;
        f.setPixelSize(15);
        p.setFont(f);
        for (size_t i = 0; i < ids.size(); ++i) {
            vh::Package pk;
            if (!buildOf(ids[i], pk)) continue;
            const int x = int(i % cols) * 2 * t, y = int(i / cols) * (t + label);
            p.drawImage(QPoint(x, y), jewelryTileImage(sheetOf(pk, kSide), t));
            p.drawImage(QPoint(x + t, y), jewelryTileImage(sheetOf(pk, kThreeQuarter), t));
            p.setPen(QColor(90, 90, 90));
            p.drawText(QRect(x, y + t, 2 * t, label), Qt::AlignCenter, QString::fromStdString(ids[i]));
        }
        p.end();
        img.save(QString::fromUtf8(argv[2]));
        return 0;
    }
    if (mode == "--contact") {
        const auto ids = idsFrom(argc, argv, 3);
        const int cols = 4, t = 260, label = 22;
        const int rows = (int(ids.size()) + cols - 1) / cols;
        QImage img(cols * t, rows * (t + label), QImage::Format_RGB32);
        img.fill(QColor(233, 233, 229));
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        QFont f;
        f.setPixelSize(14);
        p.setFont(f);
        for (size_t i = 0; i < ids.size(); ++i) {
            vh::Package pk;
            if (!buildOf(ids[i], pk)) continue;
            const int x = int(i % cols) * t, y = int(i / cols) * (t + label);
            p.drawImage(QPoint(x, y), jewelryTileImage(sheetOf(pk, kThreeQuarter), t));
            p.setPen(QColor(90, 90, 90));
            p.drawText(QRect(x, y + t, t, label), Qt::AlignCenter, QString::fromStdString(ids[i]));
        }
        p.end();
        img.save(QString::fromUtf8(argv[2]));
        return 0;
    }
    if (mode == "--parts") {
        // Each kind in a tile: made in its own frame (its z turned towards the viewer), or on a box's face.
        const auto& kinds = vh::partKinds();
        const int cols = 4, t = 260, label = 22;
        const int rows = (int(kinds.size()) + cols - 1) / cols;
        QImage img(cols * t, rows * (t + label), QImage::Format_RGB32);
        img.fill(QColor(233, 233, 229));
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        QFont f;
        f.setPixelSize(14);
        p.setFont(f);
        for (size_t i = 0; i < kinds.size(); ++i) {
            const vh::PartKind& k = kinds[i];
            vh::Package pk;
            vh::PartSpec spec;
            spec.kind = k.id;
            std::string why;
            std::unique_ptr<ON_Brep> part;
            std::string label2 = k.id;
            if (k.fromFace) {
                // A box body 4 x 2 x 1.5, the part on one of its faces by name.
                const ON_3dPoint c[8] = {ON_3dPoint(0, -1, 0), ON_3dPoint(4, -1, 0), ON_3dPoint(4, 1, 0), ON_3dPoint(0, 1, 0),
                                         ON_3dPoint(0, -1, 1.5), ON_3dPoint(4, -1, 1.5), ON_3dPoint(4, 1, 1.5), ON_3dPoint(0, 1, 1.5)};
                std::unique_ptr<ON_Brep> body(ON_BrepBox(c));
                if (body && body->SolidOrientation() < 0) body->Flip();
                vh::Spot spot;
                spot.face = k.id == "windows" || k.id == "portholes" ? "side.south" : "top";
                if (k.id == "windows") spec.v = {{"count", 6}};
                part = vh::makePartOn(spec, *body, nullptr, spot, why);
                vh::Part b;
                b.geometry = std::shared_ptr<const ON_Geometry>(body.release());
                b.role = "body";
                pk.parts.push_back(b);
                label2 += " on " + spot.face;
            } else {
                ON_Plane frame(ON_3dPoint::Origin, ON_3dVector(0.0, 1.0, 0.0), ON_3dVector(0.0, 0.0, 1.0));  // z = +x, towards the viewer
                if (k.id == "rotor" || k.id == "mast" || k.id == "sail") frame = ON_Plane::World_xy;
                if (k.id == "sail") frame = ON_Plane(ON_3dPoint::Origin, ON_3dVector(-1.0, 0.0, 0.0), ON_3dVector(0.0, 0.0, 1.0));
                if (k.id == "gear") frame = ON_Plane(ON_3dPoint::Origin, ON_3dVector(0.0, 1.0, 0.0), ON_3dVector(1.0, 0.0, 0.0));
                part = vh::makePart(spec, frame, why);
            }
            if (!part) {
                std::fprintf(stderr, "%s: %s\n", k.id.c_str(), why.c_str());
                continue;
            }
            vh::Part pp;
            pp.geometry = std::shared_ptr<const ON_Geometry>(part.release());
            pp.role = k.role;
            pk.parts.push_back(pp);
            const int x = int(i % cols) * t, y = int(i / cols) * (t + label);
            p.drawImage(QPoint(x, y), jewelryTileImage(sheetOf(pk, kThreeQuarter), t));
            p.setPen(QColor(90, 90, 90));
            p.drawText(QRect(x, y + t, t, label), Qt::AlignCenter, QString::fromStdString(label2));
        }
        p.end();
        img.save(QString::fromUtf8(argv[2]));
        return 0;
    }
    std::fprintf(stderr, "unknown mode %s\n", mode.c_str());
    return 2;
}
