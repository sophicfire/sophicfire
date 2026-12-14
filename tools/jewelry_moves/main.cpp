// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66C (docs/commands/batch66_jewelry_language.md "66C"): the jewelry moves on card 66A's four test pieces, before
// and after, as sheets (no window).
//   dnurbs_jewelry_moves OUTDIR [group ...]   OUTDIR/form66c_moves_<group>.png for each group (band, settings, surface,
//                                             finish, form): the first row the pieces before, then a row a move, each
//                                             piece in its column (a move a piece has nothing for is marked "n/a");
//                                             and on stdout a line a move and piece: parts, time, notes
//   dnurbs_jewelry_moves --list                the groups and their moves
//   dnurbs_jewelry_moves --3dm OUT.3dm         the finishes, metals and stone colours laid out for the viewport (open it
//                                             and look in the Rendered mode): each part with JewelryStyle's look
// Each tile is drawn at its own scale (src/JewelrySheetPaint.h); the row's label names the move and its parameters.
#include <QDir>
#include <QFont>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "JewelrySheetPaint.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/JewelryMoves.h"
#include "core/JewelryStyle.h"
#include "core/JewelryPreviews.h"
#include "core/nodes/Json.h"

namespace pv = dn::jewelry::previews;

namespace {

struct Demo {
    std::string move;     // the label
    std::string op;       // the move as JSON
    bool first = false;   // run before the base's moves (a band move), else after them
};
struct Group {
    std::string id, title;
    std::string base;     // the base's moves (JSON list items, comma separated)
    std::vector<Demo> demos;
};

const char* kHead =
    R"({"move": "plate", "outline": "oval", "size": 0.62, "thickness": 0.8, "on": ["pendant", "earrings", "bangle"]},)"
    R"({"move": "centre", "size": 6.5, "setting": "prongs", "prongs": 4, "rise": 0.55, "head": "none", "on": ["ring"]},)"
    R"({"move": "centre", "share": 0.62, "setting": "prongs", "prongs": 4, "rise": 0.55, "head": "none", "on": ["pendant", "earrings", "bangle"]})";
const char* kPlate = R"({"move": "plate", "outline": "cushion", "thickness": 0.9, "size": 0.95})";
const char* kPlateStone =
    R"({"move": "plate", "outline": "oval", "thickness": 0.9, "size": 0.9}, {"move": "centre", "share": 0.4, "setting": "bezel", "rise": 0.25})";

std::vector<Group> groups()
{
    return {
        {"band", "Shank and shoulders", kHead,
         {{"cathedral", R"({"move": "cathedral", "angle": 40, "rise": 0.8, "wire": 0.9})"},
          {"split", R"({"move": "split", "gap": 2.0, "span": 55})", true},
          {"twisted", R"({"move": "twisted", "wires": 2, "pitch": 5})", true},
          {"knife_edge", R"({"move": "knife_edge", "height": 1.3})", true},
          {"tapered", R"({"move": "tapered", "to": 0.55})", true}}},
        {"settings", "Settings", kHead,
         {{"halo", R"({"move": "halo", "ratio": 0.18})"},
          {"basket", R"({"move": "basket", "rails": 2})"},
          {"pierced_gallery", R"({"move": "pierced_gallery", "foils": 3})"},
          {"hidden_gallery", R"({"move": "hidden_gallery", "size": 1.1})"}}},
        {"surface", "Edges and surfaces", kPlate,
         {{"milgrain", R"({"move": "milgrain", "bead": 0.45, "rows": 2})"},
          {"filigree", R"({"move": "filigree", "wire": 0.34})"},
          {"granulation", R"({"move": "granulation", "bead": 0.55, "pattern": "triangles"})"},
          {"repousse", R"({"move": "repousse", "pattern": "flower", "count": 6, "height": 1.0})"},
          {"engraving scroll", R"({"move": "engraving", "pattern": "scroll", "width": 0.3, "depth": 0.12})"},
          {"engraving lines", R"({"move": "engraving", "pattern": "lines", "width": 0.22, "depth": 0.1, "pitch": 0.9})"}}},
        {"finish", "Finishes and metals (line drawing)", kPlateStone,
         {{"hammered", R"({"move": "hammered"})"},
          {"brushed", R"({"move": "brushed"})"},
          {"sandblast", R"({"move": "sandblast"})"},
          {"oxidised", R"({"move": "oxidised", "parts": "body"})"},
          {"two_tone", R"({"move": "two_tone", "metal": "18KW", "parts": "settings decor"})"}}},
        {"form", "Form", kPlate,
         {{"organic_cast", R"({"move": "organic_cast", "count": 8, "height": 1.3})"},
          {"geometric_stepped", R"({"move": "geometric_stepped", "count": 3, "sides": 4})"},
          {"overlapping", R"({"move": "overlapping", "shape": "leaf"})"},
          {"woven", R"({"move": "woven", "pitch": 1.6, "wire": 0.55})"},
          {"twisted_wire", R"({"move": "twisted_wire", "wire": 0.45, "where": "edge"})"}}},
    };
}

std::string entryJson(const std::string& id, const std::string& moves)
{
    return R"({"id": ")" + id + R"(", "about": {"name": ")" + id + R"(", "name_zh": ")" + id +
           R"(", "kind": "style", "group": "moves"}, "piece": {"metal": "18KY"}, "build": {"moves": [)" + moves + "]}}";
}

}  // namespace

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    dn::initOpenNurbs();
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s OUTDIR [group ...] | --list\n", argv[0]);
        return 2;
    }
    const auto all = groups();
    if (!std::strcmp(argv[1], "--list")) {
        for (const Group& g : all) {
            std::printf("%s:", g.id.c_str());
            for (const Demo& d : g.demos) std::printf(" %s", d.move.c_str());
            std::printf("\n");
        }
        return 0;
    }
    if (!std::strcmp(argv[1], "--3dm") && argc >= 3) {
        // The finishes and metals laid out for the viewport (Rendered mode): a row of pendants, one a finish, in yellow
        // gold; a row of rings, one a metal (and oxidised silver); a row of earrings, one a stone colour. Each part with
        // its look as JewelryStyle gives it (colour, Material, Material.Pattern).
        dn::Document doc;
        doc.setUnits(ON::LengthUnitSystem::Millimeters);
        auto place = [&](const std::string& moves, const std::string& piece, const std::string& metal, const ON_3dVector& at, const std::string& name) {
            std::string text = entryJson("f66c-" + name, moves);
            const size_t m = text.find("\"18KY\"");
            if (m != std::string::npos) text.replace(m, 6, "\"" + metal + "\"");
            dn::json::Value st;
            std::string why;
            if (!dn::jewelry::library().resolve(text, st, why)) return std::fprintf(stderr, "%s: %s\n", name.c_str(), why.c_str()), false;
            dn::jewelry::Piece p;
            if (!dn::jewelry::build(st, piece, p, why)) return std::fprintf(stderr, "%s: %s\n", name.c_str(), why.c_str()), false;
            for (const dn::jewelry::Part& part : p.parts) {
                std::unique_ptr<ON_Geometry> g(part.geometry->Duplicate());
                g->Translate(at);
                const dn::ObjectId id = doc.add(*g);
                doc.setObjectName(id, "Jewel / " + name + " / " + part.role);
                doc.setObjectUserStrings(id, dn::jewelry::moves::partLook(part, p));
                doc.setObjectColor(id, dn::jewelry::moves::partColour(part, p));
            }
            return true;
        };
        const char* finishes[] = {"polished", "matte", "hammered", "brushed", "sandblast", "oxidised"};
        for (int i = 0; i < 6; ++i)
            place(std::string(kPlate) + R"(, {"move": "finish", "finish": ")" + finishes[i] + R"("})", "pendant", i == 5 ? "Ag925" : "18KY",
                  ON_3dVector(26.0 * i, 0, 0), finishes[i]);
        const char* metals[] = {"18KY", "18KW", "18KR", "Ag925", "Pt950", "Ag925"};
        for (int i = 0; i < 6; ++i)
            place(std::string(kHead) + (i == 5 ? R"(, {"move": "oxidised"})" : ""), "ring", metals[i], ON_3dVector(26.0 * i, -32, -10),
                  std::string(metals[i]) + (i == 5 ? "-oxidised" : ""));
        const char* stones[] = {"Diamond", "Ruby", "Sapphire", "Emerald", "Amethyst", "Topaz"};
        for (int i = 0; i < 6; ++i)
            place(R"({"move": "centre", "size": 6, "setting": "bezel", "rise": 0.2, "stone": ")" + std::string(stones[i]) +
                      R"("}, {"move": "milgrain", "where": "centre", "bead": 0.4})",
                  "earrings", "18KY", ON_3dVector(26.0 * i + 8, 30, 0), stones[i]);
        // Two-tone and hammered on the bangle.
        place(std::string(kHead) + R"(, {"move": "two_tone", "metal": "18KW", "parts": "settings"}, {"move": "hammered", "parts": "band"})", "bangle",
              "18KY", ON_3dVector(60, 90, -30), "two-tone");
        std::string err;
        if (!dn::write3dm(doc, argv[2], &err)) return std::fprintf(stderr, "%s\n", err.c_str()), 1;
        std::printf("%zu objects in %s\n", doc.objects().size(), argv[2]);
        return 0;
    }
    const QString out = QString::fromLocal8Bit(argv[1]);
    QDir().mkpath(out);
    std::vector<std::string> want;
    for (int i = 2; i < argc; ++i) want.push_back(argv[i]);
    const std::vector<std::string>& pieces = dn::jewelry::pieceNames();
    const int px = 230, label = 170, head = 44, pad = 6;
    int bad = 0;
    for (const Group& g : all) {
        if (!want.empty() && std::find(want.begin(), want.end(), g.id) == want.end()) continue;
        const int rows = int(g.demos.size()) + 1;
        QImage sheet(label + int(pieces.size()) * (px + pad) + pad, head + rows * (px + pad) + pad, QImage::Format_RGB32);
        sheet.fill(QColor(246, 246, 243));
        QPainter p(&sheet);
        QFont f = p.font();
        f.setPixelSize(15);
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor(30, 30, 30));
        p.drawText(QRect(pad, 0, sheet.width(), head - 16), Qt::AlignVCenter | Qt::AlignLeft, QString::fromStdString("66C moves: " + g.title));
        f.setBold(false);
        f.setPixelSize(12);
        p.setFont(f);
        for (size_t c = 0; c < pieces.size(); ++c)
            p.drawText(QRect(label + pad + int(c) * (px + pad), head - 14, px, 14), Qt::AlignHCenter, QString::fromStdString(pieces[c]));
        for (int r = 0; r < rows; ++r) {
            const Demo* d = r == 0 ? nullptr : &g.demos[size_t(r - 1)];
            const std::string moves = !d ? g.base : d->first ? d->op + ", " + g.base : g.base + ", " + d->op;
            const std::string id = d ? "m66c-" + d->move : "m66c-before";
            const std::string entry = entryJson(id, moves);
            const int y = head + pad + r * (px + pad);
            f.setBold(true);
            p.setFont(f);
            p.drawText(QRect(pad, y, label - 2 * pad, 20), Qt::AlignLeft, QString::fromStdString(d ? d->move : std::string("before")));
            f.setBold(false);
            f.setPixelSize(10);
            p.setFont(f);
            if (d) {
                std::string params = d->op;
                const size_t comma = params.find(',');
                params = comma == std::string::npos ? std::string() : params.substr(comma + 1, params.size() - comma - 2);
                p.drawText(QRect(pad, y + 22, label - 2 * pad, px - 22), Qt::AlignLeft | Qt::TextWordWrap, QString::fromStdString(params));
            }
            f.setPixelSize(12);
            p.setFont(f);
            for (size_t c = 0; c < pieces.size(); ++c) {
                const auto t0 = std::chrono::steady_clock::now();
                pv::Tile t = pv::makeTile(entry, pieces[c]);
                const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                const int x = label + pad + int(c) * (px + pad);
                if (!t.ok) {
                    ++bad;
                    p.drawText(QRect(x, y, px, px), Qt::AlignCenter | Qt::TextWordWrap, QString::fromStdString(t.why));
                    std::printf("%s %s %s FAILED: %s\n", g.id.c_str(), d ? d->move.c_str() : "before", pieces[c].c_str(), t.why.c_str());
                    continue;
                }
                p.drawImage(x, y, jewelryTileImage(t, px));
                bool na = false;
                std::string notes;
                for (const std::string& n : t.built.notes) {
                    notes += " | " + n;
                    if (n.find("only on a ring or bangle") != std::string::npos) na = true;
                }
                if (na) {
                    p.setPen(QColor(150, 150, 150));
                    p.drawText(QRect(x + 4, y + 4, px - 8, 16), Qt::AlignLeft, QStringLiteral("n/a: band move"));
                    p.setPen(QColor(30, 30, 30));
                }
                std::printf("%s %-18s %-8s parts %3zu  %.2f g  %.2f s%s\n", g.id.c_str(), d ? d->move.c_str() : "before", pieces[c].c_str(),
                            t.built.parts.size(), t.weight.grams, secs, notes.c_str());
                std::fflush(stdout);
            }
        }
        p.end();
        const QString file = out + QStringLiteral("/form66c_moves_") + QString::fromStdString(g.id) + QStringLiteral(".png");
        if (!sheet.save(file)) ++bad;
    }
    return bad ? 1 : 0;
}
