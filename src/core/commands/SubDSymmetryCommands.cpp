// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// DNURBS's own SubD commands from the user's three.js SubD tool: SubDRelax (docs/commands/subd_stitch_relax.md),
// Symmetry and SubDMirrorCopy (docs/commands/subd_symmetry_edit.md).

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <sstream>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDMirrorEdit.h"
#include "core/SubDPicking.h"
#include "core/SubDRelax.h"
#include "core/SubDView.h"

namespace dn {

namespace {

Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step more(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool startsWith(const std::string& word, const std::string& typed) { return !typed.empty() && lower(word).rfind(lower(typed), 0) == 0; }
std::pair<std::string, std::string> keyValue(const std::string& text)
{
    const auto eq = text.find('=');
    return {text.substr(0, eq), eq == std::string::npos ? std::string() : text.substr(eq + 1)};
}
std::string trim(std::string t)
{
    while (!t.empty() && std::isspace((unsigned char)t.back())) t.pop_back();
    while (!t.empty() && std::isspace((unsigned char)t.front())) t.erase(t.begin());
    return t;
}
std::string number(double v)
{
    std::ostringstream s;
    s << v;
    return s.str();
}
const char* yes(bool b) { return b ? "Yes" : "No"; }
std::optional<bool> yesNo(const std::string& v, bool now)
{
    if (v.empty()) return !now;  // the option clicked: it flips
    if (startsWith("yes", v) || startsWith("on", v) || v == "1") return true;
    if (startsWith("no", v) || startsWith("off", v) || v == "0") return false;
    return std::nullopt;
}
const ON_SubD* subdOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    return o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
}
void addWire(Preview& pv, const ON_SubD& s)
{
    for (auto& w : subdWire(s)) pv.shapes.push_back(std::move(w));
}

// ---- SubDRelax: J relaxes the picked parts (with their symmetric copies), Shift+J (SubDRelax Whole) whole objects.

class SubDRelaxCommand : public Command {
public:
    const char* name() const override { return "SubDRelax"; }

    static RelaxOptions& remembered()
    {
        static RelaxOptions o;
        return o;
    }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_options = remembered();
        // What the SubD panel shows (core/SubDView.h) wins: the panel and the command line agree.
        for (const char* k : {"Strength", "Iterations", "Rings", "PreserveBoundary", "Tangential"})
            if (const std::string v = rememberedOption("SubDRelax", k); !v.empty()) option(k, v);
        m_number.clear();
        m_targets.clear();
        m_whole = false;
        m_missing = 0;
        m_asking = false;
        for (std::istringstream in(args); in;) {
            std::string w;
            in >> w;
            if (w.empty()) continue;
            if (startsWith("whole", w)) m_whole = true;
            else option(keyValue(w).first, keyValue(w).second);
        }
        if (gather(ctx.doc)) return begin(ctx);
        if (m_whole) return cancelled("No SubD objects to relax.");
        return more(selectPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            const auto [k, v] = keyValue(trim(in.text));
            if (!m_asking && v.empty() && startsWith("Whole", k)) {  // whole objects (Shift+J)
                m_whole = true;
                if (!gather(ctx.doc)) return cancelled("No SubD objects to relax.");
                return begin(ctx);
            }
            if (m_asking && v.empty() && !m_number.empty())
                if (const auto n = parseNumber(in.text)) {
                    option(m_number, number(*n));
                    m_number.clear();
                    return more(optionsPrompt());
                }
            if (!option(k, v)) return more(m_asking ? optionsPrompt() : selectPrompt(), "Unknown option.");
            return more(m_asking ? optionsPrompt() : selectPrompt());
        }
        if (in.kind != Input::Kind::Enter) return more(m_asking ? optionsPrompt() : selectPrompt());
        if (!m_asking) {
            if (!gather(ctx.doc)) return cancelled("No SubD parts or objects picked.");
            return begin(ctx);
        }
        return apply(ctx);
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (!m_asking) return pv;
        pv.highlight = true;
        for (const auto& [id, seeds] : m_targets)
            if (const ON_SubD* s = subdOf(ctx.doc, id)) {
                SubDNet net = subdNet(*s);
                relaxNet(net, seeds, m_options);
                if (auto r = subdOfNet(net, s)) addWire(pv, *r);
            }
        return pv;
    }

private:
    RelaxOptions m_options;
    bool m_whole = false, m_asking = false;
    int m_missing = 0;
    std::string m_number;  // the option whose number is asked for next
    std::vector<std::pair<ObjectId, std::vector<int>>> m_targets;

