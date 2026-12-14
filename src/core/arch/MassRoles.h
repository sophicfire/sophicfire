// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 74C1 (docs/commands/batch74_design_moves_library.md, "74C1 完成"): masses that are an existing building and the
// new parts added to it. A mass carries its role (its Arch.Role text, or a tag existing / new, role:existing ...; 73D's
// heavy and light are the same mechanism). A mass tagged existing is built in an existing manner: a plain old building
// (masonry or render, punched windows, its own colour family; or a style of its own, roles.existing.style), and the new
// style's moves leave it alone unless they say on: existing. The new parts follow the style (roles.new laid over it).
// How the two meet is one of six relations, each with a joint that makes the old / new reading clear:
//   stack       the new on top: a shadow gap (a dark recessed band), an overhang or a setback with a rail;
//   front_back  the new beside: a glass link (the new pulled back, a low glazed box between) or a plain gap;
//   wrap        a new skin round the old: a clear gap between them, the new skin glazed, the old seen through it;
//   face        one face of the old replaced: that facade in the new manner inside a proud new frame;
//   roof        only the roof new: the new style's roof on a new ring beam over the old walls;
//   inside      the shell kept: an insertion in the new colour seen through the old openings, framed in the new colour.
// The relation is the style's (roles.relation), else the mass's (Arch.Relation, or a tag relation:roof), else read from
// where the masses stand. Plain C++ and openNURBS, no Qt.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/arch/BuildingRules.h"
#include "core/nodes/Json.h"
#include "core/nodes/MassGroup.h"

namespace dn {
class Document;
}

namespace dn::arch::roles {

using Json = dn::json::Value;
namespace bld = dn::arch::building;

// A mass's role from its tags and user text: Arch.Role wins, else a tag heavy, light, existing or new (also role:<r>).
std::string roleOf(const std::vector<std::string>& tags, const std::vector<std::pair<std::string, std::string>>& userStrings);
// A relation said on a mass: Arch.Relation, else a tag relation:<r>; "" none.
std::string relationOf(const std::vector<std::string>& tags, const std::vector<std::pair<std::string, std::string>>& userStrings);
// Card 74J: the building's use said on a mass (Building Rules' function: public, retail, office, residential, mixed ...):
// Arch.Function, else a tag function:<word>; "" none (Building Rules then takes its own: homes). intent op=design says
// the programme's on the masses it makes, so a memorial hall is not built as homes with balconies.
std::string functionOf(const std::vector<std::string>& tags, const std::vector<std::pair<std::string, std::string>>& userStrings);
// Card 74K: all the programme says on a mass for Building Rules: its use (functionOf), its storeys and their heights,
// its windows: tags storeys:<n>, ground_height:<m>, storey_height:<m>, window:<word>, window_ratio:<share> (or user text
// Arch.Storeys, Arch.GroundHeight, Arch.StoreyHeight, Arch.Window, Arch.WindowRatio). intent op=design says a chapel's
// one tall storey and a quiet public building's punched windows on the mass it makes.
dn::nodes::MassUse useOf(const std::vector<std::string>& tags, const std::vector<std::pair<std::string, std::string>>& userStrings);

const std::vector<std::string>& relationNames();           // stack front_back wrap face roof inside
const std::vector<std::string>& jointTypes(const std::string& relation);  // the first is the default
std::vector<std::string> allJointTypes();
const std::vector<std::string>& finishes();                // brick render stone concrete

// The joint as used: its type and sizes (metres), each from the style or the relation's default (the cases' ranges).
struct Joint {
    std::string type;
    double size = 0, depth = 0;
    double sizeMin = 0, sizeMax = 0;
    std::string side = "S";  // face and inside: the facade (N E S W)
    std::string colour;      // #rrggbb ("" the type's own), or "existing": the old wall's colour, toned down
};
Joint jointFor(const std::string& relation, const Json* joint, std::vector<std::string>& notes);
// What the six relations do and their joints, for describe_style name=roles and the guide.
std::string relationsText();

// One mass as the plan sees it (model units).
struct MassView {
    std::string role;          // existing, new, or another (heavy, light, "")
    std::string relation;      // said on the mass
    bld::Region footprint;
    double z0 = 0, height = 0;
};

// The plan for one call of the builder: nothing when no mass is existing.
struct Plan {
    bool on = false;
    std::string relation;      // as chosen ("" none: the existing built alone in its manner)
    std::string relationFrom;  // style, mass, read from the masses
    Joint joint;
    std::vector<std::string> roleOf;  // per mass: existing, new (untagged masses next to an existing one are new)
    Json existing, fresh;      // the styles the two take (fresh: the new)
    std::string newColour, oldColour;  // #rrggbb
    std::string finish;
    std::vector<std::string> notes;
    double unit = 1;           // model units a metre
};
// `style`: the style the building is made in (null: none).
Plan plan(const Json* style, const std::vector<MassView>& masses, double unit, double tol);

// The existing manner: neutral (or roles.existing.style) with the plain old building's layers, laid over by
// roles.existing, its moves those of the style that say on: existing (the word taken out of on).
Json existingStyle(const Json* style, const std::string& relation, const std::string& finish, double unit);
// The new parts' style: the style without its on: existing moves, roles.new laid over it, and what the relation asks
// of it (wrap: a glazed skin).
Json newStyle(const Json* style, const std::string& relation);

// What the existing parts came to, for the new ones' joints.
struct Built {
    bld::Region footprint;
    double z0 = 0, top = 0, wallTop = 0;  // model units: the foot, the roof slab's top, the walls' top
};
Built builtOf(const bld::Input& in, const bld::Building& B);

// Before a new mass is built: moved by its joint (stack: lifted by the shadow gap, grown by the overhang, set back;
// front_back: pulled back for the link or gap; wrap: kept clear of the old). Said in `notes`.
void adjustNew(const Plan& p, bld::Input& in, const std::vector<Built>& existing, std::vector<std::string>& notes);
// Before the existing mass is built: face asks its side's facade for the new face's windows at a new face's ratio, inside
// for wider punched windows there (the insertion seen through them) (the
// side's plan lines get a facade hint: one ratio for the whole building would open the old walls too).
void prepareExisting(const Plan& p, bld::Input& in);
// After the existing building is made: the face's frame, the roof's ring beam, the inside's framed openings and its
// insertion (when no new mass is given), the old floors through the insertion taken away. `newMasses`: the new masses
// (inside: built as plain insertions, not buildings).
void finishExisting(const Plan& p, const bld::Input& in, bld::Building& B, const std::vector<MassView>& newMasses);
// After a new building is made: the joint's pieces (shadow band, soffit, rail, glass link); wrap: its floors and inner
// parts where the old one stands taken away.
void finishNew(const Plan& p, const bld::Input& in, bld::Building& B, const std::vector<Built>& existing);
// An insertion (inside): the new mass as one plain solid in the new colour.
bld::Piece insertion(const Plan& p, const MassView& m);

// The joint pieces carry kinds starting "joint" (and "insert"): their role is joint.
bool isJointKind(const std::string& kind);

// read_building's old_new section: the masses tagged existing / new (with the relation said), the building's pieces by
// role (count, wall and glass area in square metres), existing_share and the joint pieces. Null when nothing is tagged.
Json reading(const dn::Document& doc);

}  // namespace dn::arch::roles
