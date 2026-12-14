// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 65A (docs/commands/batch65_arch_style_quality.md, "65A"): check style_fit for architecture. A style's recognition
// layer lists 3-5 traits one sees at a glance, each a measure with a min and/or max ({"measure": "wall_beyond_mass",
// "min": 1, "what": "concrete wall plates run on past the mass"}). The measures here look at a building as Building
// Rules makes it: its parts (walls, glass, frames, slabs, roof ...) and the masses it stands on. They are registered in
// the shared measure table (core/StyleFit.h, registerMeasure), next to the form languages', so `check style_fit
// kind=arch` and the comparison sheet use the same code. Lengths are given in metres whatever the model's units.
// Plain C++, no Qt.

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/StyleFit.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"


namespace dn {
class Document;
struct Object;
}  // namespace dn

namespace dn::arch::fit {

using Json = dn::json::Value;

// One piece of a building: its geometry (a polysurface) and which part it is.
struct Part {
    std::shared_ptr<const ON_Geometry> geometry;
    std::string part;   // slab, wall, glass, frame, balcony, canopy, roof, core, floor, partition, stair (Building Rules')
    std::string kind;   // finer when known ("column", "parapet", "string" ...); may be empty
    int storey = -1;
    long long id = 0;   // the model object it is, when read from a document
};

struct Building {
    std::vector<Part> parts;
    std::vector<std::shared_ptr<const ON_Geometry>> masses;  // what it was built on (may be empty: then its parts' box)
    double metre = 1;    // model units in a metre
    double tol = 0.001;  // model units
};

// Card 65C: what a measure kept in another file (core/arch/ArchTypology.cpp) reads of a building: its plan seen from
// above, made once a check from the same reading as the measures here. Lengths and heights in model units unless named.
struct PlanView {
    double metre = 1;                 // model units in a metre
    double z0 = 0;                    // the mass's foot
    ON_BoundingBox massBox;
    // A plan grid over the mass's box (two cells of margin): cells `cell` wide from (x0, y0), nx by ny.
    double x0 = 0, y0 = 0, cell = 1;
    int nx = 0, ny = 0;
    // Per cell: -2 under a roof or an upper floor, -1 open and reached from outside, else the open court it is in (0, 1 ...).
    std::vector<int> court;
    std::vector<double> courtArea;    // each court's area (m2)
    double coveredArea = 0;           // under the roofs and upper floors (m2)
    std::vector<ON_2dPoint> columns;  // the free-standing columns' centres
    // Each upward roof face (pitched or flat, not the cornices' undersides): its lowest point above the foot (m), its area
    // (m2): where the eaves are.
    std::vector<std::pair<double, double>> roofFeet;
    // Each enclosing wall's top above the foot (m) and its upright area (m2).
    std::vector<std::pair<double, double>> wallTops;
    double cx(int i) const { return x0 + (i + 0.5) * cell; }
    double cy(int j) const { return y0 + (j + 0.5) * cell; }
};
using ViewMeasure = std::function<bool(const PlanView& v, double& value, std::string& why)>;
// A measure on the plan view, registered in the shared table beside these (lengths in metres, as here). It is listed by
// measureNames() and measured by measureAll() after the 65A ones, in the order added.
void addMeasure(const std::string& name, const std::string& what, const std::string& unit, ViewMeasure fn);
// Card 74C3: a measure on the building's pieces themselves (its parts, their storeys and kinds), registered the same way
// (core/arch/RepeatUnit.h: unit_count, step_drop ...). Lengths in model units in the parts (b.metre a metre).
using PartsMeasure = std::function<bool(const Building& b, double& value, std::string& why)>;
void addPartsMeasure(const std::string& name, const std::string& what, const std::string& unit, PartsMeasure fn);

// The architecture's measures, added to the shared table (done once; also done when the program starts).
void registerMeasures();
// Their names, in the order they are listed.
std::vector<std::string> measureNames();

// The style's recognition criteria measured on the building.
dn::form::FitResult fit(const Building& b, const Json& style);
// Every architecture measure on the building that can be measured on it, in measureNames() order.
std::vector<std::pair<std::string, double>> measureAll(const Building& b);

// The part a layer's name stands for ("Building::Walls" or "Walls" -> wall); empty for any other layer.
std::string partOfLayer(const std::string& layerName);

// Card 65C: the layer ArchStyle Typology=Regroup keeps the masses it laid out again on (for reference; never deleted).
// fromDocument does not take the solids on it as masses.
constexpr const char* kOriginalMassLayer = "Original masses";

// The buildings among these objects: the pieces on the Building layers, split by the building their name gives
// ("Building 2 / 3F / wall"); closed solids on other layers are taken as the masses of every one of them. The label of
// each is "Building 2" (or "building" when the names say none).
std::vector<std::pair<std::string, Building>> fromDocument(const Document& doc, const std::vector<const Object*>& objs);

}  // namespace dn::arch::fit
