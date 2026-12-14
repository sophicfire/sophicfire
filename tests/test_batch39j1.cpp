// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39J1 (docs/commands/batch39_plan.md): measure snap=true on thin tubes and rods. The core's side on images drawn
// here (a grey backdrop, bodies with dark outline lines 2 px wide on their true edges, as DNURBS draws them): an end
// is snapped only to an edge crossing the segment (not a line slanting along it), bounding what the segment's middle
// lies on (not a neighbouring rod's line), the outline before a seam inside; with none, it is kept and why is said.
// The MCP side is tested live on DNURBS's own renders (tests/mcp/test_batch39j1_live.py).
#include <cmath>
#include <cstdio>
#include <vector>

#include "core/ImageMeasure.h"
#include "core/ImageSilhouette.h"
#include "testing.h"

namespace {

constexpr std::uint32_t kBack39j1 = 0xa3a3a3, kLine39j1 = 0x000000, kFace39j1 = 0xb8b8b8;

dn::RgbImage blank39j1(int w = 400, int h = 300)
{
    dn::RgbImage img;
    img.width = w, img.height = h;
    img.pixels.assign(size_t(w) * size_t(h), kBack39j1);
    return img;
}

void put39j1(dn::RgbImage& img, int x, int y, std::uint32_t c)
{
    if (x >= 0 && y >= 0 && x < img.width && y < img.height) img.pixels[size_t(y) * size_t(img.width) + size_t(x)] = c;
}

// A horizontal rod from x0 to x1 between rows top and bottom (true edges at pixel boundaries): its face, and a line 2
// px wide on each long edge (the rows either side of it).
void rod39j1(dn::RgbImage& img, int x0, int x1, int top, int bottom)
{
    for (int y = top; y < bottom; ++y)
        for (int x = x0; x < x1; ++x) put39j1(img, x, y, kFace39j1);
    for (int x = x0; x < x1; ++x) put39j1(img, x, top - 1, kLine39j1), put39j1(img, x, top, kLine39j1), put39j1(img, x, bottom - 1, kLine39j1), put39j1(img, x, bottom, kLine39j1);
}

// A dark line 2 px wide from a to b.
void line39j1(dn::RgbImage& img, double ax, double ay, double bx, double by)
{
    const double len = std::hypot(bx - ax, by - ay);
    const int n = int(len * 4) + 1;
    for (int i = 0; i <= n; ++i) {
        const double t = double(i) / n, x = ax + t * (bx - ax), y = ay + t * (by - ay);
        for (int dy = -1; dy <= 0; ++dy)
            for (int dx = -1; dx <= 0; ++dx) put39j1(img, int(std::floor(x + 0.5)) + dx, int(std::floor(y + 0.5)) + dy, kLine39j1);
    }
}

}  // namespace

TEST(batch39j1_snap_takes_the_rods_own_edges)
{
    dn::RgbImage img = blank39j1();
    rod39j1(img, 50, 350, 100, 112);  // a rod 12 px across: its edges at y 100 and 112
    // Ends picked 3 px outside each edge.
    const ON_2dPoint a(200, 97), b(200, 115);
    const dn::SnapAcross sa = dn::snapEdgeAcross(img, a, b, 6), sb = dn::snapEdgeAcross(img, b, a, 6);
    CHECK(sa.edge && sb.edge);
    if (sa.edge && sb.edge) {
        const double ya = a.y + sa.edge->at, yb = b.y - sb.edge->at;  // b looks up, toward a
        CHECK(std::fabs(ya - 100) <= 0.4);
        CHECK(std::fabs(yb - 112) <= 0.4);
        CHECK(sa.outline && sb.outline);
        CHECK(sa.tiltDeg <= 5);
    }
}

TEST(batch39j1_snap_passes_over_a_line_slanting_along_the_segment)
{
    dn::RgbImage img = blank39j1();
    rod39j1(img, 50, 350, 104, 116);
    // A line 60 deg from square to the segment, crossing the segment's line just above the rod (y 96 at x 200): the
    // old snap took it (the nearest dark line); it does not cross the segment, so it is passed over.
    line39j1(img, 188, 75.2, 203, 101.2);
    const ON_2dPoint a(200, 97.5), b(200, 119);
    const auto old = dn::snapEdge(img, a, ON_2dVector(0, 1), 8, dn::backdropLuma(img));
    CHECK(old && std::fabs(a.y + old->at - 104) > 1.5);  // the old way: the slanted line
    const dn::SnapAcross sa = dn::snapEdgeAcross(img, a, b, 8);
    CHECK(sa.edge.has_value());
    if (sa.edge) CHECK(std::fabs(a.y + sa.edge->at - 104) <= 0.5);
    CHECK(sa.rejected >= 1);
}

TEST(batch39j1_snap_keeps_the_neighbouring_rods_line_out)
{
    dn::RgbImage img = blank39j1();
    rod39j1(img, 50, 350, 100, 110);  // the rod measured: edges 100 and 110
    rod39j1(img, 50, 350, 115, 125);  // its neighbour 5 px below
    // The lower end picked in the gap, nearer the neighbour's top line (115) than the rod's bottom (110).
    const ON_2dPoint a(200, 98), b(200, 113.5);
    const auto old = dn::snapEdge(img, b, ON_2dVector(0, 1), 6, dn::backdropLuma(img));
    CHECK(old && std::fabs(b.y + old->at - 115) <= 0.5);  // the old way: the neighbour's line
    const dn::SnapAcross sb = dn::snapEdgeAcross(img, b, a, 6);
    CHECK(sb.edge.has_value());
    if (sb.edge) CHECK(std::fabs(b.y - sb.edge->at - 110) <= 0.5);
}

TEST(batch39j1_snap_outline_before_a_seam_and_none_kept)
{
    dn::RgbImage img = blank39j1();
    rod39j1(img, 50, 350, 100, 116);
    line39j1(img, 50, 104, 350, 104);  // a seam along the tube, 4 px in from its top edge
    // The upper end picked between the edge and the seam, nearer the seam: the outline is taken, not the seam.
    const ON_2dPoint a(200, 102.6), b(200, 119);
    const dn::SnapAcross sa = dn::snapEdgeAcross(img, a, b, 6);
    CHECK(sa.edge.has_value());
    if (sa.edge) CHECK(std::fabs(a.y + sa.edge->at - 100) <= 0.5);
    CHECK(sa.outline);
    // Only a line slanting along the segment near an end on the plain backdrop: nothing taken, and why.
    dn::RgbImage bare = blank39j1();
    rod39j1(bare, 50, 350, 200, 212);
    line39j1(bare, 170, 30, 230, 100);  // about 49 deg from square to a vertical segment, crossing x 200 at y 65
    const ON_2dPoint c(200, 70), d(200, 205);
    const dn::SnapAcross sc = dn::snapEdgeAcross(bare, c, d, 6);
    CHECK(!sc.edge.has_value());
    if (sc.why.find("slanted") == std::string::npos) std::printf("    why: %s\n", sc.why.c_str());
    CHECK(sc.why.find("slanted") != std::string::npos);
    CHECK(sc.why.find("not snapped") != std::string::npos);
    // Nothing at all near: kept, said so.
    const dn::SnapAcross se = dn::snapEdgeAcross(bare, ON_2dPoint(30, 150), ON_2dPoint(30, 160), 6);
    CHECK(!se.edge && se.why.find("no edge") != std::string::npos);
}
