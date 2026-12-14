// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62B (docs/commands/batch62_live_modeling.md, "62B 参考副本"): reference copies share a base and the first modifier
// layers (core/Modifiers.h: ModifierStack::shareKey / shared / placement, carryStack, makeUnique, syncSharers).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Modifiers.h"
#include "core/ObjectDesign.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<std::string> in)
    {
        for (const std::string& t : in) {
            if (t == "Enter") run.input(dn::Input::enter());
            else run.typed(t);
        }
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const dn::Object* obj(dn::ObjectId id) const { return doc.find(id); }
    const ON_Geometry& geo(dn::ObjectId id) const { return *doc.find(id)->geometry; }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
    dn::ObjectId box(double x0, double y0, double x1, double y1, double h)
    {
        type({"Box", std::to_string(x0) + "," + std::to_string(y0), std::to_string(x1) + "," + std::to_string(y1), std::to_string(h)});
        return last();
    }
    void select(std::vector<dn::ObjectId> ids) { doc.setSelection(ids); }
};

// The largest distance between matching control points (each face's surface); 1e300 when they do not match.
double cvDiff(const ON_Geometry& a, const ON_Geometry& b)
{
    const auto* ba = ON_Brep::Cast(&a);
    const auto* bb = ON_Brep::Cast(&b);
    if (!ba || !bb || ba->m_F.Count() != bb->m_F.Count()) return 1e300;
    double worst = 0;
    for (int f = 0; f < ba->m_F.Count(); ++f) {
        ON_NurbsSurface nx, ny;
        if (!ba->m_F[f].SurfaceOf()->GetNurbForm(nx) || !bb->m_F[f].SurfaceOf()->GetNurbForm(ny) || nx.CVCount(0) != ny.CVCount(0) ||
            nx.CVCount(1) != ny.CVCount(1))
            return 1e300;
        for (int i = 0; i < nx.CVCount(0); ++i)
            for (int j = 0; j < nx.CVCount(1); ++j) {
                ON_3dPoint p, q;
                nx.GetCV(i, j, p), ny.GetCV(i, j, q);
                worst = std::max(worst, p.DistanceTo(q));
            }
    }
    return worst;
}

std::unique_ptr<ON_Geometry> moved(const ON_Geometry& g, const ON_Xform& xf)
{
    auto c = std::unique_ptr<ON_Geometry>(ON_Geometry::Cast(g.Duplicate()));
    c->Transform(xf);
    return c;
}

// A layer added the way MCP and the panel do (one undo step).
bool addLayer(dn::Document& doc, dn::ObjectId id, dn::ModKind k, std::vector<std::pair<std::string, std::string>> values, std::string* why = nullptr)
{
    const dn::Object* o = doc.find(id);
    auto s = dn::stackOf(doc, *o);
    const auto top = dn::evaluateStack(*s, doc.absoluteTolerance(), true).geometry;
    const auto& input = *top;
    dn::Modifier m = dn::defaultModifier(k, input, ON_Plane::World_xy);
    m.id = "m" + std::to_string(s->nextId++);
    std::string w;
    for (const auto& [n, v] : values)
        if (!dn::setParam(m, n, v, &doc, w)) {
            if (why) *why = w;
            return false;
        }
    s->layers.push_back(m);
    doc.beginUndo("add modifier");
    const bool ok = dn::applyStack(doc, id, s, why);
    if (ok) doc.endUndo();
    else doc.cancelUndo();
    return ok;
}

bool setLayer(dn::Document& doc, dn::ObjectId id, int layer, std::vector<std::pair<std::string, std::string>> values, std::string* why = nullptr)
{
    auto s = dn::editedCopy(*doc.find(id)->modifiers, size_t(layer));
    std::string w;
    for (const auto& [n, v] : values)
        if (!dn::setParam(s->layers[size_t(layer)], n, v, &doc, w)) return false;
    doc.beginUndo("set modifier");
    const bool ok = dn::applyStack(doc, id, s, why);
    if (ok) doc.endUndo();
    else doc.cancelUndo();
    return ok;
}

