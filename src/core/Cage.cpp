// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/Cage.h"

#include <algorithm>
#include <cmath>

#include "core/ClippingPlane.h"
#include "core/Deform.h"
#include "core/Document.h"

namespace dn {

namespace {

// DNURBS's application id for its user data.
const ON_UUID kDnurbsApp = ON_UuidFromString("6b0f2c71-3c55-4d7e-9a43-1e5d2b8c4a01");

// On a control object: its lasting id, which its captives name.
class ControlTag : public ON_UserData {
    ON_OBJECT_DECLARE(ControlTag);

public:
    ControlTag()
    {
        m_userdata_uuid = ControlTag::m_ControlTag_class_rtti.Uuid();
        m_application_uuid = kDnurbsApp;
        m_userdata_copycount = 1;
    }
    ControlTag(const ControlTag& o) : ON_UserData(o), m_id(o.m_id) {}
    ControlTag& operator=(const ControlTag& o)
    {
        if (this != &o) {
            ON_UserData::operator=(o);
            m_id = o.m_id;
        }
        return *this;
    }
    bool GetDescription(ON_wString& d) override
    {
        d = L"Sophicfire cage control";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
        const bool ok = a.WriteUuid(m_id);
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        const bool ok = major == 1 && a.ReadUuid(m_id);
        return a.EndRead3dmChunk() && ok;
    }
    bool Transform(const ON_Xform&) override { return true; }  // the id stays

    ON_UUID m_id = ON_nil_uuid;
};

// On a captive: its control's id, the captive as it was when caught, the control as it was then (a cage's volume or a
// curve) and whether points are added to follow closely.
class CaptiveData : public ON_UserData {
    ON_OBJECT_DECLARE(CaptiveData);

public:
    CaptiveData()
    {
        m_userdata_uuid = CaptiveData::m_CaptiveData_class_rtti.Uuid();
        m_application_uuid = kDnurbsApp;
        m_userdata_copycount = 1;
    }
    CaptiveData(const CaptiveData& o)
        : ON_UserData(o), m_control(o.m_control), m_original(o.m_original), m_cage(o.m_cage), m_curve(o.m_curve),
          m_preserve(o.m_preserve)
    {
    }
    CaptiveData& operator=(const CaptiveData& o)
    {
        if (this != &o) {
            ON_UserData::operator=(o);
            m_control = o.m_control;
            m_original = o.m_original;
            m_cage = o.m_cage;
            m_curve = o.m_curve;
            m_preserve = o.m_preserve;
        }
        return *this;
    }
    bool GetDescription(ON_wString& d) override
    {
        d = L"Sophicfire cage captive";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
        bool ok = a.WriteUuid(m_control) && a.WriteBool(m_preserve);
        // 0: none, 1: the cage's volume, 2: the curve
        const int kind = m_cage ? 1 : m_curve ? 2 : 0;
        ok = ok && a.WriteInt(kind);
        if (ok && kind == 1) ok = m_cage->Write(a);
        if (ok && kind == 2) ok = a.WriteObject(m_curve.get());
        ok = ok && a.WriteBool(bool(m_original));
        if (ok && m_original) ok = a.WriteObject(m_original.get());
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        bool ok = major == 1 && a.ReadUuid(m_control) && a.ReadBool(&m_preserve);
        int kind = 0;
        ok = ok && a.ReadInt(&kind);
        if (ok && kind == 1) {
            auto cage = std::make_shared<ON_NurbsCage>();
            ok = cage->Read(a);
            m_cage = cage;
        } else if (ok && kind == 2) {
            ON_Object* obj = nullptr;
            ok = a.ReadObject(&obj) == 1;
            if (auto* c = ON_NurbsCurve::Cast(obj)) m_curve.reset(c);
            else delete obj, ok = false;
        }
        bool hasOriginal = false;
        ok = ok && a.ReadBool(&hasOriginal);
        if (ok && hasOriginal) {
            ON_Object* obj = nullptr;
            ok = a.ReadObject(&obj) == 1;
            if (auto* g = ON_Geometry::Cast(obj)) m_original.reset(g);
            else delete obj, ok = false;
        }
        return a.EndRead3dmChunk() && ok;
    }
    bool Transform(const ON_Xform&) override { return true; }  // a captive moved by itself is caught again (afterReplace)

