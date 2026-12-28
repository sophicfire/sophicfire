// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "GlPrograms.h"
#include "GlShaded.h"

#include <QMatrix3x3>
#include <QMatrix4x4>
#include <QOpenGLBuffer>
#include <QCoreApplication>
#include <QOpenGLContext>
#include <QTimer>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QVector2D>
#include <QVector3D>
#include <QVector4D>
#include <algorithm>

#include <QOpenGLExtraFunctions>
#include <QVector4D>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <functional>
#include <mutex>
#include <tuple>

#include "GlSdf.h"
#include "core/CacheRegistry.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "core/SdfGlsl.h"
#include "core/SystemMemory.h"
#include <chrono>
#include <deque>
#include <cstdio>
#include <cstdlib>

// Roadmap 15, item 3 (2026-12-25): what is on the card is kept once for all the views whose contexts share objects (the
// views of one window: Qt makes their contexts share). Measured before: a mesh of 500,000 faces kept its lines four
// times, once a view (53.5 MB each). Each view's renderer holds a reference; the first to need a buffer fills it, the
// others find it here by what it was made from and by the context group it lives in; it goes when the last lets go
// (QOpenGLBuffer frees it in whichever context of the group is current, or when one next is). Used on the GUI thread.
namespace {
const void* cardGroup() { return QOpenGLContextGroup::currentContextGroup(); }
template <typename T>
class CardShare {
public:
    // The entry for `what` in the current group, if one lives and `same` says it is still that thing's.
    template <typename Same>
    std::shared_ptr<T> find(const void* what, Same same)
    {
        const auto it = m_held.find({what, cardGroup()});
        if (it == m_held.end()) return nullptr;
        auto held = it->second.lock();
        return held && same(*held) ? held : nullptr;
    }
    void keep(const void* what, const std::shared_ptr<T>& entry)
    {
        m_held[{what, cardGroup()}] = entry;
        dn::sweepGoneAsItGrows(m_held, m_sweptAt, [](const auto& v) { return v.expired(); });
    }

private:
    std::map<std::pair<const void*, const void*>, std::weak_ptr<T>> m_held;
    size_t m_sweptAt = 0;
};
}  // namespace

struct GlShadedRenderer::Cached {
    std::weak_ptr<const dn::DisplayMesh> mesh;
    ON_3dPoint centre;
    ON_BoundingBox box;
    QOpenGLBuffer vertices{QOpenGLBuffer::VertexBuffer};
    QOpenGLBuffer indices{QOpenGLBuffer::IndexBuffer};
    int indexCount = 0;
    int poleCount = 0;  // card 77M: indices after those, DisplayMesh::poleFlats
    QOpenGLBuffer edges{QOpenGLBuffer::IndexBuffer};  // the faces' edges, two indices each (made when first asked for)
    int edgeCount = -1;
    size_t bytes = 0;  // card MEM1: vertices and indices on the card
    // Card SCULPT-AI-P (liveCached): the move whose points are on the card, how many points, and the draw that last used it.
    long liveFrame = 0;
    size_t liveVertices = 0;
    long used = 0;
};

struct GlShadedRenderer::Merged {
    std::vector<std::weak_ptr<const dn::DisplayMesh>> meshes;  // what it was made from, to tell a reused address
    ON_3dPoint origin;  // its points are relative to this
    QOpenGLBuffer vertices{QOpenGLBuffer::VertexBuffer};  // x, y, z, normal, r, g, b, a a point
    QOpenGLBuffer indices{QOpenGLBuffer::IndexBuffer};
    int indexCount = 0;
    size_t bytes = 0;
    std::uint64_t used = 0;  // the draw it was last used in
};

namespace GlClip {
namespace {
std::vector<ON_PlaneEquation>& state()
{
    static std::vector<ON_PlaneEquation> planes;
    return planes;
}
}  // namespace
void set(std::vector<ON_PlaneEquation> planes)
{
    if (planes.size() > 8) planes.resize(8);
    state() = std::move(planes);
}
const std::vector<ON_PlaneEquation>& planes() { return state(); }
void apply(QOpenGLShaderProgram& program, const ON_Xform& local, bool on)
{
    QVector4D v[8];
    static const std::vector<ON_PlaneEquation> none;
    const auto& ps = on ? state() : none;
    for (size_t i = 0; i < ps.size() && i < 8; ++i) {
        const double e[4] = {ps[i].x, ps[i].y, ps[i].z, ps[i].d};
        double out[4] = {0, 0, 0, 0};
        for (int j = 0; j < 4; ++j)
            for (int k = 0; k < 4; ++k) out[j] += e[k] * local.m_xform[k][j];
        v[i] = QVector4D(float(out[0]), float(out[1]), float(out[2]), float(out[3]));
    }
    program.setUniformValueArray("clipPlanes", v, 8);
    program.setUniformValue("clipCount", int(std::min<size_t>(ps.size(), 8)));
}
const char* const kGlsl = R"(
        uniform vec4 clipPlanes[8];
        uniform int clipCount;
        bool clippedAt(vec3 p) {
            for (int i = 0; i < clipCount; ++i)
                if (dot(clipPlanes[i], vec4(p, 1.0)) > 0.0) return true;
            return false;
        })";
}  // namespace GlClip

namespace {
// The hardware clip distances on for as many planes as are set (the shaded vertex shader writes all eight).
void enableClipDistances(bool on)
{
    QOpenGLFunctions* f = QOpenGLContext::currentContext()->functions();
    const int n = on ? int(GlClip::planes().size()) : 8;
    for (int i = 0; i < n; ++i) on ? f->glEnable(GLenum(0x3000 + i)) : f->glDisable(GLenum(0x3000 + i));  // GL_CLIP_DISTANCE0 + i
}
}  // namespace

GlShadedRenderer::GlShadedRenderer() = default;
GlShadedRenderer::~GlShadedRenderer() = default;

namespace {
// One vertex shader for both: the clip position, the normal turned with the move, and (for the screen effects) both
// as the camera sees them.
const char* kShadedVertex = R"(
        #version 330 core
        layout(location = 0) in vec3 pos;
        layout(location = 1) in vec3 normal;
        // Card 77K: instanced draws (many items of one mesh, a cloner's clones): each instance's points to the batch's
        // frame (locations 2-5) and its colour and alpha (6), when `instanced` is on.
        layout(location = 2) in mat4 iModel;
        layout(location = 6) in vec4 iColour;
        uniform int instanced;
        flat out vec4 vInst;
        uniform mat4 clip;
        uniform mat3 turn;      // the move's turning part, for the normals
        uniform mat4 toView;    // geometry pass: the item's points to the camera's frame
        uniform mat3 viewTurn;  // geometry pass: world directions to the camera's frame
        uniform vec4 clipPlanes[8];  // clipping planes in the item's frame (GlClip); kept where <= 0
        uniform int clipCount;
        uniform mat4 sunClip;   // shadows: the item's points to the sun's clip space
        uniform float sunOffset;  // shadows: how far each point is moved along its normal before it is looked up (a texel)
        uniform float edgeLift;   // a frame's edges: depth taken off (in clip space, times w)
        out vec3 vNormal;
        out vec3 vViewPos;
        out vec4 vSun;
        out vec3 vLocal;  // FlatShade: the point in the item's frame
        out float gl_ClipDistance[8];
        void main() {
            vec3 p = pos;
            vec3 nrm = normal;
            if (instanced != 0) {
                p = (iModel * vec4(pos, 1.0)).xyz;
                nrm = transpose(inverse(mat3(iModel))) * normal;
                vInst = iColour;
                vNormal = nrm;
            } else {
                vInst = vec4(0.0);
                vNormal = turn * normal;
            }
            vLocal = p;
            vViewPos = (toView * vec4(p, 1.0)).xyz;
            // Looked up a little out from the face, on the side the sun is (修正 2026-11-24, the user: an open surface lit
            // on its back came out striped, its points pushed away from the sun and shadowing themselves), and further
            // out where the sun only grazes it (the depth changes faster across a texel there).
            float nl = length(nrm);
            vec3 nn = nl > 1e-9 ? nrm / nl : vec3(0.0);
            vec3 deeper = vec3(sunClip[0][2], sunClip[1][2], sunClip[2][2]);  // away from the sun, in the item's frame
            float dl = length(deeper);
            float c = dl > 1e-12 ? -dot(nn, deeper) / dl : 1.0;
            float graze = sqrt(max(0.0, 1.0 - c * c));
            vSun = sunClip * vec4(p + (c < 0.0 ? -nn : nn) * sunOffset * (1.0 + 2.0 * graze), 1.0);
            gl_Position = clip * vec4(p, 1.0);
            gl_Position.z -= edgeLift * gl_Position.w;  // a frame's edges a little nearer than the faces they lie on
            for (int i = 0; i < 8; ++i) gl_ClipDistance[i] = i < clipCount ? -dot(clipPlanes[i], vec4(p, 1.0)) : 1.0;
        })";

QMatrix4x4 toQt(const ON_Xform& m)
{
    float values[16];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) values[r * 4 + c] = float(m.m_xform[r][c]);
    return QMatrix4x4(values);
}

QMatrix3x3 normalTurn(const ON_Xform& move)
{
    // Normals turned with the move (its inverse transpose, for a stretch); unit again in the shader.
    ON_Xform nx = move;
    nx.Invert();
    nx.Transpose();
    float turn[9];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) turn[r * 3 + c] = float(nx.m_xform[r][c]);
    return QMatrix3x3(turn);
}
}  // namespace

// Card 77M (LineHide): whether the faces hide a line at `at` (its middle, widget pixels from the bottom left), `z` its
// distance along the view there (1 / it in perspective, which changes evenly along the line on screen).
static const char* const kLineHide = R"(
        uniform sampler2D places;
        uniform sampler2D facing;
        uniform int hideLines;
        uniform float hideTolerance;
        uniform float hideRatio;
        uniform vec2 hideStep;
        uniform int hidePersp;
        // How far the point at distance z seen at `mid` is from the plane of the face at texel q (its place: s).
        float offPlane(vec2 mid, float z, ivec2 q, vec4 s) {
            vec2 on = mid - (vec2(q) + 0.5);
            vec3 p = hidePersp == 1 ? vec3((s.xy / s.z + on * hideStep) * z, z) : vec3(s.xy + on * hideStep, z);
            return abs(dot(p - s.xyz, texelFetch(facing, q, 0).xyz));
        }
        // How far off the plane of a face of its own still counts as on it: more where the face is nearly edge on, as at
        // a curved sheet's far border, where the triangles beside the line lie at slightly other angles.
        float nearPlane(ivec2 q, vec4 s, float tol, float behind) {
            float turn = abs(dot(texelFetch(facing, q, 0).xyz, hidePersp == 1 ? normalize(s.xyz) : vec3(0.0, 0.0, 1.0)));
            if (turn >= 0.35) return 0.4 * tol;
            // Only on a face that bends there: its neighbours lie at slightly other angles. A flat one has one plane, and a
            // line a little behind it (a hinge's knuckles under the lid) is hidden.
            vec3 n = texelFetch(facing, q, 0).xyz;
            for (int i = 0; i < 8; ++i) {
                ivec2 r = clamp(q + ivec2(i < 4 ? (i % 2 == 0 ? 1 : -1) : 0, i < 4 ? 0 : (i % 2 == 0 ? 1 : -1)) * (i % 4 < 2 ? 1 : 3), ivec2(0), textureSize(facing, 0) - 1);
                float same = dot(n, texelFetch(facing, r, 0).xyz);
                if (same > 0.95 && same < 0.9995) return clamp(0.12 * behind, 0.4 * tol, 5.0 * tol);
            }
            return 0.4 * tol;
        }
        // How far off a face a curve still counts as drawn on it (card 77M): more on a broad, gently bent one, whose mesh
        // lies a little over the curve; not on a thin pipe, or the curve it was made along shows through its wall.
        float onSheet(ivec2 q, float tol) {
            vec3 n = texelFetch(facing, q, 0).xyz;
            for (int i = 0; i < 4; ++i) {
                ivec2 r = clamp(q + ivec2(i < 2 ? i * 8 - 4 : 0, i < 2 ? 0 : i * 8 - 20), ivec2(0), textureSize(facing, 0) - 1);
                if (dot(n, texelFetch(facing, r, 0).xyz) < 0.97) return 0.4 * tol;
            }
            return 2.0 * tol;
        }
        // How far along the view the plane of the face at texel q is at `mid`, at most `most` behind the texel's own place.
        float reach(vec2 mid, ivec2 q, vec4 s, float most) {
            vec2 on = mid - (vec2(q) + 0.5);
            vec3 n = texelFetch(facing, q, 0).xyz;
            float z;
            if (hidePersp == 1) {
                float turn = dot(n, vec3(s.xy / s.z + on * hideStep, 1.0));
                z = abs(turn) > 1e-6 ? dot(n, s.xyz) / turn : s.z;
            } else z = abs(n.z) > 1e-6 ? s.z - dot(n.xy, on * hideStep) / n.z : s.z;
            return clamp(z, s.z, s.z + most);
        }
        bool hiddenLine(vec2 at, float zIn, float owner, float halfWidth, float loose) {
            if (hideLines == 0) return false;
            bool sheet = owner < -0.5;  // a single open face's border: drawn where it lies on another's face, as a curve
            owner = abs(owner);
            float z = hidePersp == 1 ? 1.0 / max(zIn, 1e-30) : zIn;
            ivec2 last = textureSize(places, 0) - 1;
            vec2 mid = at * hideRatio;
            vec4 c = texelFetch(places, clamp(ivec2(floor(mid)), ivec2(0), last), 0);
            // Five by five points, no farther apart than a pixel and a half, so a face a pixel or two wide is not missed.
            float r = 0.5 * max(halfWidth * hideRatio + 0.5, 1.0);
            // Deep behind the faces there and all round: hidden, with five looks instead of twenty-five (most lines of a
            // dense model; one of 740 000 faces took 26 ms a frame without this, 18 with).
            if (c.w > 0.5 && z > c.z + 12.0 * (hidePersp == 1 ? hideTolerance * c.z : hideTolerance) + loose) {
                bool deep = true;
                for (int i = 0; deep && i < 4; ++i) {
                    ivec2 q = ivec2(floor(mid + 2.0 * r * vec2(i % 2 == 0 ? -1.0 : 1.0, i < 2 ? -1.0 : 1.0)));
                    vec4 s = texelFetch(places, clamp(q, ivec2(0), last), 0);
                    deep = s.w > 0.5 && z > s.z + 12.0 * (hidePersp == 1 ? hideTolerance * s.z : hideTolerance) + loose;
                }
                if (deep) return true;
            }
            // The face at the middle itself well in front, the line not in its plane: hidden, whatever is beside. Its own
            // faces need be farther off: on a curved one the triangle beside the line turns away a little, and not an
            // outline's (loose > 0), whose neighbours are nearly edge on.
            bool mine = abs(c.w - owner) < 0.5;
            bool away = false;
            if (c.w > 0.5 && !(mine && loose > 0.0)) {
                float tol = hidePersp == 1 ? hideTolerance * c.z : hideTolerance;
                if (z > c.z + 0.5 * tol && offPlane(mid, z, ivec2(floor(mid)), c) > (owner < 0.5 ? onSheet(ivec2(floor(mid)), tol) : !mine ? 0.6 * tol : nearPlane(ivec2(floor(mid)), c, tol, z - c.z))) away = true;
            }
            if (away && !mine) return true;
            bool front = true;
            for (int n = 0; n < 25; ++n) {
                int i = (n + 12) % 25;  // the middle first: one look is enough for most lines that show
                vec2 d = vec2(float(i % 5 - 2), float(i / 5 - 2)) * r;
                ivec2 q = ivec2(floor(mid + d));
                if (any(lessThan(q, ivec2(0))) || any(greaterThan(q, last))) continue;
                vec4 s = texelFetch(places, q, 0);
                // A line a pixel from where nothing stands before it lies at the form's border, though a sliver of face
                // too thin for any pixel may be all that shows there: a ridge with its far side nearly edge on, a
                // sheet's far corner.
                bool near = owner > 0.5 && i % 5 > 0 && i % 5 < 4 && i / 5 > 0 && i / 5 < 4;
                if (s.w < 0.5) {
                    if (near) return false;
                    continue;
                }
                float tol = hidePersp == 1 ? hideTolerance * s.z : hideTolerance;
                // Not where it is the same plane going on from the middle, which nearly edge on goes back a good deal in a
                // pixel (the underside of a lid, the hinge's knuckles just above it).
                if (near && s.z > z + 2.0 * tol && !(away && abs(dot(s.xyz - c.xyz, texelFetch(facing, ivec2(floor(mid)), 0).xyz)) < 0.2 * tol)) return false;
                if (away) continue;
                if (z >= s.z - 0.5 * tol) front = false;
                if (sheet && z <= s.z + tol) return false;
                if (owner < 0.5 || abs(s.w - owner) < 0.5) {
                    // An outline: from where that face reaches at the line's middle, not at the point beside it (a face
                    // sloping away goes back a good deal in a pixel; a ridge's outline came out dotted).
                    if (z <= (loose > 0.0 ? reach(mid, q, s, 8.0 * tol) : s.z) + tol + loose) return false;
                    // The face rising steeply to the line or away from it: whether the line's point is in its plane.
                    // A curve belongs to no face: one drawn on a surface may lie a little under its mesh.
                    if (offPlane(mid, z, q, s) <= (owner < 0.5 ? onSheet(q, tol) : nearPlane(q, s, tol, z - s.z))) return false;
                }
            }
            return away || !front;
        }
)";
namespace {
void setLineHide(QOpenGLShaderProgram& p, const LineHide& h, bool perspective)
{
    p.setUniformValue("hideLines", h.places ? 1 : 0);
    p.setUniformValue("hideTolerance", h.tolerance);
    p.setUniformValue("hideRatio", h.ratio);
    p.setUniformValue("hideStep", h.step[0], h.step[1]);
    p.setUniformValue("hidePersp", perspective ? 1 : 0);
    p.setUniformValue("places", 2);
    p.setUniformValue("facing", 3);
    auto* f = QOpenGLContext::currentContext()->functions();
    f->glActiveTexture(GL_TEXTURE3);
    f->glBindTexture(GL_TEXTURE_2D, h.normals);
    f->glActiveTexture(GL_TEXTURE2);
    f->glBindTexture(GL_TEXTURE_2D, h.places);
    f->glActiveTexture(GL_TEXTURE0);
}
void endLineHide(const LineHide& h)
{
    if (!h.places) return;
    auto* f = QOpenGLContext::currentContext()->functions();
    f->glActiveTexture(GL_TEXTURE3);
    f->glBindTexture(GL_TEXTURE_2D, 0);
    f->glActiveTexture(GL_TEXTURE2);
    f->glBindTexture(GL_TEXTURE_2D, 0);
    f->glActiveTexture(GL_TEXTURE0);
}
// The row of `view` giving the distance along it, for points in the frame `local` places.
QVector4D alongView(const ON_Xform& view, const ON_Xform& local)
{
    const ON_Xform m = view * local;
    return QVector4D(float(m.m_xform[2][0]), float(m.m_xform[2][1]), float(m.m_xform[2][2]), float(m.m_xform[2][3]));
}
}  // namespace

