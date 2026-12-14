// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// More selection commands (docs/commands/select_more.md): SelID, SelLinetype, SelLayerNumber, SelNonManifold,
// SelExtrusion, SelLeader, SelDimLinear / Angular / Radial / Ordinate / Centermark, SelDimOverride, SelDimTextOverride,
// SelControlPoint, SelControls, SelPicture, SelVolumeObject; SelectionFilter and SelectionFilterNone. The Sel commands
// add to the selection (hidden and locked objects are passed over) and are no undo step.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <functional>

#include "core/ActionLog.h"  // card CAGE: SubD parts as words
#include "core/Cage.h"
#include "core/Command.h"
#include "core/ControlPoints.h"
#include "core/PointInput.h"
#include "core/SelectionFilter.h"
#include "core/ViewImages.h"

namespace dn {

namespace {

Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::string trim(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string countText(size_t n) { return std::to_string(n) + (n == 1 ? " object" : " objects"); }

// The selectable objects passing `keep` added to the selection; what to say.
Step addWhere(Document& d, const std::function<bool(const Object&)>& keep, const std::string& what)
{
    std::vector<ObjectId> ids = d.selected();
    size_t added = 0;
    for (const Object& o : d.objects())
        if (d.isSelectable(o) && !d.isSelected(o.id) && keep(o)) ids.push_back(o.id), ++added;
    if (!added) return done("No " + what + ".");
    d.setSelection(ids);
    return done(countText(added) + " added to the selection.");
}

bool nonManifold(const ON_Geometry& g)
{
    if (const auto* b = ON_Brep::Cast(&g)) {
        for (int i = 0; i < b->m_E.Count(); ++i)
            if (b->m_E[i].m_ti.Count() > 2) return true;
        return false;
    }
    if (const auto* m = ON_Mesh::Cast(&g)) {
        const ON_MeshTopology& top = m->Topology();
        for (int i = 0; i < top.m_tope.Count(); ++i)
            if (top.m_tope[i].m_topf_count > 2) return true;
    }
    return false;
}

// A dimension's text typed in instead of the measured value: text without the "<>" that stands for the value ("R<>"
// still shows it).
bool textOverridden(const ON_Dimension& d)
{
    const wchar_t* t = d.UserText();
    if (!t || !*t) return false;
    return ON_wString(t).Find(L"<>") < 0;
}

// ---- the simple ones: a test on each object

class SelectWhereCommand : public Command {
public:
    SelectWhereCommand(const char* name, std::string what, std::function<bool(const Document&, const Object&)> keep)
        : m_name(name), m_what(std::move(what)), m_keep(std::move(keep))
    {
    }
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const Document& d = ctx.doc;
        return addWhere(ctx.doc, [&](const Object& o) { return m_keep(d, o); }, m_what);
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }

private:
    const char* m_name;
    std::string m_what;
    std::function<bool(const Document&, const Object&)> m_keep;
};

template <class T>
std::function<bool(const Document&, const Object&)> is()
{
    return [](const Document&, const Object& o) { return T::Cast(o.geometry.get()) != nullptr; };
}

// ---- SelID: an object by its ID (pasted), or by DNURBS's own number ("#12"). Card CODEGEN2: "#12 Name" (the "All
// actions" page's form for one named object): #12 when it is the object of that name; else the one object of that name
// (a replay where the numbers fell otherwise); several of that name and #12 not among them: refused, none picked.

class SelIdCommand : public Command {
public:
    const char* name() const override { return "SelID"; }
    bool recordsUndo() const override { return false; }
    bool takesArguments() const override { return true; }  // card CODEGEN2: "#12 Name" is one line
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!trim(args).empty()) return take(ctx, trim(args));
        return {Step::State::Continue, prompt(), {}};
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind != Input::Kind::Text) return {Step::State::Continue, prompt(), {}};
        return take(ctx, trim(in.text));
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "ID of the object to select (paste it)";
        return p;
    }
    static Step take(CommandContext& ctx, std::string text)
    {
        std::erase_if(text, [](char c) { return c == '{' || c == '}'; });
        // Card CAGE: SubD parts as the "All actions" page writes them ("#3/e5+#3/e9+#3/v2", list_edges' numbers): picked
        // as Ctrl+Shift picks them (these exactly), so the command after runs on them.
        if (!text.empty() && text[0] == '#' && text.find('/') != std::string::npos) {
            std::string why;
            const auto parts = subdPartsOfWord(text, ctx.doc, why);
            // Card CODEGEN2: parts that are not there stop the lines (the command after would run on other parts).
            if (parts.empty()) return cancelled(why + ".");
            ctx.doc.setSubDParts(parts);
            return done(std::to_string(parts.size()) + " SubD part" + (parts.size() == 1 ? "" : "s") + " picked.");
        }
        // Card CODEGEN2: "#12 Name": the name the object had, to find it by when #12 is not it.
        std::string named;
        if (const size_t sp = text.find(' '); sp != std::string::npos) {
            named = trim(text.substr(sp + 1));
            text = text.substr(0, sp);
        }
        const Object* o = nullptr;
        ON_UUID id = ON_nil_uuid;
        if (text.size() >= 32) id = ON_UuidFromString(text.c_str());
        if (ON_UuidIsNotNil(id)) o = ctx.doc.findUuid(id);
        if (!o && !text.empty()) {
            std::string n = text[0] == '#' ? text.substr(1) : text;
            if (!n.empty() && std::all_of(n.begin(), n.end(), [](unsigned char c) { return std::isdigit(c); }))
                o = ctx.doc.find(std::stoull(n));
        }
        std::string how;
        if (!named.empty() && !(o && lower(o->name) == lower(named))) {
            std::vector<const Object*> byName;
            for (const Object& x : ctx.doc.objects())
                if (lower(x.name) == lower(named)) byName.push_back(&x);
            if (byName.size() == 1) {
                how = " (#" + std::to_string(byName.front()->id) + ", the one object named \"" + named + "\"; " + text + " is not it)";
                o = byName.front();
            } else if (!byName.empty()) {
                return cancelled(text + " is not the object named \"" + named + "\" and " + std::to_string(byName.size()) +
                                 " objects have that name: none selected (SelID #ID picks one).");
            }
        }
        if (!o) return done("No object has the ID " + text + (named.empty() ? "" : " and none is named \"" + named + "\"") + ".");
        if (!ctx.doc.isSelectable(*o)) return done("That object is hidden, locked or on a layer that is off or locked; not selected.");
        ctx.doc.select(o->id, true);
        return done("1 object added to the selection" + how + ".");
    }
};