    ON_UUID m_control = ON_nil_uuid;
    std::shared_ptr<const ON_Geometry> m_original;
    std::shared_ptr<const ON_NurbsCage> m_cage;    // the cage when caught (a cage control)
    std::shared_ptr<const ON_NurbsCurve> m_curve;  // the curve when caught (a curve control)
    bool m_preserve = false;
};

ON_OBJECT_IMPLEMENT(ControlTag, ON_UserData, "0f6c7e52-8b1d-4a39-9d0c-3c2f5e7a9b11");
ON_OBJECT_IMPLEMENT(CaptiveData, ON_UserData, "4a2e9d13-6f70-4c58-b1e4-7d9a0c3b5e22");

const ControlTag* tagOf(const ON_Geometry& g) { return ControlTag::Cast(g.GetUserData(ControlTag::m_ControlTag_class_rtti.Uuid())); }
const CaptiveData* captiveOf(const ON_Geometry& g)
{
    return CaptiveData::Cast(g.GetUserData(CaptiveData::m_CaptiveData_class_rtti.Uuid()));
}

template <class T>
void dropUserData(ON_Geometry& g, const ON_UUID& id)
{
    if (ON_UserData* ud = g.GetUserData(id)) {
        g.DetachUserData(ud);
        delete ud;
    }
}
void dropTag(ON_Geometry& g) { dropUserData<ControlTag>(g, ControlTag::m_ControlTag_class_rtti.Uuid()); }
void dropCaptive(ON_Geometry& g) { dropUserData<CaptiveData>(g, CaptiveData::m_CaptiveData_class_rtti.Uuid()); }
void setTag(ON_Geometry& g, const ON_UUID& id)
{
    dropTag(g);
    auto* t = new ControlTag;
    t->m_id = id;
    if (!g.AttachUserData(t)) delete t;
}
void setCaptive(ON_Geometry& g, const CaptiveData& d)
{
    dropCaptive(g);
    auto* c = new CaptiveData(d);
    if (!g.AttachUserData(c)) delete c;
}

// A plain copy of a geometry without any user data (what a captive keeps of itself).
std::shared_ptr<const ON_Geometry> bare(const ON_Geometry& g)
{
    ON_Geometry* d = ON_Geometry::Cast(g.Duplicate());
    if (!d) return nullptr;
    d->PurgeUserData();
    return std::shared_ptr<const ON_Geometry>(d);
}

// Every update made by the captives following their control: their own replacing is not "changed by itself".
int g_following = 0;
bool g_releasing = false;

// The cage volume's parameter box.
void cageDomain(const ON_NurbsCage& c, ON_Interval d[3])
{
    for (int dir = 0; dir < 3; ++dir) d[dir] = ON_Interval(c.Knot(dir, c.Order(dir) - 2), c.Knot(dir, c.CVCount(dir) - 1));
}

// Where in the cage's parameters a world point is (the cage as given): Newton's steps from `guess`.
ON_3dPoint invertCage(const ON_NurbsCage& c, const ON_3dPoint& x, ON_3dPoint guess)
{
    ON_3dPoint u = guess;
    for (int it = 0; it < 30; ++it) {
        double v[12];
        if (!c.Evaluate(u.x, u.y, u.z, 1, 3, v)) break;
        const ON_3dVector r(x.x - v[0], x.y - v[1], x.z - v[2]);
        if (r.Length() < 1e-12 * (1 + ON_3dVector(x).Length())) break;
        // Columns: d/dr, d/ds, d/dt.
        const ON_3dVector a(v[3], v[4], v[5]), b(v[6], v[7], v[8]), cc(v[9], v[10], v[11]);
        const double det = a * ON_CrossProduct(b, cc);
        if (std::abs(det) < 1e-300) break;
        // Cramer's rule.
        const ON_3dVector d((r * ON_CrossProduct(b, cc)) / det, (a * ON_CrossProduct(r, cc)) / det, (a * ON_CrossProduct(b, r)) / det);
        u = u + d;
        if (d.Length() < 1e-14) break;
    }
    return u;
}

// The cage as a fresh box would be (its control points where its parameters put them, an affine map): then catching
// needs no Newton steps.
bool isBoxCage(const ON_MorphControl& m)
{
    const ON_NurbsCage& c = m.m_nurbs_cage;
    ON_Interval d[3];
    cageDomain(c, d);
    ON_Xform inv = m.m_nurbs_cage0;
    if (!inv.Invert()) return false;
    const double scale = c.BoundingBox().Diagonal().Length();
    for (int i = 0; i < c.CVCount(0); ++i)
        for (int j = 0; j < c.CVCount(1); ++j)
            for (int k = 0; k < c.CVCount(2); ++k) {
                ON_3dPoint p;
                c.GetCV(i, j, k, p);
                ON_3dPoint g(c.GrevilleAbcissa(0, i), c.GrevilleAbcissa(1, j), c.GrevilleAbcissa(2, k));
                if ((inv * g).DistanceTo(p) > 1e-9 * (1 + scale)) return false;
            }
    return true;
}

Morph cageMorph(const CaptiveData& d, const ON_NurbsCage& now, const ON_Xform& world0)
{
    // From the captive as caught to the cage's parameters there (the cage then: a box is the affine world0, otherwise
    // Newton's steps), and on through the cage now.
    std::shared_ptr<const ON_NurbsCage> then = d.m_cage;
    return [then, world0, &now](const ON_3dPoint& p) {
        ON_3dPoint u = world0 * p;
        if (then) u = invertCage(*then, p, u);
        return now.PointAt(u.x, u.y, u.z);
    };
}

double tolFor(const Document& doc, const CaptiveData& d) { return d.m_preserve ? doc.absoluteTolerance() : 0.0; }

std::unique_ptr<ON_Geometry> deformRaw(const CaptiveData& d, const ON_Geometry& control, double tol);

std::unique_ptr<ON_Geometry> deformWith(const CaptiveData& d, const ON_Geometry& control, double tol)
{
    auto g = deformRaw(d, control, tol);
    if (auto* m = ON_Mesh::Cast(g.get())) m->InvalidateBoundingBoxes();  // a mesh copied keeps the box it had
    if (g) g->ClearBoundingBox();
    return g;
}

std::unique_ptr<ON_Geometry> deformRaw(const CaptiveData& d, const ON_Geometry& control, double tol)
{
    if (!d.m_original) return nullptr;
    if (const auto* m = ON_MorphControl::Cast(&control)) {
        if (m->m_varient != 3) return nullptr;
        Deformed out = deform(*d.m_original, cageMorph(d, m->m_nurbs_cage, m->m_nurbs_cage0), tol);
        return std::move(out.geometry);
    }
    if (const auto* c = ON_Curve::Cast(&control)) {
        if (!d.m_curve) return nullptr;
        CurveFlow flow(*d.m_curve, false, *c, false, true, ON_xy_plane);
        if (!flow.ok()) return nullptr;
        Deformed out = deform(*d.m_original, flow.morph(), tol);
        return std::move(out.geometry);
    }
    return nullptr;
}

const Object* controlNamed(const Document& doc, const ON_UUID& id)
{
    if (id == ON_nil_uuid) return nullptr;
    for (const Object& o : doc.objects())
        if (o.geometry)
            if (const ControlTag* t = tagOf(*o.geometry); t && t->m_id == id) return &o;
    return nullptr;
}

bool catchable(const ON_Geometry& g)
{
    if (isCage(g) || isClippingPlane(g)) return false;
    return ON_Curve::Cast(&g) || ON_Brep::Cast(&g) || ON_Mesh::Cast(&g) || ON_Point::Cast(&g) || ON_SubD::Cast(&g);
}

// The captive data for `g` caught on `control` as it is now.
std::optional<CaptiveData> caughtData(const ON_Geometry& g, const ON_Geometry& control, const ON_UUID& id, bool preserve)
{
    CaptiveData d;
    d.m_control = id;
    d.m_preserve = preserve;
    d.m_original = bare(g);
    if (!d.m_original) return std::nullopt;
    if (const auto* m = ON_MorphControl::Cast(&control)) {
        if (m->m_varient != 3) return std::nullopt;
        if (!isBoxCage(*m)) d.m_cage = std::make_shared<ON_NurbsCage>(m->m_nurbs_cage);
    } else if (const auto* c = ON_Curve::Cast(&control)) {
        auto n = std::make_shared<ON_NurbsCurve>();
        if (!c->GetNurbForm(*n)) return std::nullopt;
        d.m_curve = n;
    } else {
        return std::nullopt;
    }
    return d;
}

}  // namespace

bool isCatchable(const ON_Geometry& g) { return catchable(g); }

bool isCage(const ON_Geometry& g)
{
    const auto* m = ON_MorphControl::Cast(&g);
    return m && m->m_varient == 3;
}

ON_UUID controlIdOf(const ON_Geometry& g)
{
    const ControlTag* t = tagOf(g);
    return t ? t->m_id : ON_nil_uuid;
}

bool isControlObject(const Object& o) { return o.geometry && (isCage(*o.geometry) || tagOf(*o.geometry)); }

bool isCaptive(const Document& doc, const Object& o)
{
    if (!o.geometry) return false;
    const CaptiveData* d = captiveOf(*o.geometry);
    return d && controlNamed(doc, d->m_control);
}

std::unique_ptr<ON_MorphControl> makeCage(const ON_BoundingBox& box0, const ON_Plane& frame, const CageOptions& o)
{
    if (!box0.IsValid()) return nullptr;
    ON_BoundingBox box = box0;
    // A flat (or straight) box gets some thickness: a tenth of its size, at least one unit.
    const double size = std::max(box.Diagonal().Length(), 1e-6);
    for (int dir = 0; dir < 3; ++dir)
        if (box.m_max[dir] - box.m_min[dir] < 1e-6 * size) {
            const double pad = std::max(0.05 * size, 0.5);
            box.m_min[dir] -= pad, box.m_max[dir] += pad;
        }
    int count[3], order[3];
    for (int dir = 0; dir < 3; ++dir) {
        count[dir] = std::clamp(o.points[dir], 2, 64);
        order[dir] = std::clamp(o.degree[dir], 1, count[dir] - 1) + 1;
    }
    auto m = std::make_unique<ON_MorphControl>();
    m->m_varient = 3;
    ON_NurbsCage& c = m->m_nurbs_cage;
    if (!c.Create(3, false, order[0], order[1], order[2], count[0], count[1], count[2])) return nullptr;
    for (int dir = 0; dir < 3; ++dir) {
        // Clamped and even over 0..1.
        const int spans = count[dir] - order[dir] + 1;
        const int kc = order[dir] + count[dir] - 2;
        for (int k = 0; k < kc; ++k) {
            const int i = std::clamp(k - (order[dir] - 2), 0, spans);
            c.SetKnot(dir, k, double(i) / spans);
        }
    }
    // Each control point where its parameters put it in the box (Greville abscissae): the cage maps the box onto itself.
    auto world = [&](double r, double s, double t) {
        return frame.PointAt(box.m_min.x + r * (box.m_max.x - box.m_min.x), box.m_min.y + s * (box.m_max.y - box.m_min.y),
                             0) +
               frame.zaxis * (box.m_min.z + t * (box.m_max.z - box.m_min.z));
    };
    for (int i = 0; i < count[0]; ++i)
        for (int j = 0; j < count[1]; ++j)
            for (int k = 0; k < count[2]; ++k)
                c.SetCV(i, j, k, world(c.GrevilleAbcissa(0, i), c.GrevilleAbcissa(1, j), c.GrevilleAbcissa(2, k)));
    // World to the cage's parameters.
    ON_Xform w = ON_Xform::ZeroTransformation;
    const ON_3dVector ax[3] = {frame.xaxis, frame.yaxis, frame.zaxis};
    for (int r = 0; r < 3; ++r) {
        const double len = box.m_max[r] - box.m_min[r];
        for (int k = 0; k < 3; ++k) w.m_xform[r][k] = ax[r][k] / len;
        w.m_xform[r][3] = (-(ON_3dVector(frame.origin) * ax[r]) - box.m_min[r]) / len;
    }
    w.m_xform[3][3] = 1;
    m->m_nurbs_cage0 = w;
    setTag(*m, ON_CreateId());
    return m;
}

ON_BoundingBox boxIn(const Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& frame)
{
    ON_BoundingBox box;
    ON_Xform toFrame;
    toFrame.ChangeBasis(ON_Plane::World_xy, frame);
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id); o && o->geometry) o->geometry->GetTightBoundingBox(box, box.IsValid(), &toFrame);
    return box;
}

