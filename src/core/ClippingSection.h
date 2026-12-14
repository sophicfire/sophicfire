// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Clipping sections (docs/commands/clipping_sections.md): where a clipping plane cuts objects, a closed object is capped
// (filled solid or with a hatch pattern) and every cut object gets a thick section outline. How a plane shows its
// sections is kept on the plane itself; the cuts are worked out from the display meshes, once per object and plane
// position, and kept (turning the view does not work them out again).

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
struct Object;

enum class SectionFill { Solid, Hatch, None };

// How a clipping plane shows its sections.
struct SectionStyle {
    bool on = false;
    SectionFill fill = SectionFill::Solid;
    int pattern = 1;                        // the hatch pattern (index into Document::hatchPatterns), for Hatch
    double patternScale = 1;
    ON_Color color = ON_Color::UnsetColor;  // the fill's colour; unset: each object's display colour
    double lineWidth = 3;                   // the outline, this many times as thick as an object's lines
    bool operator==(const SectionStyle& o) const
    {
        return on == o.on && fill == o.fill && pattern == o.pattern && patternScale == o.patternScale && color == o.color &&
               lineWidth == o.lineWidth;
    }
};

// The style kept on a clipping plane (off when it has none).
SectionStyle sectionStyle(const ON_Geometry& clippingPlane);
// A copy of the clipping plane with this style.
std::unique_ptr<ON_ClippingPlaneSurface> withSectionStyle(const ON_ClippingPlaneSurface& c, const SectionStyle& s);
// The text the style is kept in (a user string on the plane) and back; written out here so tests can check it.
std::string sectionStyleText(const SectionStyle& s);
SectionStyle sectionStyleFromText(const std::string& text);

// Saving and opening: the style as Rhino 8 keeps it, a section style of the plane's own (attributes source "from
// object"); and back. `fromAttributes` gives null when the attributes carry no section style or the plane has one already.
void sectionStyleToAttributes(const ON_Geometry& g, ON_3dmObjectAttributes& attrs);
std::unique_ptr<ON_Geometry> sectionStyleFromAttributes(const ON_Geometry& g, const ON_3dmObjectAttributes& attrs);

// Whether an object of this geometry is capped where it is cut: closed polysurfaces (solids), closed extrusions and
// closed meshes. Open ones get only the outline.
bool capsWhenCut(const ON_Geometry& g);

// One object cut by one plane.
struct SectionCut {
    std::vector<std::vector<ON_3dPoint>> loops;     // the cut, as polylines (a closed one ends where it starts)
    std::vector<std::shared_ptr<const ON_Geometry>> caps;  // ON_Hatch regions filling the closed loops (closed objects)
};
// Where `plane` cuts the object's display mesh (the cut matches the shaded picture exactly). Kept per geometry and
// plane: asked again with the same ones, the same cut is handed back without any work. Null where it does not cut.
std::shared_ptr<const SectionCut> cachedSection(const std::shared_ptr<const ON_Geometry>& g, const ON_Plane& plane);
// How many cuts have been worked out so far (tests: turning the view must not add any).
long sectionCutsMade();

// The cut of a display mesh's triangles by a plane, chained into polylines (pieces closer than `join` are joined).
std::vector<std::vector<ON_3dPoint>> meshSectionLoops(const std::vector<ON_3dPoint>& vertices,
                                                      const std::vector<std::array<int, 4>>& faces, const ON_Plane& plane,
                                                      double join);

// The clipping planes showing sections in a viewport: each with its style and where it is (dragged ones where `xf`
// puts them). Planes without sections on are left out.
struct ActiveSection {
    std::uint64_t plane = 0;
    ON_Plane where;
    SectionStyle style;
};
std::vector<ActiveSection> activeSections(const Document& doc, const ON_UUID& viewport,
                                          const std::vector<std::uint64_t>& moved = {},
                                          const ON_Xform& xf = ON_Xform::IdentityTransformation);

// ExtractClippingSections: the exact curves where the plane cuts the object (surfaces, polysurfaces and extrusions
// exactly; meshes along their faces), joined; closed ones closed.
std::vector<std::unique_ptr<ON_Curve>> exactSectionCurves(const ON_Geometry& g, const ON_Plane& plane, double tol);

}  // namespace dn
