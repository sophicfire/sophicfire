// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/GenRecord.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <utility>

#include "core/Command.h"
#include "core/SubD.h"
#include "core/Tr.h"

namespace dn {

namespace {

class GenRecordData : public ON_UserData {
    ON_OBJECT_DECLARE(GenRecordData);

public:
    GenRecordData()
    {
        m_userdata_uuid = GenRecordData::m_GenRecordData_class_rtti.Uuid();
        m_application_uuid = ON_UuidFromString("6b0f2c71-3c55-4d7e-9a43-1e5d2b8c4a01");
        m_userdata_copycount = 1;
    }
    GenRecordData(const GenRecordData& o) : ON_UserData(o), m_record(o.m_record) {}
    GenRecordData& operator=(const GenRecordData& o)
    {
        if (this != &o) {
            ON_UserData::operator=(o);
            m_record = o.m_record;
        }
        return *this;
    }
    bool GetDescription(ON_wString& d) override
    {
        d = L"Sophicfire generative settings";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 1)) return false;
        const GenRecord& r = m_record;
        bool ok = a.WriteString(ON_String(r.command.c_str())) && a.WriteUuid(r.run) && a.WriteInt(int(r.sources.size()));
        for (const ON_UUID& s : r.sources) ok = ok && a.WriteUuid(s);
        ok = ok && a.WriteInt(int(r.values.size()));
        for (const auto& [k, v] : r.values) ok = ok && a.WriteString(ON_String(k.c_str())) && a.WriteDouble(v);
        ok = ok && a.WriteInt(int(r.points.size()));
        for (const auto& l : r.points) {
            ok = ok && a.WriteInt(int(l.size()));
            for (const auto& p : l) ok = ok && a.WritePoint(p);
        }
        ok = ok && a.WriteInt(int(r.numbers.size()));
        for (const auto& l : r.numbers) ok = ok && a.WriteInt(int(l.size())) && (l.empty() || a.WriteDouble(l.size(), l.data()));
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        GenRecord r;
        ON_String s;
        int n = 0;
        auto count = [&] { return a.ReadInt(&n) && n >= 0 && n < 10000000; };
        bool ok = major == 1 && a.ReadString(s) && a.ReadUuid(r.run) && count();
        r.command = s.Array() ? s.Array() : "";
        for (int i = n; ok && i > 0; --i) {
            ON_UUID id;
            if ((ok = a.ReadUuid(id))) r.sources.push_back(id);
        }
        ok = ok && count();
        for (int i = n; ok && i > 0; --i) {
            double v = 0;
            if ((ok = a.ReadString(s) && a.ReadDouble(&v))) r.values[s.Array() ? s.Array() : ""] = v;
        }
        ok = ok && count();
        for (int i = n; ok && i > 0; --i) {
            ok = count();
            std::vector<ON_3dPoint> l;
            for (int k = n; ok && k > 0; --k) {
                ON_3dPoint p;
                if ((ok = a.ReadPoint(p))) l.push_back(p);
            }
            r.points.push_back(std::move(l));
        }
        if (minor >= 1) {
            ok = ok && count();
            for (int i = n; ok && i > 0; --i) {
                ok = count();
                std::vector<double> l(size_t(ok ? n : 0));
                ok = ok && (l.empty() || a.ReadDouble(l.size(), l.data()));
                r.numbers.push_back(std::move(l));
            }
        }
        if (ok) m_record = std::move(r);
        return a.EndRead3dmChunk() && ok;
    }

    GenRecord m_record;
    static ON_UUID id() { return GenRecordData::m_GenRecordData_class_rtti.Uuid(); }
};

ON_OBJECT_IMPLEMENT(GenRecordData, ON_UserData, "4f7c1b52-8a3e-4d19-b6c5-0e92d7a1f368");

}  // namespace

void setGenRecord(ON_Geometry& g, const GenRecord& r)
{
    if (ON_UserData* old = g.GetUserData(GenRecordData::id())) {
        g.DetachUserData(old);
        delete old;
    }
    auto* d = new GenRecordData;
    d->m_record = r;
    if (!g.AttachUserData(d)) delete d;
}

std::optional<GenRecord> genRecordOf(const ON_Geometry& g)
{
    const auto* d = GenRecordData::Cast(g.GetUserData(GenRecordData::id()));
    if (!d || d->m_record.command.empty()) return std::nullopt;
    GenRecord r = d->m_record;
    r.moved = d->m_userdata_xform;
    return r;
}