int catchOnControl(Document& doc, ObjectId control, const std::vector<ObjectId>& captives, bool preserve, std::string* why)
{
    const Object* c = doc.find(control);
    if (!c || !c->geometry || !(isCage(*c->geometry) || ON_Curve::Cast(c->geometry.get()))) {
        if (why) *why = "The control object must be a cage or a curve.";
        return 0;
    }
    ON_UUID id = controlIdOf(*c->geometry);
    if (id == ON_nil_uuid) {
        // A curve becoming a control: its lasting id.
        ON_Geometry* g = ON_Geometry::Cast(c->geometry->Duplicate());
        if (!g) return 0;
        id = ON_CreateId();
        setTag(*g, id);
        ++g_following;
        doc.replace(control, *g);
        --g_following;
        delete g;
        c = doc.find(control);
    }
    int caught = 0, skipped = 0;
    for (ObjectId cid : captives) {
        if (cid == control) continue;
        const Object* o = doc.find(cid);
        if (!o || !o->geometry || !catchable(*o->geometry)) {
            ++skipped;
            continue;
        }
        auto d = caughtData(*o->geometry, *c->geometry, id, preserve);
        if (!d) {
            ++skipped;
            continue;
        }
        // With Preserve the captive is remade at once with its points added (the same shape).
        std::unique_ptr<ON_Geometry> g;
        if (preserve) g = deformWith(*d, *c->geometry, doc.absoluteTolerance());
        if (!g) g.reset(ON_Geometry::Cast(o->geometry->Duplicate()));
        if (!g) continue;
        setCaptive(*g, *d);
        ++g_following;
        if (doc.replace(cid, *g)) ++caught;
        --g_following;
    }
    if (why && skipped) *why = std::to_string(skipped) + (skipped == 1 ? " object" : " objects") + " could not be caught.";
    return caught;
}

