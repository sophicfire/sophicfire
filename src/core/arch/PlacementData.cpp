// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50B: what a placed component and a host with openings carry, as DNURBS's own user data on their geometry (the
// 3dm file saves it, undo keeps it, Copy copies it, Move moves it). core/arch/Placement.h.
#include <cmath>
#include <cstdio>

#include "core/arch/PlacementModel.h"

namespace dn::place::detail {

namespace {

// DNURBS's application id for its user data (the same as construction history's and 35A's).
const ON_UUID kDnurbsApp = ON_UuidFromString("6b0f2c71-3c55-4d7e-9a43-1e5d2b8c4a01");

json::Value pt(const ON_3dPoint& p)
{
    json::Value a = json::Value::array();
    for (double v : {p.x, p.y, p.z}) a.push(json::Value::number(v));
    return a;
}
ON_3dPoint ptOf(const json::Value* v, const ON_3dPoint& fallback = ON_3dPoint::UnsetPoint)
{
    if (!v || !v->isArray() || v->items.size() != 3) return fallback;
    return ON_3dPoint(v->items[0].n, v->items[1].n, v->items[2].n);
}

class PlacedData : public ON_UserData {
    ON_OBJECT_DECLARE(PlacedData);

public:
    PlacedData()
    {
        m_userdata_uuid = PlacedData::m_PlacedData_class_rtti.Uuid();
        m_application_uuid = kDnurbsApp;
        m_userdata_copycount = 1;
    }
    PlacedData(const PlacedData& o) : ON_UserData(o), m_i(o.m_i) {}
    PlacedData& operator=(const PlacedData& o)
    {
        if (this != &o) ON_UserData::operator=(o), m_i = o.m_i;
        return *this;
    }
    bool GetDescription(ON_wString& d) override
    {
        d = L"Sophicfire placed component";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
        const std::string s = json::write(toJson(m_i));
        const bool ok = a.WriteString(ON_String(s.c_str()));
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        ON_String s;
        const bool ok = major == 1 && a.ReadString(s);
        if (ok)
            if (auto v = json::parse(s.Array() ? s.Array() : "{}"); v && v->isObject()) m_i = instanceFromJson(*v);
        return a.EndRead3dmChunk() && ok;
    }
    // Moved, turned, mirrored or copied with its object: where it is now is read back as its placement (refused, and
    // put back, when it does not fit there).
    bool Transform(const ON_Xform& xf) override
    {
        m_i.frame.Transform(xf);
        m_i.moved = true;
        return true;
    }
    Instance m_i;
};
ON_OBJECT_IMPLEMENT(PlacedData, ON_UserData, "8d3f61b2-47c9-4e2a-b1d5-29a7c0e48f36");

class HostFormData : public ON_UserData {
    ON_OBJECT_DECLARE(HostFormData);

public:
    HostFormData()
    {
        m_userdata_uuid = HostFormData::m_HostFormData_class_rtti.Uuid();
        m_application_uuid = kDnurbsApp;
        m_userdata_copycount = 1;
    }
    HostFormData(const HostFormData& o) : ON_UserData(o) { copy(o); }
    HostFormData& operator=(const HostFormData& o)
    {
        if (this != &o) ON_UserData::operator=(o), copy(o);
        return *this;
    }
    bool GetDescription(ON_wString& d) override
    {
        d = L"Sophicfire host form";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
        bool ok = a.WriteObject(m_f.form.get()) && a.WriteInt(int(m_f.print.size()));
        for (const auto& p : m_f.print) ok = ok && a.WritePoint(p);
        ok = ok && a.WriteString(ON_String(m_f.cutSig.c_str())) && a.WriteBool(m_f.moved) && a.WriteXform(m_f.xf);
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        ON_Object* obj = nullptr;
        int n = 0;
        bool ok = major == 1 && a.ReadObject(&obj) == 1 && a.ReadInt(&n) && n >= 0 && n < 10000000;
        HostForm f;
        if (ON_Geometry* g = ON_Geometry::Cast(obj)) f.form.reset(g), obj = nullptr;
        delete obj;
        for (int i = 0; ok && i < n; ++i) {
            ON_3dPoint p;
            ok = a.ReadPoint(p);
            f.print.push_back(p);
        }
        ON_String sig;
        ok = ok && a.ReadString(sig) && a.ReadBool(&f.moved) && a.ReadXform(f.xf);
        if (ok && f.form) {
            f.cutSig = sig.Array() ? sig.Array() : "";
            m_f = std::move(f);
        }
        return a.EndRead3dmChunk() && ok;
    }
    // Moved with its object: its form goes along (and the components on it follow it at the step's end).
    bool Transform(const ON_Xform& xf) override
    {
        if (m_f.form) {
            std::shared_ptr<ON_Geometry> g(m_f.form->Duplicate());
            if (g) g->Transform(xf), m_f.form = g;
        }
        for (auto& p : m_f.print) p.Transform(xf);
        m_f.xf = xf * m_f.xf;
        m_f.moved = true;
        return true;
    }
    HostForm m_f;

private:
    void copy(const HostFormData& o)
    {
        m_f = o.m_f;
        if (o.m_f.form) m_f.form.reset(o.m_f.form->Duplicate());
    }
};
ON_OBJECT_IMPLEMENT(HostFormData, ON_UserData, "c2a94e07-6b13-4f8d-9e52-3b8d17a6f0c4");

std::string fmt(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}

}  // namespace

std::string number(double v) { return fmt(v); }

std::vector<ON_3dPoint> Instance::outline() const
{
    auto P = [&](double u, double v) { return frame.origin + u * frame.xaxis + v * frame.yaxis; };
    return {P(u0, 0), P(u1, 0), P(u1, h), P(u0, h)};
}

json::Value toJson(const Instance& i)
{
    json::Value v = json::Value::object();
    v.set("type", json::Value::string(i.type));
    v.set("sizes", i.sizes);
    v.set("host", json::Value::string(i.host));
    const Placement& a = i.at;
    json::Value p = json::Value::object();
    p.set("mode", json::Value::string(modeName(a.mode)));
    p.set("s", json::Value::number(a.s));
    p.set("z", json::Value::number(a.z));
    p.set("level", json::Value::string(a.level));
    p.set("from", json::Value::string(fromName(a.from)));
    p.set("corner", json::Value::number(a.corner));
    p.set("axis", json::Value::string(a.axis));
    p.set("piece", json::Value::number(a.piece));
    if (a.anchor.IsValid()) p.set("anchor", pt(a.anchor));
    p.set("anchor_dir", pt(ON_3dPoint(a.anchorDir)));
    p.set("span", json::Value::number(a.span));
    p.set("x", json::Value::number(a.x));
    p.set("y", json::Value::number(a.y));
    if (a.point.IsValid()) p.set("point", pt(a.point));
    p.set("normal", pt(ON_3dPoint(a.normal)));
    p.set("reach", json::Value::number(a.reach));
    p.set("turn", json::Value::number(a.turn));
    p.set("panel", json::Value::string(panelName(a.panel)));
    p.set("depth", json::Value::number(a.depth));
    p.set("corner_gap", json::Value::number(a.cornerGap));
    v.set("at", std::move(p));
    v.set("landed", json::Value::boolean(i.landed));
    json::Value fr = json::Value::array();
    fr.push(pt(i.frame.origin)), fr.push(pt(ON_3dPoint(i.frame.xaxis))), fr.push(pt(ON_3dPoint(i.frame.yaxis)));
    v.set("frame", std::move(fr));
    for (const auto& [k, x] : {std::pair<const char*, double>{"w", i.w}, {"h", i.h}, {"u0", i.u0}, {"u1", i.u1}}) v.set(k, json::Value::number(x));
    v.set("state", json::Value::string(i.state));
    v.set("why", json::Value::string(i.why));
    v.set("nearest", json::Value::string(i.nearest));
    v.set("moved", json::Value::boolean(i.moved));
    v.set("sig", json::Value::string(i.sig));
    if (i.inHost) v.set("in_host", json::Value::boolean(true));  // card 50C
    if (i.pending) v.set("pending", json::Value::boolean(true));
    if (!i.hostPrint.empty()) {
        json::Value hp = json::Value::array();
        for (const auto& q : i.hostPrint) hp.push(pt(q));
        v.set("host_print", std::move(hp));
    }
    return v;
}

Instance instanceFromJson(const json::Value& v)
{
    Instance i;
    i.type = v.str("type");
    if (const json::Value* s = v.get("sizes"); s && s->isObject()) i.sizes = *s;
    i.host = v.str("host");
    if (const json::Value* p = v.get("at"); p && p->isObject()) {
        Placement& a = i.at;
        const std::string m = p->str("mode", "facade");
        a.mode = m == "plan" ? Mode::Plan : m == "point" ? Mode::Point : Mode::Facade;
        a.s = p->num("s"), a.z = p->num("z");
        a.level = p->str("level");
        a.from = p->str("from") == "axis" ? From::Axis : From::Corner;
        a.corner = int(p->num("corner"));
        a.axis = p->str("axis");
        a.piece = int(p->num("piece"));
        a.anchor = ptOf(p->get("anchor"));
        a.anchorDir = ON_3dVector(ptOf(p->get("anchor_dir"), ON_3dPoint::Origin));
        a.span = int(p->num("span", -1));
        a.x = p->num("x"), a.y = p->num("y");
        a.point = ptOf(p->get("point"));
        a.normal = ON_3dVector(ptOf(p->get("normal"), ON_3dPoint::Origin));
        a.reach = p->num("reach"), a.turn = p->num("turn", 30);
        a.panel = p->str("panel") == "follow" ? Panel::Follow : Panel::Flat;
        a.depth = p->num("depth");
        a.cornerGap = p->num("corner_gap", -1);
    }
    i.landed = v.flag("landed");
    if (const json::Value* fr = v.get("frame"); fr && fr->isArray() && fr->items.size() == 3) {
        const ON_3dPoint o = ptOf(&fr->items[0], ON_3dPoint::Origin);
        const ON_3dVector x(ptOf(&fr->items[1], ON_3dPoint(1, 0, 0))), y(ptOf(&fr->items[2], ON_3dPoint(0, 1, 0)));
        i.frame = ON_Plane(o, x, y);
    }
    i.w = v.num("w"), i.h = v.num("h"), i.u0 = v.num("u0"), i.u1 = v.num("u1");
    i.state = v.str("state", "cut");
    i.why = v.str("why");
    i.nearest = v.str("nearest");
    i.moved = v.flag("moved");
    i.sig = v.str("sig");
    i.inHost = v.flag("in_host");
    i.pending = v.flag("pending");
    if (const json::Value* hp = v.get("host_print"); hp && hp->isArray())
        for (const auto& q : hp->items) i.hostPrint.push_back(ptOf(&q, ON_3dPoint::Origin));
    return i;
}

std::optional<Instance> instanceOf(const ON_Geometry& g)
{
    const auto* d = PlacedData::Cast(g.GetUserData(PlacedData::m_PlacedData_class_rtti.Uuid()));
    if (!d) return std::nullopt;
    return d->m_i;
}

void setInstance(ON_Geometry& g, const Instance& i)
{
    if (ON_UserData* ud = g.GetUserData(PlacedData::m_PlacedData_class_rtti.Uuid())) {
        g.DetachUserData(ud);
        delete ud;
    }
    auto* d = new PlacedData;
    d->m_i = i;
    if (!g.AttachUserData(d)) delete d;
}

void dropInstance(ON_Geometry& g)
{
    if (ON_UserData* ud = g.GetUserData(PlacedData::m_PlacedData_class_rtti.Uuid())) {
        g.DetachUserData(ud);
        delete ud;
    }
}

std::optional<HostForm> hostFormOf(const ON_Geometry& g)
{
    const auto* d = HostFormData::Cast(g.GetUserData(HostFormData::m_HostFormData_class_rtti.Uuid()));
    if (!d || !d->m_f.form) return std::nullopt;
    return d->m_f;
}

void dropHostForm(ON_Geometry& g)
{
    if (ON_UserData* ud = g.GetUserData(HostFormData::m_HostFormData_class_rtti.Uuid())) {
        g.DetachUserData(ud);
        delete ud;
    }
}

void setHostForm(ON_Geometry& g, const HostForm& f)
{
    dropHostForm(g);
    auto* d = new HostFormData;
    d->m_f = f;
    if (f.form) d->m_f.form.reset(f.form->Duplicate());
    if (!g.AttachUserData(d)) delete d;
}

std::vector<ON_3dPoint> printOf(const ON_Geometry& g)
{
    std::vector<ON_3dPoint> out;
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = ON_Brep::Cast(&g);
    if (!b)
        if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) holder.reset(e->BrepForm()), b = holder.get();
    if (!b) {
        ON_BoundingBox box = g.BoundingBox();
        out = {box.m_min, box.m_max};
        return out;
    }
    for (int i = 0; i < b->m_V.Count(); ++i) out.push_back(b->m_V[i].point);
    for (int i = 0; i < b->m_E.Count(); ++i) {
        const ON_BrepEdge& e = b->m_E[i];
        out.push_back(e.PointAt(e.Domain().Mid()));
    }
    for (int i = 0; i < b->m_F.Count(); ++i) {
        const ON_BrepFace& f = b->m_F[i];
        out.push_back(f.PointAt(f.Domain(0).Mid(), f.Domain(1).Mid()));
    }
    return out;
}

bool samePrint(const std::vector<ON_3dPoint>& a, const std::vector<ON_3dPoint>& b, double tol)
{
    if (a.size() != b.size() || a.empty()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].DistanceTo(b[i]) > tol) return false;
    return true;
}

}  // namespace dn::place::detail
