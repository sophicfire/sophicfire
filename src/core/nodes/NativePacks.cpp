// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40D: native node packs (NativePacks.h; the interface is include/sophicfire/NodePlugin.h).
#include "core/nodes/NativePacks.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include "core/Interrupt.h"
#include "core/Meshing.h"
#include "core/nodes/Limits.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/ScriptNode.h"
#include "sophicfire/NodePlugin.h"

#ifndef DNURBS_APP_VERSION
#define DNURBS_APP_VERSION "0.0.1"
#endif

// One run of a native node, as the pack sees it (opaque there).
struct SfRun {
    dn::nodes::RunArgs* args = nullptr;
    std::vector<int32_t> outTypes;
    std::string error;
    long long values = 0, objects = 0;
    bool over = false;
};

namespace fs = std::filesystem;

namespace dn::nodes {

namespace {

// ---------------------------------------------------------------- SHA-256 (FIPS 180-4)

struct Sha256 {
    std::array<uint32_t, 8> h{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    unsigned char block[64]{};
    size_t used = 0;
    uint64_t bits = 0;

    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void compress()
    {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
            0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
            0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
            0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
            0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
            0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = uint32_t(block[4 * i]) << 24 | uint32_t(block[4 * i + 1]) << 16 | uint32_t(block[4 * i + 2]) << 8 | uint32_t(block[4 * i + 3]);
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t t1 = hh + S1 + ch + k[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + mj;
            hh = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
    }
    void add(const unsigned char* p, size_t n)
    {
        bits += uint64_t(n) * 8;
        while (n) {
            const size_t take = std::min(n, 64 - used);
            std::memcpy(block + used, p, take);
            used += take, p += take, n -= take;
            if (used == 64) compress(), used = 0;
        }
    }
    std::string hex()
    {
        const uint64_t total = bits;
        const unsigned char one = 0x80, zero = 0;
        add(&one, 1);
        while (used != 56) add(&zero, 1);
        unsigned char len[8];
        for (int i = 0; i < 8; ++i) len[i] = static_cast<unsigned char>(total >> (56 - 8 * i));
        add(len, 8);
        static const char* digits = "0123456789abcdef";
        std::string s;
        for (uint32_t v : h)
            for (int i = 7; i >= 0; --i) s += digits[(v >> (4 * i)) & 15];
        return s;
    }
};

// ---------------------------------------------------------------- state

struct Lib;

struct KindData {
    std::string key;
    std::vector<int32_t> inTypes, outTypes;
    std::vector<std::string> inNames;
    SfComputeFn compute = nullptr;
};

struct Lib {
    void* handle = nullptr;
    std::atomic<bool> open{false};
    std::string file, name;
    void (*shutdown)() = nullptr;
    std::vector<KindData> kinds;
};

struct Pending {
    std::shared_ptr<Lib> lib;
    size_t status = 0;  // index into the status list
    const SfPackInfo* info = nullptr;
    std::vector<std::pair<std::string, std::string>> deps;  // name, min version
};

struct State {
    std::mutex m;
    NativePackTrust trust;
    std::vector<std::string> builtIn;
    std::function<void(const std::string&)> log;
    std::vector<NativePackStatus> statuses;
    std::vector<std::shared_ptr<Lib>> libs;  // loaded, open
    std::map<std::string, std::string> descriptions, help, icons;
};

State& state()
{
    static State* s = new State;  // never destroyed: kinds may still refer to libraries at exit
    return *s;
}

void logLine(const std::string& s)
{
    auto& st = state();
    if (st.log) st.log(s);
    else std::fprintf(stderr, "Sophicfire native node pack: %s\n", s.c_str());
}

void closeHandle(void* h)
{
    if (!h) return;
#if defined(_WIN32)
    FreeLibrary(static_cast<HMODULE>(h));
#else
    dlclose(h);
#endif
}

void* openLibrary(const std::string& path, std::string& why)
{
#if defined(_WIN32)
    HMODULE h = LoadLibraryA(path.c_str());
    if (!h) why = "could not be opened (error " + std::to_string(GetLastError()) + ")";
    return h;
#else
    void* h = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        const char* e = dlerror();
        why = std::string("could not be opened: ") + (e ? e : "unknown reason");
    }
    return h;
#endif
}

void* symbol(void* h, const char* name)
{
#if defined(_WIN32)
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(h), name));
#else
    return dlsym(h, name);
#endif
}

std::vector<long long> versionParts(const std::string& v)
{
    std::vector<long long> parts;
    long long cur = 0;
    bool any = false;
    for (char c : v) {
        if (c >= '0' && c <= '9') {
            cur = std::min<long long>(cur * 10 + (c - '0'), 1000000000LL);
            any = true;
        } else if (c == '.') {
            parts.push_back(cur), cur = 0, any = false;
        } else {
            break;
        }
    }
    if (any || !parts.empty()) parts.push_back(cur);
    return parts;
}

bool versionAtLeast(const std::string& have, const std::string& need)
{
    if (need.empty()) return true;
    std::vector<long long> a = versionParts(have), b = versionParts(need);
    const size_t n = std::max(a.size(), b.size());
    a.resize(n), b.resize(n);
    return a >= b;
}

std::string str(const char* s) { return s ? std::string(s) : std::string(); }

bool validKey(const std::string& k)
{
    if (k.empty() || k.size() > 80) return false;
    for (char c : k)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-')) return false;
    return true;
}

bool validPackName(const std::string& k)
{
    if (k.empty() || k.size() > 60) return false;
    for (char c : k)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-' || c == ' ')) return false;
    return true;
}

Type portType(int32_t t)
{
    switch (t) {
    case SF_NUMBER: return Type::Number;
    case SF_INTEGER: return Type::Integer;
    case SF_BOOLEAN: return Type::Boolean;
    case SF_TEXT: return Type::Text;
    case SF_POINT: return Type::Point;
    case SF_VECTOR: return Type::Vector;
    case SF_PLANE: return Type::Plane;
    case SF_POLYLINE:
    case SF_MESH: return Type::Geometry;
    case SF_COLOUR: return Type::Colour;
    default: return Type::Any;
    }
}

bool validType(int32_t t) { return (t >= SF_NUMBER && t <= SF_COLOUR) || t == SF_ANY; }

// ---------------------------------------------------------------- values across

// Storage for one run's input arrays (valid while the pack's compute runs).
struct Arena {
    std::deque<std::vector<double>> doubles;
    std::deque<std::vector<int32_t>> ints;
    std::deque<std::vector<float>> floats;
    std::deque<std::string> texts;
};

bool meshValue(const ON_Mesh& m, SfValue& v, Arena& a, std::string& why)
{
    auto& p = a.doubles.emplace_back();
    const int nv = m.VertexCount();
    p.reserve(size_t(nv) * 3);
    for (int i = 0; i < nv; ++i) {
        const ON_3dPoint q = m.Vertex(i);
        if (!q.IsValid()) return why = "takes meshes whose vertices are finite numbers", false;  // 40G
        p.insert(p.end(), {q.x, q.y, q.z});
    }
    auto& f = a.ints.emplace_back();
    f.reserve(size_t(m.FaceCount()) * 4);
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& mf = m.m_F[i];
        f.insert(f.end(), {mf.vi[0], mf.vi[1], mf.vi[2], mf.vi[3]});
    }
    v.type = SF_MESH;
    v.points = p.data(), v.point_count = size_t(nv);
    v.faces = f.data(), v.face_count = size_t(m.FaceCount());
    if (m.HasVertexColors()) {
        auto& c = a.floats.emplace_back();
        for (int i = 0; i < nv; ++i) {
            const ON_Color col = m.m_C[i];
            c.insert(c.end(), {float(col.FractionRed()), float(col.FractionGreen()), float(col.FractionBlue()), float(1.0 - col.FractionAlpha())});
        }
        v.colours = c.data();
    }
    return true;
}

