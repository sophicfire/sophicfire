// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 61A (docs/commands/batch61_form_styles.md, after card 65A's plan): check style_fit. A style's recognition layer
// lists 3-5 traits one sees at a glance, each written so it can be measured on the model:
//   {"measure": "fillet_tiers", "min": 2, "what": "big radii first, then smaller"}
// style_fit measures each on the result and says which pass and, for the others, by how much they miss. The measures
// are a small vocabulary (measureKinds(): proportions, fillet tiers and radii, hard against soft edges, split lines,
// symmetry, through holes, planar share ...), each a function of the shape; card 65A registers the architecture's
// (a wall slab out past the mass, a share of the facade under a lattice ...) with registerMeasure and uses the same
// check. Plain C++, no Qt.

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/nodes/Json.h"
#include "opennurbs.h"

namespace dn::form {

using Json = dn::json::Value;

// What the measures look at: the shape and what is worked out from it once (edges, faces, features), shared by all.
class FitShape {
public:
    FitShape(const ON_Geometry& g, double tol);
    ~FitShape();
    FitShape(const FitShape&) = delete;
    FitShape& operator=(const FitShape&) = delete;
    const ON_Geometry& geometry() const { return m_g; }
    const ON_Brep* brep() const;  // the polysurface (an extrusion's brep form), null for other kinds
    double tol() const { return m_tol; }
    ON_BoundingBox box() const { return m_box; }
    double side(int i) const;     // sorted: 0 the longest, 2 the shortest
    struct Data;
    const Data& data() const;     // worked out when first asked
    // Card 61B: a place for work several measures share on this shape (the sections along it ...), by a key.
    std::shared_ptr<void>& slot(const std::string& key) const { return m_slots[key]; }

private:
    const ON_Geometry& m_g;
    double m_tol;
    ON_BoundingBox m_box;
    mutable std::unique_ptr<Data> m_data;
    mutable std::unique_ptr<ON_Brep> m_ownBrep;
    mutable std::map<std::string, std::shared_ptr<void>> m_slots;
};

// A measure: its value on the shape; false with why when it cannot be measured on it (a curve has no fillets).
using MeasureFn = std::function<bool(const FitShape& shape, double& value, std::string& why)>;
struct MeasureKind {
    std::string name;
    std::string what;   // what the number is, for describe_style kind=form name=criteria
    std::string unit;   // "", "share", "count", "ratio"
    MeasureFn fn;
};
// Card 65A adds its measures here; a name registered again replaces the earlier one.
void registerMeasure(MeasureKind kind);
const MeasureKind* measureKind(const std::string& name);
std::vector<const MeasureKind*> measureKinds();
std::string criteriaText();
// Card 61C (FormMovesSculpt.cpp): the sculpture measures (pieces, slab levels, twist, developable and concave shares ...),
// added to the table when it is first made.
void addSculptMeasures(std::vector<MeasureKind>& kinds);

struct CriterionResult {
    std::string measure, what;
    bool measured = false;
    double value = 0;
    bool hasMin = false, hasMax = false;
    double min = 0, max = 0;
    bool pass = false;
    std::string miss;   // why it fails: "1, needs at least 2 (1 short)"; or why it could not be measured
};

struct FitResult {
    std::string style;  // the style's id
    std::vector<CriterionResult> rows;
    int passed = 0;
    std::string error;  // nothing measured (no criteria, no shape)
    std::string note;   // card 77N: what was left out of the measuring, when something was
    int total() const { return int(rows.size()); }
    double score() const { return rows.empty() ? 0 : double(passed) / double(rows.size()); }
    std::string text() const;   // "style_fit restrained-industrial: 3 of 4 pass\n  pass fillet_tiers 3 (at least 2) - ..."
    Json json() const;
};

// The style's recognition.criteria measured on `g` (a resolved style: its parents laid under it).
FitResult styleFit(const ON_Geometry& g, const Json& style, double tol);
// Card 65A: the same, with `prepare` called on the shape before anything is measured (it puts what its own measures need
// in a slot: the architecture's measures find the building there, core/arch/ArchFit.h).
FitResult styleFit(const ON_Geometry& g, const Json& style, double tol, const std::function<void(const FitShape&)>& prepare);

// Card 61F: every registered measure on `g` (those that cannot be measured on it left out), in the table's order: the
// languages' distinctness check compares these vectors pair by pair.
std::vector<std::pair<std::string, double>> measureAll(const ON_Geometry& g, double tol);

// How many separate pieces a polysurface is (faces joined through shared edges); 1 for anything else.
int pieceCount(const ON_Geometry& g);

}  // namespace dn::form
