// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 76L-1 round 4 (docs/commands/vehicle_lowpoly_study.md, 命令问题): two commands a command file needs when it
// models by steps, as a modeller would by hand.
//   SelSubDRegion Kind=Faces|Edges|Vertices Box=x0,y0,z0,x1,y1,z1 [Mode=Set|Add|Remove]: picks the SubD parts whose
//     control-net place (a face's centre, an edge's middle, a vertex's point) lies in a world box, of the selected SubD
//     objects (none selected: every shown SubD). What Cmd+Shift box picking does on screen, written as a line; the objects
//     are left unselected afterwards (Delete then deletes the picked faces).
//   SetUserText Key Value: sets one user text (key, value) on each selected object (an empty value takes the key off),
//     Rhino's command of that name.
#include <algorithm>
#include <cctype>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"

namespace dn {

namespace {

std::string lowerOf(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::vector<std::string> words(const std::string& s)
{
    std::vector<std::string> out;
    std::stringstream ss(s);
    std::string w;
    while (ss >> w) out.push_back(w);
    return out;
}

bool numbers(const std::string& s, std::vector<double>& out)
{
    out.clear();
    std::string t = s;
    std::replace(t.begin(), t.end(), ',', ' ');
    std::stringstream ss(t);
    double v;
    while (ss >> v) out.push_back(v);
    return ss.eof();
}

class SelSubDRegionCommand : public Command {
public:
    const char* name() const override { return "SelSubDRegion"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        for (const auto& w : words(args)) {
            const auto eq = w.find('=');
            if (eq == std::string::npos) return bad("Unknown word \"" + w + "\".");
            if (!option(lowerOf(w.substr(0, eq)), w.substr(eq + 1))) return bad("Unknown option or value \"" + w + "\".");
        }
        return ready(ctx);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Enter && m_hasBox) return run(ctx);  // card CMDFIX2: after the options typed with the name
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Text) return {Step::State::Continue, prompt(), {}};
        for (const auto& w : words(in.text)) {
            const auto eq = w.find('=');
            if (eq == std::string::npos || !option(lowerOf(w.substr(0, eq)), w.substr(eq + 1)))
                return {Step::State::Continue, prompt(), "Unknown option \"" + w + "\"."};
        }
        return ready(ctx);
    }

private:
    int m_kind = SubDPartFace;
    int m_mode = 0;  // 0 set, 1 add, 2 remove
    bool m_hasBox = false;
    ON_BoundingBox m_box;