bool toMesh(const ON_Geometry& g, SfValue& v, Arena& a, std::string& why)
{
    if (const auto* m = ON_Mesh::Cast(&g)) return meshValue(*m, v, a, why);
    std::unique_ptr<ON_Brep> own;
    const ON_Brep* b = ON_Brep::Cast(&g);
    if (!b) {
        if (const auto* e = ON_Extrusion::Cast(&g)) own.reset(e->BrepForm());
        else if (const auto* s = ON_Surface::Cast(&g)) own.reset(s->BrepForm());
        b = own.get();
    }
    if (!b) {
        why = "takes meshes, surfaces and polysurfaces, not a " + geometryKind(g);
        return false;
    }
    if (!b->BoundingBox().IsValid()) return why = "takes geometry whose points are finite numbers", false;  // 40G
    const DisplayMesh dm = meshBrep(*b, displaySettings(*b));
    auto& p = a.doubles.emplace_back();
    for (const ON_3dPoint& q : dm.vertices) {
        if (!q.IsValid()) return why = "takes geometry whose points are finite numbers", false;
        p.insert(p.end(), {q.x, q.y, q.z});
    }
    auto& f = a.ints.emplace_back();
    for (const auto& q : dm.faces) f.insert(f.end(), {q[0], q[1], q[2], q[3]});
    v.type = SF_MESH;
    v.points = p.data(), v.point_count = dm.vertices.size();
    v.faces = f.data(), v.face_count = dm.faces.size();
    return true;
}

