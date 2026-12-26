// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "core/Export.h"
#include "core/Meshing.h"

namespace dn {

namespace {

int s_quality = 1;  // Medium
const char* kQuality[3] = {"Coarse", "Medium", "Fine"};

bool isOption(std::string typed, const char* name)
{
    std::transform(typed.begin(), typed.end(), typed.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return !typed.empty() && n.rfind(typed, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lowered(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string numberText(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

}  // namespace

// Batch 32D: the mesh by Quality, with MaxEdge and Tolerance where given; with TargetFaces, the longest edge searched
// for (halving the step each time, about a dozen tries) so the face count comes as near the target as it can.
ON_Mesh MeshCommand::meshFor(const ON_Brep& b, int* bad) const
{
    MeshSettings s = meshQuality(b, m_quality);
    if (m_tolerance > 0) s.maxDeviation = m_tolerance;
    if (m_maxEdge > 0) s.maxEdge = m_maxEdge;
    // Card NPICK-2: flat faces get even, near-equilateral triangles (EvenFlat=No: only the outline's points, the fewest
    // triangles). Their side: Max Edge when given, else by Quality from the object's size (a 20th of its box's diagonal at
    // Medium, a 12th Coarse, a 32nd Fine).
    if (m_evenFlat && m_targetFaces <= 0 && !(m_maxEdge > 0)) {
        const ON_BoundingBox bb = b.BoundingBox();
        static const double parts[3] = {12, 20, 32};
        if (bb.IsValid()) s.flatEdge = bb.Diagonal().Length() / parts[std::clamp(m_quality, 0, 2)];
    }
    if (m_targetFaces <= 0) return closedMesh(b, s, bad);
    // Faces set by their size, not by how far they may be off the surface: the deviation and angle loosened (a Tolerance
    // given still holds), then the longest edge chosen by the target.
    const ON_BoundingBox bb = b.BoundingBox();
    const double diag = bb.IsValid() ? bb.Diagonal().Length() : 1;
    if (!(m_tolerance > 0)) s.maxDeviation = 0.05 * diag;
    s.maxAngle = 45;
    const double target = double(m_targetFaces);
    double lo = diag * 1e-5, hi = diag;  // a shorter longest edge gives more faces
    ON_Mesh best;
    int bestBad = 0;
    double bestOff = 1e300;
    for (int i = 0; i < 24; ++i) {
        const double e = std::sqrt(lo * hi);
        s.maxEdge = e;
        int lost = 0;
        ON_Mesh m = closedMesh(b, s, &lost);
        const double n = double(m.FaceCount());
        const double off = std::abs(n - target);
        if (n > 0 && off < bestOff) bestOff = off, best = m, bestBad = lost;
        if (off <= 0.03 * target || hi / lo < 1.0001) break;
        if (n > target) lo = e;
        else hi = e;
    }
    if (bad) *bad = bestBad;
    return best;
}

MeshCommand::MeshCommand() : m_quality(s_quality) {}

Prompt MeshCommand::prompt(const CommandContext& ctx) const
{
    Prompt p;
    p.text = ctx.doc.selected().empty() ? "Select surfaces and polysurfaces to mesh. Press Enter when done"
                                        : "Select more, or press Enter to mesh";
    p.selectObjects = true;
    p.options = {{"Quality", kQuality[m_quality]}};
    // Batch 32D (docs/commands/mesh_and_export.md, batch 32D section): by target, each this run only (0: not used).
    p.options.push_back({"MaxEdge", numberText(m_maxEdge)});
    p.options.push_back({"Tolerance", numberText(m_tolerance)});
    p.options.push_back({"TargetFaces", std::to_string(m_targetFaces)});
    p.options.push_back({"DeleteInput", m_deleteInput ? "Yes" : "No"});  // batch 33C
    p.options.push_back({"EvenFlat", m_evenFlat ? "Yes" : "No"});  // card NPICK-2
    return p;
}

Step MeshCommand::start(CommandContext& ctx, const std::string&) { return cont(prompt(ctx)); }

Step MeshCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape && m_ask == Ask::None) return {Step::State::Cancelled, {}, {}};
    if (m_ask != Ask::None) {  // batch 32D: the number for MaxEdge, Tolerance or TargetFaces
        const Ask ask = m_ask;
        m_ask = Ask::None;
        if (in.kind != Input::Kind::Text) return cont(prompt(ctx));
        char* end = nullptr;
        const double v = std::strtod(in.text.c_str(), &end);
        if (end == in.text.c_str() || *end != 0 || !std::isfinite(v) || v < 0)
            return cont(prompt(ctx), "Type a number, 0 or more (0: not used).");
        if (ask == Ask::MaxEdge) m_maxEdge = v;
        else if (ask == Ask::Tolerance) m_tolerance = v;
        else if (v != 0 && v < 4) return cont(prompt(ctx), "TargetFaces is a number of faces, at least 4 (0: not used).");
        else m_targetFaces = int(std::lround(std::min(v, 5e6)));
        return cont(prompt(ctx));
    }
    if (in.kind == Input::Kind::Text) {
        const std::string t = lowered(in.text);
        if (t == "maxedge" || t == "tolerance" || t == "targetfaces") {
            m_ask = t == "maxedge" ? Ask::MaxEdge : t == "tolerance" ? Ask::Tolerance : Ask::TargetFaces;
            Prompt p;
            p.text = m_ask == Ask::MaxEdge ? "Longest mesh edge (0: no limit) <" + numberText(m_maxEdge) + ">"
                   : m_ask == Ask::Tolerance ? "Largest distance from the surface (0: by Quality) <" + numberText(m_tolerance) + ">"
                                             : "About how many faces in each mesh (0: not used) <" + std::to_string(m_targetFaces) + ">";
            return cont(p);
        }
        if (t == "evenflat") {  // card NPICK-2: flat faces' triangles even (Yes) or the fewest (No)
            m_evenFlat = !m_evenFlat;
            return cont(prompt(ctx));
        }
        if (t == "evenflat=yes" || t == "evenflat=no") {
            m_evenFlat = t == "evenflat=yes";
            return cont(prompt(ctx));
        }
        if (t == "deleteinput") {  // batch 33C: the surfaces and polysurfaces meshed are deleted
            m_deleteInput = !m_deleteInput;
            return cont(prompt(ctx));
        }
        if (isOption(in.text, "quality")) {
            m_quality = (m_quality + 1) % 3;
            return cont(prompt(ctx));
        }
        for (int q = 0; q < 3; ++q)
            if (isOption(in.text, kQuality[q])) {
                m_quality = q;
                return cont(prompt(ctx));
            }
        return cont(prompt(ctx), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt(ctx));
    if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
    return make(ctx);
}

Step MeshCommand::make(CommandContext& ctx)
{
    std::vector<ObjectId> made, meshed;
    int skipped = 0, faces = 0, open = 0, lost = 0;
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b) {
            ++skipped;
            continue;
        }
        int bad = 0;
        const ON_Mesh m = meshFor(*b, &bad);
        lost += bad;
        if (m.FaceCount() == 0) {
            ++skipped;
            continue;
        }
        if (b->IsSolid() && !m.IsClosed()) ++open;
        const int layer = o->layer;
        if (ObjectId nid = ctx.doc.add(m, layer)) {
            made.push_back(nid);
            faces += m.FaceCount();
            meshed.push_back(id);
        }
    }
    if (made.empty()) return {Step::State::Cancelled, {}, "Nothing to mesh: pick surfaces or polysurfaces."};
    s_quality = m_quality;
    if (m_deleteInput)  // batch 33C
        for (ObjectId id : meshed) ctx.doc.remove(id);
    ctx.doc.setSelection(made);
    std::string msg = "Made " + std::to_string(made.size()) + (made.size() == 1 ? " mesh, " : " meshes, ") +
                      std::to_string(faces) + " faces.";
    if (skipped) msg += " " + std::to_string(skipped) + " not a surface or polysurface, skipped.";
    if (open || lost) msg += " Note: some edges could not be kept closed.";
    if (m_deleteInput) msg += " " + std::to_string(meshed.size()) + (meshed.size() == 1 ? " object meshed was deleted." : " objects meshed were deleted.");
    return {Step::State::Done, {}, msg};
}

// ---- Export

Step ExportCommand::start(CommandContext& ctx, const std::string&)
{
    if (ctx.lineWordsLeft > 0) m_typed = true;  // card 77N: "Export /x.obj" (a file name follows on the line): no file window
    if (!ctx.doc.selected().empty()) {
        if (!m_typed) return {Step::State::Done, {}, {}};  // the window asks for the file
        m_askName = true;
        Prompt p;
        p.text = "File name to export (.step, .igs, .ifc, .stl, .obj, .skp, .glb, .gltf, .usda or .usdz)";
        return cont(p);
    }
    Prompt p;
    p.text = "Select objects to export. Press Enter when done";
    p.selectObjects = true;
    return cont(p);
}

Step ExportCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_askName) {
        if (in.kind != Input::Kind::Text || in.text.empty()) {
            Prompt p;
            p.text = "File name to export (.step, .igs, .ifc, .stl, .obj, .skp, .glb, .gltf, .usda or .usdz)";
            return cont(p, "Type a file name ending in .step, .stp, .igs, .iges, .ifc, .stl, .obj, .skp, .glb, .gltf, .usda or .usdz.");
        }
        std::string path = in.text;
        if (path.size() > 1 && path.front() == '"' && path.back() == '"') path = path.substr(1, path.size() - 2);
        std::string report;
        const bool ok = exportFile(ctx.doc, ctx.doc.selected(), path, 1, report);
        return {ok ? Step::State::Done : Step::State::Cancelled, {}, report};
    }
    if (in.kind != Input::Kind::Enter) {
        Prompt p;
        p.text = "Select objects to export. Press Enter when done";
        p.selectObjects = true;
        return cont(p);
    }
    if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
    if (!m_typed) return {Step::State::Done, {}, {}};
    m_askName = true;
    Prompt p;
    p.text = "File name to export (.step, .igs, .ifc, .stl, .obj, .skp, .glb, .gltf, .usda or .usdz)";
    return cont(p);
}

}  // namespace dn