    static Prompt prompt()
    {
        Prompt p;
        p.text = "Box=x0,y0,z0,x1,y1,z1 (the world box the parts' places lie in)";
        p.options = {{"Kind", "Faces"}, {"Box", ""}, {"Mode", "Set"}};
        return p;
    }
    // Card CMDFIX2: with the box given it runs, unless more options typed with the name are still to come ("Box=...
    // Mode=Add" through a command file or MCP: Mode came after the run and was "not used", so the pick replaced what
    // was picked): then it waits for them and the runner's Enter.
    Step ready(CommandContext& ctx)
    {
        if (m_hasBox && !ctx.optionsWaiting) return run(ctx);
        Prompt p = prompt();
        p.enterAfterOptions = m_hasBox;
        return {Step::State::Continue, p, {}};
    }
    static Step bad(const std::string& why) { return {Step::State::Cancelled, {}, "SelSubDRegion: " + why}; }
    bool option(const std::string& k, const std::string& v)
    {
        const std::string l = lowerOf(v);
        if (k == "kind") {
            if (l.rfind("f", 0) == 0) m_kind = SubDPartFace;
            else if (l.rfind("e", 0) == 0) m_kind = SubDPartEdge;
            else if (l.rfind("v", 0) == 0 || l.rfind("p", 0) == 0) m_kind = SubDPartVertex;
            else return false;
            return true;
        }
        if (k == "mode") {
            if (l == "set") m_mode = 0;
            else if (l == "add") m_mode = 1;
            else if (l == "remove") m_mode = 2;
            else return false;
            return true;
        }
        if (k == "box") {
            std::vector<double> n;
            if (!numbers(v, n) || n.size() != 6) return false;
            m_box = ON_BoundingBox(ON_3dPoint(std::min(n[0], n[3]), std::min(n[1], n[4]), std::min(n[2], n[5])),
                                   ON_3dPoint(std::max(n[0], n[3]), std::max(n[1], n[4]), std::max(n[2], n[5])));
            m_hasBox = true;
            return true;
        }
        return false;
    }
    Step run(CommandContext& ctx)
    {
        std::vector<ObjectId> ids = ctx.doc.selected();
        if (ids.empty())
            for (const Object& o : ctx.doc.objects())
                if (ctx.doc.isVisible(o)) ids.push_back(o.id);
        std::vector<SubDPart> parts;
        if (m_mode != 0) parts = ctx.doc.subdParts();
        int found = 0, objects = 0;
        for (ObjectId id : ids) {
            const Object* o = ctx.doc.find(id);
            const ON_SubD* s = o && o->geometry ? ON_SubD::Cast(o->geometry.get()) : nullptr;
            if (!s) continue;
            ++objects;
            auto take = [&](unsigned comp, const ON_3dPoint& p) {
                if (!m_box.IsPointIn(p)) return;
                const SubDPart part{o->id, m_kind, comp};
                const auto at = std::find(parts.begin(), parts.end(), part);
                if (m_mode == 2) {
                    if (at != parts.end()) parts.erase(at), ++found;
                } else if (at == parts.end()) {
                    parts.push_back(part), ++found;
                }
            };
            if (m_kind == SubDPartFace) {
                ON_SubDFaceIterator it = s->FaceIterator();
                for (const ON_SubDFace* f = it.FirstFace(); f; f = it.NextFace()) take(f->m_id, f->ControlNetCenterPoint());
            } else if (m_kind == SubDPartEdge) {
                ON_SubDEdgeIterator it = s->EdgeIterator();
                for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge()) take(e->m_id, e->ControlNetCenterPoint());
            } else {
                ON_SubDVertexIterator it = s->VertexIterator();
                for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) take(v->m_id, v->ControlNetPoint());
            }
        }
        if (!objects) return {Step::State::Cancelled, {}, "SelSubDRegion: no SubD selected or shown."};
        // The objects themselves left unselected, as a Cmd+Shift pick leaves them: Delete then takes the picked parts
        // (with the object selected it would delete the whole object).
        ctx.doc.setSelection({});
        ctx.doc.setSubDParts(parts);
        const char* what = m_kind == SubDPartFace ? " faces" : m_kind == SubDPartEdge ? " edges" : " vertices";
        return {Step::State::Done, {},
                std::to_string(found) + what + (m_mode == 2 ? " taken out of the pick; " : " picked; ") + std::to_string(parts.size()) + " SubD parts picked in all."};
    }
};

class SetUserTextCommand : public Command {
public:
    const char* name() const override { return "SetUserText"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_words = words(args);
        if (ctx.doc.selected().empty()) return {Step::State::Continue, selectPrompt(), {}};
        m_selecting = false;
        if (!m_words.empty()) return apply(ctx);
        return {Step::State::Continue, keyPrompt(), {}};
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (m_selecting) {
            if (in.kind != Input::Kind::Enter) return {Step::State::Continue, selectPrompt(), {}};
            if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, "Nothing selected."};
            m_selecting = false;
            if (!m_words.empty()) return apply(ctx);
            return {Step::State::Continue, keyPrompt(), {}};
        }
        if (in.kind == Input::Kind::Enter && m_words.size() == 1) return apply(ctx);  // the key alone: taken off
        if (in.kind != Input::Kind::Text) return {Step::State::Continue, keyPrompt(), {}};
        for (const auto& w : words(in.text)) m_words.push_back(w);
        if (m_words.size() >= 2) return apply(ctx);
        return {Step::State::Continue, keyPrompt(), {}};
    }

private:
    std::vector<std::string> m_words;
    bool m_selecting = true;

    static Prompt selectPrompt()
    {
        Prompt p;
        p.selectObjects = true;
        p.text = "Select objects for the user text. Press Enter when done";
        return p;
    }
    Prompt keyPrompt() const
    {
        Prompt p;
        p.text = m_words.empty() ? "Key, then its value (Key Value)" : "Value for " + m_words[0] + " (Enter: take the key off)";
        return p;
    }
    Step apply(CommandContext& ctx)
    {
        const std::string key = m_words[0];
        std::string value;
        for (size_t i = 1; i < m_words.size(); ++i) value += (i > 1 ? " " : "") + m_words[i];
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
        int n = 0;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            auto strings = o->userStrings;
            std::erase_if(strings, [&](const auto& kv) { return kv.first == key; });
            if (!value.empty()) strings.push_back({key, value});
            ctx.doc.setObjectUserStrings(id, strings);
            ++n;
        }
        return {Step::State::Done, {},
                std::to_string(n) + (n == 1 ? " object: " : " objects: ") + key + (value.empty() ? " taken off." : " = " + value + ".")};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SelSubDRegion", dn::SelSubDRegionCommand())
DN_COMMAND("SetUserText", dn::SetUserTextCommand())
