// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66C (docs/commands/batch66_jewelry_language.md, "66C"): what a jewelry move works with, shared by card 66A's
// moves (core/JewelryStyle.cpp) and the craft moves (core/JewelryMoves.cpp): the panel being decorated (its frame, outline
// and how high the decoration reaches), the centre stone, the band, and the small solids the moves are made of (plates,
// beads, wires along curves, domes). Everything in millimetres in the panel's frame (u, v on the face, z out of it) unless
// said. Internal to the jewelry code; plain C++ and openNURBS, no Qt.

#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "core/Jewelry.h"
#include "core/JewelryStyle.h"

namespace dn::jewelry::craft {

inline constexpr double kPi = 3.14159265358979323846;
using Geo = std::shared_ptr<const ON_Geometry>;

// Card 66E-2: where a pendant's bail can hang: the highest metal (not a stone) of a unit's parts on the line x = x0 of the
// piece (the drop's way up is +y), with the z it is at; false when no metal crosses that line.
bool metalTopAt(const Piece& p, int unit, double x0, double& y, double& z);

// Card 66E-2: the seats cut. Each stone whose pavilion is sunk in a band, a plate, a frame or a stone's foot (pave and
// channel stones, a centre on a plate) has GemCutter's seat taken out of that metal, one stone at a time (many cutters
// at once fail), through to the back so light and dirt get out. The parts cut, and a note for any that failed.
int cutSeats(Piece& p, std::vector<std::string>* notes = nullptr);

// Card 66E-2: what is left standing free joined on. In each unit, every group of metal parts that touches none of the
// main body (the largest group) and lies within `most` mm of it gets a short bar (role "bridge", 0.7 across) from its
// nearest point into the body, as a jeweller solders a jump between them; fittings made apart (links, backs, clasps)
// and what is not cast (stones, enamel, pearls) are left alone. The bars made; a note for groups too far to bridge.
int joinFloating(Piece& p, double most = 3.0, std::vector<std::string>* notes = nullptr);

// ---- small geometry
// A smooth closed curve through (about) these points; an open one with them as control points; a closed polyline.
std::unique_ptr<ON_Curve> smoothClosed(const std::vector<ON_3dPoint>& pts);
std::unique_ptr<ON_Curve> smoothOpen(const std::vector<ON_3dPoint>& pts);
std::unique_ptr<ON_Curve> polyClosed(const std::vector<ON_3dPoint>& pts);
// A solid plate: the outer curve (and holes) in the xy plane, from z0 up to z1.
std::unique_ptr<ON_Brep> plateBrep(const ON_Curve& outer, const std::vector<const ON_Curve*>& holes, double z0, double z1);
std::unique_ptr<ON_Brep> sphereBrep(const ON_3dPoint& c, double r);
// A flattened ellipsoid: radii a (along x of `frame`), b, c (up).
std::unique_ptr<ON_Brep> ellipsoidBrep(const ON_Plane& frame, double a, double b, double c);
std::unique_ptr<ON_Brep> pipeAlong(const ON_Curve& path, double r);
std::unique_ptr<ON_Brep> torusBrep(const ON_Plane& plane, double major, double minor);
std::unique_ptr<ON_Brep> cylinderBrep(const ON_3dPoint& base, const ON_3dVector& axis, double r, double h);
std::unique_ptr<ON_Brep> boxBrep(double x0, double y0, double z0, double x1, double y1, double z1);

// ---- outlines (in the panel's u, v)


inline std::vector<ON_3dPoint> xy(std::initializer_list<std::pair<double, double>> l)
{
    std::vector<ON_3dPoint> p;
    for (const auto& [x, y] : l) p.push_back(ON_3dPoint(x, y, 0));
    return p;
}

struct Outline {
    std::string shape = "oval";
    double a = 5, b = 4;   // half sizes along u and v
    bool smooth() const { return shape != "octagon" && shape != "stepped" && shape != "square"; }
    // The outline as points, counterclockwise, `s` times its size (insets: s < 1), `n` points for a smooth one.
    std::vector<ON_3dPoint> points(double s = 1, int n = 96, double inset = 0) const
    {
        std::vector<ON_3dPoint> p;
        const double A = a * s - inset, B = b * s - inset;
        if (shape == "octagon") {
            const double c = 0.32 * std::min(A, B);
            p = xy({{A, -B + c}, {A, B - c}, {A - c, B}, {-A + c, B}, {-A, B - c}, {-A, -B + c}, {-A + c, -B}, {A - c, -B}});
            return p;
        }
        if (shape == "square") {
            p = xy({{A, -B}, {A, B}, {-A, B}, {-A, -B}});
            return p;
        }
        if (shape == "stepped") {
            // A ziggurat: each corner cut in two square steps.
            const double t = 0.2 * std::min(A, B);
            p = xy({{A, -B + 2 * t}, {A, B - 2 * t}, {A - t, B - 2 * t}, {A - t, B - t}, {A - 2 * t, B - t}, {A - 2 * t, B},
                 {-A + 2 * t, B}, {-A + 2 * t, B - t}, {-A + t, B - t}, {-A + t, B - 2 * t}, {-A, B - 2 * t},
                 {-A, -B + 2 * t}, {-A + t, -B + 2 * t}, {-A + t, -B + t}, {-A + 2 * t, -B + t}, {-A + 2 * t, -B},
                 {A - 2 * t, -B}, {A - 2 * t, -B + t}, {A - t, -B + t}, {A - t, -B + 2 * t}});
            return p;
        }
        for (int i = 0; i < n; ++i) {
            const double th = 2 * kPi * i / n;
            double r = 1, x = std::cos(th), y = std::sin(th);
            if (shape == "cushion") {
                const double c = std::cos(th), sn = std::sin(th);
                const double q = std::pow(std::pow(std::fabs(c), 4) + std::pow(std::fabs(sn), 4), -0.25);
                x = c * q, y = sn * q;
            } else if (shape == "scalloped") {
                r = 1 + 0.06 * std::cos(14 * th);
            } else if (shape == "bow") {
                // Two lobes like a tied ribbon, one a little larger (asymmetric).
                r = 0.78 + 0.3 * std::pow(std::cos(th), 2) + 0.09 * std::cos(th);
            } else if (shape == "whiplash") {
                // An organic leaf with a flick: off-centre bulges.
                r = 1 + 0.24 * std::sin(th + 0.7) + 0.13 * std::sin(3 * th + 1.3) + 0.06 * std::sin(5 * th + 0.2);
            }
            p.push_back(ON_3dPoint(A * r * x, B * r * y, 0));
        }
        return p;
    }
    std::unique_ptr<ON_Curve> curve(double s = 1, double inset = 0) const
    {
        const auto pts = points(s, 96, inset);
        return smooth() ? smoothClosed(pts) : polyClosed(pts);
    }
    // Whether a point lies inside (s times the outline), by its polygon.
    bool inside(double u, double v, double s = 1, double inset = 0) const
    {
        const auto pts = points(s, 96, inset);
        bool in = false;
        for (size_t i = 0, j = pts.size() - 1; i < pts.size(); j = i++) {
            if (((pts[i].y > v) != (pts[j].y > v)) && (u < (pts[j].x - pts[i].x) * (v - pts[i].y) / (pts[j].y - pts[i].y) + pts[i].x)) in = !in;
        }
        return in;
    }
};

// ---- building

struct Ctx {
    std::string piece;
    Piece* out = nullptr;
    int unit = 0;
    ON_Plane face;         // the panel's frame in the piece's coordinates (mm)
    Outline outline;       // the panel's outline (set by plate)
    bool hasPlate = false;
    double top = 0;        // the face's top (z in the panel frame) as decorations reach it
    double plateBottom = 0;
    double bandRadius = 0; // ring and bangle: the band's outer radius at the top (mm), 0 otherwise
    double reach = 6;      // the panel's half size (for the unit's radius)
    // Card 66E-2: where the last granules were laid and the top they left, so a second granules move lays its beads on
    // the same plate (a rosette beside triangles) rather than 0.15 mm over it, on the top the first one raised.
    double granulesOn = -1e300, granulesTop = -1e300;
    // Card 66C: the band as build() made it (ring, bangle): its section and inner radius (mm), for the shank moves.
    ShankSpec shank;
    double innerRadius = 0;
    // The centre stone.
    bool hasCentre = false;
    GemSpec centre;
    double centreGirdle = 0;
    // Card 66G: a hand-fabricated piece (its style's about.fabrication "hand": filigree, sheet work ...): its wires,
    // sheets, cups and beads are made as drawn (as before card 66E-2), not floored to casting's minimums.
    bool hand = false;
    // Card 66G: how far the last wire scrolls stand over their middle (0: none laid): hand-laid granules sit among them.
    double wireTop = 0;
    std::vector<double> wireRings;  // card 66G: the scroll field's plain ring wires (R, as wire_scrolls lays them)
    double frameInset = 0;          // card 66G: the inner frame wire's inset from the outline (0: none)
    std::vector<std::pair<double, double>> scrollCentres;  // card 66G: where each scroll coils round (u, v)
    // The least a part is made at: casting's minimum, or on a hand-made piece the bench's (the size as drawn).
    double least(double cast, double handMade) const { return hand ? handMade : cast; }
    std::mt19937 rng{66};
    std::vector<std::string>* notes = nullptr;
    const std::atomic<bool>* cancel = nullptr;
    bool cancelled() const { return cancel && cancel->load(); }

