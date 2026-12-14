// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card undo_edit_more (docs/commands/undo_edit_more.md): UndoMultiple, RedoMultiple, UndoSelected, ClearUndo,
// InvertandLock, SaveGeometryOnly, SetRedrawOff, SetRedrawOn, ClearAllMeshes, DragMode, EditPtOn, Weight,
// RemovePerFaceColors, SelFacesToBoundary, HBar. PasteChangeToCurrentLayer is the window's (the clipboard), with
// SaveGeometryOnly's file window (MainWindowUndoEdit.cpp).

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/Command.h"
#include "core/FullPath.h"
#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/Meshing.h"
#include "core/PointInput.h"
#include "core/SubDEdit.h"
#include "core/SubDPicking.h"
#include "core/UndoEditMore.h"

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
// Whether `typed` starts `word` (an option typed in part).
bool isOption(const std::string& typed, const std::string& word)
{
    return !typed.empty() && lower(word).rfind(lower(typed), 0) == 0;
}
std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
std::string number(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}
std::string trimmed(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    s.erase(0, i);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}

// ---------------------------------------------------------------- UndoMultiple, RedoMultiple

class UndoMultipleCommand : public Command {
public:
    explicit UndoMultipleCommand(bool redo) : m_redo(redo) {}
    const char* name() const override { return m_redo ? "RedoMultiple" : "UndoMultiple"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (steps(ctx).empty()) return done(m_redo ? "Nothing to redo." : "Nothing to undo.");
        if (!trimmed(args).empty()) return input(ctx, Input::typed(trimmed(args)));
        return more(prompt(ctx));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return run(ctx, 1);
        if (in.kind != Input::Kind::Text) return more(prompt(ctx));
        if (isOption(in.text, "List")) return more(prompt(ctx), list(ctx));
        const auto n = parseNumber(in.text);
        if (!n || *n < 1 || std::abs(*n - std::round(*n)) > 1e-9) return more(prompt(ctx), "Type how many steps (a whole number from 1).");
        return run(ctx, int(std::lround(*n)));
    }

private:
    bool m_redo;
    std::vector<std::string> steps(const CommandContext& ctx) const { return m_redo ? ctx.doc.redoNames() : ctx.doc.undoNames(); }
    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.text = std::string("Number of steps to ") + (m_redo ? "redo" : "undo") + " (" + std::to_string(steps(ctx).size()) +
                 " there) <1>";
        p.options = {{"List", {}}};
        return p;
    }
    std::string list(const CommandContext& ctx) const
    {
        std::string out = m_redo ? "Steps to redo, the next first:" : "Steps to undo, the latest first:";
        const auto names = steps(ctx);
        for (size_t i = 0; i < names.size(); ++i) out += "\n  " + std::to_string(i + 1) + ": " + names[i];
        return out;
    }
    Step run(CommandContext& ctx, int n)
    {
        int doneSteps = 0;
        std::string last;
        for (; doneSteps < n; ++doneSteps) {
            const std::string what = m_redo ? ctx.doc.redoName() : ctx.doc.undoName();
            if (!(m_redo ? ctx.doc.redo() : ctx.doc.undo())) break;
            last = what;
        }
        if (!doneSteps) return done(m_redo ? "Nothing to redo." : "Nothing to undo.");
        std::string msg = std::string(m_redo ? "Redid " : "Undid ") + plural(size_t(doneSteps), "step", "steps");
        if (doneSteps < n) msg += " (all there were)";
        return done(msg + (m_redo ? ", the last: " : ", back to before ") + last + ".");
    }
};

// ---------------------------------------------------------------- UndoSelected