bool toPolyline(const ON_Geometry& g, SfValue& v, Arena& a, std::string& why)
{
    const auto* c = ON_Curve::Cast(&g);
    if (!c) {
        why = "takes curves, not a " + geometryKind(g);
        return false;
    }
    auto& p = a.doubles.emplace_back();
    ON_Polyline pl;
    if (c->IsPolyline(&pl) >= 2) {
        for (int i = 0; i < pl.Count(); ++i) p.insert(p.end(), {pl[i].x, pl[i].y, pl[i].z});
    } else {
        const int spans = std::max(1, c->SpanCount());
        const int n = std::clamp(spans * 16, 32, 10000);
        const ON_Interval d = c->Domain();
        for (int i = 0; i <= n; ++i) {
            const ON_3dPoint q = c->PointAt(d.ParameterAt(double(i) / n));
            p.insert(p.end(), {q.x, q.y, q.z});
        }
    }
    for (double d : p)
        if (!std::isfinite(d)) return why = "takes curves whose points are finite numbers", false;  // 40G
    v.type = SF_POLYLINE;
    v.integer = c->IsClosed() ? 1 : 0;
    v.points = p.data(), v.point_count = p.size() / 3;
    return true;
}

// A host value as the pack sees it; false and `why` when it cannot take it as `type`.
bool toSf(const Value& in, int32_t type, SfValue& v, Arena& a, std::string& why)
{
    v = SfValue{};
    if (in.empty()) return true;  // SF_EMPTY
    if (const double* d = in.asNumber()) v.type = SF_NUMBER, v.num[0] = *d;
    else if (const long long* i = in.asInteger()) v.type = SF_INTEGER, v.integer = *i, v.num[0] = double(*i);
    else if (const bool* b = in.asBoolean()) v.type = SF_BOOLEAN, v.integer = *b ? 1 : 0;
    else if (const std::string* t = in.asText()) v.type = SF_TEXT, v.text = a.texts.emplace_back(*t).c_str();
    else if (const ON_3dPoint* p = in.asPoint()) v.type = SF_POINT, v.num[0] = p->x, v.num[1] = p->y, v.num[2] = p->z;
    else if (const ON_3dVector* q = in.asVector()) v.type = SF_VECTOR, v.num[0] = q->x, v.num[1] = q->y, v.num[2] = q->z;
    else if (const ON_Plane* pl = in.asPlane()) {
        v.type = SF_PLANE;
        const double n[9] = {pl->origin.x, pl->origin.y, pl->origin.z, pl->xaxis.x, pl->xaxis.y, pl->xaxis.z, pl->yaxis.x, pl->yaxis.y, pl->yaxis.z};
        std::copy(n, n + 9, v.num);
    } else if (const ON_Color* c = in.asColour()) {
        v.type = SF_COLOUR;
        v.num[0] = c->FractionRed(), v.num[1] = c->FractionGreen(), v.num[2] = c->FractionBlue(), v.num[3] = 1.0 - c->FractionAlpha();
    } else if (const Value::Geometry* g = in.asGeometry()) {
        if (!*g) return true;
        if (type == SF_POLYLINE) return toPolyline(**g, v, a, why);
        if (type == SF_MESH) return toMesh(**g, v, a, why);
        // Any: a curve as a polyline, else a mesh
        if (ON_Curve::Cast(g->get())) return toPolyline(**g, v, a, why);
        std::string ignore;
        if (!toMesh(**g, v, a, ignore)) v = SfValue{};
        return true;
    }
    return true;
}

bool finite3(const double* p) { return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]); }