// ---- SelLinetype: objects drawn with the linetype chosen (their own, or their layer's); one option per linetype.

class SelLinetypeCommand : public Command {
public:
    const char* name() const override { return "SelLinetype"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!trim(args).empty()) return take(ctx, trim(args));
        return {Step::State::Continue, prompt(ctx), {}};
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind != Input::Kind::Text) return {Step::State::Continue, prompt(ctx), {}};
        return take(ctx, trim(in.text));
    }

private:
    static std::string nameOf(const ON_Linetype& lt)
    {
        const ON_String s(lt.Name());
        return std::string(static_cast<const char*>(s));
    }
    static Prompt prompt(const CommandContext& ctx)
    {
        Prompt p;
        p.text = "Linetype of the objects to select";
        p.options.push_back({"Continuous", {}});
        for (const ON_Linetype& lt : ctx.doc.linetypes())
            if (lower(nameOf(lt)) != "continuous") p.options.push_back({nameOf(lt), {}});
        return p;
    }
    static Step take(CommandContext& ctx, const std::string& name)
    {
        const std::string want = lower(name);
        bool known = want == "continuous";
        for (const ON_Linetype& lt : ctx.doc.linetypes()) known = known || lower(nameOf(lt)) == want;
        if (!known) return {Step::State::Continue, prompt(ctx), "No linetype named \"" + name + "\"."};
        const Document& d = ctx.doc;
        return addWhere(
            ctx.doc,
            [&](const Object& o) {
                const ON_Linetype* lt = d.effectiveLinetype(o);
                return lt ? lower(nameOf(*lt)) == want : want == "continuous";
            },
            "objects with linetype \"" + name + "\"");
    }
};

// ---- SelLayerNumber: the objects of the layer with that index (0 the first, as the file numbers them).