class UndoSelectedCommand : public Command {
public:
    const char* name() const override { return "UndoSelected"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return apply(ctx);
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? cancelled() : apply(ctx);
        return more(prompt());
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Select objects to undo the last change of. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    // Each object back to how it was before the latest step that changed it; the other objects of that step stay as they
    // are now (the user, 2026-11-16).
    static Step apply(CommandContext& ctx)
    {
        Document& d = ctx.doc;
        size_t undone = 0, removed = 0, none = 0;
        std::string stepName;
        std::vector<ObjectId> keep;
        for (ObjectId id : d.selected()) {
            bool existed = false;
            Object before;
            std::string name;
            if (!d.objectBeforeLastChange(id, existed, before, name)) {
                ++none;
                continue;
            }
            stepName = name;
            d.remove(id);
            if (existed) {
                d.restore(before);
                keep.push_back(id);
                ++undone;
            } else {
                ++removed;  // made in that step: undoing it there takes it away
            }
        }
        d.setSelection(keep);
        if (!undone && !removed) return done("No undo step changed the selected objects: nothing undone.");
        std::string msg = "Undid ";
        if (undone) msg += plural(undone, "object's", "objects'") + " last change";
        if (removed) msg += std::string(undone ? "; " : "") + plural(removed, "object", "objects") + " removed (made in that step)";
        if (undone + removed == 1) msg += " (" + stepName + ")";
        if (none) msg += "; " + plural(none, "object was", "objects were") + " not changed by any step";
        return done(msg + ".");
    }
};

// ---------------------------------------------------------------- ClearUndo

class ClearUndoCommand : public Command {
public:
    const char* name() const override { return "ClearUndo"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.doc.canUndo() && !ctx.doc.canRedo()) return done("The undo history is empty already.");
        if (isOption(trimmed(args), "Yes")) return clear(ctx);
        return more(prompt(ctx));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled("Undo history kept.");
        if (in.kind == Input::Kind::Enter) return clear(ctx);
        if (in.kind == Input::Kind::Text && isOption(in.text, "Yes")) return clear(ctx);
        if (in.kind == Input::Kind::Text && isOption(in.text, "No")) return cancelled("Undo history kept.");
        return more(prompt(ctx));
    }

private:
    static Prompt prompt(const CommandContext& ctx)
    {
        Prompt p;
        const size_t n = ctx.doc.undoNames().size() + ctx.doc.redoNames().size();
        p.text = "Clear the undo history (" + plural(n, "step", "steps") + ")? It cannot be brought back. Enter clears";
        p.options = {{"Yes", {}}, {"No", {}}};
        return p;
    }
    static Step clear(CommandContext& ctx)
    {
        const size_t n = ctx.doc.undoNames().size() + ctx.doc.redoNames().size();
        ctx.doc.clearUndo();
        return done("Undo history cleared (" + plural(n, "step", "steps") + ").");
    }
};

// ---------------------------------------------------------------- InvertandLock

class InvertAndLockCommand : public Command {
public:
    const char* name() const override { return "InvertandLock"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        Document& d = ctx.doc;
        // What is not selected locked (as Invert then Lock); the selection stays selected and free.
        if (d.selected().empty()) return done("Nothing selected: nothing locked.");
        std::vector<ObjectId> others;
        for (const Object& o : d.objects())
            if (d.isVisible(o) && !o.locked && !d.isSelected(o.id)) others.push_back(o.id);
        for (ObjectId id : others) d.setState(id, d.find(id)->hidden, true);
        return done(plural(others.size(), "object", "objects") + " locked; " + plural(d.selected().size(), "object", "objects") +
                    " left free and selected.");
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

// ---------------------------------------------------------------- SaveGeometryOnly

class SaveGeometryOnlyCommand : public Command {
public:
    const char* name() const override { return "SaveGeometryOnly"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!trimmed(args).empty()) return save(ctx, trimmed(args));
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text && !trimmed(in.text).empty()) return save(ctx, trimmed(in.text));
        return more(prompt());
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "File to save the geometry in (a .3dm)";
        return p;
    }
    static Step save(CommandContext& ctx, std::string path)
    {
        if (path.size() < 4 || lower(path.substr(path.size() - 4)) != ".3dm") path += ".3dm";
        std::string error;
        if (!saveGeometryOnly(ctx.doc, path, &error)) return cancelled("SaveGeometryOnly: could not save " + path + (error.empty() ? "" : ": " + error));
        return done("Saved the geometry only (" + plural(ctx.doc.objects().size(), "object", "objects") + ", the layers; no views or settings) to " +
                    path.substr(fileNameStart(path)) + ".");
    }
};

// ---------------------------------------------------------------- SetRedrawOff, SetRedrawOn

class SetRedrawCommand : public Command {
public:
    explicit SetRedrawCommand(bool on) : m_on(on) {}
    const char* name() const override { return m_on ? "SetRedrawOn" : "SetRedrawOff"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext&, const std::string&) override
    {
        const bool was = !redrawOff();
        setRedrawOff(!m_on);
        if (m_on) return done(was ? "Redraw is on already." : "Redraw on: the viewports show the model again.");
        return done("Redraw off: the viewports wait (SetRedrawOn turns it on; it comes on by itself when the next command, or "
                    "the command file, ends).");
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }

private:
    bool m_on;
};

// ---------------------------------------------------------------- ClearAllMeshes