void GlShadedRenderer::initialize()
{
    bool fresh1 = false;
    m_program = sharedGlProgram("shaded.1", fresh1);  // one for all the views of the window (GlPrograms.h)
    if (fresh1) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
    m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, kShadedVertex);
    m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, R"(
        #version 330 core
        in vec3 vNormal;
        uniform vec3 colour;
        uniform vec3 light;
        uniform vec2 shade;  // ambient, diffuse
        uniform float alpha;
        uniform float backShade;
        uniform int backTint;
        uniform vec3 backColour;
        uniform int shadowOn;
        uniform float shadowStrength;
        uniform sampler2D shadowMap;
        uniform int flatShade;  // FlatShade: the triangle's own plane, not the smoothed normals
        uniform mat3 turn;
        uniform int glossy;     // the Balloon display mode (docs/commands/balloon.md)
        uniform int persp;
        uniform vec3 eye;       // perspective: the camera's eye; parallel: the way it looks
        uniform vec3 camUp;
        uniform mat4 toWorld;   // the item's points to the world
        in vec4 vSun;
        in vec3 vLocal;
        flat in vec4 vInst;     // card 77K: an instance's colour and alpha
        uniform int instanced;
        out vec4 fragColor;
        uniform int edgeOnly;     // a frame's edges: one colour, unlit
        uniform vec4 edgeColour;
        // Card 65D: a material's texture, procedural (our own): the item's pattern and variant (DiagramMaterials.h
        // patternCode), its points to the world, model units a metre.
        uniform int pattern;
        uniform int variant;
        uniform float metre;
        float hash21(vec2 p) {
            p = fract(p * vec2(123.34, 456.21));
            p += dot(p, p + 45.32);
            return fract(p.x * p.y);
        }
        // Fades a pattern out where its repeats come closer than a few pixels (a far wall evens out, no shimmer).
        float crowd(float x) { return 1.0 - smoothstep(0.12, 0.35, max(fwidth(x), 1e-6)); }
        // A joint at each whole x, w wide (in x's units), smooth over a pixel.
        float joint(float x, float w) {
            float fw = max(fwidth(x), 1e-6);
            float d = abs(fract(x + 0.5) - 0.5);
            return (1.0 - smoothstep(0.5 * w, 0.5 * w + fw, d)) * crowd(x);
        }
        // How much darker (joints, grooves, holes) and how much lighter or darker the piece is (-0.5..0.5), at a point
        // in metres on a face whose normal is n: u level along the face, v up it (or up the slope; on a level face y).
        vec2 material(vec3 wp, vec3 n) {
            bool level = abs(n.z) >= 0.95;
            vec3 u = level ? normalize(vec3(1.0, 0.0, 0.0) - n * n.x) : normalize(cross(vec3(0.0, 0.0, 1.0), n));
            vec3 v = cross(n, u);
            float a = dot(wp, u), b = dot(wp, v);
            if (pattern == 1) {  // brick
                if (variant == 4) {  // wapan: reclaimed bricks and tiles, rows and pieces of many sizes and tones
                    float band = floor(b / 0.6);
                    float y = b / 0.1 + 0.4 * hash21(vec2(band, 3.0));
                    float row = floor(y);
                    float len = mix(0.12, 0.42, hash21(vec2(row, 7.0)));
                    float x = a / len + hash21(vec2(row, 9.0));
                    float j = max(joint(y, 0.012 / 0.1), joint(x, 0.012 / len) * crowd(y));
                    return vec2(j * 0.5, (hash21(vec2(floor(x), row)) - 0.5) * 0.55);
                }
                float c = 0.075, L = 0.225, H = 0.1125;
                float y = b / c;
                float row = floor(y);
                float odd = mod(row, 2.0);
                float bj = joint(y, 0.01 / c);
                float x, w;
                if (variant == 1) {  // flemish: a header and a stretcher in every course, centred over each other
                    float U = L + H;
                    float s = fract(a / U + odd * 0.5) * U;
                    float d = min(min(s, abs(s - L)), U - s);
                    float hj = (1.0 - smoothstep(0.005, 0.005 + fwidth(a), d)) * crowd(a / H);
                    float id = floor(a / U + odd * 0.5) * 2.0 + step(L, s);
                    return vec2(max(bj, hj * crowd(y)) * 0.5, (hash21(vec2(id, row)) - 0.5) * 0.2);
                }
                if (variant == 2 && odd > 0.5) x = a / H + 0.5, w = 0.01 / H;  // english: a course of headers
                else if (variant == 3) x = a / L, w = 0.01 / L;                // stack
                else x = a / L + (variant == 2 ? 0.0 : odd * 0.5), w = 0.01 / L;  // running bond
                return vec2(max(bj, joint(x, w) * crowd(y)) * 0.5, (hash21(vec2(floor(x), row)) - 0.5) * 0.2);
            }
            if (pattern == 2) {  // stone: uneven courses with staggered joints, or thin layers
                if (variant == 1) {
                    float y = b / 0.065;
                    float row = floor(y);
                    float len = mix(0.8, 2.2, hash21(vec2(row, 5.0)));
                    float x = a / len + hash21(vec2(row, 6.0));
                    float j = max(joint(y, 0.004 / 0.065), joint(x, 0.006 / len) * crowd(y) * step(0.5, hash21(vec2(floor(x), row))));
                    return vec2(j * 0.45, (hash21(vec2(row, 2.0)) - 0.5) * 0.32);
                }
                float y = b / 0.45;
                float row = floor(y);
                float len = mix(0.6, 1.3, hash21(vec2(row, 5.0)));
                float x = a / len + hash21(vec2(row, 6.0));
                float j = max(joint(y, 0.008 / 0.45), joint(x, 0.008 / len) * crowd(y));
                return vec2(j * 0.45, (hash21(vec2(floor(x), row)) - 0.5) * 0.18);
            }
            if (pattern == 3 || pattern == 4) {  // timber: slats with shadowed gaps, or boards with their grain
                float across = variant == 1 ? b : a, along = variant == 1 ? a : b;
                if (pattern == 3) {
                    float x = across / 0.12;
                    float s = fract(x);
                    float gap = smoothstep(0.58, 0.64, s) * (1.0 - smoothstep(0.95, 1.0, s)) * crowd(x);
                    return vec2(gap * 0.6, (hash21(vec2(floor(x), 1.0)) - 0.5) * 0.14);
                }
                float x = across / 0.15;
                float board = floor(x);
                float grain = sin(across * 190.0 + 2.5 * sin(along * 1.3 + board * 7.0) + board * 3.0);
                float tone = (hash21(vec2(board, 1.0)) - 0.5) * 0.14 + 0.06 * grain * crowd(across * 60.0);
                return vec2(joint(x, 0.006 / 0.15) * 0.5, tone);
            }
            if (pattern == 5) {  // fair-faced concrete: the formwork grid and its tie holes; or board marks
                if (variant == 1) {
                    float y = b / 0.1;
                    float j = max(joint(y, 0.004 / 0.1) * 0.6, joint(a / 2.4, 0.008 / 2.4));
                    return vec2(j * 0.35, (hash21(vec2(floor(y), 4.0)) - 0.5) * 0.08);
                }
                float x = a / 1.8, y = b / 0.9;
                float j = max(joint(x, 0.006 / 1.8), joint(y, 0.006 / 0.9));
                vec2 t = (vec2(fract(a / 0.6), fract(b / 0.45)) - 0.5) * vec2(0.6, 0.45);
                float hole = (1.0 - smoothstep(0.012, 0.012 + fwidth(a), length(t))) * crowd(a / 0.6) * crowd(b / 0.45);
                float tone = (hash21(vec2(floor(x), floor(y))) - 0.5) * 0.07 + (hash21(floor(vec2(a, b) / 0.15)) - 0.5) * 0.03 * crowd(a / 0.15);
                return vec2(max(j * 0.35, hole * 0.65), tone);
            }
            if (pattern == 6) {  // tiles: rows down the slope, curved (dark valleys), courses across
                float x = a / 0.2, y = b / 0.25;
                float valley = 0.5 + 0.5 * cos(6.2831853 * x);
                float j = max(valley * valley * 0.7 * crowd(x), joint(y, 0.015 / 0.25) * 0.8);
                return vec2(j * 0.5, (hash21(vec2(floor(x), floor(y))) - 0.5) * 0.12);
            }
            if (pattern == 7) {  // metal panels: a standing seam every half metre
                float x = a / 0.5;
                return vec2(joint(x, 0.025 / 0.5) * 0.4, (hash21(vec2(floor(x), 8.0)) - 0.5) * 0.05);
            }
            return vec2(0.0);
        }
        // Card 66C: a jewelry metal with its finish (pattern 9; variant 0 polished, 1 matte, 2 hammered, 3 brushed,
        // 4 sandblast, 5 oxidised), at a point wp (model units) with normal n. Our own: the metal reflects a soft studio in
        // its own colour; a finish changes how sharp the reflection is and bends the normal (a hammer's facets, a brush's
        // streaks) or adds grain; oxidised darkens it in blotches. Sizes in millimetres.
        vec3 metalLook(vec3 c, vec3 n, vec3 wp) {
            vec3 p = wp / metre * 1000.0;
            bool level = abs(n.z) >= 0.95;
            vec3 u = level ? normalize(vec3(1.0, 0.0, 0.0) - n * n.x) : normalize(cross(vec3(0.0, 0.0, 1.0), n));
            vec3 w = cross(n, u);
            vec2 q = vec2(dot(p, u), dot(p, w));
            vec3 nb = n;
            float gloss = 1.0, dark = 0.0, grain = 0.0;
            if (variant == 2) {  // hammered: each facet a shallow dish, its normal tipped towards its edge
                vec2 g = q / 1.6;
                vec2 ci = floor(g);
                vec2 best = vec2(0.0);
                float bd = 9.0;
                for (int i = -1; i <= 1; ++i)
                    for (int j = -1; j <= 1; ++j) {
                        vec2 cc = ci + vec2(float(i), float(j));
                        vec2 pt = cc + 0.1 + 0.8 * vec2(hash21(cc), hash21(cc + 17.0));
                        vec2 d = g - pt;
                        float dd = dot(d, d);
                        if (dd < bd) {
                            bd = dd;
                            best = d;
                        }
                    }
                nb = normalize(n + (u * best.x + w * best.y) * 0.22 * crowd(g.x));
                gloss = 0.8;
            } else if (variant == 3) {  // brushed: streaks along u, the reflection drawn out across them
                // Fine lines fade with distance; the bands of a few of them (the wheel's passes) stay.
                float s = q.y / 0.08, sb = q.y / 0.45;
                float h = mix(0.5, hash21(vec2(floor(s), 3.0)), crowd(s)) * 0.5 + hash21(vec2(floor(sb), 5.0)) * 0.5;
                grain = (h - 0.5) * 0.45;
                nb = normalize(n + w * (h - 0.5) * 0.3 * crowd(sb));
                gloss = 0.5;
            } else if (variant == 1) {  // matte
                vec2 g = q / 0.08;
                grain = (hash21(floor(g)) - 0.5) * 0.08 * crowd(g.x);
                gloss = 0.22;
            } else if (variant == 4) {  // sandblast: a frosted grain
                vec2 g = q / 0.05;
                grain = (hash21(floor(g)) - 0.5) * 0.35 * crowd(g.x);
                gloss = 0.0;
            } else if (variant == 5) {  // oxidised: dark, in blotches
                float b = hash21(floor(q / 0.9)) * 0.6 + hash21(floor(q / 0.35)) * 0.4;
                dark = 0.15 + 0.3 * b * crowd(q.x / 0.35);  // the colour is darkened already (metals.json shade)
                gloss = 0.25;
            }
            vec3 v = persp != 0 ? normalize(eye - wp) : -normalize(eye);
            vec3 r = reflect(-v, nb);
            float up = dot(r, vec3(0.0, 0.0, 1.0));
            // A studio: brighter towards the top, a few soft boxes round it and darker gaps between them (so a facet or a
            // streak tipped a little catches a different part of it), the floor dark.
            float az = atan(r.y, r.x);
            float boxes = smoothstep(0.35, 0.85, cos(3.0 * az + 0.6)) * smoothstep(0.05, 0.4, up) * (1.0 - smoothstep(0.7, 0.95, up));
            vec3 sky = vec3(0.32 + 0.5 * smoothstep(-0.1, 0.95, up)) * (0.8 + 0.2 * cos(2.0 * az)) + vec3(0.75) * boxes;
            vec3 env = up < -0.02 ? mix(vec3(0.28, 0.28, 0.29), vec3(0.10, 0.10, 0.11), smoothstep(-0.02, -0.6, up)) : sky;
            env = mix(vec3(0.6), env, 0.2 + 0.8 * gloss);  // a rough finish sees the studio blurred
            float key = max(dot(r, light), 0.0);
            float diff = max(dot(nb, light), 0.0);
            vec3 lit = mix(c * (0.38 + 0.55 * diff), c * env * 1.08, 0.3 + 0.6 * gloss);
            lit += mix(c, vec3(1.0), 0.35) * pow(key, mix(6.0, 90.0, gloss)) * (0.25 + 0.9 * gloss);
            lit *= (1.0 - dark) * (1.0 + grain);
            return min(lit, vec3(1.0));
        }
        // How much of the sun reaches this point (0..1): the shadow map compared at nine points round it, so the edge
        // of a shadow is soft by a texel.
        float sunlit(vec3 n) {
            vec3 p = vSun.xyz / vSun.w * 0.5 + 0.5;
            if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0 || p.z > 1.0) return 1.0;
            // Slope-scaled: a face the sun grazes needs more room than one facing it (the user, 2026-11-16: curved faces
            // in the sun came out striped in triangles, shadowing themselves); the normal offset does most of it.
            float ndl = clamp(abs(dot(n, light)), 0.05, 1.0);
            float bias = min(0.0002 + 0.0004 * sqrt(1.0 - ndl * ndl) / ndl, 0.004);
            vec2 texel = 1.0 / vec2(textureSize(shadowMap, 0));
            float lit = 0.0;
            for (int i = -1; i <= 1; ++i)
                for (int j = -1; j <= 1; ++j)
                    lit += p.z - bias <= texture(shadowMap, p.xy + vec2(i, j) * texel).r ? 1.0 : 0.0;
            return lit / 9.0;
        }
        void main() {
            if (edgeOnly == 1) {
                fragColor = edgeColour;
                return;
            }
            float outAlpha = instanced != 0 ? vInst.a : alpha;
            vec3 nn = vNormal;
            if (flatShade == 1) {
                // The triangle's plane from how the point changes across the pixels, turned the way the mesh faces.
                vec3 f = turn * cross(dFdx(vLocal), dFdy(vLocal));
                if (dot(f, vNormal) < 0.0) f = -f;
                if (length(f) > 0.0) nn = f;
            }
            float len = length(nn);
            vec3 n = len > 1e-12 ? nn / len : vec3(0.0, 0.0, 1.0);
            if (!gl_FrontFacing) n = -n;
            float d = max(0.0, dot(n, light));
            if (shadowOn != 0 && d > 0.0) d *= mix(1.0 - shadowStrength, 1.0, sunlit(n));
            float k = (gl_FrontFacing ? 1.0 : backShade) * min(1.0, shade.x + shade.y * d);
            vec3 c = (!gl_FrontFacing && backTint != 0) ? backColour : instanced != 0 ? vInst.rgb : colour;
            if (pattern == 9 && metre > 0.0) {
                // Card 66C: a jewelry metal and its finish (in the shadow a little darker).
                vec3 wpm = (toWorld * vec4(vLocal, 1.0)).xyz;
                float sh = (shadowOn != 0 && d > 0.0) ? mix(1.0 - 0.5 * shadowStrength, 1.0, sunlit(n)) : 1.0;
                fragColor = vec4(metalLook(c, n, wpm) * (gl_FrontFacing ? 1.0 : backShade) * sh, outAlpha);
                return;
            }
            if (pattern != 0 && metre > 0.0) {
                // Card 65D: the material's texture over its colour (the face's own normal, not the side lit).
                vec3 wp = (toWorld * vec4(vLocal, 1.0)).xyz / metre;
                vec2 m = material(wp, len > 1e-12 ? nn / len : vec3(0.0, 0.0, 1.0));
                c = clamp(c * (1.0 + m.y) * (1.0 - m.x), 0.0, 1.0);
            }
            if (glossy != 0) {
                // A clear coat (balloon latex): the studio round the model reflected, more at grazing angles (Schlick),
                // and the soft box by the light as a broad highlight with a sharp core.
                vec3 wp = (toWorld * vec4(vLocal, 1.0)).xyz;
                vec3 v = persp != 0 ? normalize(eye - wp) : -normalize(eye);
                vec3 r = reflect(-v, n);
                float up = dot(r, vec3(0.0, 0.0, 1.0));
                vec3 sky = mix(vec3(0.55, 0.58, 0.62), vec3(0.98, 0.99, 1.0), smoothstep(-0.05, 0.6, up));
                vec3 env = up < -0.02 ? mix(vec3(0.30, 0.31, 0.33), vec3(0.12, 0.12, 0.13), smoothstep(-0.02, -0.6, up)) : sky;
                float key = max(dot(r, light), 0.0);
                vec3 side = normalize(light - 2.0 * dot(light, camUp) * camUp);  // the fill box, mirrored below the light
                float fill = max(dot(r, side), 0.0);
                float fres = 0.04 + 0.96 * pow(1.0 - max(dot(n, v), 0.0), 5.0);
                vec3 lit = c * (0.30 + 0.62 * d) + fres * env * 0.85;
                lit += vec3(1.0) * (0.55 * pow(key, 18.0) + 0.9 * pow(key, 220.0)) + vec3(0.9, 0.95, 1.0) * 0.25 * pow(fill, 12.0);
                fragColor = vec4(min(lit, vec3(1.0)), outAlpha);
                return;
            }
            fragColor = vec4(min(c * k, vec3(1.0)), outAlpha);
        })");
    if (!m_program->link()) qWarning("shaded mesh shader: %s", qPrintable(m_program->log()));
    }
    bool fresh2 = false;
    m_geometry = sharedGlProgram("shaded.2", fresh2);  // one for all the views of the window (GlPrograms.h)
    if (fresh2) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
    m_geometry->addShaderFromSourceCode(QOpenGLShader::Vertex, kShadedVertex);
    m_geometry->addShaderFromSourceCode(QOpenGLShader::Fragment, R"(
        #version 330 core
        in vec3 vNormal;
        in vec3 vViewPos;
        uniform mat3 viewTurn;
        uniform float owner;
        layout(location = 0) out vec4 outNormal;    // the normal facing the viewer, 1 where there is a face
        layout(location = 1) out vec4 outPosition;  // where the pixel's face is, in the camera's frame
        layout(location = 2) out vec4 outFlat;      // card 77M: the triangle's own direction (LineHide)
        void main() {
            float len = length(vNormal);
            vec3 n = viewTurn * (len > 1e-6 ? vNormal / len : vec3(0.0, 0.0, 1.0));
            if (!gl_FrontFacing) n = -n;
            outNormal = vec4(normalize(n), 1.0);
            outPosition = vec4(vViewPos, owner);
            vec3 flatN = cross(dFdx(vViewPos), dFdy(vViewPos));
            float flatLen = length(flatN);
            outFlat = vec4(flatLen > 0.0 ? flatN / flatLen : outNormal.xyz, 1.0);
        })");
    if (!m_geometry->link()) qWarning("shaded geometry shader: %s", qPrintable(m_geometry->log()));
    }
    bool fresh3 = false;
    m_contours = sharedGlProgram("shaded.3", fresh3);  // one for all the views of the window (GlPrograms.h)
    if (fresh3) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
    m_contours->addShaderFromSourceCode(QOpenGLShader::Vertex, R"(
        #version 330 core
        layout(location = 0) in vec3 pos;
        layout(location = 1) in vec3 normal;
        out vec3 gPos;
        out vec3 gNormal;
        void main() { gPos = pos; gNormal = normal; gl_Position = vec4(pos, 1.0); })");
    m_contours->addShaderFromSourceCode(QOpenGLShader::Geometry, R"(
        #version 330 core
        layout(triangles) in;
        layout(triangle_strip, max_vertices = 4) out;
        in vec3 gPos[];
        in vec3 gNormal[];
        uniform mat4 clip;
        uniform int persp;
        uniform vec3 eye;      // in the item's own frame
        uniform vec3 forward;  // in the item's own frame
        uniform vec2 size;
        uniform float halfWidth;
        uniform float liftA;
        uniform float lift;
        uniform float orthoShift;
        uniform float minW;
        uniform vec4 clipPlanes[8];
        uniform int clipCount;
        uniform float pencil;  // Artistic: wobble in pixels
        uniform float seed;
        uniform float outward;  // the line moved off the faces (part of its half width)
        uniform vec4 alongView;  // card 77M: the distance along the view
        out vec3 vAxis;          // the line's middle (pixels) and its distance (perspective: 1 / it)
        // How far the triangle reaches along the view either side of the line: the triangle next to it, which hides the
        // half that turns away, stands that much in front.
        flat out float vLoose;
        // A pencil's slow wobble, fixed to the screen (the same at a point both pieces of a line share).
        vec2 wobble(vec2 p) {
            return pencil * vec2(sin(p.y * 0.045 + seed) + 0.5 * sin(p.x * 0.11 + 2.3 * seed),
                                 cos(p.x * 0.045 + 1.7 * seed) + 0.5 * cos(p.y * 0.13 + seed)) / 1.5;
        }
        // Less a hair: points lying exactly on the outline (a sphere's mesh seen straight from the side) count as facing
        // away, so the line runs through the triangles next to them instead of shrinking to dots at them.
        float facing(int i) {
            vec3 d = persp == 1 ? normalize(gPos[i] - eye) : normalize(forward);
            float l = length(gNormal[i]);
            return dot(l > 0.0 ? gNormal[i] / l : gNormal[i], d) + 1e-4;
        }
        float depthOf(vec4 c) {
            float z = c.z / c.w;
            z = persp == 1 ? liftA - (liftA - z) / lift : z - orthoShift;
            return clamp(z, -0.99999, 0.99999);
        }
        void main() {
            for (int i = 0; i < clipCount; ++i)  // a triangle touching what a clipping plane cuts away: no outline
                if (dot(clipPlanes[i], vec4(gPos[0], 1.0)) > 0.0 || dot(clipPlanes[i], vec4(gPos[1], 1.0)) > 0.0 ||
                    dot(clipPlanes[i], vec4(gPos[2], 1.0)) > 0.0) return;
            float g[3] = float[3](facing(0), facing(1), facing(2));
            vec3 q[2];
            vec3 qn = vec3(0.0);  // the normal where the line crosses (Technical, Artistic: which way is out)
            int n = 0;
            for (int i = 0; i < 3; ++i) {
                int j = (i + 1) % 3;
                if ((g[i] < 0.0) != (g[j] < 0.0)) {
                    float t = g[i] / (g[i] - g[j]);
                    if (n < 2) q[n] = mix(gPos[i], gPos[j], t);
                    qn += mix(gNormal[i], gNormal[j], t);
                    ++n;
                }
            }
            if (n != 2) return;
            vec4 ca = clip * vec4(q[0], 1.0), cb = clip * vec4(q[1], 1.0);
            if (persp == 1 && (ca.w < minW || cb.w < minW)) return;
            vec2 pa = (ca.xy / ca.w * 0.5 + 0.5) * size, pb = (cb.xy / cb.w * 0.5 + 0.5) * size;
            float da = dot(alongView, vec4(q[0], 1.0)), db = dot(alongView, vec4(q[1], 1.0));
            if (persp == 1) { da = 1.0 / max(da, 1e-30); db = 1.0 / max(db, 1e-30); }
            vec3 axisA = vec3(pa, da), axisB = vec3(pb, db);
            vec3 run = q[1] - q[0];
            run = length(run) > 0.0 ? normalize(run) : vec3(0.0);
            vLoose = 1e-12;
            for (int i = 0; i < 3; ++i) {
                vec3 e = gPos[i] - q[0];
                vLoose = max(vLoose, abs(dot(alongView.xyz, e - dot(e, run) * run)));
            }
            float loose = vLoose;
            if (pencil > 0.0) { pa += wobble(pa); pb += wobble(pb); }
            vec2 d = pb - pa;
            float len = length(d);
            vec2 u = len > 1e-6 ? d / len : vec2(1.0, 0.0);
            vec2 s = vec2(-u.y, u.x) * halfWidth;
            if (outward > 0.0) {
                // Out is the way the surface's normal points on screen there (at an outline it lies across the view).
                vec3 m = 0.5 * (q[0] + q[1]);
                float reach = max(length(gPos[1] - gPos[0]), 1e-6) * 0.01;
                vec3 dir = length(qn) > 0.0 ? normalize(qn) : vec3(0.0);
                vec4 cm = clip * vec4(m, 1.0), co = clip * vec4(m + dir * reach, 1.0);
                vec2 away = (co.xy / co.w - cm.xy / cm.w) * size;  // in pixels, as s
                float side = dot(away, s) >= 0.0 ? 1.0 : -1.0;
                pa += side * s * outward;
                pb += side * s * outward;
            }
            float za = depthOf(ca), zb = depthOf(cb);
            // Square caps half the width past each end, so the pieces of one line meet without gaps.
            vec2 a0 = pa - u * halfWidth, b0 = pb + u * halfWidth;
            gl_Position = vec4((a0 + s) / size * 2.0 - 1.0, za, 1.0); vAxis = axisA; vLoose = loose; EmitVertex();
            gl_Position = vec4((a0 - s) / size * 2.0 - 1.0, za, 1.0); vAxis = axisA; vLoose = loose; EmitVertex();
            gl_Position = vec4((b0 + s) / size * 2.0 - 1.0, zb, 1.0); vAxis = axisB; vLoose = loose; EmitVertex();
            gl_Position = vec4((b0 - s) / size * 2.0 - 1.0, zb, 1.0); vAxis = axisB; vLoose = loose; EmitVertex();
            EndPrimitive();
        })");
    m_contours->addShaderFromSourceCode(QOpenGLShader::Fragment, QByteArray("#version 330 core\n") + kLineHide + R"(
        uniform vec4 colour;
        uniform float pencil;
        uniform float owner;
        uniform float lineHalf;
        in vec3 vAxis;
        flat in float vLoose;
        out vec4 fragColor;
        float grain(vec2 p) { return fract(sin(dot(floor(p), vec2(12.9898, 78.233))) * 43758.5453); }
        void main() {
            if (hiddenLine(vAxis.xy, vAxis.z, owner, lineHalf, vLoose)) discard;
            float a = colour.a;
            if (pencil > 0.0) a *= 0.45 + 0.55 * grain(gl_FragCoord.xy);  // graphite on paper: broken, uneven
            fragColor = vec4(colour.rgb, a);
        })");
    if (!m_contours->link()) qWarning("contour shader: %s", qPrintable(m_contours->log()));
    }
    m_vao = std::make_unique<QOpenGLVertexArrayObject>();
    m_vao->create();
}

