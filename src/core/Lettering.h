// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66F (docs/commands/batch66_jewelry_language.md, "66F", item 3): lettering grown into solids - a name pendant
// (letters joined to each other, to a bar or to a back plate, with loops for the chain) and a name ring (letters
// engraved into or raised on a band, inside or out) - and a check of the strokes: thin strokes, counters that close up
// and gaps that fill in, each said with by how much and where.
//
// The letters come either from our own stroke font (centre lines grown to a stroke width: Print, or Script with the
// letters joined by connecting strokes), which needs no fonts so it works headless (tests, MCP, nodes), or from any
// closed outlines (the app's fonts through TextObject's window, or curves a user drew). Both go through one flat
// "region" on a fine grid: the union of every stroke, outline, bar, plate and loop as a distance field, its outline
// traced and made smooth curves, then one planar face extruded to one solid - no booleans between letters. The check
// works on the same grid (distance transforms: an opening by half the least stroke finds what is too thin).
//
// Every length is in model units; the scale (core/Scales.h) gives the defaults through the commands and nodes. The
// font is our own drawing (simple geometric monoline letters), not a copy of any typeface.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::lettering {

// ---------------------------------------------------------------- the stroke font

enum class Hand { Print, Script };
const std::vector<std::string>& handNames();
std::optional<Hand> handNamed(const std::string& text);

struct FontSet {
    Hand hand = Hand::Script;
    double height = 8;      // capital height (an "l" or "h" reaches it; an "x" is 0.6 of it)
    double stroke = 0;      // the strokes' width (0: 0.09 of the height)
    double tracking = 0;    // more room between letters (a share of the height; may be below 0)
    double slant = -1;      // degrees the letters lean (-1: 12 for Script, 0 for Print)
    bool dots = true;       // the dots of i and j
};
// The text laid out: stroke centre lines in the xy plane, the baseline on y = 0, starting at x = 0.
struct Line {
    std::vector<std::vector<ON_2dPoint>> strokes;  // polylines (finely sampled)
    std::vector<ON_2dPoint> dots;                  // centres of dots (a disc 1.5 strokes across)
    double stroke = 0;
    std::vector<std::pair<double, double>> letters;  // each letter's x from, to (spaces left out), in order
    std::string letterText;                          // the letters, one byte per letter ('?' for one not in the font)
    std::string missing;                             // characters the font does not have
    ON_BoundingBox box;
};
Line layText(const std::string& text, const FontSet& f);
// The characters the font draws (a-z, A-Z, 0-9 and . , - ' ! ? & and space).
const std::string& fontCharacters();

// ---------------------------------------------------------------- a flat region on a grid

// A signed distance field on a grid over a box in the xy plane (> 0 inside): shapes are added as a union.
class Region {
public:
    Region(const ON_BoundingBox& box, double cell);
    bool ok() const { return m_nx > 1 && m_ny > 1; }
    double cell() const { return m_cell; }
    void addStroke(const std::vector<ON_2dPoint>& line, double width);   // a round-ended stroke along a polyline
    void addDisc(const ON_2dPoint& c, double radius);
    void addRing(const ON_2dPoint& c, double inner, double outer);    // an annulus (cut out of the rest: its hole stays open)
    void addRoundedRect(const ON_2dPoint& lo, const ON_2dPoint& hi, double radius);
    void addLoops(const std::vector<const ON_Curve*>& loops);           // closed curves (even-odd: outlines and their holes)
    void grow(double by);                                               // offset out (a plate round what is there)
    // Pinholes and wedges narrower than 2 r filled (a closing): where strokes meet at a sharp angle the metal flows in
    // anyway; what is wider stays, for the check to judge.
    void close(double r);
    // Closed holes filled in (a plate is whole under its letters' counters); the rings' holes are cut again later.
    void fillHoles();
    // Along the row nearest y: the first and last x inside (false when the row is empty).
    bool rowEnds(double y, double& x0, double& x1) const;
    void unite(const Region& other);                                    // same grid
    // Traced outlines (smooth closed curves, control points about `step` apart: 0 for 1.5 cells), at z = 0.
    std::vector<std::unique_ptr<ON_Curve>> outlines(double tol, double step = 0) const;
    double area() const;
    bool inside(int i, int j) const { return value(i, j) > 0; }
    double value(int i, int j) const { return m_f[size_t(j) * size_t(m_nx) + size_t(i)]; }
    ON_2dPoint at(int i, int j) const { return ON_2dPoint(m_x0 + i * m_cell, m_y0 + j * m_cell); }
    int nx() const { return m_nx; }
    int ny() const { return m_ny; }
    // A copy with the rings' holes cut open again (whatever was drawn over them).
    Region finished() const
    {
        Region r = *this;
        r.cutHoles();
        return r;
    }

private:
    double m_x0 = 0, m_y0 = 0, m_cell = 1;
    int m_nx = 0, m_ny = 0;
    std::vector<double> m_f;
    std::vector<std::pair<ON_2dPoint, ON_2dPoint>> m_holes;  // annulus holes kept open (centre, (inner radius, 0))
    void cutHoles();
    void put(int i, int j, double v)
    {
        double& f = m_f[size_t(j) * size_t(m_nx) + size_t(i)];
        if (v > f) f = v;
    }
};

