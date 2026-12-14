// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card TILE-LIB (docs/commands/subd_nodes_tiles.md): the tile units' contact sheet and checks, without a window.
//   dnurbs_tile_previews --check                 every built-in unit: its seam kind, face counts, and the checks on a
//                                                 flat 4 x 4 grid and on a round cage (points where 3, 4 and 5 faces
//                                                 meet), one line each
//   dnurbs_tile_previews --sheet OUT.png [names]  every unit (or the names given) as a 3 x 3 patch, flat and on the
//                                                 round cage, with its name
//   dnurbs_tile_previews --big OUT.obj NAME N     NAME on an N x N grid, smoothed twice, written as OBJ (for timing)
//   dnurbs_tile_previews --patch OUT.png NAME N    NAME on an N x N grid, drawn large
//   dnurbs_tile_previews --clearance [names]       strand and ring units on a 4 x 4 grid (Thickness 1, Level 2): the
//                                                 least gap between separate pieces (strands, rings, courses) in face
//                                                 widths; at or below 0 they touch or cut into each other
#include <QFont>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "TilePaint.h"
#include "core/File3dm.h"
#include "core/TileFaces.h"

using namespace dn;

namespace {

std::string checkWords(const TileMeshCheck& c)
{
    char buf[160];
    std::snprintf(buf, sizeof buf, "naked %d, non-manifold %d, duplicate %d, pieces %d", c.naked, c.nonManifold, c.duplicates, c.pieces);
    return buf;
}

}  // namespace

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    dn::initOpenNurbs();
    if (argc >= 2 && std::strcmp(argv[1], "--check") == 0) {
        const TileCage flat = tileFlatCage(4);
        const TileCage round = tileRoundCage(3.0, 0);
        std::printf("%-18s %-10s %6s %8s %8s | %-52s | %-52s\n", "unit", "seam", "faces", "flat4x4", "flat L2", "flat 4x4 (welded, capped)",
                    "round cage (60 quads)");
        for (const auto& info : tileBuiltInInfo()) {
            const auto u = tileUnit(info.name);
            if (!u) continue;
            const TileSeam seam = tileSeamCheck(*u);
            TileOptions o = tilePreviewOptions(info.name, 0, 0.5);
            const TileResult rf = tileFaces(flat, *u, o);
            TileOptions o2 = o;
            o2.level = 2;
            const auto t0 = std::chrono::steady_clock::now();
            const TileResult rf2 = tileFaces(flat, *u, o2);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            const TileResult rr = tileFaces(round, *u, o);
            std::printf("%-18s %-10s %6d %8d %8d | %-52s | %-52s %s %.0fms\n", info.name.c_str(), seam.kind.c_str(), u->m_F.Count(), rf.mesh.m_F.Count(),
                        rf2.mesh.m_F.Count(), checkWords(tileMeshCheck(rf.mesh)).c_str(), checkWords(tileMeshCheck(rr.mesh)).c_str(),
                        seam.why.c_str(), ms);
        }
        return 0;
    }
    if (argc >= 3 && std::strcmp(argv[1], "--sheet") == 0) {
        std::vector<std::string> names;
        for (int i = 3; i < argc; ++i) names.push_back(argv[i]);
        if (names.empty()) names = tileBuiltInNames();
        const int cell = 220, label = 22, perRow = 4;
        const int cols = perRow, rows = int((names.size() + size_t(perRow) - 1) / size_t(perRow));
        QImage sheet(cols * cell * 2, rows * (cell + label), QImage::Format_ARGB32_Premultiplied);
        sheet.fill(QColor(246, 246, 242));
        QPainter p(&sheet);
        QFont f = p.font();
        f.setPixelSize(14);
        p.setFont(f);
        const TileCage round = tileRoundCage(3.0, 0);
        for (size_t k = 0; k < names.size(); ++k) {
            const int x = int(k % size_t(perRow)) * cell * 2, y = int(k / size_t(perRow)) * (cell + label);
            const auto u = tileUnit(names[k]);
            if (!u) continue;
            p.drawImage(x, y, tilePatchPicture(names[k], cell));
            const TileResult rr = tileFaces(round, *u, tilePreviewOptions(names[k], u->m_F.Count() > 1500 ? 1 : 2, 0.45));
            p.drawImage(x + cell, y, tilePaintMesh(rr.mesh, cell, cell));
            const TileSeam seam = tileSeamCheck(*u);
            p.setPen(QColor(40, 40, 40));
            p.drawText(QRect(x, y + cell, cell * 2, label), Qt::AlignCenter,
                       QString::fromStdString(names[k] + "  (" + seam.kind + ", " + std::to_string(u->m_F.Count()) + " faces)"));
            p.setPen(QColor(200, 200, 196));
            p.drawRect(x, y, cell * 2 - 1, cell + label - 1);
        }
        p.end();
        return sheet.save(QString::fromLocal8Bit(argv[2])) ? 0 : 1;
    }
    if (argc >= 5 && std::strcmp(argv[1], "--big") == 0) {
        const auto u = tileUnit(argv[3]);
        if (!u) return 1;
        TileOptions o = tilePreviewOptions(argv[3], 2, 0.5);
        const auto t0 = std::chrono::steady_clock::now();
        const TileResult r = tileFaces(tileFlatCage(std::atoi(argv[4])), *u, o);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("%d tiles, %d faces, %d points, %.0f ms\n", r.tiles, r.mesh.m_F.Count(), r.mesh.m_V.Count(), ms);
        std::ofstream(argv[2]) << meshToObj(r.mesh);
        return 0;
    }
    if (argc >= 5 && std::strcmp(argv[1], "--patch") == 0) {
        const auto u = tileUnit(argv[3]);
        if (!u) return 1;
        const TileResult r = tileFaces(tileFlatCage(std::atoi(argv[4])), *u, tilePreviewOptions(argv[3], 2, 0.5));
        return tilePaintMesh(r.mesh, 900, 900).save(QString::fromLocal8Bit(argv[2])) ? 0 : 1;
    }
    if (argc >= 2 && std::strcmp(argv[1], "--clearance") == 0) {
        std::vector<std::string> names;
        for (int i = 2; i < argc; ++i) names.push_back(argv[i]);
        if (names.empty()) names = tileStrandUnits();
        int bad = 0;
        for (const std::string& n : names) {
            const auto u = tileUnit(n);
            if (!u) continue;
            const TileClearance c = tileClearance(*u, tilePreviewOptions(n, 2, 1.0));
            if (c.gap > 1e8) std::printf("%-18s pieces %3d  least gap > 0.12  (clear)\n", n.c_str(), c.pieces);
            else std::printf("%-18s pieces %3d  least gap %+.3f  (%s)\n", n.c_str(), c.pieces, c.gap, c.gap > 0 ? "clear" : "touching or cutting");
            if (c.gap <= 0) ++bad;
        }
        return bad ? 1 : 0;
    }
    std::fprintf(stderr, "usage: dnurbs_tile_previews --check | --sheet OUT.png [names] | --big OUT.obj NAME N\n");
    return 2;
}