namespace {
// A point as the card holds it: x, y, z relative to the middle, then its normal.
inline void pointData(const dn::DisplayMesh& mesh, size_t i, const ON_3dPoint& centre, float* d)
{
    const ON_3dVector p = mesh.vertices[i] - centre;
    const ON_3dVector& n = mesh.normals[i];
    d[0] = float(p.x), d[1] = float(p.y), d[2] = float(p.z);
    d[3] = float(n.x), d[4] = float(n.y), d[5] = float(n.z);
}
}  // namespace

GlShadedRenderer::Cached* GlShadedRenderer::liveCached(const Item& item)
{
    const dn::DisplayMesh& mesh = *item.mesh;
    const size_t n = mesh.vertices.size();
    auto& slot = m_live[mesh.liveSeries];
    if (!slot || slot->liveVertices != n) {
        slot = makeCached(item, true);
        slot->liveVertices = n;
        slot->liveFrame = mesh.liveFrame;
        slot->used = m_draws;
        return slot.get();
    }
    slot->used = m_draws;
    if (slot->liveFrame == mesh.liveFrame) {  // the same move (drawn again, or in another pass)
        slot->mesh = item.mesh;
        return slot.get();
    }
    // The points moved since the frame on the card, when the list of changes reaches back to it without a gap.
    std::vector<int> changed;
    bool reaches = false;
    if (const auto& lc = mesh.liveChanges;
        lc && !lc->empty() && mesh.liveFrame > slot->liveFrame && lc->front().first <= slot->liveFrame + 1 && lc->back().first == mesh.liveFrame &&
        lc->back().first - lc->front().first + 1 == long(lc->size())) {
        reaches = true;
        for (const auto& [frame, points] : *lc)
            if (frame > slot->liveFrame && points) changed.insert(changed.end(), points->begin(), points->end());
        std::sort(changed.begin(), changed.end());
        changed.erase(std::unique(changed.begin(), changed.end()), changed.end());
        if (!changed.empty() && (changed.front() < 0 || size_t(changed.back()) >= n)) reaches = false;
    }
    slot->vertices.bind();
    if (!reaches || changed.size() * 3 > n) {
        // Too far back (a view not painted for a while), or most of the mesh: every point again, the faces as they are.
        std::vector<float> data(n * 6);
        for (size_t i = 0; i < n; ++i) pointData(mesh, i, slot->centre, data.data() + i * 6);
        slot->vertices.write(0, data.data(), int(data.size() * sizeof(float)));
        ON_BoundingBox box;
        for (const ON_3dPoint& p : mesh.vertices) box.Set(p, box.IsValid());
        slot->box = box;
    } else {
        // In runs of neighbouring numbers (a gap of a few points is sent along: fewer, larger pieces).
        std::vector<float> data;
        for (size_t a = 0; a < changed.size();) {
            size_t b = a;
            while (b + 1 < changed.size() && changed[b + 1] - changed[b] <= 48) ++b;
            const size_t first = size_t(changed[a]), count = size_t(changed[b]) - first + 1;
            data.resize(count * 6);
            for (size_t i = 0; i < count; ++i) pointData(mesh, first + i, slot->centre, data.data() + i * 6);
            slot->vertices.write(int(first * 6 * sizeof(float)), data.data(), int(count * 6 * sizeof(float)));
            a = b + 1;
        }
        for (int v : changed) slot->box.Set(mesh.vertices[size_t(v)], true);  // grows only: good for the depth range
    }
    slot->mesh = item.mesh;
    slot->liveFrame = mesh.liveFrame;
    return slot.get();
}

GlShadedRenderer::Cached* GlShadedRenderer::cached(const Item& item)
{
    const dn::DisplayMesh* mesh = item.mesh.get();
    if (!mesh || mesh->faces.empty()) return nullptr;
    if (mesh->liveSeries && mesh->normals.size() == mesh->vertices.size()) return liveCached(item);
    auto& slot = m_cache[mesh];
    if (!slot || slot->mesh.lock() != item.mesh) {
        // Roadmap 15, item 3: one copy on the card for the views that share it (a mesh being sculpted, above, stays the
        // view's own: its points are rewritten move by move).
        static CardShare<Cached> shared;
        slot = shared.find(mesh, [&](const Cached& c) { return c.mesh.lock() == item.mesh; });
        if (!slot) {
            slot = makeCached(item, false);
            shared.keep(mesh, slot);
        }
    }
    return slot.get();
}

std::unique_ptr<GlShadedRenderer::Cached> GlShadedRenderer::makeCached(const Item& item, bool live)
{
    const dn::DisplayMesh* mesh = item.mesh.get();
    std::unique_ptr<Cached> slot;
    {
        // Made once: x, y, z relative to the middle and the normal of each point; three indices a triangle.
        slot = std::make_unique<Cached>();
        slot->mesh = item.mesh;
        ON_BoundingBox box;
        for (const ON_3dPoint& p : mesh->vertices) box.Set(p, box.IsValid());
        slot->centre = box.IsValid() ? box.Center() : ON_3dPoint::Origin;
        slot->box = box;
        // Roadmap 15, item 3: both arrays handed straight back after they are on the card.
        dn::ScratchVector<float> data(mesh->vertices.size() * 6);
        for (size_t i = 0; i < mesh->vertices.size(); ++i) pointData(*mesh, i, slot->centre, data.data() + i * 6);
        dn::ScratchVector<GLuint> tri;
        tri.reserve(mesh->faces.size() * 6);
        for (const auto& fc : mesh->faces) {
            tri.insert(tri.end(), {GLuint(fc[0]), GLuint(fc[1]), GLuint(fc[2])});
            if (fc[2] != fc[3]) tri.insert(tri.end(), {GLuint(fc[0]), GLuint(fc[2]), GLuint(fc[3])});  // a quad: two
        }
        slot->indexCount = int(tri.size());
        for (const auto& fc : mesh->poleFlats)
            if (size_t(std::max({fc[0], fc[1], fc[2]})) < mesh->vertices.size()) tri.insert(tri.end(), {GLuint(fc[0]), GLuint(fc[1]), GLuint(fc[2])});
        slot->poleCount = int(tri.size()) - slot->indexCount;  // card 77M: after the faces, for the outlines alone
        slot->vertices.create();
        slot->vertices.setUsagePattern(live ? QOpenGLBuffer::DynamicDraw : QOpenGLBuffer::StaticDraw);
        slot->vertices.bind();
        slot->vertices.allocate(data.data(), int(data.size() * sizeof(float)));
        slot->indices.create();
        slot->indices.setUsagePattern(QOpenGLBuffer::StaticDraw);
        slot->indices.bind();
        slot->indices.allocate(tri.data(), int(tri.size() * sizeof(GLuint)));
        slot->bytes = data.size() * sizeof(float) + tri.size() * sizeof(GLuint);
    }
    return slot;
}

