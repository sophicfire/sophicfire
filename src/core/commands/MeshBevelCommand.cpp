// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card MTOOLS (docs/commands/model_tools.md): MeshBevel. A flat polygon mesh's edges (or vertices) bevelled with
// segments: click mesh edges (Parts=Vertices: vertices) or drag a box over them, Enter, then the width (typed, or Enter for
// the last one). Each strip is cut into Segments rows bent round the old edge; a vertex gets a rounded corner patch
// (core/BevelSegments.h). Each mesh is changed in place, one undo step. SubD parts: Bevel.

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>

#include "core/BevelSegments.h"
#include "core/Command.h"
#include "core/CursorWidth.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lowerOf(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lowerOf(typed);
    return t.size() >= 2 && lowerOf(name).rfind(t, 0) == 0;
}
std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

struct Remembered {
    double width = 1;
    int segments = 3;
    bool vertices = false;
};
Remembered& remembered()
{
    static Remembered r;
    return r;
}

class MeshBevelCommand : public Command {
public:
    const char* name() const override { return "MeshBevel"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m = remembered();
        std::string said;
        if (!args.empty()) said = take(args);
        (void)ctx;
        return cont(said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            if (m_asking) {
                if (const auto v = parseNumber(in.text)) {
                    if (!(*v > 0)) return cont("The width must be more than 0.");
                    m.width = *v;
                    return run(ctx);
                }
            }
            return cont(take(in.text));
        }
        const bool click = in.kind == Input::Kind::Edge, box = in.kind == Input::Kind::Edges;
        if (!m_asking && (click || box)) {
            const auto parts = click ? std::vector<std::pair<std::uint64_t, int>>{{in.object, in.part}} : in.parts;
            for (const auto& [id, i] : parts) {
                const Object* o = ctx.doc.find(ObjectId(id));
                if (!o || !ON_Mesh::Cast(o->geometry.get())) continue;
                const auto key = std::make_pair(ObjectId(id), i);
                auto it = std::find(m_picks.begin(), m_picks.end(), key);
                if (it == m_picks.end()) m_picks.push_back(key);
                else if (click) m_picks.erase(it);
            }
            return cont({});
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_asking) return run(ctx);
            if (m_picks.empty()) return {Step::State::Cancelled, {}, std::string("No mesh ") + (m.vertices ? "vertices" : "edges") + " picked."};
            m_asking = true;
            return cont({});
        }
        if (in.kind == Input::Kind::Point && m_asking) {
            // The mouse: how far it is, as seen, from the nearest picked part (core/CursorWidth.h).
            if (const auto w = widthAtCursor(anchors(ctx.doc), ctx.cursorRay, in.point); w && w->width > 0) m.width = w->width;
            return run(ctx);
        }
        return cont({});
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        PreviewMarks marks;
        marks.color = ON_Color(31, 111, 235);
        for (const auto& [id, i] : m_picks) {
            const Object* o = ctx.doc.find(id);
            const ON_Mesh* mesh = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
            if (!mesh) continue;
            const ON_MeshTopology& top = mesh->Topology();
            if (m.vertices && i < top.m_topv.Count()) marks.dots.push_back(top.TopVertexPoint(i));
            if (!m.vertices && i < top.m_tope.Count())
                marks.curves.push_back(std::make_shared<ON_LineCurve>(top.TopVertexPoint(top.m_tope[i].m_topvi[0]), top.TopVertexPoint(top.m_tope[i].m_topvi[1])));
        }
        if (!marks.curves.empty() || !marks.dots.empty()) pv.marks.push_back(std::move(marks));
        if (m_asking) {
            // The bevel at the mouse's width (the last one with no mouse), as wires.
            double width = m.width;
            if (const auto w = widthAtCursor(anchors(ctx.doc), ctx.cursorRay, cursor); w && w->width > 0) {
                width = w->width;
                pv.guides.push_back({w->from, w->to});
            }
            std::string why;
            for (const auto& [id, r] : results(ctx.doc, width, why)) {
                const ON_Mesh* before = ON_Mesh::Cast(ctx.doc.find(id)->geometry.get());
                for (const ON_Line& l : bevelPreviewEdges(*before, r.mesh)) pv.shapes.push_back({l.from, l.to});
            }
            pv.readout = "width " + number(width) + ", " + std::to_string(m.segments) + " segments";
        }
        return pv;
    }