    // The points to relax, by object: the picked parts' points (with their partners), or whole objects.
    bool gather(const Document& doc)
    {
        m_targets.clear();
        if (!m_whole) {
            for (const auto& [id, parts] : editParts(doc, SubDPickAll, true, &m_missing)) {
                const ON_SubD* s = subdOf(doc, id);
                if (!s) continue;
                const SubDNet net = subdNet(*s);
                const NetParts np = withSymmetricCopies(*s, net, netParts(*s, parts));
                std::set<int> pts(np.points.begin(), np.points.end());
                for (const auto& [a, b] : np.edges) pts.insert(a), pts.insert(b);
                for (int f : np.faces) pts.insert(net.faces[size_t(f)].begin(), net.faces[size_t(f)].end());
                if (!pts.empty()) m_targets.push_back({id, {pts.begin(), pts.end()}});
            }
            if (!m_targets.empty()) return true;
        }
        // Whole objects: the selected SubDs; with Whole and none selected, every shown one.
        std::vector<ObjectId> ids = selectedSubDs(doc);
        if (ids.empty() && m_whole)
            for (const Object& o : doc.objects())
                if (ON_SubD::Cast(o.geometry.get()) && doc.isVisible(o) && !o.locked) ids.push_back(o.id);
        for (ObjectId id : ids) {
            const ON_SubD* s = subdOf(doc, id);
            std::vector<int> all(subdNet(*s).pts.size());
            for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
            m_targets.push_back({id, all});
        }
        return !m_targets.empty();
    }
    bool option(const std::string& k, std::string v)
    {
        if (k.empty()) return false;
        if (!v.empty() && v.back() == '%') v.pop_back();
        RelaxOptions& o = m_options;
        auto num = [&](const char* name) -> std::optional<double> {
            if (v.empty()) {
                m_number = name;  // asked for next
                return std::nullopt;
            }
            return parseNumber(v);
        };
        if (startsWith("Strength", k)) {
            const auto n = num("Strength");
            if (v.empty()) return true;
            if (!n || *n <= 0 || *n > 100) return false;
            o.strength = *n / 100.0;
        } else if (startsWith("Iterations", k)) {
            const auto n = num("Iterations");
            if (v.empty()) return true;
            if (!n || *n < 1 || *n > 200) return false;
            o.iterations = int(std::lround(*n));
        } else if (startsWith("Rings", k)) {
            const auto n = num("Rings");
            if (v.empty()) return true;
            if (!n || *n < 0 || *n > 20) return false;
            o.rings = int(std::lround(*n));
        } else if (startsWith("PreserveBoundary", k)) {
            const auto b = yesNo(v, o.preserveBoundary);
            if (!b) return false;
            o.preserveBoundary = *b;
        } else if (startsWith("Tangential", k)) {
            const auto b = yesNo(v, o.tangential);
            if (!b) return false;
            o.tangential = *b;
        } else {
            return false;
        }
        return true;
    }
    std::vector<OptionState> optionList() const
    {
        return {{"Strength", number(std::round(m_options.strength * 1000) / 10) + "%"},
                {"Iterations", std::to_string(m_options.iterations)},
                {"Rings", std::to_string(m_options.rings)},
                {"PreserveBoundary", yes(m_options.preserveBoundary)},
                {"Tangential", yes(m_options.tangential)}};
    }
    Prompt selectPrompt() const
    {
        Prompt p;
        p.text = "Pick SubD vertices, edges or faces to relax, or SubD objects (Enter when done)";
        p.selectObjects = true;
        p.selectKinds = SelectSubD;
        p.subdParts = SubDPickAll;
        p.options = optionList();
        p.options.insert(p.options.begin(), {"Whole", ""});
        return p;
    }
    Prompt optionsPrompt() const
    {
        Prompt p;
        p.text = m_number.empty() ? "Press Enter to relax" : m_number + " (a number)";
        p.options = optionList();
        p.noSnap = true;
        return p;
    }
    Step begin(CommandContext& ctx)
    {
        m_asking = true;
        if (!ctx.askRelax || !ctx.windows()) return more(optionsPrompt());
        const auto chosen = ctx.askRelax(m_options, [this](const RelaxOptions& o) { m_options = o; });
        if (!chosen) {
            m_asking = false;
            return cancelled();
        }
        m_options = *chosen;
        return apply(ctx);
    }
    Step apply(CommandContext& ctx)
    {
        remembered() = m_options;
        rememberOption("SubDRelax", "Strength", std::to_string(int(std::lround(m_options.strength * 100))));
        rememberOption("SubDRelax", "Iterations", std::to_string(m_options.iterations));
        rememberOption("SubDRelax", "Rings", std::to_string(m_options.rings));
        rememberOption("SubDRelax", "PreserveBoundary", yes(m_options.preserveBoundary));
        rememberOption("SubDRelax", "Tangential", yes(m_options.tangential));
        int changed = 0, moved = 0;
        std::string why;
        const std::vector<SubDPart> parts = ctx.doc.subdParts();
        for (const auto& [id, seeds] : m_targets) {
            const ON_SubD* s = subdOf(ctx.doc, id);
            if (!s) continue;
            SubDNet net = subdNet(*s);
            const int n = relaxNet(net, seeds, m_options);
            if (!n) continue;
            std::string w;
            if (!replaceWithNet(ctx.doc, id, net, w)) {
                why = w;
                continue;
            }
            moved += n;
            ++changed;
        }
        // The same parts stay picked (relaxing keeps the SubD's numbering).
        ctx.doc.setSubDParts(parts);
        if (!changed) return cancelled("Nothing moved." + (why.empty() ? std::string() : " " + why));
        return done("Relaxed " + std::to_string(changed) + (changed == 1 ? " SubD object" : " SubD objects") + " (" +
                    std::to_string(m_options.iterations) + (m_options.iterations == 1 ? " round)." : " rounds).") +
                    (why.empty() ? std::string() : " " + why) + (m_whole ? std::string() : mirrorMissingText(m_missing)));
    }
};

// ---- Symmetry: symmetry editing on or off, its axis and frame.

class SymmetryCommand : public Command {
public:
    const char* name() const override { return "Symmetry"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_state = mirrorEdit();
        if (const std::string f = rememberedOption("Symmetry", "Frame"); !f.empty()) frame(f);  // the panel's choice
        // Card 39Z: "Symmetry Axis=X" typed as one line (run_command) waited for Enter, and the next command cancelled
        // it, so symmetry editing never came on: Scale and Move on picked SubD parts then left the other side behind
        // (the chair rebuilt in card 39X came out lopsided). Options typed with the name are given, then it finishes.
        if (trim(args).empty() && ctx.optionsWaiting) {
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return more(p);
        }
        if (trim(args).empty()) return more(prompt());
        for (std::istringstream in(args); in;) {
            std::string w;
            in >> w;
            if (!w.empty() && !take(w)) return cancelled("Unknown option " + w + ".");
        }
        return finish();
    }
    Step input(CommandContext&, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return finish();
        if (in.kind == Input::Kind::Text) {
            if (!take(trim(in.text))) return more(prompt(), "Unknown option.");
            return more(prompt());  // set on Enter (Escape leaves it as it was)
        }
        return more(prompt());
    }

private:
    MirrorEditState m_state;