void GlShadedRenderer::cardUse(std::unordered_set<const void*>& seen, size_t& entries, size_t& bytes) const
{
    for (const auto& [k, c] : m_cache)
        if (c && seen.insert(c.get()).second) ++entries, bytes += c->bytes + size_t(std::max(c->edgeCount, 0)) * sizeof(GLuint);
    for (const auto& [k, c] : m_live)
        if (c && seen.insert(c.get()).second) ++entries, bytes += c->bytes;
    for (const auto& [k, m] : m_merged)
        if (m && seen.insert(m.get()).second) ++entries, bytes += m->bytes;
}

size_t GlShadedRenderer::cachedBytes() const
{
    size_t b = 0;
    for (const auto& [k, c] : m_cache) b += c ? c->bytes + size_t(std::max(c->edgeCount, 0)) * sizeof(GLuint) : 0;
    for (const auto& [k, c] : m_live) b += c ? c->bytes + size_t(std::max(c->edgeCount, 0)) * sizeof(GLuint) : 0;
    for (const auto& [k, m] : m_merged) b += m->bytes;
    return b;
}

size_t GlShadedRenderer::dropGone()
{
    size_t b = 0;
    for (auto it = m_cache.begin(); it != m_cache.end();)
        if (it->second->mesh.expired()) b += it->second.use_count() == 1 ? it->second->bytes : 0, it = m_cache.erase(it);  // shared: the last view's
        else ++it;
    for (auto it = m_live.begin(); it != m_live.end();)
        if (it->second->mesh.expired() && it->second->used < m_draws) b += it->second->bytes, it = m_live.erase(it);
        else ++it;
    for (auto it = m_merged.begin(); it != m_merged.end();) {
        const auto& ms = it->second->meshes;
        if (std::any_of(ms.begin(), ms.end(), [](const auto& w) { return w.expired(); })) b += it->second->bytes, it = m_merged.erase(it);
        else ++it;
    }
    return b;
}

void GlShadedRenderer::draw(const std::vector<Item>& items, const ON_Xform& clip, const ON_3dVector& light, float ambient,
                            float diffuse, const Style& style)
{
    // Meshes no longer drawn (their object changed or went) let go.
    for (auto it = m_cache.begin(); it != m_cache.end();) it = it->second->mesh.expired() ? m_cache.erase(it) : std::next(it);
    // Card SCULPT-AI-P: a stroke's place stays between its moves (each move's mesh is gone by the next); let go once its
    // mesh is gone and it has not been drawn for a while (the stroke over, the object changed or gone).
    ++m_draws;
    for (auto it = m_live.begin(); it != m_live.end();)
        it = it->second->mesh.expired() && m_draws - it->second->used > 60 ? m_live.erase(it) : std::next(it);
    if (!m_program || items.empty()) return;
    QOpenGLFunctions* f = QOpenGLContext::currentContext()->functions();
    m_program->bind();
    m_vao->bind();
    m_program->setUniformValue("light", QVector3D(float(light.x), float(light.y), float(light.z)));
    m_program->setUniformValue("shade", QVector2D(ambient, diffuse));
    m_program->setUniformValue("alpha", style.alpha);
    m_program->setUniformValue("backShade", style.backShade);
    m_program->setUniformValue("backTint", style.backTint ? 1 : 0);
    m_program->setUniformValue("backColour", QVector3D(style.backColour[0], style.backColour[1], style.backColour[2]));
    m_program->setUniformValue("flatShade", style.flat ? 1 : 0);
    m_program->setUniformValue("glossy", style.glossy ? 1 : 0);
    m_program->setUniformValue("persp", style.perspective ? 1 : 0);
    {
        const ON_3dVector e = style.perspective ? ON_3dVector(style.eye) : style.forward;
        m_program->setUniformValue("eye", QVector3D(float(e.x), float(e.y), float(e.z)));
        m_program->setUniformValue("camUp", QVector3D(float(style.up.x), float(style.up.y), float(style.up.z)));
    }
    m_program->setUniformValue("shadowOn", m_shadowOn && m_shadowTex ? 1 : 0);
    m_program->setUniformValue("shadowStrength", m_shadowStrength);
    m_program->setUniformValue("shadowMap", 1);
    m_program->setUniformValue("sunOffset", m_sunOffset);
    if (m_shadowOn && m_shadowTex) {
        f->glActiveTexture(GL_TEXTURE1);
        f->glBindTexture(GL_TEXTURE_2D, m_shadowTex);
        f->glActiveTexture(GL_TEXTURE0);
    }
    std::vector<std::pair<const Item*, Cached*>> order;
    order.reserve(items.size());
    for (const Item& item : items)
        if (Cached* slot = cached(item)) order.push_back({&item, slot});
    if (style.backToFront) {
        // Ghosted: the farthest first, so nearer see-through faces lie over farther ones.
        auto depth = [&](const std::pair<const Item*, Cached*>& e) {
            ON_3dPoint c = e.second->centre;
            c.Transform(e.first->move);
            return ON_3dVector(c) * style.forward;
        };
        std::stable_sort(order.begin(), order.end(), [&](const auto& a, const auto& b) { return depth(a) > depth(b); });
    }
    enableClipDistances(true);
    if (m_sdf) m_sdf->prune();
    m_stats = {};
    // Card 77K: items of one mesh with nothing of their own beyond where they are and their colour (a cloner's clones, a
    // block's instances) are drawn together, in one instanced draw, where the first of them comes. Ghosted keeps its
    // order (back to front), so it draws each on its own.
    struct BatchKey {
        Cached* slot;
        int pattern, variant;
        float metre;
        bool operator<(const BatchKey& o) const
        {
            return std::tie(slot, pattern, variant, metre) < std::tie(o.slot, o.pattern, o.variant, o.metre);
        }
    };
    auto batchable = [&](const Item& item) {
        return instancingOn() && !style.backToFront && !item.frame && !(item.sdf && dn::sdfGpuDisplay() && dn::sdfGpuWorks());
    };
    std::map<BatchKey, std::vector<size_t>> batches;
    for (size_t k = 0; k < order.size(); ++k)
        if (batchable(*order[k].first))
            batches[{order[k].second, order[k].first->pattern, order[k].first->variant, order[k].first->metre}].push_back(k);
    std::vector<int> batchOf(order.size(), -1);  // -1: on its own; else 1 for the first of a batch, 0 for the rest
    for (const auto& [key, list] : batches)
        if (list.size() >= 2) {
            batchOf[list.front()] = 1;
            for (size_t j = 1; j < list.size(); ++j) batchOf[list[j]] = 0;
        }
    QOpenGLExtraFunctions* xf = QOpenGLContext::currentContext()->extraFunctions();
    // 2026-12-15: the plain items left (see m_merged) gathered into chunks of one look (pattern, variant, metre), each
    // drawn in one call where its first item comes (the depth test sorts them out: none is see-through).
    ++m_drawNumber;
    struct Chunk {
        std::vector<size_t> list;
        size_t points = 0;
    };
    // 2026-12-27: up to 5,000 points each (it was 20,000): a chunk is made again whole when an item joins it, in every
    // view, and a call saved is worth little for a larger mesh, which on its own is one buffer the views share.
    std::vector<Chunk> chunks;
    std::vector<int> chunkOf(order.size(), -1);
    if (instancingOn() && !style.backToFront) {
        std::map<std::tuple<int, int, float>, size_t> open;
        for (size_t k = 0; k < order.size(); ++k) {
            const Item& item = *order[k].first;
            const size_t n = item.mesh->vertices.size();
            if (batchOf[k] != -1 || item.frame || (item.sdf && dn::sdfGpuDisplay() && dn::sdfGpuWorks()) || style.alpha * item.alpha < 1 ||
                !item.move.IsIdentity() || n > 5000 || item.mesh->normals.size() != n)
                continue;
            const auto look = std::make_tuple(item.pattern, item.variant, item.metre);
            auto it = open.find(look);
            if (it == open.end() || chunks[it->second].list.size() >= 400 || chunks[it->second].points + n > 150000) {
                chunks.push_back({});
                it = open.insert_or_assign(look, chunks.size() - 1).first;
            }
            chunks[it->second].list.push_back(k);
            chunks[it->second].points += n;
            chunkOf[k] = int(it->second);
        }
        for (const Chunk& c : chunks)
            if (c.list.size() < 2)
                for (size_t k : c.list) chunkOf[k] = -1;
    }
    auto drawChunk = [&](const Chunk& c) {
        std::uint64_t key = 1469598103934665603ull;
        auto mix = [&](const void* data, size_t size) {
            const auto* b = static_cast<const unsigned char*>(data);
            for (size_t i = 0; i < size; ++i) key = (key ^ b[i]) * 1099511628211ull;
        };
        for (size_t k : c.list) {
            const Item& it = *order[k].first;
            const void* mesh = it.mesh.get();
            mix(&mesh, sizeof mesh);
            mix(it.colour, sizeof it.colour);
            mix(&it.alpha, sizeof it.alpha);
        }
        const Item& first = *order[c.list.front()].first;
        mix(&first.pattern, sizeof first.pattern), mix(&first.variant, sizeof first.variant), mix(&first.metre, sizeof first.metre);
        mix(&style.alpha, sizeof style.alpha);
        auto& m = m_merged[key];
        bool same = m && m->meshes.size() == c.list.size();
        for (size_t j = 0; same && j < c.list.size(); ++j) same = m->meshes[j].lock() == order[c.list[j]].first->mesh;
        if (!same) {
            m = std::make_unique<Merged>();
            m->origin = order[c.list.front()].second->centre;
            std::vector<float> data;
            std::vector<GLuint> tri;
            data.reserve(c.points * 10);
            for (size_t k : c.list) {
                const Item& it = *order[k].first;
                const dn::DisplayMesh& mesh = *it.mesh;
                m->meshes.push_back(it.mesh);
                const GLuint base = GLuint(data.size() / 10);
                for (size_t i = 0; i < mesh.vertices.size(); ++i) {
                    const ON_3dVector p = mesh.vertices[i] - m->origin;
                    const ON_3dVector& nn = mesh.normals[i];
                    data.insert(data.end(), {float(p.x), float(p.y), float(p.z), float(nn.x), float(nn.y), float(nn.z), it.colour[0],
                                             it.colour[1], it.colour[2], style.alpha * it.alpha});
                }
                for (const auto& fc : mesh.faces) {
                    tri.insert(tri.end(), {base + GLuint(fc[0]), base + GLuint(fc[1]), base + GLuint(fc[2])});
                    if (fc[2] != fc[3]) tri.insert(tri.end(), {base + GLuint(fc[0]), base + GLuint(fc[2]), base + GLuint(fc[3])});
                }
            }
            m->indexCount = int(tri.size());
            m->vertices.create();
            m->vertices.setUsagePattern(QOpenGLBuffer::StaticDraw);
            m->vertices.bind();
            m->vertices.allocate(data.data(), int(data.size() * sizeof(float)));
            m->indices.create();
            m->indices.setUsagePattern(QOpenGLBuffer::StaticDraw);
            m->indices.bind();
            m->indices.allocate(tri.data(), int(tri.size() * sizeof(GLuint)));
            m->bytes = data.size() * sizeof(float) + tri.size() * sizeof(GLuint);
        }
        m->used = m_drawNumber;
        const ON_Xform fromOrigin = ON_Xform::TranslationTransformation(ON_3dVector(m->origin));
        GlClip::apply(*m_program, fromOrigin);
        m_program->setUniformValue("instanced", 1);  // its colour from each point (location 6), its frame the plain one
        m_program->setUniformValue("clip", toQt(clip * fromOrigin));
        m_program->setUniformValue("sunClip", toQt(m_sunClip * fromOrigin));
        m_program->setUniformValue("turn", QMatrix3x3());
        m_program->setUniformValue("toWorld", toQt(fromOrigin));
        m_program->setUniformValue("pattern", first.pattern);
        m_program->setUniformValue("variant", first.variant);
        m_program->setUniformValue("metre", first.metre);
        for (int a = 0; a < 4; ++a) {
            f->glDisableVertexAttribArray(GLuint(2 + a));
            f->glVertexAttrib4f(GLuint(2 + a), a == 0, a == 1, a == 2, a == 3);  // the identity, column by column
        }
        m->vertices.bind();
        m->indices.bind();
        f->glEnableVertexAttribArray(0);
        f->glEnableVertexAttribArray(1);
        f->glEnableVertexAttribArray(6);
        f->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 10 * int(sizeof(float)), nullptr);
        f->glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 10 * int(sizeof(float)), reinterpret_cast<void*>(3 * sizeof(float)));
        f->glVertexAttribPointer(6, 4, GL_FLOAT, GL_FALSE, 10 * int(sizeof(float)), reinterpret_cast<void*>(6 * sizeof(float)));
        f->glDrawElements(GL_TRIANGLES, m->indexCount, GL_UNSIGNED_INT, nullptr);
        f->glDisableVertexAttribArray(6);
        m_program->setUniformValue("instanced", 0);
        ++m_stats.calls, ++m_stats.merged, m_stats.mergedItems += int(c.list.size());
    };
    std::vector<float> inst;
    for (size_t k = 0; k < order.size(); ++k) {
        const auto& [item, slot] = order[k];
        if (chunkOf[k] >= 0) {
            if (chunks[size_t(chunkOf[k])].list.front() == k) drawChunk(chunks[size_t(chunkOf[k])]);
            continue;
        }
        if (batchOf[k] == 0) continue;  // drawn with the first of its batch
        if (batchOf[k] == 1) {
            const std::vector<size_t>& list = batches[{slot, item->pattern, item->variant, item->metre}];
            // The batch's points relative to its first item's middle (floats stay as fine as each item's own were).
            ON_3dPoint origin = slot->centre;
            origin.Transform(item->move);
            const ON_Xform toOrigin = ON_Xform::TranslationTransformation(-ON_3dVector(origin));
            const ON_Xform fromOrigin = ON_Xform::TranslationTransformation(ON_3dVector(origin));
            const ON_Xform centre = ON_Xform::TranslationTransformation(ON_3dVector(slot->centre));
            inst.resize(list.size() * 20);
            for (size_t j = 0; j < list.size(); ++j) {
                const Item& it = *order[list[j]].first;
                const ON_Xform m = toOrigin * it.move * centre;
                float* d = inst.data() + j * 20;
                for (int c = 0; c < 4; ++c)
                    for (int r = 0; r < 4; ++r) d[c * 4 + r] = float(m.m_xform[r][c]);  // column by column
                d[16] = it.colour[0], d[17] = it.colour[1], d[18] = it.colour[2], d[19] = style.alpha * it.alpha;
            }
            GlClip::apply(*m_program, fromOrigin);
            m_program->setUniformValue("instanced", 1);
            m_program->setUniformValue("clip", toQt(clip * fromOrigin));
            m_program->setUniformValue("sunClip", toQt(m_sunClip * fromOrigin));
            m_program->setUniformValue("turn", QMatrix3x3());
            m_program->setUniformValue("toWorld", toQt(fromOrigin));
            m_program->setUniformValue("pattern", item->pattern);
            m_program->setUniformValue("variant", item->variant);
            m_program->setUniformValue("metre", item->metre);
            if (!m_instances.isCreated()) {
                m_instances.create();
                m_instances.setUsagePattern(QOpenGLBuffer::StreamDraw);
            }
            m_instances.bind();
            m_instances.allocate(inst.data(), int(inst.size() * sizeof(float)));
            for (int a = 0; a < 5; ++a) {
                f->glEnableVertexAttribArray(GLuint(2 + a));
                f->glVertexAttribPointer(GLuint(2 + a), 4, GL_FLOAT, GL_FALSE, 20 * int(sizeof(float)), reinterpret_cast<void*>(size_t(a) * 4 * sizeof(float)));
                xf->glVertexAttribDivisor(GLuint(2 + a), 1);
            }
            slot->vertices.bind();
            slot->indices.bind();
            f->glEnableVertexAttribArray(0);
            f->glEnableVertexAttribArray(1);
            f->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * int(sizeof(float)), nullptr);
            f->glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * int(sizeof(float)), reinterpret_cast<void*>(3 * sizeof(float)));
            xf->glDrawElementsInstanced(GL_TRIANGLES, slot->indexCount, GL_UNSIGNED_INT, nullptr, GLsizei(list.size()));
            for (int a = 0; a < 5; ++a) {
                xf->glVertexAttribDivisor(GLuint(2 + a), 0);
                f->glDisableVertexAttribArray(GLuint(2 + a));
            }
            m_program->setUniformValue("instanced", 0);
            ++m_stats.calls, ++m_stats.batches, m_stats.instanced += int(list.size());
            continue;
        }
        if (item->sdf && dn::sdfGpuDisplay() && dn::sdfGpuWorks()) {
            // Card 37C: the field itself, ray-marched (its own program; the mesh's bound again after).
            if (!m_sdf) m_sdf = std::make_unique<GlSdfRenderer>();
            GlSdfRenderer::Shading sh;
            sh.light = light, sh.ambient = ambient, sh.diffuse = diffuse, sh.alpha = style.alpha * item->alpha;
            sh.backShade = style.backShade, sh.backTint = style.backTint;
            std::copy(style.backColour, style.backColour + 3, sh.backColour);
            sh.glossy = style.glossy, sh.perspective = style.perspective, sh.eye = style.eye, sh.forward = style.forward;
            sh.up = style.up;
            sh.shadowOn = m_shadowOn && m_shadowTex, sh.shadowStrength = m_shadowStrength, sh.sunOffset = m_sunOffset;
            sh.sunClip = m_sunClip;
            enableClipDistances(false);
            const bool drawn = m_sdf->draw(item->sdf, item->move, clip, item->colour, sh);
            enableClipDistances(true);
            m_program->bind();
            m_vao->bind();
            if (drawn) continue;
        }
        GlClip::apply(*m_program, item->move * ON_Xform::TranslationTransformation(ON_3dVector(slot->centre)));
        m_program->setUniformValue("clip", toQt(clip * item->move * ON_Xform::TranslationTransformation(ON_3dVector(slot->centre))));
        m_program->setUniformValue("sunClip", toQt(m_sunClip * item->move * ON_Xform::TranslationTransformation(ON_3dVector(slot->centre))));
        m_program->setUniformValue("turn", normalTurn(item->move));
        if (style.glossy || item->pattern) m_program->setUniformValue("toWorld", toQt(item->move * ON_Xform::TranslationTransformation(ON_3dVector(slot->centre))));
        m_program->setUniformValue("pattern", item->pattern);  // card 65D
        m_program->setUniformValue("variant", item->variant);
        m_program->setUniformValue("metre", item->metre);
        m_program->setUniformValue("colour", QVector3D(item->colour[0], item->colour[1], item->colour[2]));
        m_program->setUniformValue("alpha", style.alpha * item->alpha);
        slot->vertices.bind();
        slot->indices.bind();
        f->glEnableVertexAttribArray(0);
        f->glEnableVertexAttribArray(1);
        f->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * int(sizeof(float)), nullptr);
        f->glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * int(sizeof(float)), reinterpret_cast<void*>(3 * sizeof(float)));
        f->glDrawElements(GL_TRIANGLES, slot->indexCount, GL_UNSIGNED_INT, nullptr);
        ++m_stats.calls;
        if (item->frame && frameEdges(*slot)) {
            // Sculpt's frame display: each face's sides as lines, dark and a little see-through, lifted over the faces.
            m_program->setUniformValue("edgeOnly", 1);
            m_program->setUniformValue("edgeLift", 2e-5f);
            m_program->setUniformValue("edgeColour", QVector4D(0.12f, 0.13f, 0.15f, 0.55f * style.alpha * item->alpha));
            const bool blending = f->glIsEnabled(GL_BLEND);
            f->glEnable(GL_BLEND);
            f->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            slot->edges.bind();
            f->glDrawElements(GL_LINES, slot->edgeCount, GL_UNSIGNED_INT, nullptr);
            if (!blending) f->glDisable(GL_BLEND);
            m_program->setUniformValue("edgeOnly", 0);
            m_program->setUniformValue("edgeLift", 0.f);
        }
    }
    enableClipDistances(false);
    m_vao->release();
    m_program->release();
    // Merged buffers not drawn for a while (their items changed, or went out of every view) let go.
    for (auto it = m_merged.begin(); it != m_merged.end();) it = it->second->used + 120 < m_drawNumber ? m_merged.erase(it) : std::next(it);
    // 2026-12-27: and before that, the oldest first, once those not drawn in the last few draws come to more than 16 MB
    // (objects added one after another by a script left every chunk of the last 120 draws on the card).
    constexpr size_t kIdleBytes = size_t(16) << 20;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> idle;  // when it was last drawn, its key
    size_t idleBytes = 0;
    for (const auto& [key, m] : m_merged)
        if (m->used + 6 < m_drawNumber) idle.push_back({m->used, key}), idleBytes += m->bytes;
    if (idleBytes > kIdleBytes) {
        std::sort(idle.begin(), idle.end());
        for (const auto& [used, key] : idle) {
            if (idleBytes <= kIdleBytes) break;
            idleBytes -= m_merged[key]->bytes;
            m_merged.erase(key);
        }
    }
}

