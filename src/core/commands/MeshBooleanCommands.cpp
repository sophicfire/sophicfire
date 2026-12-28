// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshBooleanCommands.h"
#include "core/SubD.h"

#include <algorithm>
#include <cctype>

#include "core/MeshBoolean.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

const ON_Mesh* meshOf(const Document& doc, ObjectId id)
{
    // A SubD gives its smooth surface's mesh (docs/commands/subd_basics.md), kept while the SubD exists.
    const Object* o = doc.find(id);
    return o ? meshOfObject(o->geometry).get() : nullptr;
}

std::vector<ObjectId> selectedMeshes(const Document& doc, const std::vector<ObjectId>& except = {})
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (meshOf(doc, id) && std::find(except.begin(), except.end(), id) == except.end()) ids.push_back(id);
    return ids;
}

}  // namespace

bool& MeshBooleanCommand::rememberedDeleteInput()
{
    static bool deleteInput = true;
    return deleteInput;
}

MeshBooleanCommand::MeshBooleanCommand(Kind kind) : m_kind(kind), m_deleteInput(rememberedDeleteInput()) {}

const char* MeshBooleanCommand::name() const
{
    switch (m_kind) {
    case Kind::Union: return "MeshBooleanUnion";
    case Kind::Difference: return "MeshBooleanDifference";
    case Kind::Intersection: return "MeshBooleanIntersection";
    case Kind::Split: return "MeshBooleanSplit";
    }
    return "";
}

Prompt MeshBooleanCommand::prompt() const
{
    Prompt p;
    p.selectObjects = true;
    p.selectKinds = SelectMeshes;
    switch (m_kind) {
    case Kind::Union: p.text = "Select meshes to union. Press Enter when done"; break;
    case Kind::Difference:
        p.text = m_second ? "Select meshes to subtract with. Press Enter when done" : "Select meshes to subtract from. Press Enter when done";
        break;
    case Kind::Intersection:
        p.text = m_second ? "Select the second set of meshes. Press Enter when done" : "Select the first set of meshes. Press Enter when done";
        break;
    case Kind::Split:
        p.text = m_second ? "Select cutting meshes. Press Enter when done" : "Select meshes to split. Press Enter when done";
        break;
    }
    p.options = {{"DeleteInput", m_deleteInput ? "Yes" : "No"}};
    return p;
}

Step MeshBooleanCommand::start(CommandContext& ctx, const std::string& args)
{
    const std::string a = lower(args);
    if (a.find("deleteinput=no") != std::string::npos) m_deleteInput = false;
    if (a.find("deleteinput=yes") != std::string::npos) m_deleteInput = true;
    const std::vector<ObjectId> sel = selectedMeshes(ctx.doc);
    if (m_kind == Kind::Union && sel.size() >= 2) return run(ctx, {});
    if (m_kind != Kind::Union && !sel.empty()) {
        m_first = sel;
        m_second = true;
        ctx.doc.clearSelection();
    }
    return cont(prompt());
}

Step MeshBooleanCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        const std::string t = lower(in.text);
        if (!t.empty() && std::string("deleteinput").rfind(t, 0) == 0) {
            m_deleteInput = !m_deleteInput;
            return cont(prompt());
        }
        return cont(prompt(), "Unknown input: \"" + in.text + "\"");
    }
    if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select meshes in a viewport, then press Enter.");
    const std::vector<ObjectId> sel = selectedMeshes(ctx.doc, m_first);
    if (sel.empty()) return {Step::State::Cancelled, {}, {}};
    if (m_kind == Kind::Union) {
        if (sel.size() < 2) return cont(prompt(), "Select at least two meshes.");
        return run(ctx, {});
    }
    if (!m_second) {
        m_first = sel;
        m_second = true;
        ctx.doc.clearSelection();
        return cont(prompt());
    }
    return run(ctx, sel);
}