// A value the pack gave, as a host value; false and `why` when it is not a valid one.
bool fromSf(const SfValue& v, Value& out, std::string& why)
{
    switch (v.type) {
    case SF_EMPTY: out = Value{}; return true;
    case SF_NUMBER: out = Value::number(v.num[0]); return true;
    case SF_INTEGER: out = Value::integer(v.integer); return true;
    case SF_BOOLEAN: out = Value::boolean(v.integer != 0); return true;
    case SF_TEXT: out = Value::text(v.text ? std::string(v.text) : std::string()); return true;
    case SF_POINT: out = Value::point(ON_3dPoint(v.num[0], v.num[1], v.num[2])); return true;
    case SF_VECTOR: out = Value::vector(ON_3dVector(v.num[0], v.num[1], v.num[2])); return true;
    case SF_PLANE: {
        ON_Plane p(ON_3dPoint(v.num[0], v.num[1], v.num[2]), ON_3dVector(v.num[3], v.num[4], v.num[5]), ON_3dVector(v.num[6], v.num[7], v.num[8]));
        if (!p.IsValid()) return why = "gave a plane that is not valid", false;
        out = Value::plane(p);
        return true;
    }
    case SF_COLOUR: {
        auto c255 = [](double f) { return int(std::lround(std::clamp(std::isfinite(f) ? f : 0.0, 0.0, 1.0) * 255)); };
        out = Value::colour(ON_Color(c255(v.num[0]), c255(v.num[1]), c255(v.num[2]), 255 - c255(v.num[3])));
        return true;
    }
    case SF_POLYLINE: {
        if (!v.points || v.point_count < 2) return why = "gave a polyline with fewer than two points", false;
        ON_3dPointArray pts;
        pts.Reserve(int(v.point_count));
        for (size_t i = 0; i < v.point_count; ++i) {
            if (!finite3(v.points + 3 * i)) return why = "gave a polyline with a point that is not a finite number", false;
            pts.Append(ON_3dPoint(v.points + 3 * i));
        }
        if (v.integer == 1 && pts[0] != *pts.Last()) pts.Append(pts[0]);
        if (pts.Count() == 2) {
            out = Value::geometry(Value::Geometry(new ON_LineCurve(pts[0], pts[1])));
            return true;
        }
        out = Value::geometry(Value::Geometry(new ON_PolylineCurve(pts)));
        return true;
    }
    case SF_MESH: {
        if (!v.points || !v.faces || v.point_count < 3 || v.face_count < 1) return why = "gave an empty mesh", false;
        if (v.point_count > 50000000 || v.face_count > 50000000) return why = "gave a mesh larger than 50 million vertices or faces", false;
        auto m = std::make_unique<ON_Mesh>(int(v.face_count), int(v.point_count), false, false);
        for (size_t i = 0; i < v.point_count; ++i) {
            if (!finite3(v.points + 3 * i)) return why = "gave a mesh with a vertex that is not a finite number", false;
            m->SetVertex(int(i), ON_3dPoint(v.points + 3 * i));
        }
        const int n = int(v.point_count);
        for (size_t i = 0; i < v.face_count; ++i) {
            const int32_t* f = v.faces + 4 * i;
            for (int k = 0; k < 4; ++k)
                if (f[k] < 0 || f[k] >= n) return why = "gave a mesh face with a vertex index out of range", false;
            if (f[2] == f[3]) m->SetTriangle(int(i), f[0], f[1], f[2]);
            else m->SetQuad(int(i), f[0], f[1], f[2], f[3]);
        }
        if (v.colours) {
            m->m_C.SetCount(0);
            for (size_t i = 0; i < v.point_count; ++i) {
                const float* c = v.colours + 4 * i;
                auto c255 = [](float f) { return int(std::lround(std::clamp(std::isfinite(f) ? double(f) : 0.0, 0.0, 1.0) * 255)); };
                m->m_C.Append(ON_Color(c255(c[0]), c255(c[1]), c255(c[2]), 255 - c255(c[3])));
            }
        }
        m->ComputeVertexNormals();
        m->BoundingBox();
        out = Value::geometry(Value::Geometry(m.release()));
        return true;
    }
    default: return why = "gave a value of an unknown type " + std::to_string(v.type), false;
    }
}

// ---------------------------------------------------------------- the host's services