bool& GlShadedRenderer::instancingOn()
{
    static bool on = !qEnvironmentVariableIsSet("DNURBS_NO_INSTANCING");
    return on;
}

bool GlShadedRenderer::frameEdges(Cached& slot)
{
    if (slot.edgeCount >= 0) return slot.edgeCount > 0;
    slot.edgeCount = 0;
    const auto mesh = slot.mesh.lock();
    if (!mesh) return false;
    // While sculpting each mouse move brings a new display mesh with the same faces: the edges are made once for those
    // faces (found again by a fingerprint of them) and shared.
    std::uint64_t key = 1469598103934665603ull ^ mesh->faces.size();
    for (const auto& fc : mesh->faces)
        for (int v : fc) key = (key ^ std::uint64_t(std::uint32_t(v))) * 1099511628211ull;
    for (auto it = m_edgeCache.begin(); it != m_edgeCache.end(); ++it)
        if (it->key == key) {
            slot.edges = it->buffer;  // the same buffer on the card
            slot.edgeCount = it->count;
            std::rotate(m_edgeCache.begin(), it, std::next(it));  // the most recent first
            return slot.edgeCount > 0;
        }
    const std::vector<std::uint32_t> lines = dn::displayMeshEdges(*mesh);
    slot.edgeCount = int(lines.size());
    if (lines.empty()) return false;
    slot.edges.create();
    slot.edges.setUsagePattern(QOpenGLBuffer::StaticDraw);
    slot.edges.bind();
    slot.edges.allocate(lines.data(), int(lines.size() * sizeof(GLuint)));
    m_edgeCache.insert(m_edgeCache.begin(), EdgeCache{key, slot.edges, slot.edgeCount});
    if (m_edgeCache.size() > 8) m_edgeCache.pop_back();
    return true;
}

ON_BoundingBox GlShadedRenderer::itemsBox(const std::vector<Item>& items)
{
    ON_BoundingBox all;
    for (const Item& item : items) {
        const Cached* slot = cached(item);
        if (!slot || !slot->box.IsValid()) continue;
        ON_3dPoint c[8];
        slot->box.GetCorners(c);
        for (ON_3dPoint p : c) {
            p.Transform(item.move);
            all.Set(p, all.IsValid());
        }
    }
    return all;
}

void GlShadedRenderer::setShadows(bool on, const ON_Xform& sunClip, float strength)
{
    m_shadowOn = on;
    m_sunClip = sunClip;
    m_shadowStrength = strength;
    // A texel of the shadow map in model units (the sun's view is 2 / |row 0| wide): the points are looked up that far
    // out along their normals, so the depth tolerance can stay tiny and shadows start right at the edge that casts them
    // (the user, 2026-11-15: a gap between a shadow and the face).
    const double sx = ON_3dVector(sunClip.m_xform[0][0], sunClip.m_xform[0][1], sunClip.m_xform[0][2]).Length();
    m_sunOffset = sx > 0 ? float(1.5 * (2.0 / sx) / m_shadowSize) : 0.f;
}

bool GlShadedRenderer::renderShadowMap(const std::vector<Item>& items, const ON_Xform& sunClip)
{
    QOpenGLContext* ctx = QOpenGLContext::currentContext();
    if (!ctx || items.empty()) return false;
    QOpenGLExtraFunctions* f = ctx->extraFunctions();
    if (!m_depthOnly) {
        bool fresh4 = false;
        m_depthOnly = sharedGlProgram("shaded.4", fresh4);  // one for all the views of the window (GlPrograms.h)
        if (fresh4) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
        m_depthOnly->addShaderFromSourceCode(QOpenGLShader::Vertex, R"(
            #version 330 core
            layout(location = 0) in vec3 pos;
            uniform mat4 clip;
            void main() { gl_Position = clip * vec4(pos, 1.0); })");
        m_depthOnly->addShaderFromSourceCode(QOpenGLShader::Fragment, R"(
            #version 330 core
            void main() {})");
        if (!m_depthOnly->link()) qWarning("shadow map shader: %s", qPrintable(m_depthOnly->log()));
        }
    }
    // The picture's own framebuffer and viewport, put back after: read before the shadow map's own is made (a capture
    // draws into a framebuffer of its own, not the context's default one; docs/commands/display_modes_more.md).
    GLint was = 0, vp[4] = {0, 0, 0, 0};
    f->glGetIntegerv(GL_FRAMEBUFFER_BINDING, &was);
    f->glGetIntegerv(GL_VIEWPORT, vp);
    if (!m_shadowFbo) {
        f->glGenTextures(1, &m_shadowTex);
        f->glBindTexture(GL_TEXTURE_2D, m_shadowTex);
        f->glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, m_shadowSize, m_shadowSize, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        f->glGenFramebuffers(1, &m_shadowFbo);
        f->glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo);
        f->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_shadowTex, 0);
        const GLenum none = GL_NONE;
        f->glDrawBuffers(1, &none);
        f->glReadBuffer(GL_NONE);
        f->glBindFramebuffer(GL_FRAMEBUFFER, GLuint(was));
    }
    f->glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo);
    f->glViewport(0, 0, m_shadowSize, m_shadowSize);
    f->glEnable(GL_DEPTH_TEST);
    f->glDepthFunc(GL_LESS);
    f->glDepthMask(GL_TRUE);
    f->glClearDepthf(1.0f);
    f->glClear(GL_DEPTH_BUFFER_BIT);
    // The sun's depths pushed back by the faces' slope as seen from the sun, so a curved face does not shadow itself
    // between the depth picture's texels (shadow acne).
    f->glEnable(GL_POLYGON_OFFSET_FILL);
    f->glPolygonOffset(2.0f, 2.0f);
    m_depthOnly->bind();
    m_vao->bind();
    for (const Item& item : items) {
        Cached* slot = cached(item);
        if (!slot || item.alpha < 0.999f) continue;
        m_depthOnly->setUniformValue("clip", toQt(sunClip * item.move * ON_Xform::TranslationTransformation(ON_3dVector(slot->centre))));
        slot->vertices.bind();
        slot->indices.bind();
        f->glEnableVertexAttribArray(0);
        f->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * int(sizeof(float)), nullptr);
        f->glDrawElements(GL_TRIANGLES, slot->indexCount, GL_UNSIGNED_INT, nullptr);
    }
    m_vao->release();
    m_depthOnly->release();
    f->glPolygonOffset(0.0f, 0.0f);
    f->glDisable(GL_POLYGON_OFFSET_FILL);
    f->glBindFramebuffer(GL_FRAMEBUFFER, GLuint(was));
    f->glViewport(vp[0], vp[1], vp[2], vp[3]);
    return true;
}

void GlShadedRenderer::drawGroundShadow(const ON_Xform& clip, const ON_BoundingBox& area)
{
    if (!m_shadowOn || !m_shadowTex || !area.IsValid()) return;
    QOpenGLExtraFunctions* f = QOpenGLContext::currentContext()->extraFunctions();
    if (!m_ground) {
        bool fresh5 = false;
        m_ground = sharedGlProgram("shaded.5", fresh5);  // one for all the views of the window (GlPrograms.h)
        if (fresh5) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
        m_ground->addShaderFromSourceCode(QOpenGLShader::Vertex, R"(
            #version 330 core
            layout(location = 0) in vec3 pos;
            uniform mat4 clip;
            uniform mat4 sunClip;
            uniform float sunOffset;
            out vec4 vSun;
            void main() { vSun = sunClip * vec4(pos + vec3(0.0, 0.0, sunOffset), 1.0); gl_Position = clip * vec4(pos, 1.0); })");
        m_ground->addShaderFromSourceCode(QOpenGLShader::Fragment, R"(
            #version 330 core
            in vec4 vSun;
            uniform sampler2D shadowMap;
            uniform float shadowStrength;
            out vec4 fragColor;
            void main() {
                vec3 p = vSun.xyz / vSun.w * 0.5 + 0.5;
                if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0 || p.z > 1.0) discard;
                vec2 texel = 1.0 / vec2(textureSize(shadowMap, 0));
                float shade = 0.0;
                for (int i = -1; i <= 1; ++i)
                    for (int j = -1; j <= 1; ++j)
                        shade += p.z - 0.0003 > texture(shadowMap, p.xy + vec2(i, j) * texel).r ? 1.0 : 0.0;
                shade /= 9.0;
                if (shade <= 0.0) discard;
                // At the far depth, so it lands only where nothing was drawn: an object (a terrain dipping below z = 0,
                // a basement) shows its own shadows, not the ground's over it (the user, 2026-11-17).
                gl_FragDepth = 1.0;
                fragColor = vec4(0.12, 0.13, 0.16, shade * shadowStrength * 0.75);
            })");
        if (!m_ground->link()) qWarning("ground shadow shader: %s", qPrintable(m_ground->log()));
        }
    }
    const float x0 = float(area.m_min.x), y0 = float(area.m_min.y), x1 = float(area.m_max.x), y1 = float(area.m_max.y);
    const float quad[] = {x0, y0, 0, x1, y0, 0, x1, y1, 0, x0, y0, 0, x1, y1, 0, x0, y1, 0};
    QOpenGLBuffer buf(QOpenGLBuffer::VertexBuffer);
    buf.create();
    buf.bind();
    buf.allocate(quad, int(sizeof(quad)));
    m_ground->bind();
    m_vao->bind();
    m_ground->setUniformValue("clip", toQt(clip));
    m_ground->setUniformValue("sunClip", toQt(m_sunClip));
    m_ground->setUniformValue("shadowStrength", m_shadowStrength);
    m_ground->setUniformValue("sunOffset", m_sunOffset);
    m_ground->setUniformValue("shadowMap", 1);
    f->glActiveTexture(GL_TEXTURE1);
    f->glBindTexture(GL_TEXTURE_2D, m_shadowTex);
    f->glActiveTexture(GL_TEXTURE0);
    const GLboolean blendWas = f->glIsEnabled(GL_BLEND);
    f->glEnable(GL_BLEND);
    f->glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    f->glDepthMask(GL_FALSE);
    f->glEnableVertexAttribArray(0);
    f->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * int(sizeof(float)), nullptr);
    f->glDrawArrays(GL_TRIANGLES, 0, 6);
    f->glDepthMask(GL_TRUE);
    if (!blendWas) f->glDisable(GL_BLEND);
    m_vao->release();
    m_ground->release();
    buf.destroy();
}

void GlShadedRenderer::drawGeometry(const std::vector<Item>& items, const ON_Xform& clip, const ON_Xform& view)
{
    if (!m_geometry || items.empty()) return;
    QOpenGLFunctions* f = QOpenGLContext::currentContext()->functions();
    m_geometry->bind();
    m_vao->bind();
    float vt[9];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) vt[r * 3 + c] = float(view.m_xform[r][c]);
    m_geometry->setUniformValue("viewTurn", QMatrix3x3(vt));
    enableClipDistances(true);
    // Two objects' faces at one place (a slab's side in the mass's) fight for the pixels, and the lines went with them:
    // the smaller object wins, by some steps of the depth buffer (far below a pixel's size) for each 1.4 times it is smaller.
    double largest = 0;
    for (const Item& item : items)
        if (const Cached* slot = cached(item); slot && slot->box.IsValid()) largest = std::max(largest, slot->box.Diagonal().Length());
    f->glEnable(GL_POLYGON_OFFSET_FILL);
    for (const Item& item : items) {
        Cached* slot = cached(item);
        if (!slot) continue;
        const double size = slot->box.IsValid() ? slot->box.Diagonal().Length() : 0;
        f->glPolygonOffset(0.f, size > 0 && largest > 0 ? -192.f * float(std::min(4, int(2 * std::log2(largest / size)))) : 0.f);
        const ON_Xform local = item.move * ON_Xform::TranslationTransformation(ON_3dVector(slot->centre));
        GlClip::apply(*m_geometry, local);
        m_geometry->setUniformValue("clip", toQt(clip * local));
        m_geometry->setUniformValue("toView", toQt(view * local));
        m_geometry->setUniformValue("turn", normalTurn(item.move));
        m_geometry->setUniformValue("owner", item.owner > 0 ? item.owner : 16777215.f);  // (nobody's: a number no object has)
        slot->vertices.bind();
        slot->indices.bind();
        f->glEnableVertexAttribArray(0);
        f->glEnableVertexAttribArray(1);
        f->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * int(sizeof(float)), nullptr);
        f->glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * int(sizeof(float)), reinterpret_cast<void*>(3 * sizeof(float)));
        f->glDrawElements(GL_TRIANGLES, slot->indexCount, GL_UNSIGNED_INT, nullptr);
    }
    f->glPolygonOffset(0.f, 0.f);
    f->glDisable(GL_POLYGON_OFFSET_FILL);
    enableClipDistances(false);
    m_vao->release();
    m_geometry->release();
}