// ---------------------------------------------------------------- the stroke check

struct ThinSpot {
    std::string what;   // "stroke", "counter", "gap" or "piece"
    ON_3dPoint at;      // where (the region's plane)
    double size = 0;    // the stroke's width, the counter's or the gap's width across (a piece: its area)
    double need = 0;    // what it should be at least
    int letter = -1;    // the letter it is in or nearest (Line::letters), -1 when none
};
struct StrokeCheck {
    double thinnest = 0;          // the thinnest stroke found (2 x the least inscribed radius along the strokes)
    double smallestCounter = 0;   // the smallest closed counter across (0: none)
    double narrowestGap = 0;      // the narrowest gap between strokes that reach out to the open (0: none)
    int pieces = 0;               // separate pieces
    std::vector<ThinSpot> spots;  // everything under the limits, worst first in each kind
    bool ok() const { return spots.empty(); }
};
struct CheckLimits {
    double stroke = 0.6;     // least stroke width
    double counter = 0.5;    // least counter across
    double gap = 0.4;        // least gap
    bool onePiece = true;    // more than one piece is a fault
};
StrokeCheck checkRegion(const Region& r, const CheckLimits& lim, const Line* letters = nullptr);
// One line per spot: "stroke of 'e' 0.42 mm wide at (3.1, 2.0), 0.18 mm under 0.6".
std::string checkText(const StrokeCheck& c, const Line* letters, const std::string& units, int most = 8);

// ---------------------------------------------------------------- name pendant

enum class Backing { Joined, Bar, Plate };
const std::vector<std::string>& backingNames();
std::optional<Backing> backingNamed(const std::string& text);

struct PendantSet {
    FontSet font;
    Backing backing = Backing::Joined;
    double thickness = 0.8;    // the letters' (and bar's) thickness
    double plateMargin = 0;    // Plate: round the letters (0: 0.8 of a stroke, at least the least stroke)
    double plateThickness = 0; // Plate: the plate under the raised letters (0: 0.7 of the thickness, at least the least
                               // stroke); the letters stand half the thickness above it
    double barHeight = 0;      // Bar: its height (0: 1.6 strokes)
    bool loops = true;         // a loop at each end for the chain's jump rings
    double loopHole = 0;       // across the loops' holes (0: 1.1 mm at 8 mm letters, scaled with the stroke)
    CheckLimits limits;
    double tol = 0.001;
};
struct PendantResult {
    std::vector<std::unique_ptr<ON_Brep>> solids;   // one solid (two when a plate carries raised letters)
    std::vector<std::unique_ptr<ON_Curve>> outlines; // the letters' outline (z = 0)
    StrokeCheck check;
    Line line;
    ON_3dPoint loops[2];   // the loops' centres (z at the middle of the thickness)
    double loopHole = 0;
    ON_BoundingBox box;
    double volume = 0;     // mm3 in model units cubed
    std::string why;
};
// From the stroke font (text) or from outlines (closed curves in the xy plane, baseline near y = 0) when given.
PendantResult namePendant(const std::string& text, const std::vector<const ON_Curve*>& outlines, const PendantSet& s);

// ---------------------------------------------------------------- name ring

struct RingSet {
    FontSet font;              // font.height: the letters' height on the band
    double inner = 17.32;      // inside diameter (US 7)
    double width = 4, thickness = 1.6;
    bool inside = true;        // the letters on the inside of the band (else the outside)
    bool engrave = true;       // engraved (else raised)
    double depth = 0.2, raise = 0.4;
    bool join = true;          // the letters joined into the band (false: left as solids, cutters when engraved)
    CheckLimits limits;
    double tol = 0.001;
};
struct RingResult {
    std::unique_ptr<ON_Brep> band;                  // the band with the letters joined (engraved or raised)
    std::vector<std::unique_ptr<ON_Brep>> letters;  // the letters as solids (cutters when engraved) when they did not join
    StrokeCheck check;
    Line line;
    double textLength = 0, room = 0;                // along the band, and how much there is
    std::string why, note;
};
// The band round the y axis (the finger along y), its top at +z; the letters centred at the top.
RingResult nameRing(const std::string& text, const std::vector<const ON_Curve*>& outlines, const RingSet& s);

}  // namespace dn::lettering
