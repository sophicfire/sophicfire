// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 52A (docs/commands/structure.md, docs/commands/batch52_structure.md "52A"): reading a form for a structure and
// listing candidate structural systems. Concept only, to be confirmed by a structural engineer.
//
// The form (surfaces, polysurfaces, SubD, meshes) is meshed and read: curvature regions (positive / negative Gaussian,
// single curvature, flat) with their area shares; where it touches the ground (a level or a terrain) or the support
// points given; the largest unsupported span, the rise, the largest cantilever; the openings (a big one in the middle of
// a shell is said); open, self-intersecting or fragmented forms are said and read anyway. The candidate systems are rule
// data (data/struct_systems/*.json, checked against data/struct_systems/schema.json, built in): each says which features
// suit it, what does not, its materials with rule-of-thumb sizes, how to draw it (for 52C) and a few public references.
// Ranking: every system is scored on the features; the best few are shown with a sentence or two of reasons and risks;
// "always" systems (regular primary structure + skin) are always listed, and the user can add any system.
//
// Lengths: geometry and the ground level in model units; the rules and the report in metres (metersPerUnit converts).

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/nodes/Json.h"
#include "opennurbs.h"

namespace dn::structure {

enum class Curv { Positive = 0, Negative = 1, Single = 2, Flat = 3 };
constexpr int kCurvKinds = 4;
const char* curvKey(Curv c);     // "positive", "negative", "single", "flat" (the rule data's keys)
const char* curvName(Curv c);    // "positive Gaussian (dome)" ...
const char* curvNameZh(Curv c);  // "正高斯曲率（穹顶）" ...
// The region colours (one colour per meaning, restrained): warm for domes, blue for saddles, ochre for single
// curvature, light grey for flat.
ON_Color curvColor(Curv c);

enum class Support { Edge = 0, Points = 1, Little = 2, None = 3 };
const char* supportKey(Support s);  // "edge", "points", "little", "none"
enum class Use { Unknown = 0, Roof = 1, Floors = 2 };

// ---- the rule data

struct Range {
    bool set = false;
    double min = 0, bestLo = 0, bestHi = 0, max = 0;
};
struct RiskRule {
    std::string feature, op;  // op: ">", ">=", "<", "<=", "==" ("support" compares its key: value_text)
    double value = 0;
    std::string valueText;
    std::string text, textZh;  // {span}, {rise_span}, {cantilever}, {cantilever_ratio}, {opening}, {positive} ...
};
struct SizeRule {
    std::string member, memberZh;
    std::string of;  // "span", "cantilever", "rise", "fixed" (lo .. hi in millimetres)
    double lo = 0, hi = 0;  // divisors: of/lo .. of/hi (lo the larger size); fixed: millimetres
    double minMm = 0;
    std::string by;  // card 52D: "curvature": the divisor from lo (rise/span 0.1 or flatter) to hi (0.35 or more curved)
};
struct MaterialRule {
    std::string id;  // "steel", "timber", "concrete", "membrane", "glass", "cable"
    bool isDefault = false;
    std::vector<SizeRule> sizes;
};
struct Reference {
    std::string name, author, note, noteZh;
    std::string why, whyZh;  // card 52E: why it stands for its system (one line, our own words)
    int year = 0;
};
struct System {
    std::string id, name, nameZh, family, summary, summaryZh, why, whyZh;
    bool always = false;
    bool curvSet = false;
    double curv[kCurvKinds] = {0, 0, 0, 0};
    Range spanM, riseSpan;
    bool supportSet = false;
    double support[4] = {0, 0, 0, 0};
    double cantileverMax = -1;  // the ratio above which it is penalised (-1: not said)
    double cantileverMin = -1;  // a system made for cantilevers: rewarded above this ratio (-1: not said)
    double floors = 0, centralOpening = 0, deviation = 0, mixed = 0, fragmented = 0;
    std::vector<RiskRule> risks;
    std::vector<std::pair<std::string, std::string>> unsuited;  // text, text_zh
    std::vector<MaterialRule> materials;
    json::Value draw;  // how 52C draws it (grid, members, supports), kept as written
    json::Value quick;  // card 52D's quick numbers (the zone to leave, the checks' common ranges), kept as written
    std::vector<Reference> references;
    std::string file;
    const MaterialRule* material(const std::string& id) const;  // the id's, or the default when empty / not offered
};

struct Library {
    std::vector<System> systems;
    std::vector<std::string> errors;  // "file: field: what is wrong"
    const System* find(const std::string& idOrName) const;
};
// The built-in systems (data/struct_systems/*.json), read and checked once.
const Library& builtInLibrary();
// Systems from texts (file name, JSON text) checked against a schema text (the built-in one when empty).
Library loadLibrary(const std::vector<std::pair<std::string, std::string>>& files, const std::string& schemaText = {});
// The built-in schema text (data/struct_systems/schema.json).
const std::string& builtInSchemaText();
// A JSON value checked against a schema (a subset of JSON Schema: type, required, properties, additionalProperties,
// items, enum, minimum, maximum, minItems); each problem names its field ("materials[1].sizes[0].of: ...").
// Fields starting with "_" (notes) are always allowed.
std::vector<std::string> validate(const json::Value& schema, const json::Value& doc, const std::string& where = {});

// ---- reading a form

struct Request {
    std::vector<std::shared_ptr<const ON_Geometry>> forms;
    std::optional<double> groundZ;                 // the ground level (model units); none: the forms' lowest point
    std::shared_ptr<const ON_Geometry> terrain;    // a terrain surface or mesh (instead of a level)
    std::vector<ON_3dPoint> supports;              // support points given (then no automatic search)
    Use use = Use::Unknown;
    double metersPerUnit = 0.001;
    double deviation = -1;  // 52B: 0..1 how far from a compression-only form (-1: not known yet)
    std::vector<std::string> add;  // systems the user adds (ids or names)
    std::string material;          // "steel", "timber", "concrete" (empty: each system's default)
    int count = 3;                 // candidates shown (0: all)
};

struct Region {
    Curv kind = Curv::Flat;
    ON_Mesh mesh;  // the triangles of the form in this region (lifted a hair off it, to draw over it)
    double area = 0;
};
struct SupportGroup {
    std::vector<ON_3dPoint> points;  // along it (a line support) or the one point
    std::vector<ON_Line> lines;      // the ground edges it is made of (empty: a point support)
    double length = 0;               // model units
    ON_3dPoint centre;
    bool line = false;
};
struct Opening {
    std::vector<ON_3dPoint> loop;
    double area = 0;  // model units²
    ON_3dPoint centre;
    bool central = false;
};

struct Features {
    double size = 0;  // the forms' larger plan side (model units), the scale curvature is judged by
    double area = 0;  // the area read (without faces lying on the ground)
    double share[kCurvKinds] = {0, 0, 0, 0};
    double groundZ = 0;
    bool groundAuto = true, onTerrain = false;
    // Model units:
    double span = 0, rise = 0, cantilever = 0, supportSpacing = 0, supportLength = 0, height = 0;
    double riseSpan = 0, cantileverRatio = 0;
    ON_3dPoint spanAt = ON_3dPoint::UnsetPoint, cantileverAt = ON_3dPoint::UnsetPoint;
    Support support = Support::None;
    int supportCount = 0;
    bool supportsGiven = false;
    double openingShare = 0;
    bool centralOpening = false;
    Use use = Use::Unknown;
    double deviation = -1;  // 52B (-1: not known)
    bool open = false, selfIntersecting = false, fragmented = false;
    int pieces = 0, faces = 0, triangles = 0, boundaryLoops = 0;
    // A feature by its rule-data name ("span_m", "share_positive", "cantilever_ratio" ...); NaN when unknown.
    double value(const std::string& name, double metersPerUnit) const;
};

struct Candidate {
    const System* system = nullptr;
    double score = 0;  // 0..100
    bool added = false;
    std::vector<std::string> reasons, reasonsZh, risks, risksZh;
    std::string material;  // the material used for the sizes
    std::vector<std::string> sizes, sizesZh;  // "Shell thickness: 80–120 mm"
};

struct Result {
    bool ok = false;
    std::string error;
    Features f;
    std::vector<Region> regions;
    std::vector<SupportGroup> supports;
    std::vector<Opening> openings;
    std::vector<Candidate> ranked;  // every system, best first
    std::vector<size_t> shown;      // into ranked: the ones to list (the best `count`, the always-listed, the added)
    std::vector<std::string> notes, notesZh;  // open, self-intersecting, fragmented, no supports ...
    std::vector<std::string> unknownAdds;     // Request::add entries that name no system
    bool needSupports = false;  // nothing touches the ground: ask for support points
    double metersPerUnit = 0.001;
};

Result suggest(const Request& rq, const Library& lib = builtInLibrary());

// "Concept only, to be confirmed by a structural engineer. 概念方案，需结构工程师确认。"
const char* conceptNote();
// The report: the features, the candidates with reasons, risks and sizes, the notes and the concept line. In Chinese
// when `zh`.
std::string report(const Result& r, bool zh);
// The same as JSON (lengths in metres and in model units).
json::Value resultJson(const Result& r);
// "1/5" for 0.2 ...
std::string ratioText(double r);

}  // namespace dn::structure