bool hasGenRecord(const ON_Geometry& g)
{
    const auto* d = GenRecordData::Cast(g.GetUserData(GenRecordData::id()));
    return d && !d->m_record.command.empty();
}

std::optional<MembraneNet> membraneNetOf(const ON_Geometry& g)
{
    const auto* d = GenRecordData::Cast(g.GetUserData(GenRecordData::id()));
    if (!d || !d->m_record.command.empty()) return std::nullopt;
    const int net = int(d->m_record.value("membrane_net")), cloth = int(d->m_record.value("membrane_cloth"));
    if (net < 1 || cloth < 1) return std::nullopt;
    return MembraneNet{net, cloth};
}

void removeGenRecord(ON_Geometry& g)
{
    if (ON_UserData* old = g.GetUserData(GenRecordData::id())) {
        g.DetachUserData(old);
        delete old;
    }
}

namespace {
// What is left of a membrane's record (leaveMembraneNet): empty when `r` is not Membrane's.
// A mesh result is the cloth itself; a SubD's net has result_density faces a side (no more than the cloth's).
std::optional<GenRecord> netLeftOf(const GenRecord& r)
{
    if (r.command != "Membrane") return std::nullopt;
    const int cloth = std::max(1, int(r.value("density", 1)));
    const int net = r.value("mesh") > 0 ? cloth : std::clamp(int(r.value("result_density", 2)), 1, cloth);
    GenRecord left;
    left.values = {{"membrane_net", double(net)}, {"membrane_cloth", double(cloth)}};
    return left;
}
bool netKind(const ON_Geometry& g) { return ON_SubD::Cast(&g) || ON_Mesh::Cast(&g); }
}  // namespace

std::optional<MembraneNet> membraneGridOf(const ON_Geometry& g)
{
    if (const auto net = membraneNetOf(g)) return net;
    const auto* d = GenRecordData::Cast(g.GetUserData(GenRecordData::id()));
    const auto left = d && netKind(g) ? netLeftOf(d->m_record) : std::nullopt;
    if (!left) return std::nullopt;
    return MembraneNet{int(left->value("membrane_net")), int(left->value("membrane_cloth"))};
}

void leaveMembraneNet(ON_Geometry& g)
{
    const auto* d = GenRecordData::Cast(g.GetUserData(GenRecordData::id()));
    if (!d) return;
    if (d->m_record.command.empty() && netKind(g)) return;  // left already
    const auto left = netKind(g) ? netLeftOf(d->m_record) : std::nullopt;
    if (left) setGenRecord(g, *left);
    else removeGenRecord(g);
}

namespace {
int& lost()
{
    static int n = 0;
    return n;
}
std::vector<ON_3dPoint> pointsOf(const ON_Geometry& g)
{
    if (const ON_SubD* s = ON_SubD::Cast(&g)) return subdControlPoints(*s);
    std::vector<ON_3dPoint> p;
    if (const ON_Mesh* m = ON_Mesh::Cast(&g))
        for (int i = 0; i < m->VertexCount(); ++i) p.push_back(m->Vertex(i));
    return p;
}
}  // namespace

void genRecordAfterEdit(const ON_Geometry& before, ON_Geometry& after)
{
    const auto* was = GenRecordData::Cast(before.GetUserData(GenRecordData::id()));
    if (!was) return;
    if (!after.GetUserData(GenRecordData::id())) {
        // The edit built the object anew (a SubD's faces deleted, two SubDs stitched into one) and nothing came along:
        // a membrane's net stays known as one (the user, 2026-12-26: Delete in face mode, then Membrane again).
        if (!netKind(after)) return;
        if (was->m_record.command.empty()) {
            setGenRecord(after, was->m_record);
        } else if (const auto left = netLeftOf(was->m_record)) {
            setGenRecord(after, *left);
            ++lost();
        }
        return;
    }
    if (!hasGenRecord(after) || !hasGenRecord(before)) return;
    const auto a = genRecordOf(before), b = genRecordOf(after);
    if (!a || !b || a->command != "Membrane" || a->run != b->run) return;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            if (a->moved[i][j] != b->moved[i][j]) return;  // moved as a whole
    const auto p = pointsOf(before), q = pointsOf(after);
    // The same points and the same faces: not reshaped. (One face deleted inside a SubD takes no point away: by the
    // points alone it was still "the membrane", and opened again it had the face back.)
    auto faces = [](const ON_Geometry& g) {
        if (const ON_SubD* s = ON_SubD::Cast(&g)) return long(s->FaceCount()) * 1000003 + long(s->EdgeCount());
        if (const ON_Mesh* m = ON_Mesh::Cast(&g)) return long(m->FaceCount());
        return 0L;
    };
    if (before.ObjectType() == after.ObjectType() && p.size() == q.size() && (p.empty() || std::equal(p.begin(), p.end(), q.begin())) && faces(before) == faces(after)) return;
    leaveMembraneNet(after);
    ++lost();
}