    static std::string text(const MirrorEditState& s)
    {
        if (!s.on()) return "Symmetry off.";
        return std::string("Symmetry ") + mirrorAxisName(s.axis) + " (" + (s.local ? "Local" : "World") + ").";
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Symmetry (Enter when done)";
        p.options = {{"Axis", mirrorAxisName(m_state.axis)}, {"Frame", m_state.local ? "Local" : "World"}};
        p.noSnap = true;
        return p;
    }
    bool axis(const std::string& v)
    {
        const std::string l = lower(v);
        if (l == "x") m_state.axis = MirrorAxis::X;
        else if (l == "y") m_state.axis = MirrorAxis::Y;
        else if (l == "z") m_state.axis = MirrorAxis::Z;
        else if (startsWith("off", l) || l == "o" || l == "none") m_state.axis = MirrorAxis::Off;
        else return false;
        return true;
    }
    bool frame(const std::string& v)
    {
        if (startsWith("world", v)) m_state.local = false;
        else if (startsWith("local", v)) m_state.local = true;
        else return false;
        return true;
    }
    bool take(const std::string& w)
    {
        const auto [k, v] = keyValue(w);
        if (startsWith("Axis", k) && k.size() > 1) {
            if (!v.empty()) return axis(v);
            // clicked: on round Off, X, Y, Z
            m_state.axis = MirrorAxis((int(m_state.axis) + 1) % 4);
            return true;
        }
        if (startsWith("Frame", k)) {
            if (!v.empty()) return frame(v);
            m_state.local = !m_state.local;
            return true;
        }
        return v.empty() && (axis(k) || frame(k));
    }
    Step finish()
    {
        setMirrorEdit(m_state);
        return done(text(m_state));
    }
};

// ---- SubDMirrorCopy: a mirrored copy of each selected SubD, named "<name>_mirror", selected.

class SubDMirrorCopyCommand : public Command {
public:
    const char* name() const override { return "SubDMirrorCopy"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_axis = rememberedAxis() == MirrorAxis::Off ? MirrorAxis::X : rememberedAxis();
        m_local = rememberedLocal();
        // What the SubD panel shows (core/SubDView.h).
        if (const std::string a = rememberedOption("SubDMirrorCopy", "Axis"); !a.empty()) option(a);
        if (const std::string f = rememberedOption("SubDMirrorCopy", "Frame"); !f.empty()) option(f);
        for (std::istringstream in(args); in;) {
            std::string w;
            in >> w;
            if (!w.empty()) option(w);
        }
        if (!selectedSubDs(ctx.doc).empty()) {
            // Batch 29B (docs/commands/mcp_ai_round3.md): options typed with the name (SubDMirrorCopy Axis=Y) are
            // given first, as batch 27B does for the other commands that run at once on a ready selection.
            if (!ctx.optionsWaiting) return run(ctx);
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return more(p);
        }
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) return more(prompt(), option(trim(in.text)) ? std::string() : "Unknown option.");
        if (in.kind == Input::Kind::Enter) {
            if (selectedSubDs(ctx.doc).empty()) return cancelled("No SubD objects selected.");
            return run(ctx);
        }
        return more(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        for (ObjectId id : selectedSubDs(ctx.doc))
            if (const ON_SubD* s = subdOf(ctx.doc, id))
                if (auto m = subdMirrored(*s, mirrorXformFor(ctx.doc, id, state()))) addWire(pv, *m);
        return pv;
    }

