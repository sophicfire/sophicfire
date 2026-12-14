// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 50B (docs/commands/components.md section 7, docs/commands/batch50_components.md "50B"): components placed on a
// host by real lengths, the way an architect says where a window goes, never by a surface's UV:
//   - Facade (s, z): z the height of its bottom above a 35A level (or the host's base); s the length along the host's
//     horizontal section at the component's middle height, from a corner of that section (or where a grid axis crosses
//     it). On a box that is a wall's `along`; on a curved facade it is the arc length, so the window is never stretched.
//     A section of several pieces (a form with two towers, a courtyard) records which piece; a piece gone is reported.
//   - Plan (x, y): skylights and shallow roofs, the middle put straight down onto the host.
//   - Point: a point on the host and the normal there; when the host changes, the nearest point of the new form, refused
//     when that is too far or the normal turned too much.
// The opening is always a prism along the placement's normal, the component's outer outline, cut out of the host (real
// sizes, across the polysurface's edges); the component itself (frame, glass or leaf) is a flat panel (default) or
// follows the surface.
//
// Hosts: 35A walls (the component is a 35A door or window: `along` is s, `sill` is z, core/arch/ArchObject.h), closed
// polysurfaces, extrusions and Sketch solids. A placed component is a document object (its frame and glass, or the
// opening's outline for an `opening` type) carrying what it is (type, its own sizes, host, placement) as DNURBS's own
// user data; the host keeps its uncut form as user data too, so it is always cut again from that form:
//   - at the end of every undo step (core/History.h step-end hook) a host that changed (moved, its history made it
//     again, replaced) or whose components changed is cut again from its form; every component is placed again from its
//     placement (re-measured on the new section); a host deleted takes its components with it, and the step says so.
//   - a component that no longer fits, or whose piece or point is lost, is not cut and the step says why.
// Placing or moving refuses (with the reason and the nearest position that fits) instead of moving anything quietly:
// past the host's edge, over another opening, too near a corner, a flat panel on a surface too curved for it.
// Everything here is DNURBS's own design (BIM programs were ideas only). Plain C++, no Qt.

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/Document.h"
#include "core/ObjectInfo.h"
#include "core/arch/ComponentType.h"
#include "core/nodes/Json.h"