// The base edited as a user does it: Edit base on, the shown base made taller (no transform given: an edit), off; one
// undo step.
void editBaseTaller(dn::Document& doc, dn::ObjectId id, double factor)
{
    doc.beginUndo("edit base");
    dn::setEditingBase(doc, id, true);
    const ON_BoundingBox bb = doc.find(id)->geometry->BoundingBox();
    ON_Xform up = ON_Xform::IdentityTransformation;
    up.m_xform[2][2] = factor;
    up.m_xform[2][3] = bb.m_min.z * (1 - factor);  // stretched up from its foot
    doc.replace(id, *moved(*doc.find(id)->geometry, up));
    dn::setEditingBase(doc, id, false);
    doc.endUndo();
}

double height(const ON_Geometry& g)
{
    const ON_BoundingBox bb = g.BoundingBox();
    return bb.m_max.z - bb.m_min.z;
}

// The stack worked out from nothing (no cache) gives the object's geometry: the result is not stale.
bool fresh(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    auto st = dn::editedCopy(*o->modifiers, 0);
    st->placedCache = {};
    const dn::StackResult r = dn::evaluateStack(*st, doc.absoluteTolerance(), true);
    return r.geometry && cvDiff(*r.geometry, *o->geometry) < 1e-7;
}

std::string tmpFile(const char* name) { return (std::filesystem::temp_directory_path() / name).string(); }

// An original (a 2 x 2 x 10 box twisted and tapered: two layers) and three reference copies made by Copy Reference=Yes at
// x = 10, 20, 30, each given its own third layer (a bend of 20, 40, 60 degrees).
struct Four {
    Session s;
    dn::ObjectId orig = 0;
    std::vector<dn::ObjectId> copies;
    Four()
    {
        orig = s.box(0, 0, 2, 2, 10);
        CHECK(addLayer(s.doc, orig, dn::ModKind::Twist, {{"Start", "1,1,0"}, {"End", "1,1,10"}, {"Degrees", "90"}}));
        CHECK(addLayer(s.doc, orig, dn::ModKind::Taper, {{"Start", "1,1,0"}, {"End", "1,1,10"}, {"Factor", "0.5"}}));
        s.select({orig});
        s.type({"Copy", "Reference=Yes", "0,0,0", "10,0,0", "20,0,0", "30,0,0", "Enter"});
        for (const auto& o : s.doc.objects())
            if (o.id != orig) copies.push_back(o.id);
        CHECK(copies.size() == 3);
        for (size_t i = 0; i < copies.size(); ++i) {
            const dn::ObjectId c = copies[i];
            const double x = 10.0 * double(i + 1) + 1;
            CHECK(addLayer(s.doc, c, dn::ModKind::Bend,
                           {{"Start", std::to_string(x) + ",1,0"}, {"End", std::to_string(x) + ",1,10"}, {"Degrees", std::to_string(20 * (i + 1))},
                            {"Direction", "1,0,0"}}));
        }
    }
};

}  // namespace

// ---- the checks of the card ----------------------------------------------------------------------------------------------