void hostEmit(SfRun* run, uint32_t output, const SfValue* value)
{
    if (!run || !run->args || !value || run->over || !run->error.empty()) return;
    if (output >= run->args->out.size()) {
        run->error = "The pack gave output " + std::to_string(output) + ", which the node does not have.";
        return;
    }
    const RunLimits lim = runLimits();
    run->values += 1;
    if (value->type == SF_MESH || value->type == SF_POLYLINE) run->objects += 1;
    if (run->values > lim.runs * 10 || run->objects > lim.objects) {
        run->over = true;
        run->error = "The node made more than " + std::to_string(run->objects > lim.objects ? lim.objects : lim.runs * 10) +
                     (run->objects > lim.objects ? " objects" : " values") + " in one run (the node limits).\n" + limitFixesOneObject();
        return;
    }
    Value out;
    std::string why;
    if (!fromSf(*value, out, why)) {
        run->error = "The pack " + why + " (output " + std::to_string(output) + ").";
        return;
    }
    run->args->out[output].push_back(std::move(out));
}

void hostFail(SfRun* run, const char* message)
{
    if (run && run->error.empty()) run->error = message && *message ? message : "The node failed.";
}

void hostWarn(SfRun* run, const char* message)
{
    if (run && run->args && message && *message && run->args->warnings.size() < 100) run->args->warnings.push_back(message);
}

int hostStopped(SfRun*) { return dn::interrupted() ? 1 : 0; }
int hostRunIndex(SfRun* run) { return run && run->args ? run->args->item : 0; }
int hostRunCount(SfRun* run) { return run && run->args ? run->args->items : 1; }
void hostLog(const char* message)
{
    if (message) logLine(message);
}

// Card 41E: a pack's progress goes to the run's progress bar (Stop is still read through hostStopped).
void hostProgress(SfRun* run, double fraction)
{
    if (!run || !run->args || !run->args->ctx.progress || !(fraction >= 0)) return;
    run->args->ctx.progress(std::string(), std::min(fraction, 1.0));
}

const SfHost& host()
{
    static const SfHost h = {sizeof(SfHost), SF_NODE_API_VERSION, DNURBS_APP_VERSION, hostEmit, hostFail, hostWarn, hostStopped, hostRunIndex, hostRunCount, hostLog, hostProgress};
    return h;
}

// ---------------------------------------------------------------- kinds

NodeKind makeKind(const std::shared_ptr<Lib>& lib, size_t index, const SfKindInfo& ki, const std::string& packName)
{
    const KindData& kd = lib->kinds[index];
    NodeKind k;
    k.key = kd.key;
    k.name = str(ki.name);
    k.category = str(ki.category).empty() ? packName : str(ki.category);
    k.group = packName;
    auto port = [](const SfPortInfo& p, bool input) {
        Port q;
        q.name = str(p.name);
        q.type = portType(p.type);
        if (input) {
            q.wholeList = (p.flags & SF_PORT_WHOLE_LIST) != 0;
            q.optional = (p.flags & SF_PORT_OPTIONAL) != 0;
            const std::string d = str(p.default_value);
            if (!d.empty()) {
                const Value typed = readInput(d);
                if (const auto c = convert(typed, q.type)) q.defaults = {*c};
            }
        } else {
            q.list = (p.flags & SF_PORT_WHOLE_LIST) != 0;
        }
        return q;
    };
    for (uint32_t i = 0; i < ki.input_count; ++i) k.inputs.push_back(port(ki.inputs[i], true));
    for (uint32_t i = 0; i < ki.output_count; ++i) k.outputs.push_back(port(ki.outputs[i], false));
    const std::string key = kd.key;
    k.run = [lib, index, key](RunArgs& a, std::string& error) {
        if (!lib->open) return error = "Its native node pack is not loaded (unloaded or the app is quitting).", false;
        if (kindHidden(key)) return error = "Its node pack is turned off (NodePluginList).", false;
        const KindData& kd = lib->kinds[index];
        Arena arena;
        std::vector<std::vector<SfValue>> values(kd.inTypes.size());
        std::vector<SfInput> inputs(kd.inTypes.size());
        for (size_t i = 0; i < kd.inTypes.size() && i < a.in.size(); ++i) {
            values[i].resize(a.in[i].size());
            for (size_t j = 0; j < a.in[i].size(); ++j) {
                std::string why;
                if (!toSf(a.in[i][j], kd.inTypes[i], values[i][j], arena, why)) {
                    error = kd.inNames[i] + " " + why + ".";
                    return false;
                }
            }
            inputs[i] = {values[i].data(), values[i].size()};
        }
        SfRun run;
        run.args = &a;
        run.outTypes = kd.outTypes;
        int ok = 0;
        try {
            ok = kd.compute(&host(), &run, inputs.data(), uint32_t(inputs.size()));
        } catch (const std::exception& e) {
            error = std::string("The native node threw an exception: ") + e.what();
            return false;
        } catch (...) {
            error = "The native node threw an exception.";
            return false;
        }
        if (!run.error.empty()) return error = run.error, false;
        if (!ok) return error = "The native node failed (it gave no reason).", false;
        if (dn::interrupted()) return error = "Stopped.", false;
        return true;
    };
    return k;
}