    // Kept for the next run once a copy is made.
    static MirrorAxis& rememberedAxis()
    {
        static MirrorAxis a = MirrorAxis::X;
        return a;
    }
    static bool& rememberedLocal()
    {
        static bool l = false;
        return l;
    }

private:
    MirrorAxis m_axis = MirrorAxis::X;
    bool m_local = false;
    MirrorAxis& axis() { return m_axis; }
    bool& local() { return m_local; }
    MirrorAxis axis() const { return m_axis; }
    bool local() const { return m_local; }
    MirrorEditState state() const
    {
        MirrorEditState s;
        s.axis = m_axis;
        s.local = m_local;
        return s;
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Select SubD objects to copy mirrored (Enter when done)";
        p.selectObjects = true;
        p.selectKinds = SelectSubD;
        p.options = {{"Axis", mirrorAxisName(axis())}, {"Frame", local() ? "Local" : "World"}};
        return p;
    }
    bool option(const std::string& w)
    {
        const auto [k, v] = keyValue(w);
        const std::string l = lower(v.empty() ? k : v);
        if (startsWith("Axis", k) && k.size() > 1 && v.empty()) {
            axis() = axis() == MirrorAxis::X ? MirrorAxis::Y : axis() == MirrorAxis::Y ? MirrorAxis::Z : MirrorAxis::X;
            return true;
        }
        if (startsWith("Frame", k) && v.empty()) {
            local() = !local();
            return true;
        }
        if (l == "x") axis() = MirrorAxis::X;
        else if (l == "y") axis() = MirrorAxis::Y;
        else if (l == "z") axis() = MirrorAxis::Z;
        else if (startsWith("world", l)) local() = false;
        else if (startsWith("local", l)) local() = true;
        else return false;
        return true;
    }
    Step run(CommandContext& ctx)
    {
        std::vector<ObjectId> made;
        for (ObjectId id : selectedSubDs(ctx.doc)) {
            const Object* o = ctx.doc.find(id);
            const ON_SubD* s = subdOf(ctx.doc, id);
            if (!s) continue;
            const ON_Xform m = mirrorXformFor(ctx.doc, id, state());
            auto copy = subdMirrored(*s, m);
            if (!copy) continue;
            const ON_Plane frame = transformedFrame(o->frame, m);
            const std::string name = (o->name.empty() ? std::string("SubD") : o->name) + "_mirror";
            const int layer = o->layer;
            const ObjectId nid = ctx.doc.add(*copy, layer, &frame);
            if (!nid) continue;
            ctx.doc.setObjectName(nid, name);
            made.push_back(nid);
        }
        if (made.empty()) return cancelled("Nothing was copied.");
        rememberedAxis() = m_axis;
        rememberedLocal() = m_local;
        rememberOption("SubDMirrorCopy", "Axis", mirrorAxisName(m_axis));
        rememberOption("SubDMirrorCopy", "Frame", m_local ? "Local" : "World");
        ctx.doc.clearSelection();
        for (ObjectId id : made) ctx.doc.select(id);
        return done(std::to_string(made.size()) + (made.size() == 1 ? " mirrored SubD copy made across " : " mirrored SubD copies made across ") +
                    mirrorAxisName(axis()) + (local() ? " (Local)." : " (World)."));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SubDRelax", dn::SubDRelaxCommand())
DN_COMMAND("Symmetry", dn::SymmetryCommand())
DN_COMMAND("SubDMirrorCopy", dn::SubDMirrorCopyCommand())
