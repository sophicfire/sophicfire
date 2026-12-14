// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50A: component types built (ComponentBuild.h).
#include "core/arch/ComponentBuild.h"

#include <cmath>

namespace dn::component {
namespace parts = dn::arch::parts;

namespace {

int whole(const Values& a, const char* k) { return int(std::lround(a.get(k))); }

s1001::FrameParams frameOf(const Type& t, const Values& a)
{
    s1001::FrameParams p;
    p.style = s1001::FrameStyle(argChoice(t, a, "style"));
    p.width = a.get("width"), p.depth = a.get("depth"), p.width2 = a.get("width2"), p.depth2 = a.get("depth2");
    p.location = s1001::Location(argChoice(t, a, "location"));
    return p;
}

void readStair(const Type& t, const Values& a, s1001::StairParams& p)
{
    p.style = s1001::StairParams::Style(argChoice(t, a, "style"));
    p.width = a.get("width"), p.riser = a.get("riser"), p.tread = a.get("tread"), p.slab = a.get("slab");
    p.stringerWidth = a.get("stringer_width"), p.stringerDepth = a.get("stringer_depth");
    p.railOffset = a.get("rail_offset"), p.railHeight = a.get("rail_height"), p.rails = a.flag("rails");
}

}  // namespace

Built buildSketch(const Type& t, const Values& params, SketchTarget& g)
{
    Built r;
    if (!g.out) {
        r.why = "nothing to build into";
        return r;
    }
    const Values a = arguments(t, params, unitsPerMm(g.unit));
    const std::string& b = t.builder;
    auto needFace = [&] {
        if (g.src && g.face >= 0) return true;
        r.why = "Pick a face.";
        return false;
    };
    if (b == "sketch.frame") {
        if (!needFace()) return r;
        r.ok = s1001::buildFrame(*g.out, *g.src, g.face, a.flag("door"), frameOf(t, a), &r.why);
        r.count = r.ok ? 1 : 0;
    } else if (b == "sketch.through_wall") {
        if (g.face < 0) {
            r.why = "Pick a wall face.";
            return r;
        }
        if (!g.frameOut) {
            r.why = "no model for the frame";
            return r;
        }
        // As SketchWindow and SketchDoor always did: the frame's second width and depth stay the section's own.
        s1001::FrameParams fp;
        fp.style = s1001::FrameStyle(argChoice(t, a, "frame_style"));
        fp.width = a.get("frame_width"), fp.depth = a.get("frame_depth");
        const bool door = a.flag("door");
        r.ok = s1001::cutWindowOrDoor(*g.out, *g.frameOut, g.face, g.at, a.get("width"), a.get("height"), door, door ? 0.0 : g.sill, g.left, g.right,
                                      a.flag("frame"), fp, g.placed, &r.why);
        r.count = r.ok ? 1 : 0;
    } else if (b == "sketch.opening") {
        r.ok = s1001::cutOpening(*g.out, g.face, g.at, a.get("width"), a.get("height"), a.get("depth"), &r.why);
        r.count = r.ok ? 1 : 0;
    } else if (b == "sketch.panel_divide") {
        if (!needFace()) return r;
        r.ok = s1001::buildPanelDivide(*g.out, *g.src, g.face, whole(a, "rows"), whole(a, "columns"), a.get("divider"), frameOf(t, a), &r.why);
        r.count = r.ok ? whole(a, "rows") * whole(a, "columns") : 0;
    } else if (b == "sketch.louvres") {
        if (!needFace()) return r;
        r.count = s1001::buildLouvres(*g.out, *g.src, g.face, argChoice(t, a, "direction") == 1, a.get("depth"), a.get("thickness"), a.get("spacing"),
                                      a.get("angle"), s1001::Location(argChoice(t, a, "location")), &r.why);
        r.ok = r.count > 0;
    } else if (b == "sketch.grille") {
        if (!needFace()) return r;
        r.count = s1001::buildGrille(*g.out, *g.src, g.face, argChoice(t, a, "shape") == 1, a.get("bar_width"), a.get("bar_depth"), a.get("spacing"),
                                     a.get("spacing_y"), whole(a, "spokes"), s1001::Location(argChoice(t, a, "location")), &r.why);
        r.ok = r.count > 0;
    } else if (b == "sketch.screen") {
        if (!needFace()) return r;
        r.count = s1001::buildScreen(*g.out, *g.src, g.face, a.get("opening_width"), a.get("opening_height"), a.get("column_spacing"),
                                     a.get("row_spacing"), a.get("angle"), a.get("thickness"), s1001::Location(argChoice(t, a, "location")), &r.why);
        r.ok = r.count > 0;
    } else if (b == "sketch.stair") {
        s1001::StairParams p;
        readStair(t, a, p);
        p.risers = whole(a, "risers");
        if (p.riser <= 0 || p.tread <= 0 || p.width <= 0 || p.risers < 1) {
            r.why = "Riser, tread, width and risers must be more than 0.";
            return r;
        }
        s1001::buildFlight(*g.out, g.a, g.b - g.a, p);
        r.ok = true, r.count = p.risers;
    } else if (b == "sketch.stair_u") {
        s1001::StairUParams p;
        readStair(t, a, p);
        p.channel = argChoice(t, a, "stringer_type") == 1;
        p.gap = a.get("gap"), p.risers = whole(a, "risers1"), p.risers2 = whole(a, "risers2"), p.left = argChoice(t, a, "hand") == 1;
        if (p.riser <= 0 || p.tread <= 0 || p.width <= 0 || p.risers < 1 || p.risers2 < 1) {
            r.why = "Riser, tread, width and risers must be more than 0.";
            return r;
        }
        s1001::buildStairU(*g.out, g.a, g.b - g.a, p);
        r.ok = true, r.count = p.risers + p.risers2;
    } else if (b == "sketch.spiral") {
        s1001::SpiralParams p;
        p.width = a.get("width"), p.riser = a.get("riser"), p.angleDeg = a.get("angle"), p.risers = whole(a, "risers");
        p.thickness = a.get("thickness"), p.pole = a.get("pole"), p.railOffset = a.get("rail_offset"), p.railHeight = a.get("rail_height");
        p.rails = a.flag("rails"), p.left = argChoice(t, a, "turn") == 1;
        if (p.width <= 0 || p.riser <= 0 || p.risers < 1 || p.angleDeg <= 0) {
            r.why = "Width, riser, angle and risers must be more than 0.";
            return r;
        }
        s1001::buildSpiral(*g.out, g.a, g.b - g.a, p);
        r.ok = true, r.count = p.risers;
    } else {
        r.why = t.id + " is made by " + t.builder + ", not by a Sketch tool";
    }
    return r;
}

bool openingKit(const Type& t, const FromMm& fromMm, OpeningKit& out, std::string* why)
{
    if (t.builder != "arch.opening") {
        if (why) *why = t.id + " is made by " + t.builder + ", not as a door or window object (arch.opening)";
        return false;
    }
    const Values a = arguments(t, defaults(t, fromMm), fromMm);
    out.door = a.flag("door");
    out.frameWidth = a.get("frame_width"), out.frameDepth = a.get("frame_depth");
    out.leaf = a.get("leaf", fromMm(40)), out.glass = a.get("glass", fromMm(10));
    return true;
}

bool facadeKit(const Type& t, const FromMm& fromMm, FacadeKit& out, std::string* why)
{
    if (t.builder != "facade.opening") {
        if (why) *why = t.id + " is made by " + t.builder + ", not as a facade opening (facade.opening)";
        return false;
    }
    const Values a = arguments(t, defaults(t, fromMm), fromMm);
    out.layout = a.str("layout");
    out.reveal = a.get("reveal"), out.frameDepth = a.get("frame_depth"), out.frameWidth = a.get("frame_width"), out.mullion = a.get("mullion");
    out.paneWidth = a.get("pane_width");
    out.paneWidthTall = a.has("pane_width_tall") ? a.get("pane_width_tall") : out.paneWidth;
    return true;
}

std::string facadeTypeFor(const std::string& word) { return word == "door" ? "facade-entrance" : "facade-" + word; }

// ---- card 49B: style components

double styleModule(const Type& t, const Values& params, const FromMm& fromMm)
{
    if (t.param("grade")) return fromMm(parts::fenMetres(int(std::lround(params.get("grade", 5)))) * 1000.0);
    return params.get("module", fromMm(100));
}

Values styleParams(const Type& t, const Values& over, const FromMm& fromMm)
{
    Values p = defaults(t, fromMm);
    for (const auto& [k, v] : over.num) {
        if (const Param* q = t.param(k); q && q->kind == ParamKind::Choice) {
            // a choice given by its index
            if (v >= 0 && size_t(v) < q->choices.size()) p.text[k] = q->choices[size_t(v)], p.num[k] = v;
            continue;
        }
        p.num[k] = v;
    }
    for (const auto& [k, v] : over.text) {
        p.text[k] = v;
        if (const Param* q = t.param(k))
            for (size_t i = 0; i < q->choices.size(); ++i)
                if (q->choices[i] == v) p.num[k] = double(i);
    }
    return p;
}

parts::Made buildStyle(const Type& t, const Values& over, const FromMm& fromMm, bool full, parts::Kit& k)
{
    parts::Made m;
    if (!isStyleType(t)) {
        m.why = t.id + " is made by " + t.builder + ", not as a style component";
        return m;
    }
    const Values p = styleParams(t, over, fromMm);
    parts::Ctx c;
    c.module = styleModule(t, p, fromMm);
    c.full = full;
    // The builder's arguments: numbers stay in modules (no length parameters other than the module itself).
    Values a = arguments(t, p, [](double v) { return v; });
    m = parts::build(t.builder, a, c, k);
    m.dims["module"] = c.module;
    return m;
}

std::string typeIdFor(const Document* doc, const std::string& name)
{
    auto norm = [](std::string s) {
        std::string o;
        for (char ch : s) {
            const unsigned char u = static_cast<unsigned char>(ch);
            o += u < 128 ? (ch == ' ' || ch == '_' ? '-' : char(std::tolower(u))) : ch;
        }
        return o;
    };
    const std::string n = norm(name);
    if (n.empty()) return {};
    const std::vector<std::string> ids = allIds(doc);
    for (const std::string& id : ids)
        if (id == n) return id;
    for (const std::string& id : ids)
        if (TypePtr t = find(doc, id))
            for (const std::string& al : t->aliases)
                if (norm(al) == n) return id;
    return {};
}

}  // namespace dn::component
