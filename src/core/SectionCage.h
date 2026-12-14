// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card CAGE (docs/commands/section_cage.md): a quad SubD cage from a table of sections. The AI client plans the
// topology up front, as data: stations along an axis, each a section with the same number of points in the same order
// (for a half body: from the centre line on the mirror plane round to the centre line, or to a sill when the bottom is
// open). The cage is the table's grid of quads: every loop runs end to end and evenly. Options:
//   mirror        half sections mirrored on the plane across = 0, the seam points welded there (the output is whole);
//                 off: the half alone, open on the plane (FitBase KeepMirror, Reflect later);
//   closed loops  each section a closed loop (no mirror);
//   cap           the first and / or last station closed by a quad grid patch (never a fan): its poles are of valence 3
//                 at the patch's corners;
//   close bottom  an open half section carried on to the plane (the floor);
//   creases       a lengthwise line through point j of every station, or the ring at station i, named (shoulder, belt,
//                 scuttle ...); the names stay on the object as named sets of points (FormHandle Name=) and edges;
//   openings      a rectangle of the table's faces (stations s0..s1, points p0..p1) made a recess (inset rim, pushed in)
//                 or an opening with a thin flange turned in; Round lays its rim on an ellipse (a wheel arch).
// The table is written as words with no spaces or quotes (cageSpecWords), so a command line made from it runs again as
// it is, and as JSON (the File= / Data= form). No Qt.

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <limits>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/History.h"
#include "core/SubDNet.h"

