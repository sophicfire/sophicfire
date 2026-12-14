// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SK-ROUND (docs/commands/sketch_face_model.md, "NURBS edits of Sketch objects"): SketchFilletEdge and
// SketchChamferEdge, Sketch's own edge rounding. They are FilletEdge and ChamferEdge (FilletEdgeCommand: picking, the live
// preview, the arrow, the kernels) taking edges of Sketch objects only, with a size that starts from the picked edges;
// the step-end hook (core/SketchNurbsEdit.cpp) then makes the result a Sketch object again (a round of Segments flat
// facets with soft edges between them).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "FilletEdgeCommand.h"
#include "core/Command.h"
#include "core/Document.h"
#include "core/PointInput.h"
#include "core/SketchModel.h"
#include "core/SketchNurbsEdit.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}
bool named(const std::string& typed, const char* name)
{
    const std::string t = lower(typed), n = lower(name);
    return !t.empty() && n.rfind(t, 0) == 0 && t.size() >= std::min<size_t>(n.size(), 3);
}
std::string shortNumber(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

// How far each face beside a brep edge reaches away from it (its points' greatest distance from the edge's line).
double faceReach(const ON_Brep& b, int face, const ON_Line& line)
{
    double far = 0;
    const ON_BrepFace& F = b.m_F[face];
    for (int k = 0; k < F.m_li.Count(); ++k) {
        const ON_BrepLoop& L = b.m_L[F.m_li[k]];
        for (int t = 0; t < L.m_ti.Count(); ++t) {
            const ON_BrepTrim& T = b.m_T[L.m_ti[t]];
            if (T.m_ei < 0) continue;
            const ON_BrepEdge& E = b.m_E[T.m_ei];
            for (int i = 0; i <= 4; ++i) far = std::max(far, line.DistanceTo(E.PointAt(E.Domain().ParameterAt(i / 4.0))));
        }
    }
    return far;
}

// The narrowest of the faces beside the chosen edges (how far it reaches from its edge); 0 when there is none.
double narrowest(const Document& doc, const std::vector<std::pair<ObjectId, int>>& edges)
{
    double least = 0;
    for (const auto& [id, ei] : edges) {
        const Object* o = doc.find(id);
        const ON_Brep* b = o && o->geometry ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b || ei < 0 || ei >= b->m_E.Count()) continue;
        const ON_BrepEdge& E = b->m_E[ei];
        const ON_Line line(E.PointAtStart(), E.PointAtEnd());
        for (int k = 0; k < E.m_ti.Count(); ++k) {
            const ON_BrepFace* tf = b->m_T[E.m_ti[k]].Face();
            const int f = tf ? tf->m_face_index : -1;
            if (f < 0) continue;
            const double r = faceReach(*b, f, line);
            if (r > 0 && (least == 0 || r < least)) least = r;
        }
    }
    return least;
}

// A round size about a tenth of `w`: 1, 2 or 5 times a power of ten.
double roundSize(double w)
{
    const double want = w / 10;
    if (want <= 0) return 1;
    const double p = std::pow(10.0, std::floor(std::log10(want)));
    for (double m : {5.0, 2.0, 1.0})
        if (m * p <= want) return m * p;
    return p;
}