void GlShadedRenderer::drawContours(const std::vector<Item>& items, const ON_Xform& clip, int width, int height,
                                    const Contour& c)
{
    if (!m_contours || !m_contours->isLinked() || items.empty()) return;
    QOpenGLFunctions* f = QOpenGLContext::currentContext()->functions();
    m_contours->bind();
    m_vao->bind();
    m_contours->setUniformValue("persp", c.perspective ? 1 : 0);
    m_contours->setUniformValue("size", QVector2D(float(std::max(width, 1)), float(std::max(height, 1))));
    m_contours->setUniformValue("halfWidth", std::max(0.5f * c.width, 0.5f));
    m_contours->setUniformValue("liftA", c.a);
    m_contours->setUniformValue("lift", c.lift);
    m_contours->setUniformValue("orthoShift", c.orthoShift);
    m_contours->setUniformValue("minW", c.minW);
    m_contours->setUniformValue("colour", QVector4D(c.colour[0], c.colour[1], c.colour[2], c.colour[3]));
    m_contours->setUniformValue("pencil", c.pencil);
    m_contours->setUniformValue("seed", c.seed);
    m_contours->setUniformValue("outward", c.outward);
    m_contours->setUniformValue("lineHalf", std::max(0.5f * c.width, 0.5f));
    setLineHide(*m_contours, c.hide, c.perspective);
    f->glEnable(GL_BLEND);
    f->glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);  // the picture stays opaque
    for (const Item& item : items) {
        Cached* slot = cached(item);
        if (!slot) continue;
        const ON_Xform local = item.move * ON_Xform::TranslationTransformation(ON_3dVector(slot->centre));
        ON_Xform back = local;
        if (!back.Invert()) continue;
        // The camera in the item's own frame: n . (p - eye) there is the world's facing (normals turn by the inverse
        // transpose), so the sign, and the line, are the same.
        ON_3dPoint e = c.eye;
        e.Transform(back);
        ON_3dVector fw = c.forward;
        fw.Transform(back);
        GlClip::apply(*m_contours, local);
        m_contours->setUniformValue("clip", toQt(clip * local));
        m_contours->setUniformValue("alongView", alongView(c.hide.view, local));
        m_contours->setUniformValue("owner", item.owner);
        m_contours->setUniformValue("eye", QVector3D(float(e.x), float(e.y), float(e.z)));
        m_contours->setUniformValue("forward", QVector3D(float(fw.x), float(fw.y), float(fw.z)));
        slot->vertices.bind();
        slot->indices.bind();
        f->glEnableVertexAttribArray(0);
        f->glEnableVertexAttribArray(1);
        f->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * int(sizeof(float)), nullptr);
        f->glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * int(sizeof(float)), reinterpret_cast<void*>(3 * sizeof(float)));
        f->glDrawElements(GL_TRIANGLES, slot->indexCount + slot->poleCount, GL_UNSIGNED_INT, nullptr);
    }
    endLineHide(c.hide);
    m_vao->release();
    m_contours->release();
}

// ---------------------------------------------------------------- screen effects (Arctic, Pen)

GlScreenEffects::GlScreenEffects() = default;

GlScreenEffects::~GlScreenEffects()
{
    if (!m_fbo || !QOpenGLContext::currentContext()) return;
    auto* f = QOpenGLContext::currentContext()->extraFunctions();
    f->glDeleteFramebuffers(1, &m_fbo);
    f->glDeleteTextures(1, &m_normals);
    f->glDeleteTextures(1, &m_positions);
    f->glDeleteTextures(1, &m_flats);
    f->glDeleteRenderbuffers(1, &m_depth);
}

void GlScreenEffects::initialize()
{
    bool fresh6 = false;
    m_program = sharedGlProgram("shaded.6", fresh6);  // one for all the views of the window (GlPrograms.h)
    if (fresh6) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
    m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, R"(
        #version 330 core
        void main() {  // one triangle over the whole view
            vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
            gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
        })");
    m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, R"(
        #version 330 core
        uniform sampler2D normals;
        uniform sampler2D positions;
        uniform int occlusion;
        uniform float strength;
        uniform float radius;
        uniform int persp;
        uniform float worldPerPixel;
        uniform int edges;
        uniform float outlineWidth;
        uniform float creaseWidth;
        uniform float creaseCos;
        uniform float depthRange;
        uniform vec4 edgeColour;
        out vec4 fragColor;
        ivec2 size;
        vec4 N(ivec2 q) { return texelFetch(normals, clamp(q, ivec2(0), size - 1), 0); }
        vec3 P(ivec2 q) { return texelFetch(positions, clamp(q, ivec2(0), size - 1), 0).xyz; }
        // Depth that changes evenly across the screen over a plane: 1/z in perspective, z in a parallel view.
        float evenDepth(ivec2 q) { float z = P(q).z; return persp == 1 ? 1.0 / max(z, 1e-9) : z; }
        bool jump(ivec2 c, ivec2 d) {
            // The second difference of the even depth: about nothing on a face, large where it steps.
            vec4 na = N(c + d), nb = N(c - d);
            if (na.a < 0.5 || nb.a < 0.5) return false;
            float sc = evenDepth(c), lap = abs(evenDepth(c + d) + evenDepth(c - d) - 2.0 * sc);
            return persp == 1 ? lap > 0.02 * abs(sc) : lap > 0.01 * depthRange;
        }
        void main() {
            size = textureSize(normals, 0);
            ivec2 c = ivec2(gl_FragCoord.xy);
            vec4 nc = N(c);
            bool face = nc.a > 0.5;
            float edge = 0.0;
            if (edges == 1) {
                // The outline: where faces meet the background or step in depth, `outlineWidth` across.
                int w = max(1, int(outlineWidth + 0.5));
                ivec2 dirs[4] = ivec2[4](ivec2(1, 0), ivec2(0, 1), ivec2(1, 1), ivec2(1, -1));
                for (int i = 0; i < 4 && edge == 0.0; ++i) {
                    for (int k = 1; k <= w && edge == 0.0; ++k) {
                        ivec2 d = dirs[i] * k;
                        bool a = N(c + d).a > 0.5, b = N(c - d).a > 0.5;
                        if (k <= (w + 1) / 2 && (a != face || b != face)) edge = 1.0;
                        else if (face && jump(c, d)) edge = 1.0;
                    }
                }
                // Sharp edges: the normal turns by more than the crease angle within `creaseWidth`.
                int cw = max(1, int(creaseWidth + 0.5));
                for (int i = 0; i < 4 && face && edge == 0.0; ++i) {
                    ivec2 d = dirs[i] * cw;
                    vec4 a = N(c + d), b = N(c - d);
                    if ((a.a > 0.5 && dot(a.xyz, nc.xyz) < creaseCos) || (b.a > 0.5 && dot(b.xyz, nc.xyz) < creaseCos)) edge = 1.0;
                }
            }
            if (edge > 0.0) { fragColor = edgeColour; return; }
            if (occlusion == 0 || !face) discard;
            // Ambient occlusion: points round about (a spiral turned a little for each pixel) that stand in front of
            // this face's side, near enough, darken it.
            vec3 p = P(c), n = nc.xyz;
            float perPixel = persp == 1 ? p.z * worldPerPixel : worldPerPixel;
            float reach = radius * perPixel;
            float turn = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
            float occ = 0.0;
            const int samples = 20;
            for (int i = 0; i < samples; ++i) {
                float t = (float(i) + 0.5) / float(samples);
                float a = turn + float(i) * 2.3999632;
                ivec2 q = c + ivec2(round(vec2(cos(a), sin(a)) * radius * sqrt(t)));
                if (N(q).a < 0.5) continue;
                vec3 v = P(q) - p;
                float len = length(v);
                if (len < 1e-9 * max(reach, 1e-9)) continue;
                // The camera's frame has z away from the viewer; a face's normal points towards it.
                float towards = dot(v / len, n);
                occ += max(0.0, towards - 0.15) * (1.0 - smoothstep(0.5 * reach, reach, len));
            }
            float dark = strength * clamp(occ / float(samples) * 3.0, 0.0, 1.0);
            fragColor = vec4(0.0, 0.0, 0.0, dark);
        })");
    if (!m_program->link()) qWarning("screen effects shader: %s", qPrintable(m_program->log()));
    }
    m_vao = std::make_unique<QOpenGLVertexArrayObject>();
    m_vao->create();
}

void GlScreenEffects::paper(const float tint[3], float grain)
{
    auto* f = QOpenGLContext::currentContext()->extraFunctions();
    if (!m_paper) {
        bool fresh7 = false;
        m_paper = sharedGlProgram("shaded.7", fresh7);  // one for all the views of the window (GlPrograms.h)
        if (fresh7) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
        m_paper->addShaderFromSourceCode(QOpenGLShader::Vertex, R"(
            #version 330 core
            void main() {
                vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
                gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
            })");
        m_paper->addShaderFromSourceCode(QOpenGLShader::Fragment, R"(
            #version 330 core
            uniform vec3 tint;
            uniform float grain;
            out vec4 fragColor;
            float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
            float noise(vec2 p) {  // smooth value noise
                vec2 i = floor(p), f = fract(p);
                f = f * f * (3.0 - 2.0 * f);
                return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
            }
            void main() {
                vec2 p = gl_FragCoord.xy;
                // Fibres a little longer one way than the other, a finer tooth over them.
                float n = 0.55 * noise(p * vec2(0.08, 0.22)) + 0.3 * noise(p * 0.45) + 0.15 * hash(floor(p));
                fragColor = vec4(tint * (1.0 - grain * n), 1.0);
            })");
        if (!m_paper->link()) qWarning("paper shader: %s", qPrintable(m_paper->log()));
        }
    }
    if (!m_paper->isLinked()) return;
    const GLboolean depthWas = f->glIsEnabled(GL_DEPTH_TEST), blendWas = f->glIsEnabled(GL_BLEND);
    f->glDisable(GL_DEPTH_TEST);
    f->glEnable(GL_BLEND);
    f->glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE);  // multiplied in; the picture stays opaque
    m_paper->bind();
    m_vao->bind();
    m_paper->setUniformValue("tint", QVector3D(tint[0], tint[1], tint[2]));
    m_paper->setUniformValue("grain", grain);
    f->glDrawArrays(GL_TRIANGLES, 0, 3);
    m_vao->release();
    m_paper->release();
    f->glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    if (!blendWas) f->glDisable(GL_BLEND);
    if (depthWas) f->glEnable(GL_DEPTH_TEST);
}

bool GlScreenEffects::begin()
{
    auto* f = QOpenGLContext::currentContext()->extraFunctions();
    f->glGetIntegerv(GL_FRAMEBUFFER_BINDING, &m_previous);
    f->glGetIntegerv(GL_VIEWPORT, m_viewport);
    const int w = std::max(m_viewport[2], 1), h = std::max(m_viewport[3], 1);
    if (!m_fbo || w != m_w || h != m_h) {
        if (!m_fbo) {
            f->glGenFramebuffers(1, &m_fbo);
            f->glGenTextures(1, &m_normals);
            f->glGenTextures(1, &m_positions);
            f->glGenTextures(1, &m_flats);
            f->glGenRenderbuffers(1, &m_depth);
        }
        m_w = w, m_h = h;
        for (unsigned tex : {m_normals, m_positions, m_flats}) {
            f->glBindTexture(GL_TEXTURE_2D, tex);
            f->glTexImage2D(GL_TEXTURE_2D, 0, tex == m_positions ? GL_RGBA32F : GL_RGBA16F, w, h, 0, GL_RGBA, GL_FLOAT, nullptr);
            f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        f->glBindTexture(GL_TEXTURE_2D, 0);
        f->glBindRenderbuffer(GL_RENDERBUFFER, m_depth);
        f->glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        f->glBindRenderbuffer(GL_RENDERBUFFER, 0);
        f->glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
        f->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_normals, 0);
        f->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, m_positions, 0);
        f->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, m_flats, 0);
        f->glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_depth);
    }
    f->glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    if (f->glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        f->glBindFramebuffer(GL_FRAMEBUFFER, GLuint(m_previous));
        return false;
    }
    const GLenum all[3] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2};
    f->glDrawBuffers(3, all);
    f->glViewport(0, 0, w, h);
    f->glClearColor(0, 0, 0, 0);
    f->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    return true;
}

void GlScreenEffects::end()
{
    auto* f = QOpenGLContext::currentContext()->extraFunctions();
    f->glBindFramebuffer(GL_FRAMEBUFFER, GLuint(m_previous));
    f->glViewport(m_viewport[0], m_viewport[1], m_viewport[2], m_viewport[3]);
}

void GlScreenEffects::compose(const Params& p)
{
    if (!m_program || !m_fbo) return;
    auto* f = QOpenGLContext::currentContext()->extraFunctions();
    m_program->bind();
    m_vao->bind();
    f->glActiveTexture(GL_TEXTURE0);
    f->glBindTexture(GL_TEXTURE_2D, m_normals);
    f->glActiveTexture(GL_TEXTURE1);
    f->glBindTexture(GL_TEXTURE_2D, m_positions);
    f->glActiveTexture(GL_TEXTURE0);
    m_program->setUniformValue("normals", 0);
    m_program->setUniformValue("positions", 1);
    m_program->setUniformValue("occlusion", p.occlusion ? 1 : 0);
    m_program->setUniformValue("strength", p.strength);
    m_program->setUniformValue("radius", p.radius);
    m_program->setUniformValue("persp", p.perspective ? 1 : 0);
    m_program->setUniformValue("worldPerPixel", p.worldPerPixel);
    m_program->setUniformValue("edges", p.edges ? 1 : 0);
    m_program->setUniformValue("outlineWidth", p.outlineWidth);
    m_program->setUniformValue("creaseWidth", p.creaseWidth);
    m_program->setUniformValue("creaseCos", p.creaseCos);
    m_program->setUniformValue("depthRange", p.depthRange);
    m_program->setUniformValue("edgeColour", QVector4D(p.edgeColour[0], p.edgeColour[1], p.edgeColour[2], p.edgeColour[3]));
    f->glDisable(GL_DEPTH_TEST);
    f->glEnable(GL_BLEND);
    f->glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);  // the picture stays opaque
    f->glDrawArrays(GL_TRIANGLES, 0, 3);
    f->glActiveTexture(GL_TEXTURE1);
    f->glBindTexture(GL_TEXTURE_2D, 0);
    f->glActiveTexture(GL_TEXTURE0);
    f->glBindTexture(GL_TEXTURE_2D, 0);
    m_vao->release();
    m_program->release();
}

// ---------------------------------------------------------------- wires

struct GlWireRenderer::Cached {  // roadmap 15, item 3: shared by the views of a window (CardShare)
    std::weak_ptr<const std::vector<dn::WireSamples>> wire;
    ON_3dPoint centre;
    QOpenGLBuffer segments{QOpenGLBuffer::VertexBuffer};
    int count = 0;
    size_t bytes = 0;  // card MEM1
};

namespace {
// A batch's segments on the card (roadmap 15, item 3: once for the views that share it).
struct BatchCard {
    QOpenGLBuffer segments{QOpenGLBuffer::VertexBuffer};
    size_t bytes = 0;
    const void* group = nullptr;
};
}  // namespace

// Card PERF-DWG: what a batch holds, worked out once and shared by every view's renderer: its segments placed in the
// model (from its centre, so the floats stay small), then the same lines with their points snapped to coarser grids, one
// level after another, each level's segments after the last's.
namespace {
struct BatchSegment {
    float a[3], b[3];
    std::uint8_t rgba[4];
    float halfWidth, bias;
    float owner;  // card 77M
};
static_assert(sizeof(BatchSegment) == 40);

// Roadmap 15, item 3: a batch's segments in memory are taken from the system and handed straight back when let go (a
// mesh of 500,000 faces: 48 MB, held four seconds; freed to the general allocator they stayed with the process).
using BatchLines = dn::ScratchVector<BatchSegment>;
struct BatchData {
    std::vector<std::weak_ptr<const std::vector<dn::WireSamples>>> wires;  // a wire gone: made again
    ON_3dPoint centre;
    ON_BoundingBox box;  // in the model
    bool clipped = true;
    BatchLines segments;  // every level, finest first (while it is made; then in `lines`)
    // Card 56E: the segments, held by the batch only while the views put them on the card (a few seconds, see
    // keepFresh), then let go: each view keeps its copy on the card, the CPU copy is made again only when a view needs
    // it later (a view shown afterwards).
    std::weak_ptr<const BatchLines> lines;
    size_t lineCount = 0;
    // Roadmap 15, item 3: where it is on the card already, one entry a context group (batchLock held).
    mutable std::vector<std::weak_ptr<BatchCard>> cards;
    struct Level {
        double grid = 0;  // the snapping grid (0: the fine lines)
        size_t first = 0, count = 0;
    };
    std::vector<Level> levels;
    bool gone() const
    {
        return std::any_of(wires.begin(), wires.end(), [](const auto& w) { return w.expired(); });
    }
};
}  // namespace

struct GlWireRenderer::Batch {
    std::shared_ptr<const BatchData> data;
    std::shared_ptr<BatchCard> card;
    std::uint64_t used = 0;  // the draw it was last drawn in
};

