// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Make2DCommand.h"

#include <algorithm>
#include <cctype>

#include "core/Make2D.h"

namespace dn {

namespace {

// The choices of the last Make2D that drew, kept while the program runs.
Make2DCommand::Choice& last()
{
    static Make2DCommand::Choice c;
    return c;
}

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

bool drawable(const ON_Geometry& g) { return ON_Curve::Cast(&g) || ON_Brep::Cast(&g) || ON_Mesh::Cast(&g); }

std::vector<std::shared_ptr<const ON_Geometry>> selectedObjects(const CommandContext& ctx)
{
    std::vector<std::shared_ptr<const ON_Geometry>> out;
    for (ObjectId id : ctx.doc.selected())
        if (const Object* o = ctx.doc.find(id); o && drawable(*o->geometry)) out.push_back(o->geometry);
    return out;
}

// The layer `name` inside `parent` (-1: at the top), made when there is none.
int layerFor(Document& doc, const std::string& name, int parent, const ON_Color& colour)
{
    const auto& layers = doc.layers();
    for (size_t i = 0; i < layers.size(); ++i)
        if (layers[i].name == name && layers[i].parent == parent) return int(i);
    Layer l;
    l.name = name;
    l.color = colour;
    l.parent = parent;
    return doc.addLayer(l);
}

// A perspective seen from the front, to the right and above, when no viewport gives one.
Make2DView defaultPerspective(const ON_BoundingBox& box)
{
    Make2DView v;
    v.name = "Perspective";
    v.perspective = true;
    const ON_3dPoint c = box.Center();
    const double d = std::max(box.Diagonal().Length(), 1.0) * 2.5;
    ON_3dVector toEye(1, -1.3, 0.9);
    toEye.Unitize();
    v.eye = c + toEye * d;
    v.forward = -toEye;
    v.right = ON_CrossProduct(v.forward, ON_3dVector::ZAxis);
    v.right.Unitize();
    v.up = ON_CrossProduct(v.right, v.forward);
    return v;
}

void moveAll(Make2DResult& r, const ON_3dVector& by)
{
    const ON_Xform xf = ON_Xform::TranslationTransformation(by);
    for (auto* list : {&r.visible, &r.hidden})
        for (auto& c : *list) c->Transform(xf);
    if (r.box.IsValid()) r.box.m_min += by, r.box.m_max += by;
}

}  // namespace

Prompt Make2DCommand::prompt() const
{
    Prompt p;
    if (m_selecting) {
        p.text = "Select objects to draw. Press Enter when done";
        p.selectObjects = true;
        return p;
    }
    p.text = "Make2D (Enter to draw)";
    p.options = {{"View", m_choice.fourViews ? "FourViews" : "CurrentView"},
                 {"HiddenLines", m_choice.hidden ? "Yes" : "No"},
                 {"Tangents", m_choice.tangents ? "Yes" : "No"},
                 {"StructureLines", m_choice.structure ? "Yes" : "No"}};
    return p;
}

Step Make2DCommand::start(CommandContext& ctx, const std::string&)
{
    m_choice = last();
    if (!selectedObjects(ctx).empty()) m_selecting = false;
    return {Step::State::Continue, prompt(), {}};
}

Step Make2DCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_selecting) {
        if (in.kind == Input::Kind::Enter) {
            if (selectedObjects(ctx).empty()) return {Step::State::Cancelled, {}, "No surfaces, meshes or curves selected."};
            m_selecting = false;
            return {Step::State::Continue, prompt(), {}};
        }
        return {Step::State::Continue, prompt(), "Select objects in a viewport, then press Enter."};
    }
    if (in.kind == Input::Kind::Enter) return run(ctx);
    const std::string t = lower(in.text);
    if (t == "view") m_choice.fourViews = !m_choice.fourViews;
    else if (t == "hiddenlines") m_choice.hidden = !m_choice.hidden;
    else if (t == "tangents") m_choice.tangents = !m_choice.tangents;
    else if (t == "structurelines") m_choice.structure = !m_choice.structure;
    else if (t == "fourviews" || t == "currentview") m_choice.fourViews = t == "fourviews";
    else return {Step::State::Continue, prompt(), "Choose an option, or press Enter to draw."};
    return {Step::State::Continue, prompt(), {}};
}