class SketchEdgeRoundCommand : public Command {
public:
    explicit SketchEdgeRoundCommand(bool chamfer) : m_chamfer(chamfer), m_inner(chamfer) {}
    const char* name() const override { return m_chamfer ? "SketchChamferEdge" : "SketchFilletEdge"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        // Edges picked first: only those of Sketch objects.
        const auto before = ctx.doc.edgeParts();
        std::vector<std::pair<ObjectId, int>> sketchEdges;
        for (const auto& e : before)
            if (const Object* o = ctx.doc.find(e.first); o && isSketchObject(*o)) sketchEdges.push_back(e);
        if (!before.empty() && sketchEdges.empty()) {
            ctx.doc.clearSelection();
            return wrap(ctx, m_inner.start(ctx, args), notSketch());
        }
        if (!sketchEdges.empty()) {
            m_edges = sketchEdges;
            sizeFromEdges(ctx);
        }
        return wrap(ctx, m_inner.start(ctx, args));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Edge) {
            const Object* o = ctx.doc.find(in.object);
            if (!o || !isSketchObject(*o)) return cont(m_prompt, notSketch());
            const auto key = std::make_pair(ObjectId(in.object), in.part);
            auto it = std::find(m_edges.begin(), m_edges.end(), key);
            if (it == m_edges.end()) m_edges.push_back(key);
            else m_edges.erase(it);
            if (!m_sizeGiven) sizeFromEdges(ctx);
        } else if (in.kind == Input::Kind::Edges) {
            Input only = in;
            only.parts.clear();
            for (const auto& [id, e] : in.parts)
                if (const Object* o = ctx.doc.find(id); o && isSketchObject(*o)) {
                    only.parts.emplace_back(id, e);
                    if (std::find(m_edges.begin(), m_edges.end(), std::make_pair(ObjectId(id), e)) == m_edges.end())
                        m_edges.emplace_back(ObjectId(id), e);
                }
            if (only.parts.empty()) return cont(m_prompt, notSketch());
            if (!m_sizeGiven) sizeFromEdges(ctx);
            return wrap(ctx, m_inner.input(ctx, only));
        } else if (in.kind == Input::Kind::Text) {
            const size_t eq = in.text.find('=');
            const std::string key = eq == std::string::npos ? in.text : in.text.substr(0, eq);
            const std::string value = eq == std::string::npos ? std::string() : in.text.substr(eq + 1);
            if (!m_chamfer && named(key, "Segments")) {
                if (value.empty()) return cont(m_prompt, "Segments=n: the flat facets across each round (now " + std::to_string(sketchRoundSegments()) + ").");
                const auto n = parseNumber(value);
                if (!n || *n < 1 || *n > 1000) return cont(m_prompt, "Segments is a whole number from 1 to 1000.");
                setSketchRoundSegments(int(std::lround(*n)));
                return wrap(ctx, {Step::State::Continue, m_prompt, {}}, "Segments " + std::to_string(sketchRoundSegments()) + ".");
            }
            if (named(key, "Type") || named(key, "Variable"))
                return cont(m_prompt, m_chamfer ? "SketchChamferEdge chamfers only (SketchFilletEdge rounds)."
                                                : "SketchFilletEdge rounds with one radius (SketchChamferEdge chamfers).");
            // A size typed (a number, or Radius= / Distance=): not past what the faces beside the edges allow.
            std::optional<double> size;
            if (eq != std::string::npos && named(key, m_chamfer ? "Distance" : "Radius")) size = parseNumber(value);
            else if (eq == std::string::npos) size = parseNumber(in.text);
            if (size) {
                const double limit = narrowest(ctx.doc, m_edges);
                if (limit > 0 && *size >= limit)
                    return cont(m_prompt, std::string(m_chamfer ? "Distance " : "Radius ") + shortNumber(*size) +
                                              " is too big: the faces beside the chosen edges allow less than " + shortNumber(limit) + ".");
                m_sizeGiven = true;
            }
        } else if (in.kind == Input::Kind::Drag) {
            m_sizeGiven = true;
        }
        return wrap(ctx, m_inner.input(ctx, in));
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override { return m_inner.preview(ctx, cursor); }
    bool poll(std::string& message) override { return m_inner.poll(message); }

private:
    std::string notSketch() const
    {
        return std::string("Pick edges of a Sketch object (") + (m_chamfer ? "ChamferEdge" : "FilletEdge") + " works on polysurfaces).";
    }
    void sizeFromEdges(const CommandContext& ctx)
    {
        const double w = narrowest(ctx.doc, m_edges);
        if (w > 0) FilletEdgeCommand::setRememberedSize(m_chamfer, roundSize(w));
    }
    // The inner command's step as Sketch's: its name, the options this command has, each marked with its kind.
    Step wrap(const CommandContext&, Step st, const std::string& extra = {})
    {
        if (st.state == Step::State::Continue) {
            Prompt& p = st.prompt;
            std::vector<OptionState> opts;
            for (OptionState o : p.options) {
                if (o.name == "Type" || o.name == "Variable" || o.name == "AddPoint" || o.name == "Reset" || o.name == "StartRadius" ||
                    o.name == "EndRadius")
                    continue;
                if (o.name == "Radius" || o.name == "Distance" || o.name == "Distance2" || o.name == "Angle") o.kind = OptionState::Kind::Number;
                if (o.name == "Style") {
                    o.kind = OptionState::Kind::Choice;
                    o.choices = {"Equal", "TwoDistances", "DistanceAngle"};
                }
                opts.push_back(std::move(o));
            }
            if (!m_chamfer && p.pickEdges) opts.push_back({"Segments", std::to_string(sketchRoundSegments()), {}, OptionState::Kind::Number});
            p.options = std::move(opts);
            p.tabTyped.clear();
            if (p.text.rfind("Select edges to ", 0) == 0) p.text = "Select edges of a Sketch object to " + p.text.substr(16);
            m_prompt = p;
        }
        if (!extra.empty()) st.message = st.message.empty() ? extra : extra + " " + st.message;
        return st;
    }

    bool m_chamfer;
    FilletEdgeCommand m_inner;
    std::vector<std::pair<ObjectId, int>> m_edges;
    bool m_sizeGiven = false;
    Prompt m_prompt;
};

}  // namespace

}  // namespace dn

DN_COMMAND("SketchFilletEdge", dn::SketchEdgeRoundCommand(false))
DN_COMMAND("SketchChamferEdge", dn::SketchEdgeRoundCommand(true))