size_t GlWireRenderer::cachedBytes() const
{
    size_t b = 0;
    for (const auto& [k, c] : m_cache) b += c ? c->bytes : 0;
    for (const auto& [k, c] : m_batches) b += c && c->card ? c->card->bytes : 0;
    return b;
}

void GlWireRenderer::cardUse(std::unordered_set<const void*>& seen, size_t& entries, size_t& bytes) const
{
    for (const auto& [k, c] : m_cache)
        if (c && seen.insert(c.get()).second) ++entries, bytes += c->bytes;
    for (const auto& [k, c] : m_batches)
        if (c && c->card && seen.insert(c->card.get()).second) ++entries, bytes += c->card->bytes;
}

size_t GlWireRenderer::dropGone()
{
    size_t b = 0;
    for (auto it = m_cache.begin(); it != m_cache.end();)
        if (it->second->wire.expired()) b += it->second.use_count() == 1 ? it->second->bytes : 0, it = m_cache.erase(it);
        else ++it;
    for (auto it = m_batches.begin(); it != m_batches.end();)
        if (it->second->data->gone()) b += it->second->card && it->second->card.use_count() == 1 ? it->second->card->bytes : 0, it = m_batches.erase(it);
        else ++it;
    return b;
}

GlWireRenderer::GlWireRenderer() = default;
GlWireRenderer::~GlWireRenderer() = default;

void GlWireRenderer::initialize()
{
    bool fresh8 = false;
    m_program = sharedGlProgram("shaded.8", fresh8);  // one for all the views of the window (GlPrograms.h)
    if (fresh8) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
    m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, R"(
        #version 330 core
        layout(location = 0) in vec3 a;  // per segment
        layout(location = 1) in vec3 b;
        // Card PERF-DWG: colour, half width and depth bias per segment (a batch of many objects' lines in one buffer),
        // or the same for every segment (one object's wire: set as constant attributes).
        layout(location = 2) in vec4 segColour;
        layout(location = 3) in vec2 segWidthBias;
        layout(location = 4) in float segOwner;  // card 77M (LineHide)
        uniform vec4 alongView;
        out vec3 vAxis;
        flat out float vOwner;
        flat out float vHalf;
        uniform float alphaScale;  // X-Ray and Ghosted: lines behind faces fainter
        out vec4 vColour;
        uniform mat4 clip;
        uniform vec2 size;
        uniform int useDepth;
        uniform int persp;
        uniform float liftA;
        uniform float lift;
        uniform float orthoShift;
        uniform float minW;
        float halfWidth, bias;
        uniform vec4 clipPlanes[8];  // clipping planes in the wire's frame (GlClip); kept where <= 0
        uniform int clipCount;
        uniform float pencil;  // Artistic: wobble in pixels
        uniform float seed;
        uniform float fadeBelow;  // card 39S: shorter segments (pixels) fainter
        uniform float fadeFloor;
        uniform float capScale;   // 1: square caps half the width past each end; 0: none
        out float fade;
        float depthOf(vec4 c) {
            float z = c.z / c.w;
            z = persp == 1 ? liftA - (liftA - z) / lift : z - orthoShift;
            return clamp(z - bias, -0.99999, 0.99999);
        }
        // As the contours': a slow wobble fixed to the screen, the same where two pieces of a line meet.
        vec2 wobble(vec2 p) {
            return pencil * vec2(sin(p.y * 0.045 + seed) + 0.5 * sin(p.x * 0.11 + 2.3 * seed),
                                 cos(p.x * 0.045 + 1.7 * seed) + 0.5 * cos(p.y * 0.13 + seed)) / 1.5;
        }
        void main() {
            fade = 1.0;
            halfWidth = segWidthBias.x;
            bias = segWidthBias.y;
            vOwner = segOwner;
            vHalf = halfWidth;
            vAxis = vec3(0.0);
            vColour = vec4(segColour.rgb, segColour.a * alphaScale);
            // The part of the segment the clipping planes keep (their kept sides together are convex: one piece).
            float t0 = 0.0, t1 = 1.0;
            for (int i = 0; i < clipCount; ++i) {
                float da = dot(clipPlanes[i], vec4(a, 1.0)), db = dot(clipPlanes[i], vec4(b, 1.0));
                if (da > 0.0 && db > 0.0) { t0 = 1.0; t1 = 0.0; }
                else if (da > 0.0) t0 = max(t0, da / (da - db));
                else if (db > 0.0) t1 = min(t1, da / (da - db));
            }
            if (t0 >= t1) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); return; }
            vec3 a1 = mix(a, b, t0), b1 = mix(a, b, t1);
            vec4 ca = clip * vec4(a1, 1.0), cb = clip * vec4(b1, 1.0);
            float da = dot(alongView, vec4(a1, 1.0)), db = dot(alongView, vec4(b1, 1.0));
            if (persp == 1) {  // the part in front of the near plane
                if (ca.w < minW && cb.w < minW) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); return; }
                if (ca.w < minW) ca = mix(ca, cb, (minW - ca.w) / (cb.w - ca.w));
                if (cb.w < minW) cb = mix(cb, ca, (minW - cb.w) / (ca.w - cb.w));
                da = 1.0 / max(ca.w, 1e-30);  // (w is the distance along the view)
                db = 1.0 / max(cb.w, 1e-30);
            }
            vec2 pa = (ca.xy / ca.w * 0.5 + 0.5) * size, pb = (cb.xy / cb.w * 0.5 + 0.5) * size;
            vec3 axis = vec3(0.0);
            {
                int vk = gl_VertexID;
                axis = (vk == 2 || vk == 3 || vk == 5) ? vec3(pb, db) : vec3(pa, da);
            }
            vAxis = axis;
            if (pencil > 0.0) { pa += wobble(pa); pb += wobble(pb); }
            vec2 d = pb - pa;
            float len = length(d);
            if (!(len > 1e-6)) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); return; }
            vec2 u = d / len, n = vec2(-u.y, u.x) * halfWidth;
            fade = fadeBelow > 0.0 ? clamp(len / fadeBelow, fadeFloor, 1.0) : 1.0;
            // Six corners a segment (two triangles), as LineBatch::quad: square caps half the width past each end.
            int k = gl_VertexID;
            bool atB = k == 2 || k == 3 || k == 5;
            float side = (k == 0 || k == 2 || k == 3) ? 1.0 : -1.0;
            float cap = capScale * halfWidth;
            vec2 p = atB ? pb + u * cap + side * n : pa - u * cap + side * n;
            float z = useDepth == 1 ? depthOf(atB ? cb : ca) : 0.0;
            gl_Position = vec4(p / size * 2.0 - 1.0, z, 1.0);
        })");
    m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, QByteArray("#version 330 core\n") + kLineHide + R"(
        uniform float pencil;
        in vec3 vAxis;
        flat in float vOwner;
        flat in float vHalf;
        in float fade;
        in vec4 vColour;
        out vec4 fragColor;
        float grain(vec2 p) { return fract(sin(dot(floor(p), vec2(12.9898, 78.233))) * 43758.5453); }
        void main() {
            if (hiddenLine(vAxis.xy, vAxis.z, vOwner, vHalf, 0.0)) discard;
            float a = vColour.a * fade;
            if (pencil > 0.0) a *= 0.45 + 0.55 * grain(gl_FragCoord.xy);  // graphite on paper: broken, uneven
            fragColor = vec4(vColour.rgb, a);
        })");
    if (!m_program->link()) qWarning("wire shader: %s", qPrintable(m_program->log()));
    }
    m_vao = std::make_unique<QOpenGLVertexArrayObject>();
    m_vao->create();
}

namespace {

// A wire's polylines sampled once for good: each interval halved while its middle is more than `tol` off the chord.
void finePolyline(const dn::WireSamples& w, double tol, std::vector<ON_3dPoint>& out)
{
    out.clear();
    if (w.exact || w.ts.size() < 2 || !w.curve) {
        out = w.pts;
        return;
    }
    const ON_Curve* c = w.curve.get();
    out.push_back(w.pts[0]);
    std::function<void(double, double, const ON_3dPoint&, const ON_3dPoint&, const ON_3dPoint&, int)> add =
        [&](double t0, double t1, const ON_3dPoint& p0, const ON_3dPoint& p1, const ON_3dPoint& pm, int depth) {
            const ON_3dVector ab = p1 - p0;
            const double len = ab.Length();
            const double off = len > 0 ? ON_CrossProduct(ab, pm - p0).Length() / len : pm.DistanceTo(p0);
            if (depth < 10 && off > tol) {
                const double tm = 0.5 * (t0 + t1);
                add(t0, tm, p0, pm, c->PointAt(0.5 * (t0 + tm)), depth + 1);
                add(tm, t1, pm, p1, c->PointAt(0.5 * (tm + t1)), depth + 1);
            } else {
                out.push_back(p1);
            }
        };
    for (size_t i = 1; i < w.ts.size(); ++i) add(w.ts[i - 1], w.ts[i], w.pts[i - 1], w.pts[i], w.mids[i - 1], 0);
}

}  // namespace

namespace {
// Card PERF-DWG: what a batch keeps of an item (its look and place), hashed.
std::uint64_t mix64(std::uint64_t h, std::uint64_t v)
{
    h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    h *= 0xff51afd7ed558ccdULL;
    return h ^ (h >> 33);
}
std::uint64_t bitsOf(double d)
{
    std::uint64_t u;
    std::memcpy(&u, &d, sizeof u);
    return u;
}
std::uint64_t bitsOf(float f)
{
    std::uint32_t u;
    std::memcpy(&u, &f, sizeof u);
    return u;
}
std::uint64_t itemHash(const GlWireRenderer::Item& item)
{
    std::uint64_t h = mix64(0x51ed270b27a1cbadULL, std::uint64_t(reinterpret_cast<std::uintptr_t>(item.wire.get())));
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) h = mix64(h, bitsOf(item.move.m_xform[r][c]));
    for (float c : item.colour) h = mix64(h, bitsOf(c));
    h = mix64(h, bitsOf(item.width));
    h = mix64(h, bitsOf(item.bias));
    h = mix64(h, bitsOf(item.owner));
    return mix64(h, item.clipped ? 1 : 2);
}
// Plain lines go into batches; a pencil line, one fading where short or one without caps is drawn on its own.
bool batchable(const GlWireRenderer::Item& item) { return item.pencil <= 0 && item.fadeBelow <= 0 && item.caps; }
std::uint8_t byteOf(float f) { return std::uint8_t(std::clamp(std::lround(f * 255.0f), 0L, 255L)); }

// A wire's polylines sampled fine (as GlWireRenderer::Cached's), with the middle and size of its box; shared by every
// view, let go with the wire.
struct FineWire {
    std::weak_ptr<const std::vector<dn::WireSamples>> wire;
    // Card 56E: a line or polyline's points are read where the wire keeps them (alive while the batch is made from
    // it); only a curve's refined points are kept here, in `own`.
    std::deque<std::vector<ON_3dPoint>> own;
    std::vector<const std::vector<ON_3dPoint>*> polylines;
    ON_3dPoint centre = ON_3dPoint::Origin;
    double size = 0;
    size_t segments = 0;  // 2026-12-27: how many line segments they come to (where the batches are cut)
};
std::mutex& batchLock()
{
    static std::mutex m;
    return m;
}
const FineWire& fineWire(const std::shared_ptr<const std::vector<dn::WireSamples>>& wire)
{
    static std::map<const std::vector<dn::WireSamples>*, std::unique_ptr<FineWire>> cache;
    static size_t sweptAt = 0;
    auto& slot = cache[wire.get()];
    if (!slot || slot->wire.lock() != wire) {
        slot = std::make_unique<FineWire>();
        slot->wire = wire;
        ON_BoundingBox box;
        for (const auto& w : *wire)
            for (const ON_3dPoint& p : w.pts) box.Set(p, box.IsValid());
        if (box.IsValid()) slot->centre = box.Center(), slot->size = box.Diagonal().Length();
        const double tol = box.IsValid() ? std::max(1e-9, 2e-4 * box.Diagonal().Length()) : 1e-3;
        for (const auto& w : *wire) {
            if (w.exact || w.ts.size() < 2 || !w.curve) {
                if (w.pts.size() >= 2) slot->polylines.push_back(&w.pts);
                continue;
            }
            std::vector<ON_3dPoint> poly;
            finePolyline(w, tol, poly);
            if (poly.size() >= 2) slot->polylines.push_back(&slot->own.emplace_back(std::move(poly)));
        }
        for (const auto* line : slot->polylines) slot->segments += line->size() - 1;
        dn::sweepGoneAsItGrows(cache, sweptAt, [](const auto& v) { return !v || v->wire.expired(); });
    }
    return *cache[wire.get()];
}

// Card 56E: batches' segments made lately, held a few seconds so every view finds them to put on its card; called with
// batchLock held.
std::vector<std::pair<std::chrono::steady_clock::time_point, std::shared_ptr<const BatchLines>>>& freshLines()
{
    static std::vector<std::pair<std::chrono::steady_clock::time_point, std::shared_ptr<const BatchLines>>> held;
    return held;
}
void dropStaleLines()
{
    auto& held = freshLines();
    const auto now = std::chrono::steady_clock::now();
    held.erase(std::remove_if(held.begin(), held.end(), [&](const auto& e) { return now - e.first > std::chrono::seconds(4); }),
               held.end());
}
// Roadmap 15, item 3: let go by the clock too, not only at the next draw (a still window does not draw: a large mesh's
// 48 MB of lines stayed in memory until the view was next touched). batchLock held.
bool g_linesTimer = false;
void armLinesTimer()
{
    if (g_linesTimer || !QCoreApplication::instance()) return;
    g_linesTimer = true;
    QTimer::singleShot(4500, QCoreApplication::instance(), [] {
        std::lock_guard<std::mutex> lock(batchLock());
        g_linesTimer = false;
        dropStaleLines();
        if (!freshLines().empty()) armLinesTimer();
    });
}
void keepFresh(std::shared_ptr<const BatchLines> lines)
{
    freshLines().emplace_back(std::chrono::steady_clock::now(), std::move(lines));
    armLinesTimer();
}

// The batch's lines worked out: placed, then snapped to coarser and coarser grids (each four times the last), kept while
// a level still has clearly fewer segments than the one before.
std::shared_ptr<const BatchData> makeBatch(const std::vector<const GlWireRenderer::Item*>& items, size_t from, size_t to)
{
    auto out = std::make_shared<BatchData>();
    out->clipped = items[from]->clipped;
    // Roadmap 15, item 3: a run reads its points where the wire keeps them (alive while the batch is made); only a moved
    // item's points are copied. (Before: every point copied once more, 27 MB for a mesh of 500,000 faces.)
    struct Run {
        const std::vector<ON_3dPoint>* points;
        BatchSegment look;
    };
    std::vector<Run> runs;
    std::deque<std::vector<ON_3dPoint>> movedPoints;
    size_t fineCount = 0;
    for (size_t k = from; k < to; ++k) {
        const GlWireRenderer::Item& item = *items[k];
        out->wires.push_back(item.wire);
        const FineWire& f = fineWire(item.wire);
        const bool moved = !item.move.IsIdentity();
        BatchSegment look{};
        for (int c = 0; c < 4; ++c) look.rgba[c] = byteOf(item.colour[c]);
        look.halfWidth = std::max(0.5f * item.width, 0.5f);
        look.bias = item.bias;
        look.owner = item.owner;
        for (const auto* poly : f.polylines) {
            Run r{poly, look};
            if (moved) {
                auto& own = movedPoints.emplace_back(*poly);
                for (ON_3dPoint& p : own) p.Transform(item.move);
                r.points = &own;
            }
            for (const ON_3dPoint& p : *r.points) out->box.Set(p, out->box.IsValid());
            fineCount += r.points->size() - 1;
            runs.push_back(r);
        }
    }
    out->centre = out->box.IsValid() ? out->box.Center() : ON_3dPoint::Origin;
    auto put = [&](BatchLines& to, const ON_3dPoint& a, const ON_3dPoint& b, const BatchSegment& look) {
        BatchSegment s = look;
        const ON_3dVector u = a - out->centre, v = b - out->centre;
        s.a[0] = float(u.x), s.a[1] = float(u.y), s.a[2] = float(u.z);
        s.b[0] = float(v.x), s.b[1] = float(v.y), s.b[2] = float(v.z);
        to.push_back(s);
    };
    // Roadmap 15, item 3: room for everything at once (the fine lines, and levels each at most half the one before:
    // twice the fine lines in all), so the array never grows by copying itself into a larger one (measured before: 80,
    // 60 and 48 MB blocks for 48 MB of lines). From the system the part never written costs nothing. A level is worked
    // out apart and added only when it is kept.
    const bool large = fineCount * 2 * sizeof(BatchSegment) >= dn::ScratchAllocator<BatchSegment>::kFromSystem;
    out->segments.reserve(large ? fineCount * 2 + 16 : fineCount);
    BatchLines level;
    // The fine lines.
    for (const Run& r : runs)
        for (size_t i = 1; i < r.points->size(); ++i) put(out->segments, (*r.points)[i - 1], (*r.points)[i], r.look);
    out->levels.push_back({0, 0, out->segments.size()});
    // Coarser levels: each point snapped to the grid's nearest corner, a segment kept where its ends land apart (a curve
    // smaller than the grid kept as one short segment: well under a pixel when the level is drawn, a dot).
    const double size = out->box.IsValid() ? out->box.Diagonal().Length() : 0;
    if (size > 0) {
        level.reserve(fineCount);
        for (double grid = size * 1e-5; grid < size * 0.05; grid *= 4) {
            const size_t first = out->segments.size();
            level.clear();
            auto snap = [&](const ON_3dPoint& p) {
                const ON_3dVector d = p - out->centre;
                return out->centre + ON_3dVector(std::round(d.x / grid) * grid, std::round(d.y / grid) * grid, std::round(d.z / grid) * grid);
            };
            for (const Run& r : runs) {
                const std::vector<ON_3dPoint>& pts = *r.points;
                ON_3dPoint last = snap(pts[0]);
                bool any = false;
                for (size_t i = 1; i < pts.size(); ++i) {
                    const ON_3dPoint q = snap(pts[i]);
                    if (q == last) continue;
                    put(level, last, q, r.look);
                    last = q;
                    any = true;
                }
                if (!any) {
                    // Smaller than the grid: still a dot as wide as its line (as the fine level draws it), from its first
                    // point to its farthest.
                    size_t far = 1;
                    for (size_t i = 2; i < pts.size(); ++i)
                        if (pts[i].DistanceTo(pts[0]) > pts[far].DistanceTo(pts[0])) far = i;
                    put(level, pts[0], pts[far], r.look);
                }
            }
            const size_t count = level.size();
            // Card 56E: a level is kept only at half the one before or fewer (a dense mesh's levels at 65% held as
            // much again as its fine lines, on each view's card).
            if (count * 2 > out->levels.back().count) continue;  // not much fewer: not worth a level
            out->segments.insert(out->segments.end(), level.begin(), level.end());
            out->levels.push_back({grid, first, count});
        }
    }
    if (!large) out->segments.shrink_to_fit();
    if (std::getenv("DNURBS_BATCH_TRACE")) {  // card 56E: what a batch's levels hold
        std::fprintf(stderr, "batch %zu runs:", runs.size());
        for (const BatchData::Level& l : out->levels) std::fprintf(stderr, " [grid %g: %zu]", l.grid, l.count);
        std::fprintf(stderr, " = %.1f MB\n", double(out->segments.size() * sizeof(BatchSegment)) / 1048576.0);
    }
    auto lines = std::make_shared<const BatchLines>(std::move(out->segments));
    out->segments = {};
    out->lines = lines;
    out->lineCount = lines->size();
    keepFresh(std::move(lines));
    return out;
}