TEST(modifiers_62b_1_three_copies_follow_the_base_each_keeps_its_layer_3)
{
    Four f;
    dn::Document& doc = f.s.doc;
    const dn::Object* o = f.s.obj(f.orig);
    CHECK(o->modifiers && !o->modifiers->shareKey.empty() && o->modifiers->shared == 2);
    for (dn::ObjectId c : f.copies) {
        const dn::Object* x = f.s.obj(c);
        CHECK(x->modifiers && x->modifiers->shareKey == o->modifiers->shareKey);
        CHECK(x->modifiers->shared == 2 && x->modifiers->layers.size() == 3);
        CHECK(x->modifiers->base == o->modifiers->base);  // one base, shared by pointer
        CHECK(fresh(doc, c));
    }
    // The copies' first two layers are the original's, moved: a copy's result before its own bend = the original moved.
    {
        auto st = dn::editedCopy(*f.s.obj(f.copies[0])->modifiers, 2);
        st->layers[2].enabled = false;
        const dn::StackResult r = dn::evaluateStack(*st, doc.absoluteTolerance(), true);
        CHECK(r.geometry && cvDiff(*r.geometry, *moved(f.s.geo(f.orig), ON_Xform::TranslationTransformation(10, 0, 0))) < 1e-9);
    }
    // MCP: get_object and modifiers op=list say what is shared.
    const std::string info = dn::modifiersInfo(*o, &doc).json();
    const std::string want = "shares base and first 2 layers with objects " + std::to_string(f.copies[0]) + ", " + std::to_string(f.copies[1]) +
                             ", " + std::to_string(f.copies[2]);
    CHECK(info.find(want) != std::string::npos);
    CHECK(dn::sharingText(doc, *o) == want);
    const std::string ci = dn::modifiersInfo(*f.s.obj(f.copies[1]), &doc).json();
    CHECK(ci.find("\"shared_layers\":2") != std::string::npos);
    // Layers 0 and 1 marked shared, the copy's own bend (m3) not.
    CHECK(ci.find("\"id\":\"m1\",\"index\":0,\"type\":\"Twist\",\"on\":true,\"shared\":true") != std::string::npos);
    CHECK(ci.find("\"id\":\"m3\",\"index\":2,\"type\":\"Bend\",\"on\":true,\"params\"") != std::string::npos);
    {
        dn::Info details = dn::Info::mapOf();
        dn::addDesignDetails(doc, *f.s.obj(f.copies[1]), details);
        CHECK(details.json().find("shares base and first 2 layers with objects") != std::string::npos);
    }

    // The original's base edited (twice as tall): every copy follows, each keeping its own bend.
    std::vector<std::shared_ptr<const ON_Geometry>> before;
    for (dn::ObjectId c : f.copies) before.push_back(f.s.obj(c)->geometry);
    const double h0 = height(f.s.geo(f.copies[0]));
    editBaseTaller(doc, f.orig, 2);
    CHECK(std::abs(f.s.obj(f.orig)->modifiers->base->BoundingBox().m_max.z - 20) < 1e-9);
    for (size_t i = 0; i < f.copies.size(); ++i) {
        const dn::Object* x = f.s.obj(f.copies[i]);
        CHECK(x->geometry != before[i]);
        CHECK(x->modifiers->base == f.s.obj(f.orig)->modifiers->base);
        CHECK(x->modifiers->layers.size() == 3 && x->modifiers->layers[2].id == "m3");
        CHECK(std::abs(x->modifiers->layers[2].number("Degrees") - 20.0 * double(i + 1)) < 1e-9);  // its own layer 3 kept
        CHECK(fresh(doc, f.copies[i]));
        CHECK(x->geometry->BoundingBox().m_min.x > 10.0 * double(i + 1) - 6);  // still in its own place
    }
    CHECK(height(f.s.geo(f.copies[0])) > h0 * 1.3);
    // The three copies differ (their own bends), though they share the rest.
    CHECK(cvDiff(f.s.geo(f.copies[0]), *moved(f.s.geo(f.copies[1]), ON_Xform::TranslationTransformation(-10, 0, 0))) > 1e-3);

    // A shared layer changed on a copy: the original and the other copies follow.
    const auto origBefore = f.s.obj(f.orig)->geometry;
    CHECK(setLayer(doc, f.copies[2], 0, {{"Degrees", "45"}}));
    CHECK(f.s.obj(f.orig)->geometry != origBefore);
    for (dn::ObjectId id : {f.orig, f.copies[0], f.copies[1]}) CHECK(std::abs(f.s.obj(id)->modifiers->layers[0].number("Degrees") - 45) < 1e-12);
    CHECK(fresh(doc, f.orig) && fresh(doc, f.copies[0]));

    // A layer of its own cannot go among the shared ones (it would be one copy's in the middle of what all share).
    {
        auto st = dn::editedCopy(*f.s.obj(f.copies[0])->modifiers, 0);
        std::rotate(st->layers.begin(), st->layers.begin() + 2, st->layers.end());  // m3 first
        std::string why;
        doc.beginUndo("move");
        CHECK(!dn::applyStack(doc, f.copies[0], st, &why));
        doc.cancelUndo();
        CHECK(why.find("cannot go among the layers") != std::string::npos);
        CHECK(f.s.obj(f.copies[0])->modifiers->layers[0].id == "m1");
    }
    // A shared layer taken off (the taper, on the original): taken off every copy; each keeps its bend.
    {
        auto st = dn::editedCopy(*f.s.obj(f.orig)->modifiers, 1);
        st->layers.erase(st->layers.begin() + 1);
        doc.beginUndo("remove");
        CHECK(dn::applyStack(doc, f.orig, st));
        doc.endUndo();
        for (dn::ObjectId c : f.copies) {
            const dn::Object* x = f.s.obj(c);
            CHECK(x->modifiers->shared == 1 && x->modifiers->layers.size() == 2);
            CHECK(x->modifiers->layers[0].id == "m1" && x->modifiers->layers[1].id == "m3");
            CHECK(fresh(doc, c));
        }
        CHECK(dn::sharingText(doc, *f.s.obj(f.orig)).find("shares base and first layer with objects") == 0);
    }
    // A layer added on the original goes after the shared ones: its own.
    CHECK(addLayer(doc, f.orig, dn::ModKind::Smooth, {}));
    CHECK(f.s.obj(f.orig)->modifiers->shared == 1 && f.s.obj(f.copies[0])->modifiers->layers.size() == 2);
}