class ClearAllMeshesCommand : public Command {
public:
    const char* name() const override { return "ClearAllMeshes"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext&, const std::string&) override
    {
        size_t count = 0;
        const size_t bytes = clearDisplayMeshes(&count);
        char b[96];
        std::snprintf(b, sizeof b, "%.1f MB", double(bytes) / (1024.0 * 1024.0));
        return done("Display meshes cleared (" + plural(count, "object", "objects") + ", about " + b +
                    "); they are made again as the viewports draw.");
    }
    Step input(CommandContext&, const Input&) override { return cancelled(); }
};

// ---------------------------------------------------------------- DragMode

class DragModeCommand : public Command {
public:
    const char* name() const override { return "DragMode"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!trimmed(args).empty()) return input(ctx, Input::typed(trimmed(args)));
        return more(prompt());
    }
    Step input(CommandContext&, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return done(std::string("Drag mode: ") + dragModeName(dragMode()) + ".");
        if (in.kind == Input::Kind::Text)
            if (const auto m = dragModeNamed(in.text)) {
                setDragMode(*m);
                return done(std::string("Drag mode: ") + dragModeName(*m) + " (dragged control points move " + what(*m) + ").");
            }
        return more(prompt(), "Pick one of the options.");
    }

private:
    static const char* what(DragMode m)
    {
        switch (m) {
        case DragMode::CPlane: return "across the construction plane";
        case DragMode::World: return "across the world's XY plane";
        case DragMode::View: return "across the view";
        case DragMode::UVN: return "along the object's own U and V";
        case DragMode::ControlPolygon: return "along the control polygon";
        }
        return "";
    }
    static Prompt prompt()
    {
        Prompt p;
        p.text = std::string("Drag mode <") + dragModeName(dragMode()) + ">";
        for (DragMode m : {DragMode::CPlane, DragMode::World, DragMode::View, DragMode::UVN, DragMode::ControlPolygon})
            p.options.push_back({dragModeName(m), {}});
        return p;
    }
};

// ---------------------------------------------------------------- EditPtOn

class EditPtOnCommand : public Command {
public:
    const char* name() const override { return "EditPtOn"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return apply(ctx);
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? cancelled() : apply(ctx);
        return more(prompt());
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Select curves to show edit points of. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectCurves;
        return p;
    }
    static Step apply(CommandContext& ctx)
    {
        size_t on = 0, skipped = 0;
        const auto sel = ctx.doc.selected();
        for (ObjectId id : sel) {
            const Object* o = ctx.doc.find(id);
            if (!o || !ON_Curve::Cast(o->geometry.get())) {
                ++skipped;
                continue;
            }
            ctx.doc.setPointsOn(id, true);
            ctx.doc.setEditPointsOn(id, true);
            ++on;
        }
        ctx.doc.clearSelection();  // as PointsOn: the points are picked now
        if (!on) return done("EditPtOn works on curves: none selected.");
        return done("Edit points shown on " + plural(on, "curve", "curves") +
                    (skipped ? " (" + plural(skipped, "object that is not a curve", "objects that are not curves") + " left)" : "") +
                    "; drag one and the curve passes through where it goes. PointsOff hides them.");
    }
};

// ---------------------------------------------------------------- Weight