class SelLayerNumberCommand : public Command {
public:
    const char* name() const override { return "SelLayerNumber"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (auto n = parseNumber(args)) return take(ctx, *n);
        return {Step::State::Continue, prompt(ctx), {}};
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text)
            if (auto n = parseNumber(in.text)) return take(ctx, *n);
        return {Step::State::Continue, prompt(ctx), "Type a layer number."};
    }

private:
    static Prompt prompt(const CommandContext& ctx)
    {
        Prompt p;
        p.text = "Layer number (0 to " + std::to_string(int(ctx.doc.layers().size()) - 1) + ")";
        return p;
    }
    static Step take(CommandContext& ctx, double n)
    {
        const int i = int(n);
        if (i != n || i < 0 || i >= int(ctx.doc.layers().size()))
            return {Step::State::Continue, prompt(ctx), "There is no layer number " + number(n) + "."};
        const std::string name = ctx.doc.layers()[size_t(i)].name;
        return addWhere(ctx.doc, [i](const Object& o) { return o.layer == i; }, "objects on layer " + std::to_string(i) + " (\"" + name + "\")");
    }
    static std::string number(double v)
    {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%g", v);
        return buf;
    }
};

// ---- SelControlPoint: every shown control point.

class SelControlPointCommand : public Command {
public:
    const char* name() const override { return "SelControlPoint"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        Document& d = ctx.doc;
        size_t added = 0;
        for (ObjectId id : d.objectsWithPointsOn()) {
            const Object* o = d.find(id);
            if (!o || !d.isVisible(*o)) continue;
            const auto pts = controlPoints(*o->geometry);
            for (int i = 0; i < int(pts.size()); ++i)
                if (!d.isPointHidden(id, i) && !d.isPointSelected(id, i)) d.selectPoint(id, i, true), ++added;
        }
        if (d.objectsWithPointsOn().empty()) return done("No control points are shown (PointsOn shows them).");
        if (!added) return done("No control points to add.");
        return done(std::to_string(added) + (added == 1 ? " control point" : " control points") + " added to the selection.");
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

// ---- SelectionFilter, SelectionFilterNone

// Without the window's hooks (tests) the filter lives as long as the command: nothing is shared between documents.
unsigned filterOf(const CommandContext& ctx, unsigned own) { return ctx.selectionFilter ? ctx.selectionFilter() : own; }
void setFilter(CommandContext& ctx, unsigned f, unsigned& own)
{
    if (ctx.setSelectionFilter) ctx.setSelectionFilter(f);
    own = f;
}

// With the window: its panel, and the same kinds as options on the command line (On or Off); Enter when done.
class SelectionFilterCommand : public Command {
public:
    const char* name() const override { return "SelectionFilter"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        // The window's panel shows; the kinds are options on the command line as well, until Enter.
        if (ctx.showSelectionFilter) ctx.showSelectionFilter();
        if (!trim(args).empty()) {
            const Step s = input(ctx, Input::typed(trim(args)));
            if (s.state != Step::State::Continue) return s;
        }
        return {Step::State::Continue, prompt(ctx), {}};
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter)
            return done("Selection filter: " + filterText(filterOf(ctx, m_own)) + " can be picked.");
        if (in.kind != Input::Kind::Text) return {Step::State::Continue, prompt(ctx), {}};
        // "Curves", "Curves=Off", "All", "None" (each kind off but... no: "None" means no filtering, as SelectionFilterNone).
        std::string t = lower(trim(in.text));
        std::string value;
        if (const size_t eq = t.find('='); eq != std::string::npos) value = t.substr(eq + 1), t = t.substr(0, eq);
        unsigned f = filterOf(ctx, m_own);
        if (t == "all" || t == "none" || t == "clear") {
            setFilter(ctx, kFilterAll, m_own);
            return {Step::State::Continue, prompt(ctx), {}};
        }
        for (const FilterKind& k : filterKinds())
            if (lower(k.name) == t) {
                const bool on = value.empty() ? !(f & k.bit) : (value == "on" || value == "yes" || value == "1");
                setFilter(ctx, on ? (f | k.bit) : (f & ~k.bit), m_own);
                return {Step::State::Continue, prompt(ctx), {}};
            }
        return {Step::State::Continue, prompt(ctx), "Click a kind to turn it on or off; Enter when done."};
    }

private:
    unsigned m_own = kFilterAll;
    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.text = "Kinds that can be picked (click to turn on or off; Enter when done)";
        const unsigned f = filterOf(ctx, m_own);
        for (const FilterKind& k : filterKinds()) p.options.push_back({k.name, (f & k.bit) ? "On" : "Off"});
        p.options.push_back({"All", {}});
        return p;
    }
};