TEST(modifiers_62b_2_make_unique_stops_following)
{
    Four f;
    dn::Document& doc = f.s.doc;
    const dn::ObjectId a = f.copies[0];
    const auto shapeBefore = f.s.obj(a)->geometry;
    f.s.select({a});
    f.s.type({"MakeUnique"});
    CHECK(f.s.saidText("1 object made unique"));
    const dn::Object* x = f.s.obj(a);
    CHECK(x->modifiers && x->modifiers->shareKey.empty() && x->modifiers->layers.size() == 3);
    CHECK(x->modifiers->placement.IsIdentity() && x->modifiers->shared == 0);  // a move: folded into the base
    CHECK(cvDiff(*x->geometry, *shapeBefore) < 1e-9);  // its shape stays
    CHECK(fresh(doc, a));
    CHECK(std::abs(x->modifiers->base->BoundingBox().m_min.x - 10) < 1e-9);  // its base now where it is
    CHECK(dn::sharersOf(doc, a).empty());
    CHECK(dn::sharersOf(doc, f.orig).size() == 2);
    // The original's base edited: the other two follow, the unique one does not.
    const auto other = f.s.obj(f.copies[1])->geometry;
    editBaseTaller(doc, f.orig, 1.5);
    CHECK(f.s.obj(a)->geometry == x->geometry && cvDiff(f.s.geo(a), *shapeBefore) < 1e-9);
    CHECK(f.s.obj(f.copies[1])->geometry != other);
    // Undo brings the sharing back.
    CHECK(doc.undo());  // the base edit
    CHECK(doc.undo());  // MakeUnique
    CHECK(f.s.obj(a)->modifiers->shareKey == f.s.obj(f.orig)->modifiers->shareKey);

    // A copy placed by a non-uniform scale (stretched along x): MakeUnique keeps the placement so the shape stays.
    std::string why;
    ON_Xform stretch = ON_Xform::DiagonalTransformation(2, 1, 1);
    stretch = ON_Xform::TranslationTransformation(0, 20, 0) * stretch;
    doc.beginUndo("reference copy");
    const dn::ObjectId s2 = dn::addReferenceCopy(doc, f.orig, stretch, &why);
    doc.endUndo();
    CHECK(s2 != 0);
    CHECK(fresh(doc, s2));
    const auto stretched = f.s.obj(s2)->geometry;
    CHECK(cvDiff(*stretched, *moved(f.s.geo(f.orig), stretch)) < 1e-7);  // the original's result, placed
    doc.beginUndo("unique");
    CHECK(dn::makeUnique(doc, s2, &why));
    doc.endUndo();
    CHECK(f.s.obj(s2)->modifiers->shareKey.empty() && !f.s.obj(s2)->modifiers->placement.IsIdentity());
    CHECK(cvDiff(f.s.geo(s2), *stretched) < 1e-9 && fresh(doc, s2));
    editBaseTaller(doc, f.orig, 1.5);
    CHECK(cvDiff(f.s.geo(s2), *stretched) < 1e-9);
    // A move of it moves its placement (its base stays).
    const auto base = f.s.obj(s2)->modifiers->base;
    const ON_Xform mv = ON_Xform::TranslationTransformation(0, 5, 0);
    doc.beginUndo("move");
    doc.replace(s2, *moved(f.s.geo(s2), mv), &mv);
    doc.endUndo();
    CHECK(f.s.obj(s2)->modifiers && f.s.obj(s2)->modifiers->base == base && fresh(doc, s2));
    // MakeUnique on a plain object says so.
    f.s.said.clear();
    const dn::ObjectId plain = f.s.box(50, 0, 51, 1, 1);
    f.s.select({plain});
    f.s.type({"MakeUnique"});
    CHECK(f.s.saidText("No reference copy selected"));
}