// Checks what a pack described; fills the Lib's kinds. Empty when it is fine, else why not.
std::string checkInfo(const SfPackInfo* info, Lib& lib)
{
    if (info->struct_size < sizeof(SfPackInfo)) return "its description is too short (struct_size " + std::to_string(info->struct_size) + ")";
    if (info->api_version != SF_NODE_API_VERSION)
        return "its description says node API version " + std::to_string(info->api_version) + "; this Sophicfire supports " + std::to_string(SF_NODE_API_VERSION);
    const std::string name = str(info->name);
    if (!validPackName(name)) return "its name \"" + name + "\" is empty or has characters other than letters, digits, spaces, '.', '_' and '-'";
    if (versionParts(str(info->version)).empty()) return "its version \"" + str(info->version) + "\" is not dotted numbers";
    if (info->kind_count > 10000 || (info->kind_count && !info->kinds)) return "its list of kinds is not valid";
    if (info->dependency_count > 100 || (info->dependency_count && !info->dependencies)) return "its list of dependencies is not valid";
    std::set<std::string> keys;
    for (uint32_t i = 0; i < info->kind_count; ++i) {
        const SfKindInfo& k = info->kinds[i];
        const std::string key = str(k.key);
        const std::string where = "kind " + std::to_string(i + 1) + " (" + key + ")";
        if (k.struct_size < sizeof(SfKindInfo)) return where + ": its description is too short";
        if (!validKey(key)) return where + ": the key must be letters, digits, '.', '_' or '-'";
        if (!keys.insert(key).second) return where + ": two kinds have this key";
        if (str(k.name).empty()) return where + ": no name";
        if (!k.compute) return where + ": no compute function";
        if (k.input_count > 64 || k.output_count > 64 || (k.input_count && !k.inputs) || (k.output_count && !k.outputs))
            return where + ": its ports are not valid";
        KindData kd;
        kd.key = "native:" + name + "/" + key;
        kd.compute = k.compute;
        for (const auto& [list, count, types] : {std::tuple{k.inputs, k.input_count, &kd.inTypes}, std::tuple{k.outputs, k.output_count, &kd.outTypes}}) {
            std::set<std::string> names;
            for (uint32_t p = 0; p < count; ++p) {
                const std::string pn = str(list[p].name);
                if (pn.empty() || !names.insert(pn).second) return where + ": a port has no name, or two have the same name";
                if (!validType(list[p].type)) return where + ": port " + pn + " has an unknown type";
                types->push_back(list[p].type);
                if (types == &kd.inTypes) kd.inNames.push_back(pn);
            }
        }
        lib.kinds.push_back(std::move(kd));
    }
    return {};
}

}  // namespace

void setNativePackTrust(NativePackTrust trust) { state().trust = std::move(trust); }
void setBuiltInNativePackFolders(std::vector<std::string> folders) { state().builtIn = std::move(folders); }
const std::vector<std::string>& builtInNativePackFolders() { return state().builtIn; }
void setNativePackLog(std::function<void(const std::string&)> log) { state().log = std::move(log); }

bool isNativeLibraryFile(const std::string& path)
{
    const std::string e = fs::path(path).extension().string();
    return e == ".dylib" || e == ".so" || e == ".dll";
}

std::string sha256Hex(const void* data, size_t size)
{
    Sha256 s;
    s.add(static_cast<const unsigned char*>(data), size);
    return s.hex();
}

std::string sha256File(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    Sha256 s;
    std::vector<char> buf(1 << 16);
    while (f) {
        f.read(buf.data(), std::streamsize(buf.size()));
        const auto n = f.gcount();
        if (n > 0) s.add(reinterpret_cast<const unsigned char*>(buf.data()), size_t(n));
    }
    return s.hex();
}