std::shared_ptr<const BatchData> sharedBatch(std::uint64_t key, const std::vector<const GlWireRenderer::Item*>& items, size_t from, size_t to)
{
    static std::map<std::uint64_t, std::weak_ptr<const BatchData>> cache;
    static size_t sweptAt = 0;
    std::lock_guard<std::mutex> lock(batchLock());
    if (auto it = cache.find(key); it != cache.end())
        if (auto held = it->second.lock(); held && !held->gone()) return held;
    auto made = makeBatch(items, from, to);
    cache[key] = made;
    dn::sweepGoneAsItGrows(cache, sweptAt, [](const auto& v) { return v.expired(); });
    return made;
}

// How many pixels one model unit takes, at most, over a box seen through `clip` (0: part of it behind the camera's near
// plane, so not known).
double pixelsPerUnit(const ON_Xform& clip, const ON_BoundingBox& box, int width, int height, double minW)
{
    double best = 0;
    const double step = std::max(box.Diagonal().Length() * 1e-3, 1e-12);
    for (int i = 0; i < 8; ++i) {
        const ON_3dPoint c = box.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1);
        auto screen = [&](const ON_3dPoint& p, ON_2dPoint& s) {
            const double* m0 = clip.m_xform[0];
            const double* m1 = clip.m_xform[1];
            const double* m3 = clip.m_xform[3];
            const double w = m3[0] * p.x + m3[1] * p.y + m3[2] * p.z + m3[3];
            if (!(w > minW)) return false;
            s.x = (m0[0] * p.x + m0[1] * p.y + m0[2] * p.z + m0[3]) / w * 0.5 * width;
            s.y = (m1[0] * p.x + m1[1] * p.y + m1[2] * p.z + m1[3]) / w * 0.5 * height;
            return true;
        };
        ON_2dPoint s0;
        if (!screen(c, s0)) return 0;
        for (const ON_3dVector& d : {ON_3dVector::XAxis, ON_3dVector::YAxis, ON_3dVector::ZAxis}) {
            ON_2dPoint s1;
            if (!screen(c + d * step, s1)) return 0;
            best = std::max(best, s0.DistanceTo(s1) / step);
        }
    }
    return best;
}
}  // namespace

void GlWireRenderer::drawBatch(const std::vector<const Item*>& items, size_t from, size_t to, std::uint64_t key, const ON_Xform& clip,
                               int width, int height, const Depth& depth)
{
    auto& slot = m_batches[key];
    if (slot && slot->data->gone()) slot.reset();
    if (!slot) {
        slot = std::make_unique<Batch>();
        slot->data = sharedBatch(key, items, from, to);
        // Roadmap 15, item 3: on the card already for a view that shares it? Then that buffer.
        const void* group = cardGroup();
        std::shared_ptr<const BatchLines> lines;
        {
            std::lock_guard<std::mutex> lock(batchLock());
            auto& cards = slot->data->cards;
            cards.erase(std::remove_if(cards.begin(), cards.end(), [](const auto& w) { return w.expired(); }), cards.end());
            for (const auto& w : cards)
                if (auto c = w.lock(); c && c->group == group) slot->card = std::move(c);
            if (!slot->card) {
                lines = slot->data->lines.lock();
                if (!lines || lines->size() != slot->data->lineCount) lines = makeBatch(items, from, to)->lines.lock();  // let go: again
            }
        }
        if (!slot->card) {
            const size_t n = lines ? lines->size() : 0;
            slot->card = std::make_shared<BatchCard>();
            slot->card->group = group;
            slot->card->segments.create();
            slot->card->segments.setUsagePattern(QOpenGLBuffer::StaticDraw);
            slot->card->segments.bind();
            slot->card->segments.allocate(n ? lines->data() : nullptr, int(n * sizeof(BatchSegment)));
            slot->card->bytes = n * sizeof(BatchSegment);
            std::lock_guard<std::mutex> lock(batchLock());
            slot->data->cards.push_back(slot->card);
        }
    }
    slot->used = m_drawCount;
    const BatchData& d = *slot->data;
    if (d.levels.empty() || d.levels.front().count == 0) return;
    // The coarsest level whose grid is under a third of a pixel anywhere in the batch.
    const BatchData::Level* level = &d.levels.front();
    if (d.levels.size() > 1) {
        const double ppu = pixelsPerUnit(clip, d.box, width, height, depth.perspective ? depth.minW : -1e300);
        if (ppu > 0)
            for (const BatchData::Level& l : d.levels)
                if (l.grid * ppu < 0.33) level = &l;
    }
    if (level->count == 0) return;
    auto* f = QOpenGLContext::currentContext()->extraFunctions();
    const ON_Xform at = ON_Xform::TranslationTransformation(ON_3dVector(d.centre));
    const ON_Xform m = clip * at;
    float values[16];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) values[r * 4 + c] = float(m.m_xform[r][c]);
    m_program->setUniformValue("clip", QMatrix4x4(values));
    m_program->setUniformValue("alongView", alongView(depth.hide.view, at));
    GlClip::apply(*m_program, at, d.clipped);
    slot->card->segments.bind();
    const int stride = int(sizeof(BatchSegment));
    const size_t base = level->first * sizeof(BatchSegment);
    for (GLuint k = 0; k < 5; ++k) f->glEnableVertexAttribArray(k);
    f->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(base + offsetof(BatchSegment, a)));
    f->glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(base + offsetof(BatchSegment, b)));
    f->glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, reinterpret_cast<void*>(base + offsetof(BatchSegment, rgba)));
    f->glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(base + offsetof(BatchSegment, halfWidth)));
    f->glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(base + offsetof(BatchSegment, owner)));
    for (GLuint k = 0; k < 5; ++k) f->glVertexAttribDivisor(k, 1);
    f->glDrawArraysInstanced(GL_TRIANGLES, 0, 6, int(level->count));
    f->glDisableVertexAttribArray(2);
    f->glDisableVertexAttribArray(3);
    f->glDisableVertexAttribArray(4);
    f->glVertexAttribDivisor(2, 0);
    f->glVertexAttribDivisor(3, 0);
    f->glVertexAttribDivisor(4, 0);
}

void GlWireRenderer::draw(const std::vector<Item>& items, const ON_Xform& clip, int width, int height, const Depth& depth)
{
    ++m_drawCount;
    {
        std::lock_guard<std::mutex> lock(batchLock());
        dropStaleLines();  // card 56E
    }
    for (auto it = m_cache.begin(); it != m_cache.end();) it = it->second->wire.expired() ? m_cache.erase(it) : std::next(it);
    // Batches not drawn for a while (what they held changed): let go, after a few draws' grace, so a view drawn twice a
    // frame (X-Ray) or a selection turned on and off again finds them.
    for (auto it = m_batches.begin(); it != m_batches.end();) it = it->second->used + 8 < m_drawCount ? m_batches.erase(it) : std::next(it);
    if (!m_program || items.empty()) return;
    auto* f = QOpenGLContext::currentContext()->extraFunctions();
    m_program->bind();
    m_vao->bind();
    m_program->setUniformValue("size", QVector2D(float(std::max(width, 1)), float(std::max(height, 1))));
    m_program->setUniformValue("useDepth", depth.on ? 1 : 0);
    m_program->setUniformValue("persp", depth.perspective ? 1 : 0);
    m_program->setUniformValue("liftA", depth.a);
    m_program->setUniformValue("lift", depth.lift);
    m_program->setUniformValue("orthoShift", depth.orthoShift);
    m_program->setUniformValue("minW", depth.minW);
    m_program->setUniformValue("alphaScale", depth.fade);
    setLineHide(*m_program, depth.hide, depth.perspective);
    f->glEnable(GL_BLEND);
    f->glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);  // the picture stays opaque
    std::vector<ON_3dPoint> poly;
    // Card PERF-DWG: runs of plain lines in batches, cut where what they hold says (so the cuts fall in the same places
    // when an item is added or taken out before them), in the order given (what is drawn later stays on top). A batch is
    // also cut before an item far from where it started (for its size), so the floats on the card keep their precision.
    std::vector<const Item*> run;
    auto flushRun = [&] {
        if (run.empty()) return;
        m_program->setUniformValue("pencil", 0.f);
        m_program->setUniformValue("seed", 0.f);
        m_program->setUniformValue("fadeBelow", 0.f);
        m_program->setUniformValue("fadeFloor", 0.f);
        m_program->setUniformValue("capScale", 1.0f);
        size_t segments = 0;  // those of the item placed last
        auto placed = [&](const Item& item, ON_3dPoint& centre, double& size) {
            std::lock_guard<std::mutex> lock(batchLock());
            const FineWire& fw = fineWire(item.wire);
            centre = fw.centre;
            size = fw.size;
            segments = fw.segments;
            if (!item.move.IsIdentity()) {
                centre.Transform(item.move);
                const double sx = ON_3dVector(item.move.m_xform[0][0], item.move.m_xform[1][0], item.move.m_xform[2][0]).Length();
                const double sy = ON_3dVector(item.move.m_xform[0][1], item.move.m_xform[1][1], item.move.m_xform[2][1]).Length();
                const double sz = ON_3dVector(item.move.m_xform[0][2], item.move.m_xform[1][2], item.move.m_xform[2][2]).Length();
                size *= std::max({sx, sy, sz});
            }
        };
        size_t from = 0;
        std::uint64_t key = 0x2545f4914f6cdd1dULL;
        ON_3dPoint start;
        double startSize = 0;
        placed(*run[0], start, startSize);
        // 2026-12-27 (70 balloons from one script took over 2 GB): an item added to a batch makes the whole batch again,
        // and the ones before it are still held for a few draws, so what a batch holds is bounded by its lines, not only
        // by its items. An item of many lines ends its batch more often, for what it holds (about 32,000 segments a
        // batch on average, 1.3 MB); plain lines as before (256 items on average).
        constexpr size_t kBatchSegments = 32768;
        size_t held = 0, here = segments;  // in the batch so far; the item at k's
        for (size_t k = 0; k < run.size(); ++k) {
            const std::uint64_t h = itemHash(*run[k]);
            key = mix64(key, h);
            held += here;
            const std::uint64_t ends = std::max<std::uint64_t>(1, here / (kBatchSegments / 256));  // times in 256
            bool cut = k + 1 == run.size() || (h & 255) < ends || held >= 4 * kBatchSegments || k + 1 - from >= 4096 ||
                       run[k + 1]->clipped != run[from]->clipped;
            if (k + 1 < run.size()) {
                ON_3dPoint next;
                double nextSize = 0;
                placed(*run[k + 1], next, nextSize);
                here = segments;
                // Far, for its size, from where the batch began: a float's step there would show when zoomed in on it.
                const double reach = 16000 * std::max(std::min(startSize, nextSize), 1e-9);
                cut = cut || next.DistanceTo(start) > reach;
            }
            if (!cut) continue;
            drawBatch(run, from, k + 1, mix64(key, k + 1 - from), clip, width, height, depth);
            from = k + 1;
            held = 0;
            key = 0x2545f4914f6cdd1dULL;
            if (from < run.size()) placed(*run[from], start, startSize);
        }
        run.clear();
    };
    for (const Item& item : items) {
        const auto* wire = item.wire.get();
        if (!wire || wire->empty()) continue;
        if (batchable(item)) {
            run.push_back(&item);
            continue;
        }
        flushRun();
        auto& slot = m_cache[wire];
        static CardShare<Cached> sharedWires;  // roadmap 15, item 3
        if (!slot || slot->wire.lock() != item.wire) slot = sharedWires.find(wire, [&](const Cached& c) { return c.wire.lock() == item.wire; });
        if (!slot) {
            slot = std::make_shared<Cached>();
            sharedWires.keep(wire, slot);
            slot->wire = item.wire;
            ON_BoundingBox box;
            for (const auto& w : *wire)
                for (const ON_3dPoint& p : w.pts) box.Set(p, box.IsValid());
            slot->centre = box.IsValid() ? box.Center() : ON_3dPoint::Origin;
            const double tol = box.IsValid() ? std::max(1e-9, 2e-4 * box.Diagonal().Length()) : 1e-3;
            dn::ScratchVector<float> data;  // roadmap 15, item 3: handed straight back after it is on the card
            size_t points = 0;
            for (const auto& w : *wire) points += w.pts.size();
            data.reserve(points * 6);  // a line or polyline: exact; a curve refined finer grows it
            for (const auto& w : *wire) {
                finePolyline(w, tol, poly);
                for (size_t i = 1; i < poly.size(); ++i) {
                    const ON_3dVector a = poly[i - 1] - slot->centre, b = poly[i] - slot->centre;
                    data.insert(data.end(), {float(a.x), float(a.y), float(a.z), float(b.x), float(b.y), float(b.z)});
                }
            }
            slot->count = int(data.size() / 6);
            slot->segments.create();
            slot->segments.setUsagePattern(QOpenGLBuffer::StaticDraw);
            slot->segments.bind();
            slot->segments.allocate(data.data(), int(data.size() * sizeof(float)));
            slot->bytes = data.size() * sizeof(float);
        }
        if (slot->count == 0) continue;
        const ON_Xform m = clip * item.move * ON_Xform::TranslationTransformation(ON_3dVector(slot->centre));
        float values[16];
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) values[r * 4 + c] = float(m.m_xform[r][c]);
        m_program->setUniformValue("clip", QMatrix4x4(values));
        GlClip::apply(*m_program, item.move * ON_Xform::TranslationTransformation(ON_3dVector(slot->centre)), item.clipped);
        m_program->setUniformValue("alongView", alongView(depth.hide.view, item.move * ON_Xform::TranslationTransformation(ON_3dVector(slot->centre))));
        // One colour, width and bias for every segment: constant attributes.
        f->glVertexAttrib4f(2, item.colour[0], item.colour[1], item.colour[2], item.colour[3]);
        f->glVertexAttrib2f(3, std::max(0.5f * item.width, 0.5f), item.bias);
        f->glVertexAttrib1f(4, item.owner);
        m_program->setUniformValue("pencil", item.pencil);
        m_program->setUniformValue("seed", item.seed);
        m_program->setUniformValue("fadeBelow", item.fadeBelow);
        m_program->setUniformValue("fadeFloor", item.fadeFloor);
        m_program->setUniformValue("capScale", item.caps ? 1.0f : 0.0f);
        slot->segments.bind();
        f->glEnableVertexAttribArray(0);
        f->glEnableVertexAttribArray(1);
        f->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * int(sizeof(float)), nullptr);
        f->glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * int(sizeof(float)), reinterpret_cast<void*>(3 * sizeof(float)));
        f->glVertexAttribDivisor(0, 1);
        f->glVertexAttribDivisor(1, 1);
        f->glDrawArraysInstanced(GL_TRIANGLES, 0, 6, slot->count);
    }
    flushRun();
    endLineHide(depth.hide);
    f->glVertexAttribDivisor(0, 0);
    f->glVertexAttribDivisor(1, 0);
    m_vao->release();
    m_program->release();
}