    ON_3dPoint at(double u, double v, double z) const { return face.PointAt(u, v, z); }
    ON_Plane frameAt(double u, double v, double z) const
    {
        ON_Plane p = face;
        p.origin = at(u, v, z);
        p.UpdateEquation();
        return p;
    }
    // The support under (u, v): the plate's top (0 without one ... ), or the band's surface below the face.
    double baseZ(double u) const
    {
        if (bandRadius > 0) return std::sqrt(std::max(0.0, bandRadius * bandRadius - u * u)) - bandRadius;
        return 0;
    }
    ON_Xform toPiece() const
    {
        ON_Xform x;
        x.ChangeBasis(face, ON_Plane::World_xy);
        return x;
    }
    int failed = 0;        // parts that could not be made (a pipe too tight for its bend ...)
    void add(std::unique_ptr<ON_Brep> b, const std::string& role, bool inFrame = true)
    {
        if (!b) {
            ++failed;
            return;
        }
        if (inFrame) b->Transform(toPiece());
        Part p;
        p.geometry = std::shared_ptr<const ON_Geometry>(b.release());
        p.role = role;
        p.unit = unit;
        out->parts.push_back(std::move(p));
    }
    void addGem(const GemSpec& g, const ON_Plane& frameInPiece)
    {
        auto b = gemBrep(g, frameInPiece, 1);
        if (b) add(std::move(b), "gem", false);
    }
    void note(const std::string& s)
    {
        if (notes) notes->push_back(s);
    }
};

double num(const Json& op, const char* key, double fallback);
std::string str(const Json& op, const char* key, const std::string& fallback);
GemCut cutOf(const Json& op, GemCut fallback = GemCut::Round);
// A claw thick enough to cast on this stone (card 66E-2: 66E's minimums).
double clawDiameter(const GemSpec& g);
// The prongs of one gem (in the piece's coordinates), reaching down to `baseZPanel` in the panel frame; their feet.
std::vector<ON_3dPoint> prongsFor(Ctx& c, const GemSpec& g, const ON_Plane& frameInPiece, int count, double baseZPanel,
                                  const std::string& shape = "Round");
// A basket under a raised stone: a ring under the girdle, a post from the support, legs from the claws' feet to it.
void headFor(Ctx& c, const GemSpec& g, double u, double v, double girdleZ, double baseZPanel, const std::vector<ON_3dPoint>& feet = {});
// Points evenly along a curve, about `step` apart (at least `minN`).
std::vector<ON_3dPoint> evenPoints(const ON_Curve& path, double step, int minN = 3);
// Beads along a closed curve in the panel (its points in u, v), on the face at z.
void beadsAlong(Ctx& c, const ON_Curve& path, double d, double z, const std::string& role, double spacing = 1.08);
// An Archimedean spiral in the panel: centre, start radius, end radius, turns, starting angle, direction.
std::vector<ON_3dPoint> spiral(double cu, double cv, double r0, double r1, double turns, double a0, int dir, double z);

// ---- the moves
using MoveFn = void (*)(Ctx&, const Json&);
// Card 66A's moves (core/JewelryStyle.cpp), by name.
void mPlate(Ctx& c, const Json& op);
void mSteps(Ctx& c, const Json& op);
void mCentre(Ctx& c, const Json& op);
void mHalo(Ctx& c, const Json& op);
void mMilgrain(Ctx& c, const Json& op);
void mGranules(Ctx& c, const Json& op);
void mWireScrolls(Ctx& c, const Json& op);
void mDomes(Ctx& c, const Json& op);
// Every move by name: 66A's and the craft moves.
const std::vector<std::pair<std::string, MoveFn>>& moveTable();
// Card 66C: the craft moves (core/JewelryMoves.cpp) added to the table `t` (a move of the same name replaces 66A's).
void addCraftMoves(std::vector<std::pair<std::string, MoveFn>>& t);
// Card 66D: the style library's own moves (core/JewelryStyleMoves.cpp), added after the craft moves by addCraftMoves.
void addStyleMoves(std::vector<std::pair<std::string, MoveFn>>& t);
// Card 66C: runs `ops` (build.moves, each {"move": ...}) on the shared move executor (core/FormMoves.h, each move registered
// as "jewelry:<name>"), from the state in `c` and `out`, leaving the state after the last in them. Moves not known go
// into out.notes ("no move ... (skipped)"); false with why when cancelled.
bool runOnExecutor(Ctx& c, Piece& out, const std::vector<Json>& ops, std::string& why);

}  // namespace dn::jewelry::craft