int release(Document& doc, const std::vector<ObjectId>& captives)
{
    int n = 0;
    std::vector<ON_UUID> controls;
    for (ObjectId id : captives) {
        const Object* o = doc.find(id);
        const CaptiveData* d = o && o->geometry ? captiveOf(*o->geometry) : nullptr;
        if (!d) continue;
        controls.push_back(d->m_control);
        ON_Geometry* g = ON_Geometry::Cast(o->geometry->Duplicate());
        if (!g) continue;
        dropCaptive(*g);
        g_releasing = true;
        if (doc.replace(id, *g)) ++n;
        g_releasing = false;
        delete g;
    }
    // A curve left with no captives is a plain curve again.
    for (const ON_UUID& cid : controls) {
        const Object* c = controlNamed(doc, cid);
        if (!c || isCage(*c->geometry)) continue;
        bool any = false;
        for (const Object& o : doc.objects())
            if (const CaptiveData* d = o.geometry ? captiveOf(*o.geometry) : nullptr; d && d->m_control == cid) any = true;
        if (any) continue;
        ON_Geometry* g = ON_Geometry::Cast(c->geometry->Duplicate());
        if (!g) continue;
        dropTag(*g);
        g_releasing = true;
        doc.replace(c->id, *g);
        g_releasing = false;
        delete g;
    }
    return n;
}