std::vector<NativePackStatus> loadNativePacks(const std::string& userFolder)
{
    State& st = state();
    std::vector<std::pair<std::string, bool>> files;  // path, built in
    auto scan = [&](const fs::path& dir, bool builtIn, bool sub) {
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) return;
        std::vector<fs::path> found, dirs;
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            if (e.is_regular_file(ec) && isNativeLibraryFile(e.path().string())) found.push_back(e.path());
            else if (sub && e.is_directory(ec)) dirs.push_back(e.path());
        }
        std::sort(dirs.begin(), dirs.end());
        for (const fs::path& d : dirs)
            for (const auto& e : fs::directory_iterator(d, ec))
                if (e.is_regular_file(ec) && isNativeLibraryFile(e.path().string())) found.push_back(e.path());
        std::sort(found.begin(), found.end());
        for (const fs::path& f : found) files.emplace_back(fs::absolute(f, ec).lexically_normal().string(), builtIn);
    };
    for (const std::string& b : st.builtIn) scan(b, true, true);
    if (!userFolder.empty()) scan(userFolder, false, true);

    std::vector<NativePackStatus> out;
    std::vector<Pending> pending;
    std::set<std::string> names;  // packs loaded or about to be
    for (const auto& l : st.libs) names.insert(l->name);
    for (const auto& [file, builtIn] : files) {
        NativePackStatus s;
        s.file = file;
        s.builtIn = builtIn;
        s.name = fs::path(file).filename().string();
        s.sha256 = sha256File(file);
        // Already loaded from this path: keep it (a changed file needs a restart).
        const auto prev = std::find_if(st.statuses.begin(), st.statuses.end(), [&](const NativePackStatus& p) { return p.file == file && p.loaded; });
        if (prev != st.statuses.end()) {
            NativePackStatus keep = *prev;
            if (keep.sha256 != s.sha256) keep.error = "changed on disk since it was loaded; restart Sophicfire to load the new version (the old one stays in use)";
            out.push_back(keep);
            continue;
        }
        auto fail = [&](const std::string& why) {
            s.error = why;
            logLine(s.file + ": " + why);
            out.push_back(s);
        };
        if (s.sha256.empty()) {
            fail("could not be read");
            continue;
        }
        if (!builtIn) {
            bool trusted = false;
            try {
                trusted = st.trust && st.trust(file, s.sha256);
            } catch (...) {
                trusted = false;
            }
            if (!trusted) {
                fail("not loaded: not trusted (a native pack runs its own code; Sophicfire loads it only after you say yes)");
                continue;
            }
        }
        std::string why;
        void* h = openLibrary(file, why);
        if (!h) {
            fail(why);
            continue;
        }
        auto api = reinterpret_cast<SfPackApiFn>(symbol(h, SF_NODE_PACK_API_SYMBOL));
        if (!api) {
            closeHandle(h);
            fail(std::string("not a Sophicfire node pack: the symbol ") + SF_NODE_PACK_API_SYMBOL + " is missing");
            continue;
        }
        uint32_t version = 0;
        try {
            version = api();
        } catch (...) {
            closeHandle(h);
            fail(std::string(SF_NODE_PACK_API_SYMBOL) + " threw an exception");
            continue;
        }
        if (version != SF_NODE_API_VERSION) {
            closeHandle(h);
            fail("built for node API version " + std::to_string(version) + "; this Sophicfire supports version " + std::to_string(SF_NODE_API_VERSION) +
                 " (ask for a build of the pack for this version)");
            continue;
        }
        auto entry = reinterpret_cast<SfPackEntryFn>(symbol(h, SF_NODE_PACK_ENTRY_SYMBOL));
        if (!entry) {
            closeHandle(h);
            fail(std::string("the symbol ") + SF_NODE_PACK_ENTRY_SYMBOL + " is missing");
            continue;
        }
        const SfPackInfo* info = nullptr;
        try {
            info = entry(&host());
        } catch (const std::exception& e) {
            fail(std::string("threw an exception while registering: ") + e.what());
            continue;  // not closed: code of it may still be on the stack's unwind tables; it stays mapped
        } catch (...) {
            fail("threw an exception while registering");
            continue;
        }
        if (!info) {
            closeHandle(h);
            fail("the pack refused to load (it gave no description)");
            continue;
        }
        auto lib = std::make_shared<Lib>();
        lib->handle = h;
        lib->file = file;
        const std::string bad = checkInfo(info, *lib);
        if (!bad.empty()) {
            if (info->struct_size >= sizeof(SfPackInfo) && info->shutdown) try {
                    info->shutdown();
                } catch (...) {
                }
            closeHandle(h);
            fail(bad);
            continue;
        }
        lib->name = str(info->name);
        lib->shutdown = info->shutdown;
        s.name = lib->name;
        s.version = str(info->version);
        s.description = str(info->description);
        if (names.count(lib->name)) {
            if (lib->shutdown) try {
                    lib->shutdown();
                } catch (...) {
                }
            closeHandle(h);
            fail("a pack called \"" + lib->name + "\" is loaded already");
            continue;
        }
        names.insert(lib->name);
        Pending p;
        p.lib = lib;
        p.info = info;
        p.status = out.size();
        for (uint32_t i = 0; i < info->dependency_count; ++i) p.deps.emplace_back(str(info->dependencies[i].name), str(info->dependencies[i].min_version));
        out.push_back(s);
        pending.push_back(std::move(p));
    }

    // Dependencies: register the packs whose dependencies are met, until none more can be.
    std::map<std::string, std::string> have;  // name -> version
    for (const NativePackStatus& s : st.statuses)
        if (s.loaded) have[s.name] = s.version;
    std::vector<bool> done(pending.size(), false);
    for (bool more = true; more;) {
        more = false;
        for (size_t i = 0; i < pending.size(); ++i) {
            if (done[i]) continue;
            Pending& p = pending[i];
            bool met = true;
            for (const auto& [name, need] : p.deps) {
                if (name == "sophicfire") met = met && versionAtLeast(DNURBS_APP_VERSION, need);
                else met = met && have.count(name) && versionAtLeast(have[name], need);
            }
            if (!met) continue;
            done[i] = true;
            more = true;
            NativePackStatus& s = out[p.status];
            p.lib->open = true;
            for (size_t k = 0; k < p.lib->kinds.size(); ++k) {
                const SfKindInfo& ki = p.info->kinds[k];
                const std::string& key = p.lib->kinds[k].key;
                registerKind(makeKind(p.lib, k, ki, p.lib->name));
                st.descriptions[key] = str(ki.description);
                st.help[key] = str(ki.help);
                st.icons[key] = str(ki.icon_svg);
                s.kinds.push_back(key);
            }
            s.loaded = true;
            have[s.name] = s.version;
            st.libs.push_back(p.lib);
        }
    }
    for (size_t i = 0; i < pending.size(); ++i) {
        if (done[i]) continue;
        Pending& p = pending[i];
        std::string why;
        for (const auto& [name, need] : p.deps) {
            const bool ok = name == "sophicfire" ? versionAtLeast(DNURBS_APP_VERSION, need) : (have.count(name) && versionAtLeast(have[name], need));
            if (!ok) why += (why.empty() ? "" : ", ") + name + (need.empty() ? "" : " " + need + " or later") + (name == "sophicfire" ? " (this is " DNURBS_APP_VERSION ")" : "");
        }
        if (p.lib->shutdown) try {
                p.lib->shutdown();
            } catch (...) {
            }
        closeHandle(p.lib->handle);
        p.lib->handle = nullptr;
        out[p.status].error = "needs " + why;
        logLine(out[p.status].file + ": needs " + why);
    }
    // Keep earlier loaded packs that were not found again (their kinds are still registered).
    for (const NativePackStatus& s : st.statuses)
        if (s.loaded && std::none_of(out.begin(), out.end(), [&](const NativePackStatus& o) { return o.file == s.file; })) out.push_back(s);
    st.statuses = out;
    return out;
}

const std::vector<NativePackStatus>& nativePacks() { return state().statuses; }

void unloadNativePacks()
{
    State& st = state();
    for (auto& lib : st.libs) {
        if (!lib->open.exchange(false)) continue;
        if (lib->shutdown) try {
                lib->shutdown();
            } catch (...) {
            }
        closeHandle(lib->handle);
        lib->handle = nullptr;
    }
    st.libs.clear();
    for (NativePackStatus& s : st.statuses) s.loaded = false;
}

std::string nativeKindDescription(const std::string& key)
{
    const auto it = state().descriptions.find(key);
    return it == state().descriptions.end() ? std::string() : it->second;
}
std::string nativeKindHelp(const std::string& key)
{
    const auto it = state().help.find(key);
    return it == state().help.end() ? std::string() : it->second;
}
std::string nativeKindIcon(const std::string& key)
{
    const auto it = state().icons.find(key);
    return it == state().icons.end() ? std::string() : it->second;
}

}  // namespace dn::nodes