class WeightCommand : public Command {
public:
    const char* name() const override { return "Weight"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_args = trimmed(args);
        if (ctx.doc.hasSelectedPoints()) return askWeight(ctx);
        if (!ctx.doc.anyPointsOn()) return cancelled("Weight changes control points: show them with PointsOn (F10) and pick some first.");
        return more(pickPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_asking) {
            if (in.kind == Input::Kind::Enter) return ctx.doc.hasSelectedPoints() ? askWeight(ctx) : cancelled();
            return more(pickPrompt());
        }
        if (in.kind == Input::Kind::Enter) return apply(ctx, m_current);
        if (in.kind == Input::Kind::Text)
            if (const auto w = parseNumber(in.text)) return apply(ctx, *w);
        return more(weightPrompt(), "Type a weight from 0.01 to 100.");
    }

private:
    bool m_asking = false;
    double m_current = 1;
    std::string m_args;
    static Prompt pickPrompt()
    {
        Prompt p;
        p.text = "Select control points to change the weight of. Press Enter when done";
        p.selectObjects = true;
        p.pickPoints = true;
        return p;
    }
    Prompt weightPrompt() const
    {
        Prompt p;
        p.text = "New weight (0.01 to 100) <" + number(m_current) + ">";
        return p;
    }
    Step askWeight(CommandContext& ctx)
    {
        m_asking = true;
        // The weight of the first picked point as the default.
        for (const auto& [id, idx] : ctx.doc.selectedPoints())
            if (const Object* o = ctx.doc.find(id); o && !idx.empty())
                if (const auto w = controlPointWeight(*o->geometry, idx.front())) {
                    m_current = *w;
                    break;
                }
        if (!m_args.empty()) {
            if (const auto w = parseNumber(m_args)) return apply(ctx, *w);
        }
        return more(weightPrompt());
    }
    Step apply(CommandContext& ctx, double w)
    {
        if (!(w >= 0.01 && w <= 100)) return more(weightPrompt(), "A weight is from 0.01 to 100.");
        size_t changed = 0, points = 0;
        std::string why;
        std::vector<std::pair<ObjectId, std::unique_ptr<ON_Geometry>>> out;
        for (const auto& [id, idx] : ctx.doc.selectedPoints()) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (ctx.doc.editPointsOn(id)) {
                why = "edit points have no weight: PointsOn shows the control points.";
                continue;
            }
            std::string w1;
            auto g = withWeight(*o->geometry, idx, w, &w1);
            if (!g) {
                why = w1;
                continue;
            }
            points += idx.size();
            out.emplace_back(id, std::move(g));
        }
        for (auto& [id, g] : out) {
            const auto sel = ctx.doc.selectedPoints();
            const auto it = sel.find(id);
            const std::vector<int> idx = it == sel.end() ? std::vector<int>{} : it->second;
            if (ctx.doc.replace(id, *g)) {
                ++changed;
                for (int i : idx) ctx.doc.selectPoint(id, i, true);  // the points stay picked
            }
        }
        if (!changed) return cancelled("Weight: " + (why.empty() ? std::string("nothing changed.") : why));
        return done("Weight " + number(w) + " on " + plural(points, "control point", "control points") + " of " +
                    plural(changed, "object", "objects") + (why.empty() ? "." : "; not on the rest: " + why));
    }
};

// ---------------------------------------------------------------- RemovePerFaceColors

class RemovePerFaceColorsCommand : public Command {
public:
    const char* name() const override { return "RemovePerFaceColors"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.doc.selected().empty()) return apply(ctx);
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? cancelled() : apply(ctx);
        return more(prompt());
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Select polysurfaces, SubDs or meshes to remove face colours from. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectSubD | SelectMeshes;
        return p;
    }
    static Step apply(CommandContext& ctx)
    {
        size_t objects = 0;
        int faces = 0;
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            int n = 0;
            if (auto g = o ? withoutPerFaceColors(*o->geometry, &n) : nullptr; g && ctx.doc.replace(id, *g)) ++objects, faces += n;
        }
        if (!objects) return done("None of the selected objects has face colours.");
        return done("Face colours removed from " + plural(objects, "object", "objects") + " (" +
                    plural(size_t(faces), "face or vertex", "faces or vertices") + ").");
    }
};

// ---------------------------------------------------------------- SelFacesToBoundary

class SelFacesToBoundaryCommand : public Command {
public:
    const char* name() const override { return "SelFacesToBoundary"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const auto picked = partsByObject(ctx.doc, SubDPickFaces);
        if (!picked.empty()) {
            size_t added = 0;
            for (const auto& [id, parts] : picked)
                for (const SubDPart& p : parts) added += grow(ctx, id, p.comp);
            return done(report(added));
        }
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return done({});
        if (in.kind != Input::Kind::Face || !in.object) return more(prompt());
        return more(prompt(), report(grow(ctx, in.object, unsigned(in.part))));
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "Pick a SubD face: the faces round it up to creased and open edges are selected (Enter when done)";
        p.subdParts = SubDPickFaces;
        return p;
    }
    static size_t grow(CommandContext& ctx, ObjectId id, unsigned face)
    {
        const Object* o = ctx.doc.find(id);
        const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
        if (!s) return 0;
        size_t added = 0;
        for (unsigned f : subdFacesToBoundary(*s, face)) {
            const SubDPart p{id, SubDPartFace, f};
            if (!ctx.doc.isSubDPartSelected(p)) ctx.doc.selectSubDPart(p), ++added;
        }
        return added;
    }
    static std::string report(size_t added) { return plural(added, "face", "faces") + " added to the selection."; }
};

// ---------------------------------------------------------------- HBar