private:
    Remembered m;
    bool m_asking = false;
    std::vector<std::pair<ObjectId, int>> m_picks;  // topology edges (or vertices)

    std::string take(const std::string& text)
    {
        std::string said;
        size_t pos = 0;
        while (pos < text.size()) {
            size_t end = text.find(' ', pos);
            if (end == std::string::npos) end = text.size();
            const std::string w = text.substr(pos, end - pos);
            pos = end + 1;
            if (w.empty()) continue;
            const size_t eq = w.find('=');
            const std::string k = w.substr(0, eq), v = eq == std::string::npos ? std::string() : w.substr(eq + 1);
            if (isOption(k, "Segments")) {
                const auto n = parseNumber(v);
                if (!n || *n < 1 || *n > 16) said += "Segments is 1 to 16. ";
                else m.segments = int(*n);
            } else if (isOption(k, "Width") || isOption(k, "Distance")) {
                const auto n = parseNumber(v);
                if (!n || !(*n > 0)) said += "The width must be more than 0. ";
                else m.width = *n;
            } else if (isOption(k, "Parts")) {
                const std::string t = lowerOf(v);
                if (t.rfind("v", 0) == 0) m.vertices = true;
                else if (t.rfind("e", 0) == 0) m.vertices = false;
                else if (t.empty()) m.vertices = !m.vertices;
                else said += "Parts is Edges or Vertices. ";
                m_picks.clear();
            } else if (lowerOf(k) == "vertices" || lowerOf(k) == "edges") {
                m.vertices = lowerOf(k) == "vertices";
                m_picks.clear();
            } else if (const auto n = parseNumber(w); n && m_asking) {
                m.width = *n;
            } else {
                said += "Unknown option \"" + w + "\". ";
            }
        }
        remembered() = m;
        return said;
    }
    Prompt prompt() const
    {
        Prompt p;
        p.valueOptions = true;
        p.options = {{"Parts", m.vertices ? "Vertices" : "Edges", {"Edges", "Vertices"}, OptionState::Kind::Choice},
                     {"Segments", std::to_string(m.segments), {}, OptionState::Kind::Number}};
        if (m_asking) {
            p.text = "Bevel width: move the mouse and click, or a number (Enter: " + number(m.width) + ")";
            p.wantsRay = p.noSnap = true;
            p.options.push_back({"Width", number(m.width), {}, OptionState::Kind::Number});
            return p;
        }
        p.text = std::string("Pick mesh ") + (m.vertices ? "vertices" : "edges") + " to bevel (Enter when done)";
        if (m.vertices) p.pickMeshVertices = true;
        else p.pickMeshEdges = true;
        return p;
    }
    Step cont(std::string msg) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    std::vector<ON_Line> anchors(const Document& doc) const
    {
        std::vector<ON_Line> out;
        for (const auto& [id, i] : m_picks) {
            const Object* o = doc.find(id);
            const ON_Mesh* mesh = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
            if (!mesh) continue;
            const ON_MeshTopology& top = mesh->Topology();
            if (m.vertices && i < top.m_topv.Count()) out.emplace_back(top.TopVertexPoint(i), top.TopVertexPoint(i));
            if (!m.vertices && i < top.m_tope.Count())
                out.emplace_back(top.TopVertexPoint(top.m_tope[i].m_topvi[0]), top.TopVertexPoint(top.m_tope[i].m_topvi[1]));
        }
        return out;
    }
    std::map<ObjectId, MeshBevelResult> results(const Document& doc, double width, std::string& why) const
    {
        std::map<ObjectId, std::vector<int>> byMesh;
        for (const auto& [id, i] : m_picks) byMesh[id].push_back(i);
        std::map<ObjectId, MeshBevelResult> out;
        for (const auto& [id, idx] : byMesh) {
            const Object* o = doc.find(id);
            const ON_Mesh* mesh = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
            if (!mesh) continue;
            MeshBevelResult r;
            if (m.vertices) {
                r = bevelMeshVertices(*mesh, idx, width, m.segments);
            } else {
                const ON_MeshTopology& top = mesh->Topology();
                std::vector<std::pair<int, int>> edges;
                for (int e : idx)
                    if (e >= 0 && e < top.m_tope.Count()) edges.emplace_back(top.m_tope[e].m_topvi[0], top.m_tope[e].m_topvi[1]);
                r = bevelMeshEdges(*mesh, edges, width, m.segments);
            }
            if (!r.ok) {
                why = r.why;
                continue;
            }
            out.emplace(id, std::move(r));
        }
        return out;
    }
    Step run(CommandContext& ctx)
    {
        remembered() = m;
        std::string why;
        auto rs = results(ctx.doc, m.width, why);
        if (rs.empty()) return {Step::State::Cancelled, {}, "Nothing bevelled." + (why.empty() ? std::string() : " " + why)};
        int done = 0, before = 0, after = 0;
        for (auto& [id, r] : rs) {
            ctx.doc.replace(id, r.mesh);
            done += r.done, before += r.facesBefore, after += r.facesAfter;
        }
        char buf[200];
        std::snprintf(buf, sizeof buf, "MeshBevel: %d %s bevelled %s wide, %d segments; faces %d -> %d.", done,
                      m.vertices ? (done == 1 ? "vertex" : "vertices") : (done == 1 ? "edge" : "edges"), number(m.width).c_str(), m.segments,
                      before, after);
        return {Step::State::Done, {}, buf};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("MeshBevel", dn::MeshBevelCommand())