class SelectionFilterNoneCommand : public Command {
    unsigned m_own = kFilterAll;

public:
    const char* name() const override { return "SelectionFilterNone"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const bool was = filterActive(filterOf(ctx, m_own));
        setFilter(ctx, kFilterAll, m_own);
        return done(was ? "Selection filter cleared: everything can be picked." : "The selection filter was not on.");
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SelID", dn::SelIdCommand())
DN_COMMAND("SelLinetype", dn::SelLinetypeCommand())
DN_COMMAND("SelLayerNumber", dn::SelLayerNumberCommand())
DN_COMMAND("SelControlPoint", dn::SelControlPointCommand())
DN_COMMAND("SelectionFilter", dn::SelectionFilterCommand())
DN_COMMAND("SelectionFilterNone", dn::SelectionFilterNoneCommand())
DN_COMMAND("SelNonManifold", dn::SelectWhereCommand("SelNonManifold", "non-manifold meshes or polysurfaces",
                                                    [](const dn::Document&, const dn::Object& o) { return dn::nonManifold(*o.geometry); }))
DN_COMMAND("SelExtrusion", dn::SelectWhereCommand("SelExtrusion", "extrusion objects (Sophicfire keeps extrusions read from files as polysurfaces)",
                                                  dn::is<ON_Extrusion>()))
DN_COMMAND("SelLeader", dn::SelectWhereCommand("SelLeader", "leaders", dn::is<ON_Leader>()))
DN_COMMAND("SelDimLinear", dn::SelectWhereCommand("SelDimLinear", "linear dimensions", dn::is<ON_DimLinear>()))
DN_COMMAND("SelDimAngular", dn::SelectWhereCommand("SelDimAngular", "angular dimensions", dn::is<ON_DimAngular>()))
DN_COMMAND("SelDimRadial", dn::SelectWhereCommand("SelDimRadial", "radial dimensions", dn::is<ON_DimRadial>()))
DN_COMMAND("SelDimOrdinate", dn::SelectWhereCommand("SelDimOrdinate", "ordinate dimensions", dn::is<ON_DimOrdinate>()))
DN_COMMAND("SelDimCentermark", dn::SelectWhereCommand("SelDimCentermark", "center marks", dn::is<ON_Centermark>()))
DN_COMMAND("SelDimOverride", dn::SelectWhereCommand("SelDimOverride", "dimensions with style overrides",
                                                    [](const dn::Document&, const dn::Object& o) {
                                                        const auto* d = ON_Dimension::Cast(o.geometry.get());
                                                        return d && d->HasDimensionStyleOverrides();
                                                    }))
DN_COMMAND("SelDimTextOverride", dn::SelectWhereCommand("SelDimTextOverride", "dimensions with typed-in text",
                                                        [](const dn::Document&, const dn::Object& o) {
                                                            const auto* d = ON_Dimension::Cast(o.geometry.get());
                                                            return d && dn::textOverridden(*d);
                                                        }))
DN_COMMAND("SelControls", dn::SelectWhereCommand("SelControls", "control objects",
                                                 [](const dn::Document&, const dn::Object& o) { return dn::isControlObject(o); }))
// Card 77G: Picture's image surfaces (they carry the picture's file, core/ViewImages.h); it was written to find none.
DN_COMMAND("SelPicture", dn::SelectWhereCommand("SelPicture", "pictures",
                                                [](const dn::Document&, const dn::Object& o) { return !dn::picturePath(*o.geometry).empty(); }))
DN_COMMAND("SelVolumeObject", dn::SelectWhereCommand("SelVolumeObject", "closed objects",
                                                     [](const dn::Document&, const dn::Object& o) {
                                                         const ON_Geometry* g = o.geometry.get();
                                                         if (const auto* b = ON_Brep::Cast(g)) return b->IsSolid();
                                                         if (const auto* m = ON_Mesh::Cast(g)) return m->IsClosed();
                                                         if (const auto* s = ON_SubD::Cast(g)) return s->IsSolid();
                                                         return false;
                                                     }))