TEST(modifiers_62b_3_save_and_reload_keep_the_sharing)
{
    dn::initOpenNurbs();
    Four f;
    // One copy turned a quarter (its placement no mere move).
    const dn::ObjectId turned = f.copies[2];
    ON_Xform rot;
    rot.Rotation(ON_PI / 2, ON_3dVector::ZAxis, ON_3dPoint(31, 1, 0));
    f.s.doc.beginUndo("rotate");
    f.s.doc.replace(turned, *moved(f.s.geo(turned), rot), &rot);
    f.s.doc.endUndo();
    CHECK(fresh(f.s.doc, turned));
    const std::string path = tmpFile("dn_62b_roundtrip.3dm");
    CHECK(dn::write3dm(f.s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    auto inBack = [&](dn::ObjectId id) -> const dn::Object* {
        for (const auto& x : back.objects())
            if (x.uuid == f.s.obj(id)->uuid) return &x;
        return nullptr;
    };
    const dn::Object* o = inBack(f.orig);
    CHECK(o && o->modifiers && !o->modifiers->shareKey.empty() && o->modifiers->shared == 2);
    CHECK(dn::sharersOf(back, o->id).size() == 3);
    for (dn::ObjectId c : f.copies) {
        const dn::Object* x = inBack(c);
        CHECK(x && x->modifiers && x->modifiers->shareKey == o->modifiers->shareKey && x->modifiers->shared == 2);
        CHECK(x->modifiers->layers.size() == 3 && x->modifiers->layers[2].kind == dn::ModKind::Bend);
        CHECK(cvDiff(*x->geometry, f.s.geo(c)) < 1e-9);  // the file keeps the result
        const dn::StackResult r = dn::evaluateStack(*dn::editedCopy(*x->modifiers, 0), back.absoluteTolerance(), true);
        CHECK(r.geometry && cvDiff(*r.geometry, f.s.geo(c)) < 1e-7);  // and the placement, worked out again
    }
    CHECK(dn::sharingText(back, *o).find("shares base and first 2 layers with objects") == 0);
    // After reading, the base edited on the original: the copies follow there too.
    const auto old = inBack(f.copies[0])->geometry;
    editBaseTaller(back, o->id, 2);
    const dn::Object* c0 = inBack(f.copies[0]);
    CHECK(c0->geometry != old && c0->modifiers->base == inBack(f.orig)->modifiers->base);
    CHECK(height(*c0->geometry) > height(*old) * 1.3);
    CHECK(fresh(back, c0->id) && fresh(back, inBack(turned)->id));
    std::filesystem::remove(path);
}

TEST(modifiers_62b_4_undo_and_redo_across_sharers)
{
    Four f;
    dn::Document& doc = f.s.doc;
    std::vector<std::shared_ptr<const ON_Geometry>> g0, g1;
    std::vector<dn::ObjectId> all = {f.orig};
    all.insert(all.end(), f.copies.begin(), f.copies.end());
    for (dn::ObjectId id : all) g0.push_back(f.s.obj(id)->geometry);
    editBaseTaller(doc, f.orig, 2);  // one undo step
    for (dn::ObjectId id : all) g1.push_back(f.s.obj(id)->geometry);
    for (size_t i = 0; i < all.size(); ++i) CHECK(g1[i] != g0[i]);
    CHECK(doc.undo());
    for (size_t i = 0; i < all.size(); ++i) {
        CHECK(f.s.obj(all[i])->geometry == g0[i]);
        CHECK(std::abs(f.s.obj(all[i])->modifiers->base->BoundingBox().m_max.z - 10) < 1e-9);
    }
    CHECK(doc.redo());
    for (size_t i = 0; i < all.size(); ++i) CHECK(f.s.obj(all[i])->geometry == g1[i]);
    // A shared layer's value: one step for all of them, undone together.
    CHECK(setLayer(doc, f.copies[1], 1, {{"Factor", "0.8"}}));
    for (dn::ObjectId id : all) CHECK(std::abs(f.s.obj(id)->modifiers->layers[1].number("Factor") - 0.8) < 1e-12);
    CHECK(doc.undo());
    for (size_t i = 0; i < all.size(); ++i) {
        CHECK(f.s.obj(all[i])->geometry == g1[i]);
        CHECK(std::abs(f.s.obj(all[i])->modifiers->layers[1].number("Factor") - 0.5) < 1e-12);
    }
    // Undo back to before the copies: the original alone again, sharing with none.
    while (doc.objects().size() > 1 && doc.undo()) {
    }
    CHECK(doc.objects().size() == 1 && f.s.obj(f.orig)->modifiers && f.s.obj(f.orig)->modifiers->shareKey.empty());
    while (doc.redo()) {
    }
    CHECK(doc.objects().size() == 4 && dn::sharersOf(doc, f.orig).size() == 3);
    for (size_t i = 0; i < all.size(); ++i) CHECK(fresh(doc, all[i]));
}

TEST(modifiers_62b_5_deleting_the_original_leaves_the_copies_working)
{
    Four f;
    dn::Document& doc = f.s.doc;
    f.s.select({f.orig});
    f.s.type({"Delete"});
    CHECK(!doc.find(f.orig) && doc.objects().size() == 3);
    for (dn::ObjectId c : f.copies) {
        CHECK(f.s.obj(c)->modifiers && f.s.obj(c)->modifiers->base);
        CHECK(fresh(doc, c));
        CHECK(dn::sharersOf(doc, c).size() == 2);
    }
    // The base edited on one copy: the other two follow; the shown base is where the copy is.
    const auto other = f.s.obj(f.copies[2])->geometry;
    doc.beginUndo("base on");
    CHECK(dn::setEditingBase(doc, f.copies[0], true));
    doc.endUndo();
    const ON_BoundingBox shown = f.s.geo(f.copies[0]).BoundingBox();
    CHECK(std::abs(shown.m_min.x - 10) < 1e-9 && std::abs(shown.m_max.z - 10) < 1e-9);
    editBaseTaller(doc, f.copies[0], 2);
    CHECK(f.s.obj(f.copies[2])->geometry != other && fresh(doc, f.copies[2]));
    CHECK(std::abs(f.s.obj(f.copies[2])->modifiers->base->BoundingBox().m_min.x) < 1e-9);  // the base stays in the shared frame
    CHECK(std::abs(f.s.obj(f.copies[2])->modifiers->base->BoundingBox().m_max.z - 20) < 1e-9);
    // Undo the delete: the original is back, in the group again (its base as it was at the delete: undone first).
    CHECK(doc.undo() && doc.undo() && doc.undo());
    CHECK(doc.find(f.orig) && dn::sharersOf(doc, f.orig).size() == 3);
}

TEST(modifiers_62b_6_plain_copy_carries_its_own_stack)
{
    Session s;
    const dn::ObjectId id = s.box(0, 0, 2, 2, 10);
    CHECK(addLayer(s.doc, id, dn::ModKind::Twist, {{"Start", "1,1,0"}, {"End", "1,1,10"}, {"Degrees", "90"}}));
    CHECK(addLayer(s.doc, id, dn::ModKind::Taper, {{"Start", "1,1,0"}, {"End", "1,1,10"}, {"Factor", "0.5"}}));
    s.select({id});
    s.type({"Copy", "0,0,0", "10,0,0", "Enter"});
    const dn::ObjectId c = s.last();
    CHECK(c != id);
    const dn::Object* x = s.obj(c);
    CHECK(x->modifiers && x->modifiers->layers.size() == 2 && x->modifiers->shareKey.empty() && !x->modifiers->placed());
    CHECK(!s.obj(id)->modifiers->placed());  // the original is no reference copy either
    CHECK(std::abs(x->modifiers->layers[0].param("Start")->point.x - 11) < 1e-9);  // its axis went with it
    CHECK(std::abs(x->modifiers->base->BoundingBox().m_min.x - 10) < 1e-9);
    CHECK(cvDiff(*x->geometry, *moved(s.geo(id), ON_Xform::TranslationTransformation(10, 0, 0))) < 1e-9);
    CHECK(fresh(s.doc, c));
    // Its own: the original's base edited, the copy stays.
    const auto copyShape = x->geometry;
    editBaseTaller(s.doc, id, 2);
    CHECK(s.obj(c)->geometry == copyShape);
    CHECK(setLayer(s.doc, c, 0, {{"Degrees", "30"}}));
    CHECK(std::abs(s.obj(id)->modifiers->layers[0].number("Degrees") - 90) < 1e-12);

    // A plain copy of a reference copy is on its own too; Rotate Copy=Yes and ArrayPolar carry it as well.
    s.select({id});
    s.type({"Copy", "Reference=Yes", "0,0,0", "0,10,0", "Enter"});
    const dn::ObjectId r = s.last();
    CHECK(s.obj(r)->modifiers->shareKey == s.obj(id)->modifiers->shareKey);
    s.select({r});
    s.type({"Copy", "0,0,0", "0,10,0", "Enter"});
    const dn::ObjectId rc = s.last();
    CHECK(s.obj(rc)->modifiers && s.obj(rc)->modifiers->shareKey.empty() && fresh(s.doc, rc));
    CHECK(cvDiff(s.geo(rc), *moved(s.geo(r), ON_Xform::TranslationTransformation(0, 10, 0))) < 1e-9);

    // The arrays: Reference=Yes shares, without it each copy has its own stack.
    const size_t n0 = s.doc.objects().size();
    s.select({id});
    s.type({"ArrayPolar", "0,-20,0", "4", "360", "Reference=Yes", "Enter"});
    CHECK(s.doc.objects().size() == n0 + 3);
    CHECK(dn::sharersOf(s.doc, id).size() == 4);  // the reference copy made above and three of the array
    for (size_t i = n0; i < s.doc.objects().size(); ++i) {
        const dn::Object& a = s.doc.objects()[i];
        CHECK(a.modifiers && a.modifiers->shareKey == s.obj(id)->modifiers->shareKey && fresh(s.doc, a.id));
    }
    // Turned copies follow a base edit turned: each one's height grows, and stays round the array's center.
    editBaseTaller(s.doc, id, 1.5);
    for (size_t i = n0; i < s.doc.objects().size(); ++i) {
        CHECK(height(*s.doc.objects()[i].geometry) > 14 && fresh(s.doc, s.doc.objects()[i].id));
        const ON_3dPoint mid = s.doc.objects()[i].geometry->BoundingBox().Center();
        CHECK(std::abs(ON_3dPoint(mid.x, mid.y, 0).DistanceTo(ON_3dPoint(0, -20, 0)) - ON_3dPoint(1, 1, 0).DistanceTo(ON_3dPoint(0, -20, 0))) < 1.5);
    }
    const size_t n1 = s.doc.objects().size();
    s.select({id});
    s.type({"Array", "2", "1", "1", "40", "Enter"});
    CHECK(s.doc.objects().size() == n1 + 1);
    const dn::Object& plainArr = s.doc.objects().back();
    CHECK(plainArr.modifiers && plainArr.modifiers->shareKey.empty() && plainArr.modifiers->layers.size() == 2 && fresh(s.doc, plainArr.id));
}

TEST(modifiers_62b_7_sel_references_and_a_plain_object_copied_by_reference)
{
    Session s;
    const dn::ObjectId a = s.box(0, 0, 1, 1, 1);
    const dn::ObjectId lone = s.box(5, 5, 6, 6, 1);
    // An object with no stack copied by reference: both get an empty stack that shares the base.
    s.select({a});
    s.type({"Copy", "Reference=Yes", "0,0,0", "3,0,0", "Enter"});
    const dn::ObjectId b = s.last();
    CHECK(s.obj(a)->modifiers && s.obj(b)->modifiers && s.obj(a)->modifiers->shareKey == s.obj(b)->modifiers->shareKey);
    CHECK(s.obj(a)->modifiers->layers.empty() && s.obj(b)->modifiers->base == s.obj(a)->modifiers->base);
    CHECK(dn::sharingText(s.doc, *s.obj(b)) == "shares base with object " + std::to_string(a));
    // Its own layer's values not given suit it where it is (the placed result), not the shared base at the original.
    CHECK(addLayer(s.doc, b, dn::ModKind::Bend, {}));
    CHECK(s.obj(b)->modifiers->layers[0].param("Start")->point.x > 2.5 && fresh(s.doc, b));
    CHECK(s.obj(b)->modifiers->shared == 0 && s.obj(a)->modifiers->layers.empty());
    s.select({b});
    s.type({"SelReferences"});
    CHECK(s.doc.selected().size() == 2);
    CHECK(s.saidText("2 objects share a base"));
    // The base edited on the copy: the original follows (its own place kept).
    editBaseTaller(s.doc, b, 3);
    CHECK(std::abs(height(s.geo(a)) - 3) < 1e-9 && std::abs(s.geo(a).BoundingBox().m_min.x) < 1e-9);
    s.select({lone});
    s.said.clear();
    s.type({"SelReferences"});
    CHECK(s.saidText("No reference copy selected"));
    // A copy that changes its result itself (not its base, not a transform) leaves the group: baked, the others stay.
    auto edited = std::unique_ptr<ON_Geometry>(ON_Geometry::Cast(s.geo(b).Duplicate()));
    const auto aShape = s.obj(a)->geometry;
    s.doc.beginUndo("edit result");
    s.doc.replace(b, *edited);
    s.doc.endUndo();
    CHECK(!s.obj(b)->modifiers && s.obj(a)->geometry == aShape);
    dn::takeBakedByEdit();
}