std::vector<ObjectId> captivesOf(const Document& doc, const std::vector<ObjectId>& controls)
{
    std::vector<ON_UUID> ids;
    for (ObjectId id : controls)
        if (const Object* o = doc.find(id); o && o->geometry)
            if (const ControlTag* t = tagOf(*o->geometry)) ids.push_back(t->m_id);
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects()) {
        const CaptiveData* d = o.geometry ? captiveOf(*o.geometry) : nullptr;
        if (d && std::find(ids.begin(), ids.end(), d->m_control) != ids.end() && doc.isSelectable(o)) out.push_back(o.id);
    }
    return out;
}

std::vector<ObjectId> extractOriginals(Document& doc, const std::vector<ObjectId>& captives)
{
    std::vector<ObjectId> out;
    for (ObjectId id : captives) {
        const Object* o = doc.find(id);
        const CaptiveData* d = o && o->geometry ? captiveOf(*o->geometry) : nullptr;
        if (!d || !d->m_original) continue;
        const int layer = o->layer, linetype = o->linetype;
        const std::string name = o->name;
        const ON_Color colour = o->color;
        if (const ObjectId made = doc.add(*d->m_original, layer)) {
            doc.copyAttributes(made, linetype, name, colour);
            out.push_back(made);
        }
    }
    return out;
}