int takeGenRecordsLost() { return std::exchange(lost(), 0); }

bool asksBeforeEdit(const Document& doc, const std::string& name)
{
    static const std::set<std::string> kinds = {
        "PointsOn", "EditPtOn", "Split", "Trim", "Join", "Explode", "BooleanUnion", "BooleanDifference", "BooleanIntersection", "BooleanSplit",
        "InsertEdge", "InsertPoint", "Bevel", "Bridge", "Stitch", "ExtrudeSubD", "OffsetSubD", "SubDSplit", "SubDLoopCut", "SubDCap", "SubDRelax",
        "SubDExpandEdges", "DeleteFaces", "DeleteMeshFaces", "Crease", "RemoveCrease", "Sculpt", "QuadRemesh", "ReduceMesh", "Weld", "Unweld",
        "SolidPtOn", "CageEdit", "SoftMove", "ToNURBS", "MeshTrim", "MeshSplit", "Knife", "FilletEdge", "ChamferEdge"};
    if (!kinds.count(name)) return false;
    for (ObjectId id : doc.selected()) {
        const Object* o = doc.find(id);
        const auto r = o && o->geometry && hasGenRecord(*o->geometry) ? genRecordOf(*o->geometry) : std::nullopt;
        if (r && r->command == "Membrane") return true;
    }
    return false;
}

namespace {
// Stands in for the command until it is answered; the runner then starts the command itself.
class EditAskCommand : public Command {
public:
    explicit EditAskCommand(std::string n) : m_name(std::move(n)) {}
    const char* name() const override { return m_name.c_str(); }
    Step start(CommandContext&, const std::string&) override { return ask(); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, tr("The membrane was left as it is.")};
        if (in.kind != Input::Kind::Text) return ask();
        const char c = in.text.empty() ? ' ' : char(std::tolower(static_cast<unsigned char>(in.text[0])));
        if (c == 'n') return {Step::State::Cancelled, {}, tr("The membrane was left as it is.")};
        if (c != 'c' && c != 'y') return ask();
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            const auto r = o && o->geometry ? genRecordOf(*o->geometry) : std::nullopt;
            if (!r || r->command != "Membrane") continue;
            const std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
            leaveMembraneNet(*g);
            ctx.doc.replace(id, *g);
        }
        return {Step::State::Done, {}, tr("The membrane is now plain geometry (Undo brings its anchors back).")};
    }

private:
    Step ask() const
    {
        Prompt p;
        p.text = tr("%1 would take away the membrane's anchors and settings. Convert it to plain geometry? Enter leaves it", m_name);
        p.options = {{"Convert", ""}, {"No", ""}};
        return {Step::State::Continue, p, {}};
    }
    std::string m_name;
};
}  // namespace

std::unique_ptr<Command> editAskCommand(const std::string& name) { return std::make_unique<EditAskCommand>(name); }

std::vector<ObjectId> genRunOf(const Document& doc, ObjectId id)
{
    std::vector<ObjectId> out;
    const Object* o = doc.find(id);
    const auto r = o ? genRecordOf(*o->geometry) : std::nullopt;
    if (!r) return out;
    auto same = [&](const ON_Xform& x) {
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                if (std::abs(x[i][j] - r->moved[i][j]) > 1e-7 * (1 + std::abs(x[i][j]))) return false;
        return true;
    };
    for (const Object& x : doc.objects()) {
        const auto q = x.geometry ? genRecordOf(*x.geometry) : std::nullopt;
        if (q && q->command == r->command && q->run == r->run && same(q->moved)) out.push_back(x.id);
    }
    return out;
}

}  // namespace dn