Step Make2DCommand::run(CommandContext& ctx)
{
    const auto objects = selectedObjects(ctx);
    ON_BoundingBox model;
    for (const auto& g : objects) g->GetBoundingBox(model, true);
    if (!model.IsValid()) return {Step::State::Cancelled, {}, "Nothing to draw."};
    last() = m_choice;  // kept for next time
    Make2DOptions opt;
    opt.hidden = m_choice.hidden;
    opt.tangents = m_choice.tangents;
    opt.structure = m_choice.structure;
    const double tol = ctx.doc.absoluteTolerance();

    std::vector<Make2DResult> drawings;
    std::vector<std::string> names;
    auto draw = [&](const Make2DView& v) {
        drawings.push_back(make2D(objects, v, opt, tol));
        names.push_back(v.name);
    };
    if (!m_choice.fourViews) {
        std::optional<Make2DView> v = ctx.viewNamed ? ctx.viewNamed("") : std::nullopt;
        draw(v ? *v : Make2DView::standard("Top"));
    } else {
        for (const char* n : {"Top", "Front", "Right"}) draw(Make2DView::standard(n));
        std::optional<Make2DView> p = ctx.viewNamed ? ctx.viewNamed("Perspective") : std::nullopt;
        draw(p && p->perspective ? *p : defaultPerspective(model));
    }
    // Laid out: one drawing to the right of the objects; four as a third-angle sheet (Front under Top, Right beside
    // Front) with the perspective beside Top, the whole sheet to the right of the objects.
    const double gap = 0.15 * std::max({model.m_max.x - model.m_min.x, model.m_max.y - model.m_min.y, model.m_max.z - model.m_min.z, 1e-3});
    if (drawings.size() == 4) {
        Make2DResult &top = drawings[0], &front = drawings[1], &right = drawings[2], &persp = drawings[3];
        if (top.box.IsValid() && front.box.IsValid()) moveAll(front, ON_3dVector(0, top.box.m_min.y - gap - front.box.m_max.y, 0));
        // Right beside Front, level with it (both show heights as y).
        if (front.box.IsValid() && right.box.IsValid())
            moveAll(right, ON_3dVector(front.box.m_max.x + gap - right.box.m_min.x, front.box.m_min.y - right.box.m_min.y, 0));
        double rightEdge = top.box.IsValid() ? top.box.m_max.x : 0;
        if (right.box.IsValid()) rightEdge = std::max(rightEdge, right.box.m_max.x);
        if (persp.box.IsValid() && top.box.IsValid())
            moveAll(persp, ON_3dVector(rightEdge + gap - persp.box.m_min.x, top.box.m_min.y - persp.box.m_min.y, 0));
    }
    ON_BoundingBox sheet;
    for (const auto& d : drawings)
        if (d.box.IsValid()) sheet.Union(d.box);
    if (!sheet.IsValid()) return {Step::State::Done, {}, "Nothing to see from there."};
    const ON_3dVector shift(model.m_max.x + gap - sheet.m_min.x, model.m_min.y - sheet.m_min.y, 0);
    for (auto& d : drawings) moveAll(d, shift);

    // Layers: Make2D, then the view, then Visible and Hidden.
    const int root = layerFor(ctx.doc, "Make2D", -1, ON_Color(0, 0, 0));
    std::vector<ObjectId> made;
    for (size_t i = 0; i < drawings.size(); ++i) {
        const int view = layerFor(ctx.doc, names[i], root, ON_Color(0, 0, 0));
        if (!drawings[i].visible.empty()) {
            const int vis = layerFor(ctx.doc, "Visible", view, ON_Color(0, 0, 0));
            for (const auto& c : drawings[i].visible)
                if (ObjectId id = ctx.doc.add(*c, vis)) made.push_back(id);
        }
        if (!drawings[i].hidden.empty()) {
            const size_t before = ctx.doc.layers().size();
            const int hid = layerFor(ctx.doc, "Hidden", view, ON_Color(140, 140, 140));
            // A Hidden layer made now draws its lines in the Hidden linetype (docs/commands/linetypes.md, item 5).
            if (ctx.doc.layers().size() > before) {
                Layer l = ctx.doc.layers()[size_t(hid)];
                l.linetype = ctx.doc.linetypeIndex(L"Hidden");
                ctx.doc.setLayer(hid, l);
            }
            for (const auto& c : drawings[i].hidden)
                if (ObjectId id = ctx.doc.add(*c, hid)) made.push_back(id);
        }
    }
    ctx.doc.clearSelection();
    ctx.doc.setSelection(made);
    return {Step::State::Done, {}, std::to_string(made.size()) + (made.size() == 1 ? " curve" : " curves") + " made."};
}

}  // namespace dn