std::unique_ptr<ON_Geometry> deformedCaptive(const ON_Geometry& captive, const ON_UUID& controlId, const ON_Geometry& control)
{
    const CaptiveData* d = captiveOf(captive);
    if (!d || d->m_control != controlId) return nullptr;
    return deformWith(*d, control, 0.0);
}

std::vector<std::pair<ObjectId, std::shared_ptr<const ON_Geometry>>> captivesFollowing(const Document& doc, ObjectId control,
                                                                                       const ON_Geometry& changed)
{
    std::vector<std::pair<ObjectId, std::shared_ptr<const ON_Geometry>>> out;
    const Object* c = doc.find(control);
    if (!c || !c->geometry) return out;
    const ON_UUID id = controlIdOf(*c->geometry);
    if (id == ON_nil_uuid) return out;
    for (const Object& o : doc.objects()) {
        if (!o.geometry || !doc.isVisible(o)) continue;
        if (auto g = deformedCaptive(*o.geometry, id, changed)) out.push_back({o.id, std::shared_ptr<const ON_Geometry>(std::move(g))});
    }
    return out;
}

std::vector<ObjectId> withCaptives(const Document& doc, const std::vector<ObjectId>& ids)
{
    std::vector<ObjectId> out = ids;
    for (ObjectId id : captivesOf(doc, ids))
        if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    return out;
}

std::vector<ObjectId> withoutCaptivesOfMoved(const Document& doc, const std::vector<ObjectId>& ids)
{
    std::vector<ObjectId> out;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        const CaptiveData* d = o && o->geometry ? captiveOf(*o->geometry) : nullptr;
        const Object* c = d ? controlNamed(doc, d->m_control) : nullptr;
        if (c && std::find(ids.begin(), ids.end(), c->id) != ids.end()) continue;
        out.push_back(id);
    }
    return out;
}

void cageBeforeStore(const Document& doc, const ON_Geometry* old, ON_Geometry& incoming)
{
    if (!old) {
        // A copy of a control (Copy, Paste, a file with two of the same): its own id, so the two do not share captives.
        if (const ControlTag* t = tagOf(incoming); t && controlNamed(doc, t->m_id)) setTag(incoming, ON_CreateId());
        return;
    }
    if (g_releasing) return;
    // Remade by a command that builds it anew: keep what it was.
    if (const ControlTag* t = tagOf(*old); t && !tagOf(incoming) && (ON_Curve::Cast(&incoming) || isCage(incoming)))
        setTag(incoming, t->m_id);
    if (const CaptiveData* d = captiveOf(*old); d && !captiveOf(incoming) && catchable(incoming)) setCaptive(incoming, *d);
}

void cageAfterReplace(Document& doc, ObjectId id)
{
    if (g_releasing) return;
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return;
    if (const ControlTag* t = tagOf(*o->geometry)) {
        // The control changed: its captives follow.
        const ON_UUID cid = t->m_id;
        const std::shared_ptr<const ON_Geometry> control = o->geometry;
        std::vector<ObjectId> ids;
        for (const Object& c : doc.objects())
            if (const CaptiveData* d = c.geometry ? captiveOf(*c.geometry) : nullptr; d && d->m_control == cid) ids.push_back(c.id);
        for (ObjectId cap : ids) {
            const Object* c = doc.find(cap);
            const CaptiveData* d = captiveOf(*c->geometry);
            auto g = deformWith(*d, *control, tolFor(doc, *d));
            if (!g) continue;
            setCaptive(*g, *d);
            ++g_following;
            doc.replace(cap, *g);
            --g_following;
        }
        return;
    }
    if (g_following) return;
    if (const CaptiveData* d = captiveOf(*o->geometry)) {
        // Changed by itself (moved, edited): caught again as it now is, on the control as it now is.
        const Object* c = controlNamed(doc, d->m_control);
        if (!c) return;
        auto again = caughtData(*o->geometry, *c->geometry, d->m_control, d->m_preserve);
        if (!again) return;
        ON_Geometry* g = ON_Geometry::Cast(o->geometry->Duplicate());
        if (!g) return;
        setCaptive(*g, *again);
        ++g_following;
        doc.replace(id, *g);
        --g_following;
        delete g;
    }
}