class HBarCommand : public Command {
public:
    const char* name() const override { return "HBar"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        (void)ctx;
        return more(pickPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        switch (m_stage) {
        case 0: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (in.kind != Input::Kind::Curve || !in.object) return more(pickPrompt());
            const Object* o = ctx.doc.find(in.object);
            const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!c) return more(pickPrompt());
            auto test = ON_NurbsCurve();
            if (!c->GetNurbForm(test) || test.Degree() < 2) return more(pickPrompt(), "HBar bends curves of degree 2 or more (not lines or polylines).");
            m_id = in.object;
            m_t = closestParameter(*c, in.point);
            m_at = c->PointAt(m_t);
            m_target = m_at;
            ON_3dPoint p;
            c->Ev1Der(m_t, p, m_d1);
            m_stage = 1;
            return more(movePrompt());
        }
        case 1: {
            if (in.kind == Input::Kind::Text && isOption(in.text, "Along")) {
                m_along = !m_along;
                return more(movePrompt());
            }
            if (in.kind == Input::Kind::Point) m_target = in.point;
            else if (in.kind != Input::Kind::Enter) return more(movePrompt());
            m_stage = 2;
            return more(handlePrompt());
        }
        default: {
            ON_3dVector tangent = m_d1;
            if (in.kind == Input::Kind::Point) {
                tangent = 3.0 * (in.point - m_target);
                if (tangent.Length() < 1e-9) return more(handlePrompt(), "The handle needs a length.");
            } else if (in.kind != Input::Kind::Enter) {
                return more(handlePrompt());
            }
            const Object* o = ctx.doc.find(m_id);
            const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            auto out = c ? handlebarEdit(*c, m_t, m_target, &tangent) : nullptr;
            if (!out || !ctx.doc.replace(m_id, *out)) return cancelled("HBar: the curve could not be changed so.");
            return done("Curve reshaped through the handle's point.");
        }
        }
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_stage == 0) return pv;
        const Object* o = ctx.doc.find(m_id);
        const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
        if (!c) return pv;
        ON_3dPoint target = m_target;
        ON_3dVector tangent = m_d1;
        if (m_stage == 1 && cursor.IsValid()) target = cursor;
        if (m_stage == 2 && cursor.IsValid() && cursor.DistanceTo(m_target) > 1e-9) tangent = 3.0 * (cursor - m_target);
        if (auto out = handlebarEdit(*c, m_t, target, &tangent)) {
            pv.curves.push_back(std::shared_ptr<const ON_Curve>(out.release()));
            pv.highlight = true;
        }
        const ON_3dVector h = tangent / 3.0;
        pv.guides.push_back({target - h, target + h});  // the handle bar
        pv.markers = {target, target - h, target + h};
        return pv;
    }

private:
    int m_stage = 0;
    ObjectId m_id = 0;
    double m_t = 0;
    ON_3dPoint m_at, m_target;
    ON_3dVector m_d1;
    bool m_along = true;
    static Prompt pickPrompt()
    {
        Prompt p;
        p.text = "Pick a point on a curve to put the handle bar on";
        p.pickCurve = true;
        p.selectKinds = SelectCurves;
        return p;
    }
    Prompt movePrompt() const
    {
        Prompt p;
        p.text = "Where the point goes (Enter keeps it)";
        p.options = {{"Along", m_along ? "Tangent" : "Free"}};
        p.orthoFrom = m_at;
        if (m_along) {
            ON_3dVector d = m_d1;
            if (d.Unitize()) p.constrainTo = ON_Line(m_at, m_at + d);
        }
        return p;
    }
    Prompt handlePrompt() const
    {
        Prompt p;
        p.text = "End of the handle: its direction and length set the curve's tangent there (Enter keeps the tangent)";
        p.orthoFrom = m_target;
        return p;
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("UndoMultiple", dn::UndoMultipleCommand(false))
DN_COMMAND("RedoMultiple", dn::UndoMultipleCommand(true))
DN_COMMAND("UndoSelected", dn::UndoSelectedCommand())
DN_COMMAND("ClearUndo", dn::ClearUndoCommand())
DN_COMMAND("InvertandLock", dn::InvertAndLockCommand())
DN_COMMAND("SaveGeometryOnly", dn::SaveGeometryOnlyCommand())
DN_COMMAND("SetRedrawOff", dn::SetRedrawCommand(false))
DN_COMMAND("SetRedrawOn", dn::SetRedrawCommand(true))
DN_COMMAND("ClearAllMeshes", dn::ClearAllMeshesCommand())
DN_COMMAND("DragMode", dn::DragModeCommand())
DN_COMMAND("EditPtOn", dn::EditPtOnCommand())
DN_COMMAND("Weight", dn::WeightCommand())
DN_COMMAND("RemovePerFaceColors", dn::RemovePerFaceColorsCommand())
DN_COMMAND("SelFacesToBoundary", dn::SelFacesToBoundaryCommand())
DN_COMMAND("HBar", dn::HBarCommand())
