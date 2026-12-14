// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35A: an architecture object's parameters as DNURBS's own user data on its geometry (core/arch/ArchObject.h).
#include "core/arch/ArchObject.h"

#include <algorithm>
#include <cctype>

namespace dn::arch {

namespace {

// DNURBS's application id for its user data (the same as construction history's).
const ON_UUID kDnurbsApp = ON_UuidFromString("6b0f2c71-3c55-4d7e-9a43-1e5d2b8c4a01");

class ArchObjectData : public ON_UserData {
    ON_OBJECT_DECLARE(ArchObjectData);

public:
    ArchObjectData()
    {
        m_userdata_uuid = ArchObjectData::m_ArchObjectData_class_rtti.Uuid();
        m_application_uuid = kDnurbsApp;
        m_userdata_copycount = 1;  // copies of the geometry (Copy, undo's snapshots) keep it
    }
    ArchObjectData(const ArchObjectData& o) : ON_UserData(o), m_data(o.m_data) {}
    ArchObjectData& operator=(const ArchObjectData& o)
    {
        if (this != &o) {
            ON_UserData::operator=(o);
            m_data = o.m_data;
        }
        return *this;
    }
    bool GetDescription(ON_wString& d) override
    {
        d = L"Sophicfire architecture object";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
        const std::string params = json::write(m_data.params), facts = json::write(m_data.facts);
        bool ok = a.WriteInt(int(m_data.kind)) && a.WriteString(ON_String(params.c_str())) && a.WriteBool(m_data.moved) &&
                  a.WriteString(ON_String(m_data.sig.c_str())) && a.WriteInt(int(m_data.pts.size()));
        for (const ON_3dPoint& p : m_data.pts) ok = ok && a.WritePoint(p);
        ok = ok && a.WriteString(ON_String(facts.c_str()));
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        Data d;
        int kind = 0, n = 0;
        ON_String params, sig, facts;
        bool ok = major == 1 && a.ReadInt(&kind) && a.ReadString(params) && a.ReadBool(&d.moved) && a.ReadString(sig) &&
                  a.ReadInt(&n) && n >= 0 && n < 1000000;
        for (int i = 0; ok && i < n; ++i) {
            ON_3dPoint p;
            ok = a.ReadPoint(p);
            d.pts.push_back(p);
        }
        ok = ok && a.ReadString(facts);
        if (ok) {
            d.kind = kind >= int(Kind::None) && kind <= int(kLastKind) ? Kind(kind) : Kind::None;
            if (auto v = json::parse(params.Array() ? params.Array() : "{}"); v && v->isObject()) d.params = std::move(*v);
            d.sig = sig.Array() ? sig.Array() : "";
            if (auto v = json::parse(facts.Array() ? facts.Array() : "{}"); v && v->isObject()) d.facts = std::move(*v);
            m_data = std::move(d);
        }
        return a.EndRead3dmChunk() && ok;
    }
    // Moved, turned or mirrored with its object: its points go along, and it is made again from where they are now.
    bool Transform(const ON_Xform& xf) override
    {
        for (ON_3dPoint& p : m_data.pts) p.Transform(xf);
        m_data.moved = true;
        return true;
    }

    Data m_data;
};

ON_OBJECT_IMPLEMENT(ArchObjectData, ON_UserData, "3c71e2a8-95d4-4b0e-a6f1-7d2e8b4c19a5");

const ArchObjectData* findData(const ON_Geometry& g)
{
    return ArchObjectData::Cast(g.GetUserData(ArchObjectData::m_ArchObjectData_class_rtti.Uuid()));
}

const char* const kNames[] = {"", "level", "grid", "wall", "door", "window", "room", "slab", "stair", "roof", "column", "beam", "railing", "curtain_wall"};

}  // namespace

const char* kindName(Kind k)
{
    const int i = int(k);
    return i >= 0 && i <= int(kLastKind) ? kNames[i] : "";
}

Kind kindFromName(const std::string& name)
{
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (int i = 1; i <= int(kLastKind); ++i)
        if (n == kNames[i]) return Kind(i);
    return Kind::None;
}

std::optional<Data> dataOf(const ON_Geometry& g)
{
    const ArchObjectData* d = findData(g);
    if (!d || d->m_data.kind == Kind::None) return std::nullopt;
    return d->m_data;
}

std::optional<Data> dataOf(const Object& o) { return o.geometry ? dataOf(*o.geometry) : std::nullopt; }

Kind kindOf(const Object& o)
{
    if (!o.geometry) return Kind::None;
    const ArchObjectData* d = findData(*o.geometry);
    return d ? d->m_data.kind : Kind::None;
}

std::string kindNameOf(const Object& o) { return kindName(kindOf(o)); }

void dropData(ON_Geometry& g)
{
    if (ON_UserData* ud = g.GetUserData(ArchObjectData::m_ArchObjectData_class_rtti.Uuid())) {
        g.DetachUserData(ud);
        delete ud;
    }
}

void setData(ON_Geometry& g, const Data& d)
{
    dropData(g);
    auto* ud = new ArchObjectData;
    ud->m_data = d;
    if (!g.AttachUserData(ud)) delete ud;
}

double mm(const Document& doc, double v) { return v * ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units()); }

std::string key(const ON_UUID& id)
{
    char buf[40] = {};
    ON_UuidToString(id, buf);
    return buf;
}

const Object* byKey(const Document& doc, const std::string& k)
{
    if (k.empty()) return nullptr;
    if (k.size() < 32) return nullptr;
    const ON_UUID u = ON_UuidFromString(k.c_str());
    if (u == ON_nil_uuid) return nullptr;
    return doc.findUuid(u);
}

std::string Report::summary() const
{
    std::string s;
    auto add = [&](const std::string& t) { s += (s.empty() ? "" : " ") + t; };
    if (!made.empty()) add(std::to_string(made.size()) + (made.size() == 1 ? " object made." : " objects made."));
    if (!rebuilt.empty()) add(std::to_string(rebuilt.size()) + (rebuilt.size() == 1 ? " object followed." : " objects followed."));
    if (!removed.empty()) add(std::to_string(removed.size()) + (removed.size() == 1 ? " object taken out." : " objects taken out."));
    for (const auto& c : changes) add(c + ".");
    for (const auto& n : notes) add(n);
    return s;
}

}  // namespace dn::arch