std::vector<std::vector<ON_3dPoint>> cageLines(const ON_MorphControl& m)
{
    std::vector<std::vector<ON_3dPoint>> out;
    if (m.m_varient != 3) return out;
    const ON_NurbsCage& c = m.m_nurbs_cage;
    ON_Interval d[3];
    cageDomain(c, d);
    constexpr int kSteps = 24;
    for (int dir = 0; dir < 3; ++dir) {
        const int a = (dir + 1) % 3, b = (dir + 2) % 3;
        for (int ea = 0; ea < 2; ++ea)
            for (int eb = 0; eb < 2; ++eb) {
                std::vector<ON_3dPoint> line;
                for (int i = 0; i <= kSteps; ++i) {
                    double u[3];
                    u[dir] = d[dir].ParameterAt(double(i) / kSteps);
                    u[a] = d[a][ea];
                    u[b] = d[b][eb];
                    line.push_back(c.PointAt(u[0], u[1], u[2]));
                }
                out.push_back(std::move(line));
            }
    }
    return out;
}

std::vector<std::unique_ptr<ON_Curve>> cageEdgeCurves(const ON_MorphControl& m)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    const auto lines = cageLines(m);  // in the same order as below
    if (lines.empty()) return out;
    const ON_NurbsCage& c = m.m_nurbs_cage;
    const double tiny = 1e-9 * (1 + c.BoundingBox().Diagonal().Length());
    for (int dir = 0; dir < 3; ++dir) {
        const int a = (dir + 1) % 3, b = (dir + 2) % 3;
        for (int ea = 0; ea < 2; ++ea)
            for (int eb = 0; eb < 2; ++eb) {
                const std::vector<ON_3dPoint>& line = lines[out.size()];
                // The control points of the volume along the edge are the edge's own (its knots are clamped).
                auto nc = std::make_unique<ON_NurbsCurve>(3, c.m_is_rat != 0, c.Order(dir), c.CVCount(dir));
                ON_Polyline through;
                for (int i = 0; i < c.CVCount(dir); ++i) {
                    int at[3];
                    at[dir] = i, at[a] = ea ? c.CVCount(a) - 1 : 0, at[b] = eb ? c.CVCount(b) - 1 : 0;
                    ON_4dPoint h;
                    c.GetCV(at[0], at[1], at[2], h);
                    nc->SetCV(i, h);
                    through.Append(ON_3dPoint(h));
                }
                for (int k = 0; k < nc->KnotCount(); ++k) nc->SetKnot(k, c.Knot(dir, k));
                const bool same = nc->IsValid() && nc->PointAtStart().DistanceTo(line.front()) <= tiny &&
                                  nc->PointAtEnd().DistanceTo(line.back()) <= tiny &&
                                  nc->PointAt(nc->Domain().Mid()).DistanceTo(line[line.size() / 2]) <= tiny;
                if (same && nc->IsLinear(tiny)) out.push_back(std::make_unique<ON_LineCurve>(line.front(), line.back()));
                else if (same && nc->Order() == 2) out.push_back(std::make_unique<ON_PolylineCurve>(through));
                else if (same) out.push_back(std::move(nc));
                else {  // a cage from elsewhere, not clamped: as it is drawn
                    ON_Polyline pl;
                    for (const ON_3dPoint& p : line) pl.Append(p);
                    out.push_back(std::make_unique<ON_PolylineCurve>(pl));
                }
            }
    }
    return out;
}

}  // namespace dn
