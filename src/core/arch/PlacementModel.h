// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 50B: the inside of component placement (core/arch/Placement.h): what a placed component and a host carry, a
// host's form read for placing (its sections, rays at it, its sharp edges), landing a placement on it, the checks that
// refuse a placement, and the geometry made (the component, the opening prism). Not for other code: use Placement.h.

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/arch/ComponentType.h"
#include "core/arch/Placement.h"

namespace dn {
class SketchModel;
}

namespace dn::place::detail {

// ---- what a placed component carries (user data on its geometry)
struct Instance {
    std::string type;
    json::Value sizes = json::Value::object();  // its own sizes (model units)
    std::string host;                           // the host's lasting id
    Placement at;
    // As it was last landed: frame origin at its bottom middle on the host, x across (left to right seen from outside),
    // y up its face, z out of the host. The opening's outline (u0..u1 across, 0..h up) in that frame.
    bool landed = false;
    ON_Plane frame = ON_Plane::World_xy;
    double w = 0, h = 0, u0 = 0, u1 = 0;
    std::string state = "cut";  // "cut", "not cut" (does not fit), "lost" (its piece, axis or point is gone)
    std::string why, nearest;
    bool moved = false;         // transformed since it was last made (Move, Copy ...)
    std::string sig;            // what it was last made from
    // Card 50C: its opening was cut by the Sketch tool into the host's own model (a Sketch window or door): a Sketch
    // edit of the host keeps it there, so it is found there again.
    bool inHost = false;
    // Card 50C: made elsewhere (a window baked from Building Rules) and not yet taken as placed: the next update reads its
    // placement from where it stands, keeps its geometry and cuts the host.
    bool pending = false;
    // Card 50C: a pending one whose host was not known where it was made (Building Rules computing away from the
    // model): the host's print (printOf); the update finds the object in the document that has it.
    std::vector<ON_3dPoint> hostPrint;
    std::vector<ON_3dPoint> outline() const;  // the outline's four corners (bottom left first, counterclockwise from outside)
};
std::optional<Instance> instanceOf(const ON_Geometry& g);
void setInstance(ON_Geometry& g, const Instance& i);
void dropInstance(ON_Geometry& g);  // card 50C: made plain
json::Value toJson(const Instance& i);
Instance instanceFromJson(const json::Value& v);

// ---- what a host with openings carries: its form without them, a print of the geometry the openings were cut into
// (so a change made elsewhere is told from it), what was cut, and how it was moved since.
struct HostForm {
    std::shared_ptr<ON_Geometry> form;
    std::vector<ON_3dPoint> print;
    std::string cutSig;
    bool moved = false;
    ON_Xform xf = ON_Xform::IdentityTransformation;
};
std::optional<HostForm> hostFormOf(const ON_Geometry& g);
void setHostForm(ON_Geometry& g, const HostForm& f);
void dropHostForm(ON_Geometry& g);
// Points that change when the geometry changes (its vertices, each face's middle, each edge's middle).
std::vector<ON_3dPoint> printOf(const ON_Geometry& g);
bool samePrint(const std::vector<ON_3dPoint>& a, const std::vector<ON_3dPoint>& b, double tol);

// ---- a host's form read for placing
struct Piece {
    std::vector<ON_3dPoint> pts;  // a polyline (closed: the first point not repeated); solid on its left (seen from above)
    bool closed = true;
    bool hole = false;            // a courtyard's side
    std::vector<double> at;       // the length along it at each point (closed: at.size() == pts.size() + 1)
    double len = 0;
    std::vector<int> kinks;       // points where it turns more than 30 degrees (corners)
    ON_BoundingBox box;
    ON_3dPoint pointAt(double s) const;
    ON_3dVector tangentAt(double s) const;  // horizontal, unit
    double nearest(const ON_3dPoint& p, double* dist = nullptr) const;  // the length along it nearest p (in plan)
    double wrap(double s) const;            // closed: into [0, len)
    int segmentAt(double s) const;
};

struct SharpEdge {
    std::vector<ON_3dPoint> pts;  // points along it
    ON_3dVector dir;              // its direction (from first to last, unit)
};

class HostView {
public:
    HostView(const Document& doc, const ON_Geometry& form);
    bool ok() const { return m_ok; }
    const std::string& why() const { return m_why; }
    const ON_Brep& brep() const { return *m_brep; }
    const ON_BoundingBox& box() const { return m_box; }
    double tol() const { return m_tol; }
    double mm(double v) const { return v * m_perMm; }
    // The pieces of the horizontal section at height z, sorted (left to right, then front to back).
    const std::vector<Piece>& sectionAt(double z);
    // The first place a ray meets the form: distance along `dir` (unit) and the face's outward normal there.
    bool ray(const ON_3dPoint& from, const ON_3dVector& dir, double& t, ON_3dVector& n) const;
    // The form's point nearest p, with its outward normal (exact).
    bool nearest(const ON_3dPoint& p, ON_3dPoint& on, ON_3dVector& n) const;
    // Where a vertical line through (x, y) meets the form highest, with the normal there (exact).
    bool fromAbove(double x, double y, ON_3dPoint& on, ON_3dVector& n) const;
    const std::vector<SharpEdge>& sharpEdges() const { return m_sharp; }

private:
    struct Tri {
        ON_3dPoint a, b, c;
        ON_3dVector n;
    };
    struct Node {
        ON_BoundingBox box;
        int left = -1, right = -1, first = 0, count = 0;
    };
    bool m_ok = false;
    std::string m_why;
    double m_tol = 0.001, m_perMm = 1;
    std::unique_ptr<ON_Brep> m_brep;
    ON_BoundingBox m_box;
    std::vector<Tri> m_tris;
    std::vector<Node> m_nodes;
    std::vector<SharpEdge> m_sharp;
    std::map<long long, std::vector<Piece>> m_sections;
    int buildNode(int first, int count, int depth);
};

// ---- landing a placement on a form
struct Landing {
    bool ok = false;
    std::string lost;  // when it cannot land: why
    ON_Plane frame;    // as Instance::frame
    double w = 0, h = 0, u0 = 0, u1 = 0;
    // Facade: the pieces at its middle height, the length along its piece (from the piece's start) and from where s was
    // measured; the follow points (on the section at its middle height, s - w/2 to s + w/2) with their outward normals.
    int pieces = 0;
    double along = 0, from = 0;
    ON_3dPoint anchor = ON_3dPoint::UnsetPoint;
    ON_3dVector anchorDir = ON_3dVector::ZeroVector;
    int span = -1;
    std::vector<ON_3dPoint> strip;
    std::vector<ON_3dVector> stripN;
    double thickness = -1;  // the host's thickness behind its middle (-1: unknown)
    double styleDepth = 0;  // card 50C: a style part's own depth (its recess); 0 none
};
// The base height z is measured from (a level's elevation, else the form's bottom).
double baseHeight(const Document& doc, HostView& v, const Placement& at);
Landing land(const Document& doc, HostView& v, const Placement& at, double w, double h);

// ---- the checks. `others`: the outlines of the host's other openings (four corners each) with their names.
struct Other {
    std::vector<ON_3dPoint> outline;
    ON_3dVector normal;
    std::string name;
};
struct Fit {
    bool ok = true;
    std::string why;
    double bendOut = 0, bendIn = 0;  // how far the surface stands out of / back from the panel's plane
};
Fit check(HostView& v, const Landing& l, const Placement& at, const std::vector<Other>& others);
// The nearest placement that fits (only the coordinates moved), as typed options ("S=2400 Z=900"); "" when none near.
// `widthHint`: a narrower width that fits where it is ("" none).
std::string nearestFit(const Document& doc, HostView& v, const Placement& at, double w, double h, const std::vector<Other>& others,
                       std::string* widthHint = nullptr);
// Card 75D: nearestFit's time (wall seconds, 4 by default: it must answer while the user waits). Tests on a loaded
// machine stretch it (the width hint was cut short under load and placement_50b_refusals failed).
double& nearestFitSeconds();

// ---- geometry
struct Kit {
    bool door = false, holeOnly = false;
    double frameWidth = 0, frameDepth = 0, pane = 0, mullion = 0, paneWidth = 0, reveal = -1;
    // Card 50C: a style window, door or screen (49B, builder style.*): built by its own rules in modules at the landing
    // (flat), its size its own (styleW x styleH, styleD deep: the opening is a recess that deep unless Depth= says).
    component::TypePtr style;
    component::Values styleOver;
    double styleW = 0, styleH = 0, styleD = 0;
};
// What a type gives a placed component (refused for kinds that are no opening: louvres, stairs ...).
bool kitOf(const Document& doc, const component::Type& t, Kit& kit, std::string& why);
// Card 50C: the same with the instance's own values (`sizes`: a style type's module or parameters; a Sketch type's
// frame width and depth).
bool kitOf(const Document& doc, const component::Type& t, const json::Value& sizes, Kit& kit, std::string& why);
// Card 50C: a type's parameter values for an instance: the type's defaults (model units) with its own values laid on
// (numbers as they are, choices by their word).
component::Values valuesOf(const Document& doc, const component::Type& t, const json::Value& sizes);
// The instance's width and height: its own, else the type's, else 1200 x 1500 (a door 900 x 2100).
void sizesOf(const Document& doc, const component::Type& t, const json::Value& sizes, double& w, double& h);
// How deep the opening is cut behind the frame's plane (through: the thickness and a little).
double cutDepth(HostView& v, const Landing& l, const Placement& at, bool& through);
// The opening: a prism along the normal, the outline from just outside the surface to the depth.
std::unique_ptr<ON_Brep> openingPrism(HostView& v, const Landing& l, const Placement& at, const Fit& fit);
// The component: frame and glass (or leaf) at its landing; an opening type: its outline.
std::unique_ptr<ON_Geometry> buildComponent(HostView& v, const Landing& l, const Placement& at, const Kit& kit);

// "12.5" (model units, to 6 digits)
std::string number(double v);

// ---- card 50C: Sketch windows and doors on a Sketch host (core/arch/PlacementSketch.cpp)
// Whether a type is cut and framed by the Sketch tool itself (sketch.through_wall: SketchWindow, SketchDoor).
bool viaSketch(const component::Type& t);
// The opening cut and the frame made by the Sketch tool at a landing: into `m` (the host's model), the frame into
// `frame` (left empty when the instance says Frame=No).
bool sketchCut(const Document& doc, SketchModel& m, const component::Type& t, const json::Value& sizes, const Landing& l, SketchModel& frame,
               std::string& why);
// Where an opening went when a Sketch tool edited its host: the old frame pushed along its normal (at most `reach`) onto
// the face it is a hole in now (`now`), and the wall's thickness there.
bool findSketchOpening(const SketchModel& m, const ON_Plane& old, double w, double h, double reach, ON_Plane& now, double& thickness);
// An opening filled again: its reveals taken out, its front and back (and a door's foot) closed and merged into the
// faces round them.
bool fillSketchOpening(SketchModel& m, const ON_Plane& f, double w, double h, double t, bool door);

}  // namespace dn::place::detail