namespace dn::place {

enum class Mode { Facade, Plan, Point };
enum class Panel { Flat, Follow };
enum class From { Corner, Axis };
const char* modeName(Mode m);   // "facade", "plan", "point"
const char* panelName(Panel p);  // "flat", "follow"
const char* fromName(From f);    // "corner", "axis"

// Where a component is, in the model's units.
struct Placement {
    Mode mode = Mode::Facade;
    // Facade: its bottom z above `level` (a 35A level's lasting id; "" the host's base), s along the section piece
    // `piece` at its middle height, from corner `corner` (counted round the piece from the one nearest its south-west)
    // or from where grid axis `axis` (lasting id) crosses it. `anchor`: where s was measured from last time (plan point),
    // so the same corner or crossing is found again after a change.
    double s = 0, z = 0;
    std::string level;
    From from = From::Corner;
    int corner = 0;
    std::string axis;
    int piece = 0;
    ON_3dPoint anchor = ON_3dPoint::UnsetPoint;
    ON_3dVector anchorDir = ON_3dVector::ZeroVector;  // the way the section leaves that corner (found again by it too)
    // How many corners lie between where s is measured from and the component (-1: not known yet). A host that
    // changes so that the same s would land on another face of the section loses it instead of moving it there.
    int span = -1;
    // Plan: its middle (x, y), straight down onto the host.
    double x = 0, y = 0;
    // Point: a point on the host and its normal there (as placed); reach and turn: how far the nearest point of a
    // changed host may be (model units) and how far its normal may turn (degrees).
    ON_3dPoint point = ON_3dPoint::UnsetPoint;
    ON_3dVector normal = ON_3dVector::ZeroVector;
    double reach = 0, turn = 30;
    // The component: flat or following the surface; how deep the opening goes (0: through the host where it is no
    // more than 1 m thick, else a 300 mm recess); how far from a corner it must keep.
    Panel panel = Panel::Flat;
    double depth = 0;
    double cornerGap = -1;  // below 0: 300 mm
};

// A request to place one component.
struct Request {
    std::string type;             // a component type id (ComponentType List)
    ObjectId host = 0;
    Placement at;
    json::Value sizes = json::Value::object();  // the instance's own sizes (width, height ... in model units)
    // Ways to give the coordinates: a point on (or near) the host. Facade: s and z from it; Plan: x and y; Point: it.
    std::optional<ON_3dPoint> near;
    bool haveS = false, haveZ = false, haveXY = false;
};

// What placing or moving gave: the component's id, or a refusal with the reason and the nearest that fits.
struct Result {
    bool ok = false;
    ObjectId id = 0;
    std::string why;      // refused: why
    std::string nearest;  // refused: the nearest placement that fits, as options to type ("S=2400 Z=900"); "" none
    std::string said;     // done: one line
};

// Places a component (inside the caller's undo step): the host cut, the component made. Refused with why and nearest.
Result place(Document& doc, const Request& r);
// Changes a placed component's placement and own sizes (a 35A door or window too: s is its along, z its sill).
// `patch` holds only what changes: any of the Placement fields as typed names (s, z, ds, dz, level, from, corner, axis,
// piece, x, y, dx, dy, point, panel, depth, corner_gap) and sizes (width, height). Refused as place() is.
Result move(Document& doc, ObjectId id, const json::Value& patch);

// MoveComponent At= on a facade: the s (and piece) of the point for a component (a 35A door or window: along its wall),
// set into `patch`. Refused when the point is nowhere near its host.
Result locate(const Document& doc, ObjectId id, const ON_3dPoint& p, json::Value& patch);

// What a step's update did.
struct Report {
    std::vector<ObjectId> rebuilt, removed;
    std::vector<ObjectId> recut;  // hosts cut again
    std::vector<std::string> notes;
    std::string summary() const;
};
// Every host and component brought up to date (called at the end of every undo step; inside it).
Report update(Document& doc);

// Whether an object is a placed component (not 35A's doors and windows); its host's id (0: none or gone).
bool isPlaced(const Object& o);
bool isHost(const Object& o);
ObjectId hostOf(const Document& doc, const Object& o);
// The components placed on a host (35A walls: its doors and windows).
std::vector<ObjectId> componentsOn(const Document& doc, ObjectId host);
// get_object's "placement": {type, host, mode, s, z, level, piece, from, corner/axis, x, y, point, normal, panel,
// width, height, depth, state ("cut", "not cut", "lost"), why, nearest} (a 35A door or window: mode facade, s = along,
// z = sill). Null for other objects.
Info details(const Document& doc, const Object& o);
// Every placed component and 35A door or window of the document (or those of `only`), as text lines or a JSON array.
std::string listText(const Document& doc, const std::vector<ObjectId>& only = {});
std::string listJson(const Document& doc, const std::vector<ObjectId>& only = {});

// The host's form without its openings (null when it is no host with openings: its own geometry is its form).
std::shared_ptr<const ON_Geometry> formOf(const Object& host);

// ---------------------------------------------------------------- card 50C (docs/commands/batch50_components.md "50C")
// The three places joined to the one set of components: Sketch's windows and doors, 35A's ArchWindow / ArchDoor on any
// host, Building Rules' windows baked as components, and the nodes arch.component / arch.place.

// A component its own tool already made (SketchWindow's opening and frame cut into a Sketch wall; a window baked from
// Building Rules laid on its mass) taken as placed where it is, its geometry kept as made: `comp` is the component's
// object, `host` the host's; `form` the host as it was before the cut (null: the host's geometry is uncut, e.g. a mass
// the baked window was laid on, which is cut by the next update). `frame`: where it stands (origin its bottom middle on
// the host's surface, x across left to right seen from outside, y up, z out of the host); w x h its outline; `sizes`
// its own values (width, height and any type parameter it sets for itself, model units, choices as words). `at` gives
// the mode and how it is measured (facade by default, from the nearest corner; Plan; Point); its coordinates are read
// from the frame. From then on it is a placed component: the host's changes carry it, MoveComponent and ArchSet change
// it, ArchRelease makes it plain. Refused (nothing changed) when the host cannot hold components.
Result adopt(Document& doc, ObjectId host, const ON_Geometry* form, ObjectId comp, const std::string& type, const json::Value& sizes,
             const ON_Plane& frame, double w, double h, const Placement& at = Placement());

// A component made where no document is (a window Building Rules made, as its node gives it) marked to be taken as
// placed on `hostKey` (the host's lasting id, arch::key) once it is in a document (baked): the update at the end of that
// step reads its placement from where it stands (`frame` as in adopt), keeps its geometry and cuts the host (`depth`
// deep: the wall's thickness). Changed later like any placed component (ArchSet Type=, MoveComponent).
// `host`: the host's geometry when its lasting id is not known (computed away from the model): the object of the
// document with the same geometry is taken (none: it is baked as plain geometry).
void markPending(ON_Geometry& g, const std::string& hostKey, const std::string& type, const json::Value& sizes, const ON_Plane& frame, double w,
                 double h, double depth, const ON_Geometry* host = nullptr);

// Changes a placed component's type and its own values (`values`: width, height and the type's parameters an
// instance may set, model units; choices as words). The new type must be placeable (a window, door, opening or frame;
// a style window or door). 35A doors and windows change type with ArchSet as before (arch::setParams).
Result setType(Document& doc, ObjectId id, const std::string& type, const json::Value& values);

// Placed components, and hosts, made plain geometry: the openings stay cut as they are, nothing follows any more.
// A component given releases its host and every component on it (they belong together); a host the same. Returns
// how many objects were made plain.
int release(Document& doc, const std::vector<ObjectId>& ids);

// Whether a type can be placed (a window, door, opening or frame, or a style window, door or screen); why not.
bool placeable(const Document& doc, const std::string& type, std::string* why = nullptr);

// ---- placing on geometry that is in no document (the node arch.place). Types come from `types` (a document's own and
// the library's, or one written by the node arch.component). Each request's host is ignored: they are all placed on
// `host` in order (later ones checked against the earlier ones' openings). The host comes back cut (one object, a
// Sketch stays a Sketch), each component as its geometry; one refused says why and the nearest that fits.
struct Made {
    bool ok = false;
    std::string why, nearest, said;
    std::unique_ptr<ON_Geometry> geometry;  // its frame and glass (an opening type: its outline)
    Placement at;                           // as placed (s, piece ... read where it was given by a point)
    double w = 0, h = 0;
    ON_Plane frame = ON_Plane::World_xy;    // where it landed
};
struct OnGeometry {
    bool ok = false;
    std::string why;                    // the host cannot hold components
    std::unique_ptr<ON_Geometry> host;  // cut (as given when nothing was cut)
    std::vector<Made> made;             // one per request
};
OnGeometry placeOn(const Document& doc, const ON_Geometry& host, const std::vector<Request>& requests,
                   const std::function<component::TypePtr(const std::string&)>& types);

}  // namespace dn::place