Step MeshBooleanCommand::run(CommandContext& ctx, const std::vector<ObjectId>& second)
{
    const std::vector<ObjectId> first = m_kind == Kind::Union ? selectedMeshes(ctx.doc) : m_first;
    auto done = [&](const std::string& msg) {
        ctx.doc.clearSelection();
        return Step{Step::State::Done, {}, msg};
    };
    // Every mesh must be closed, except those Split cuts.
    std::vector<std::string> open;
    auto check = [&](const std::vector<ObjectId>& ids) {
        for (ObjectId id : ids) {
            const int holes = meshOpenings(*meshOf(ctx.doc, id));
            if (holes) {
                const Object* o = ctx.doc.find(id);
                const std::string name = o && !o->name.empty() ? "\"" + o->name + "\"" : "a mesh";
                open.push_back(name + " has " + count(size_t(holes), "hole", "holes"));
            }
        }
    };
    if (m_kind != Kind::Split) check(first);
    check(second);
    if (!open.empty()) {
        std::string list;
        for (size_t i = 0; i < open.size(); ++i) list += (i ? "; " : "") + open[i];
        return done("Only closed meshes can be used: " + list + ". Fill them first (FillMeshHoles). Nothing was changed.");
    }
    std::vector<const ON_Mesh*> a, b;
    for (ObjectId id : first) a.push_back(meshOf(ctx.doc, id));
    for (ObjectId id : second) b.push_back(meshOf(ctx.doc, id));

    const Object* firstObj = ctx.doc.find(first.front());
    const int layer = firstObj->layer;
    const ON_Plane frame = firstObj->frame;
    std::vector<ObjectId> made;
    std::vector<ObjectId> removed;
    int lost = 0;
    std::string note;

    if (m_kind == Kind::Split) {
        size_t cut = 0;
        for (size_t i = 0; i < a.size(); ++i) {
            // Each cutter in turn cuts every piece so far; a piece it does not reach stays whole.
            std::vector<ON_Mesh> pieces{*a[i]};
            bool any = false;
            for (const ON_Mesh* c : b) {
                std::vector<ON_Mesh> next;
                for (const ON_Mesh& p : pieces) {
                    MeshBooleanResult r = meshSplit(p, *c);
                    lost += r.lostFaces;
                    if (!r.met || r.meshes.size() < 2) {
                        next.push_back(p);
                        continue;
                    }
                    any = true;
                    for (ON_Mesh& m : r.meshes) next.push_back(std::move(m));
                }
                pieces = std::move(next);
            }
            if (!any) continue;
            ++cut;
            const Object* o = ctx.doc.find(first[i]);
            for (const ON_Mesh& p : pieces)
                if (ObjectId id = ctx.doc.add(p, o->layer, &o->frame)) made.push_back(id);
            if (m_deleteInput) removed.push_back(first[i]);
        }
        if (!cut) return done("The cutting meshes do not cut " + std::string(a.size() == 1 ? "the mesh" : "any of the meshes") + ". Nothing was changed.");
        note = count(cut, "mesh", "meshes") + " split into " + count(made.size(), "piece", "pieces") + ".";
    } else {
        const MeshBoolOp op = m_kind == Kind::Union ? MeshBoolOp::Union : m_kind == Kind::Difference ? MeshBoolOp::Difference : MeshBoolOp::Intersection;
        // Many cutters, or dense meshes, take a while: the progress window (with Cancel; Escape through MCP) is fed.
        std::function<bool(double)> progress;
        if (ctx.progress) progress = [&ctx](double x) { return ctx.progress("Cutting meshes", x); };
        MeshBooleanResult r = meshBooleanSets(a, b, op, true, progress);
        if (ctx.progress) ctx.progress("", 1);
        if (r.error == "Cancelled.") {
            ctx.doc.clearSelection();
            return {Step::State::Cancelled, {}, "Cancelled. Nothing was changed."};
        }
        lost = r.lostFaces;
        if (!r.met) {
            if (m_kind == Kind::Intersection && r.meshes.empty()) return done("The meshes do not overlap. Nothing was changed.");
            if (m_kind == Kind::Difference) {
                // Only meshes that swallow one of the first set whole (or lie inside it) would change anything.
                bool same = r.meshes.size() == a.size();
                for (size_t i = 0; same && i < a.size(); ++i) same = r.meshes[i].FaceCount() == a[i]->FaceCount();
                if (same) return done("The meshes do not intersect. Nothing was changed.");
            }
            if (m_kind == Kind::Union) note = "The meshes do not intersect; they were put together as one mesh. ";
        }
        for (const ON_Mesh& m : r.meshes)
            if (ObjectId id = ctx.doc.add(m, layer, &frame)) made.push_back(id);
        if (m_deleteInput) {
            removed = first;
            removed.insert(removed.end(), second.begin(), second.end());
        }
        note += made.empty() ? std::string("Nothing is left.") : count(made.size(), "mesh", "meshes") + " made.";
    }
    for (ObjectId id : removed) ctx.doc.remove(id);
    rememberedDeleteInput() = m_deleteInput;
    ctx.doc.clearSelection();
    if (!made.empty()) ctx.doc.setSelection(made);
    if (lost) note += " " + count(size_t(lost), "face", "faces") + " could not be cut cleanly; check the result with ShowEdges.";
    return {Step::State::Done, {}, note};
}

}  // namespace dn

DN_COMMAND("MeshBooleanUnion", dn::MeshBooleanCommand(dn::MeshBooleanCommand::Kind::Union))
DN_COMMAND("MeshBooleanDifference", dn::MeshBooleanCommand(dn::MeshBooleanCommand::Kind::Difference))
DN_COMMAND("MeshBooleanIntersection", dn::MeshBooleanCommand(dn::MeshBooleanCommand::Kind::Intersection))
DN_COMMAND("MeshBooleanSplit", dn::MeshBooleanCommand(dn::MeshBooleanCommand::Kind::Split))