namespace dn {

struct CageCrease {
    std::string name;
    bool station = false;  // false: the lengthwise line through point `index`; true: the ring at station `index`
    int index = 0;
    int from = -1, to = -1;  // a line: stations from..to (edges between them); a ring: points from..to; -1: all
    bool soft = false;       // card CODEGEN2: named only (a loop later steps find by name), not creased (word ":soft")
    // Card CAGE2 (7): a tight turn instead of a crease (word ":tight=R"): support loops beside the line at a gap from the
    // radius R (the limit surface turns on about R there, smooth); `tightSide` 0 both sides, 1 towards the later points
    // or stations only (":tight=R>"), -1 the earlier ("<").
    double tight = 0;
    int tightSide = 0;
    // Card CAGE4: a lengthwise line given by its height (word NAME@up=Z): the point of the middle station nearest Z on the
    // outer half of the section; resolved to its index (pJ) when the cage is made.
    double atUp = std::numeric_limits<double>::quiet_NaN();
    // Card CAGEFIX (2): a soft line's points are where the smooth (limit) surface passes (word ":soft:through"): its
    // control points are set out by the subdivision's inverse so the limit runs through the table's points on it, with
    // no support pair; the rest of the net stays.
    bool through = false;
};

struct CageOpening {
    std::string name;
    bool recess = true;  // false: an opening (faces taken out) with a flange
    int s0 = 0, s1 = 1;  // faces between stations s0..s1
    int p0 = 0, p1 = 1;  // and between points p0..p1 of the (half) section
    double depth = -1;   // recess: how far in; opening: the flange's width (-1: from the faces' size)
    double rim = -1;     // recess: the rim ring's width (-1: from the faces' size)
    bool round = false;  // the rim laid on an ellipse in the side view (a wheel arch)
    bool crease = true;  // the lip creased
    // Card CAGE3: a round arch of a given size (word ":arch=R", with ":ca=A" its centre along the axis and ":cu=U" its
    // height; each defaults to the rim's middle, an open bottom's lowest line for the height): the rim's control points
    // spread evenly round the centre and set out so the smooth (limit) lip runs on the circle of radius R, however few
    // points the rim has; points on an open bottom's edge keep their height and go out to where the circle crosses it.
    double arch = 0;
    double archAlong = 0, archUp = 0;
    bool hasArchAlong = false, hasArchUp = false;
    // Card CAGE4: concentric loops on the skin round the opening's lip (word ":rings=N", 0..4): the lip, then N rings
    // outside it a little apart (a round arch: on circles R + k gap), then the flange or recess as before.
    int rings = 0;
    double ringGap = -1;  // the rings' spacing (word ":rg=G"; -1: from the faces' size)
    // Card GENERAL: a hole through the body (word ":to=OTHER"): this opening's rim joined to OTHER's rim by a tunnel of
    // quads (no flanges); OTHER may be this opening itself on a mirrored body (its two mirror rims joined, a hole from
    // one flank through to the other). Both rims need the same number of points.
    std::string to;
};

// Card CAGE2: a nose or tail cap's shape (docs/commands/section_cage.md, "CAGE2 完成"). The cap rolls in from the end
// station over a few graded rows (a ring each, inset towards the middle and carried forward on a quarter round) and is
// closed by a quad grid on the last row, corners at the section's shoulder and lower corner (valence 3); its faces stay
// within about 2x the size of the faces next to it.
struct CageCapShape {
    double bulge = -1;  // the cap's middle ahead of its rim (the end station) along the axis; -1 auto (half the roll)
    double round = -1;  // the roll from the sides into the cap: how far in it reaches (its forward part up to Bulge); -1 auto
    double plan = -1;   // 0..1: 0 the face domed both ways, 1 swept in the top view only (straight up and down); -1 auto (0.6)
    double drop = 0;    // the cap's centre moved down (nose down); negative: up (tail up)
    int corner = -1;    // the grid's top corners at point `corner` of the section (-1: at the shoulder, or a lengthwise crease)
    std::vector<ON_3dPoint> edge;  // a leading / trailing edge curve's points: the cap's face follows it in the top view
    bool shaped() const { return round >= 0 || plan >= 0 || drop != 0 || corner >= 0 || !edge.empty(); }
};

struct CageSpec {
    int axis = 0;              // the stations run along x (0), y (1) or z (2)
    bool mirror = true;        // half sections mirrored and welded on the plane across = 0
    bool closedLoops = false;  // each section a closed loop (no mirror)
    std::vector<std::vector<ON_3dPoint>> stations;  // the points, in model space
    bool flat = true;          // written as at:across,up pairs (else x,y,z)
    int cap = 3;               // bit 1: the first station capped, bit 2: the last
    bool closeBottom = false;
    int bottomSegments = 0;    // 0: as many as suit the edge length
    CageCapShape caps[2];      // card CAGE2: the start (0) and end (1) caps' shapes
    int capRows = -1;          // card CAGE2: rows rolling into each cap: -1 as needed (shaped, or faces over 2x the spacing),
                               // 0 none (the plain patch of card CAGE), N
    bool resample = false;     // sections of other counts resampled (by length) to `points`
    int points = 0;            // 0: the most points any section has
    std::vector<CageCrease> creases;
    std::vector<CageOpening> openings;
    // Card CAGE4: Points=auto[:DEG[:SPAN]]: each section resampled by curvature (cageAutoPoints) so every span turns
    // at most about DEG degrees (0: off) and is at most SPAN long (0: from the stations' spacing); named lines, openings'
    // edges and the caps' corners keep their places; every station the same count.
    double autoPointsDeg = 0;
    double autoPointsSpan = 0;
    // Card CAGE4: Support=auto|none|R: every crease (not :soft, not already :tight) made a tight pair of support loops
    // of radius R (auto: from the spacing). -1: as before (creases stay creases).
    double support = -1;
    // Card CAGEFIX (3): Fit=Limit: the control points set out so the smooth (limit) surface passes through the table's
    // points, the soft parts only: crisp lines (creases, tight pairs and their support loops), the end stations, the
    // caps and the openings stay where the table puts them (cageFitLimit).
    bool fitLimit = false;
};

// Card CAGEFIX: each net point's place on the smooth (limit) surface, by the Catmull-Clark masks openNURBS's SubD
// uses: a smooth point of valence n (n^2 P + 4 sum(edge ends) + sum(faces' far corners)) / (n (n + 5)), a point on a
// crease or open edge (a + 4 P + b) / 6 along it, a corner (three crisp edges or more, a corner tag) itself.
std::vector<ON_3dPoint> cageLimitPoints(const SubDNet& net);
// Card CAGEFIX: the points `targets` (net index -> where the limit surface should pass) moved so it does, the other
// points kept (Jacobi steps on the masks above, `iterations` of them); `onPlane` points stay on the plane `axis` = 0.
// Gives the largest miss after (and before, in `before`).
double cageFitLimit(SubDNet& net, const std::map<int, ON_3dPoint>& targets, int iterations, const std::set<int>& onPlane, int axis, double* before = nullptr);

// Card CAGE4: each section resampled by curvature (see CageSpec::autoPointsDeg): a coarse table first made smooth
// (centripetal Catmull-Rom through its points, a corner at each crease), then each span between kept points (the ends,
// lengthwise lines, openings' edges, the caps' corners) given as many points as its most turning station needs for
// `deg` degrees a span (and `span` long at most; 0: 1.6 x the stations' median spacing), placed by turn and length
// together and evened out between neighbouring stations. Indices (creases, openings, caps) mapped to the new ones.
// `notes` says what changed. False with `why` when the table cannot be resampled.
bool cageAutoPoints(CageSpec& spec, double deg, double span, std::string& notes, std::string& why);
// Card CAGE4: lines given by height (NAME@up=Z) set to their point's index; says which in `notes`.
void cageResolveHeights(CageSpec& spec, std::string& notes);

// The across and up axes for stations along `axis` (x: y and z; y: x and z; z: x and y).
int cageAcross(int axis);
int cageUp(int axis);

struct CageLoop {
    std::vector<unsigned> vertexIds;  // the SubD's vertex ids (FormHandle sets)
    std::vector<int> edges;           // list_edges numbers
};

struct CageCapInfo {
    bool made = false, shaped = false;
    int rows = 0, corner = 0;  // rows rolling in; the grid's top corner at point `corner` of the section
    double spacing = 0;        // the size of the faces next to it (the square root of the largest one's area in the tube's end row)
    double ratio = 0;          // its largest face's size (square root of its area) over that
    double spread = 0;         // the largest area step between neighbouring faces over it and the tube's end row
    double bulge = 0, round = 0;
    bool concentric = false;  // card CAGEFIX (7): the rows are the closing grid's own rings, its corners on the end station
};

struct CageResult {
    std::unique_ptr<ON_SubD> subd;
    SubDNet net;
    CageCapInfo caps[2];
    // Card CAGE2: each table point's place in `net` (its own side, its mirror image; -1 none): [station][point][side].
    std::vector<std::vector<std::array<int, 2>>> tableAt;
    std::vector<std::string> danglingEnds;  // creases that stop in the middle of a panel, with where they could end
    int faces = 0, quads = 0, poles = 0, capPoles = 0, maxValence = 0, capMaxValence = 0, openEdges = 0;
    int stations = 0, points = 0;  // the table's size as used (after resampling, close bottom, support loops)
    int tablePoints = 0;           // card CAGE2: each station's points as the table gives them (after resampling)
    bool closed = false;
    std::map<std::string, CageLoop> loops;  // creases by name, openings' rims as NAME.rim
    // Card CAGEFIX: Fit=Limit and :through lines: how many points were fitted and how far the limit surface was from
    // them before and after (the largest).
    int fitted = 0;
    double fitBefore = 0, fitAfter = 0;
    std::string notes;                      // what was assumed or changed (resampled, snapped to the plane ...)
    std::string why;                        // when not made
};
CageResult sectionCage(const CageSpec& spec);

// ---- words and JSON

// The spec as command-line options with no spaces or quotes: Axis=X Mirror=Yes Closed=No Cap=Both CloseBottom=No
// Bulge=0 Table=at:a,u;a,u/at:... Crease=shoulder@p3,scuttle@s2:p0-3 Recess=wf@s1-3:p4-6:d40:r10:round ...
std::string cageSpecWords(const CageSpec& spec);
// One option of those words (or of SectionCage's other options with the same names) applied to the spec; false with
// `why` when the value does not read. Names are matched without case. Unknown names: false, `why` empty.
bool cageOption(CageSpec& spec, const std::string& name, const std::string& value, std::string& why);
// A table: "at:a,u;a,u/at:a,u;..." (across, up pairs at a place along the axis) or "x,y,z;x,y,z/..." (points).
bool parseCageTable(const std::string& text, int axis, std::vector<std::vector<ON_3dPoint>>& out, bool& flat, std::string& why);
// The JSON form: {"axis": "x", "mirror": true, "stations": [{"at": 0, "points": [[a, u], ...]}, ...], "creases": [...],
// "openings": [...], "cap": "both", "close_bottom": false, ...} (docs/commands/section_cage.md).
bool parseCageJson(const std::string& text, CageSpec& spec, std::string& why);
// The whole spec read from its words (as cageSpecWords writes them).
bool parseCageWords(const std::string& words, CageSpec& spec, std::string& why);

// A station read off a curve: `count` points evenly by length (a polyline with that many corners: its corners; count 0:
// a polyline's corners, else 7), ordered as a section is: a half section from its end on the mirror plane (both on it:
// the higher first), a closed loop from its highest point, turning the same way as `like` (when given).
std::vector<ON_3dPoint> cageSectionFromCurve(const ON_Curve& c, int count, int axis, bool closedLoop, const std::vector<ON_3dPoint>* like = nullptr);

// Card CAGE2 (6), lines first: a table from lengthwise lines, one curve per column (the centre line on the plane first,
// round to the last: roof edge, window line, shoulder, belt, rocker ...): column j is where each station's plane crosses
// curve j. A curve that does not reach a station gives its nearer end there (said in `notes`). The stations' places:
// `at`; cageStationsAlong gives `count` of them evenly over the length all the curves share.
std::vector<double> cageStationsAlong(const std::vector<const ON_Curve*>& lines, int axis, int count);
bool cageTableFromLines(const std::vector<const ON_Curve*>& lines, const std::vector<double>& at, int axis, std::vector<std::vector<ON_3dPoint>>& out,
                        std::string& notes, std::string& why);
// A leading / trailing edge curve as points for a cap (CageCapShape::edge).
std::vector<ON_3dPoint> cageEdgePoints(const ON_Curve& c);

// Card CAGE2 (2): the table read back from a cage's control net (its points moved by Move, the gumball or a fit): each
// table point where the net has it now (a mirrored pair averaged, the plane's points kept on it). False with `why` when
// the net is not the one the spec makes (another count of points or faces); `outside` counts the moved points that are
// not the table's (the caps' rows and grids, recess floors, support loops), which a re-make puts back.
bool cageAbsorb(CageSpec& spec, const SubDNet& now, std::string& why, int* moved = nullptr, int* outside = nullptr);

// The spec kept in a history record and read back (values for set_history_value: Bulge, recess.NAME.depth, s3.at ...;
// numbers: the table; `curves` false: the table from the numbers).
void cageToRecord(const CageSpec& spec, HistoryRecord& r, bool fromCurves);
bool cageFromRecord(const HistoryRecord& r, CageSpec& spec, std::string& why);

// A summary in words for the command's answer.
std::string cageSummary(const CageResult& r);

}  // namespace dn
