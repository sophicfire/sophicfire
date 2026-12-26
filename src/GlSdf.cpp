// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "GlPrograms.h"
#include "GlSdf.h"

#include <QMatrix3x3>
#include <QMatrix4x4>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QVector2D>
#include <QVector3D>
#include <QVector4D>

#ifndef GL_DEPTH_CLAMP
#define GL_DEPTH_CLAMP 0x864F
#endif
#include <algorithm>
#include <cmath>

#include "GlShaded.h"
#include "core/SdfGlsl.h"
#include "core/VoxelField.h"

struct GlSdfRenderer::Data {
    std::weak_ptr<const dn::SdfGpu> owner;
    unsigned params = 0;
    unsigned fields[dn::kSdfGlslFields] = {0, 0, 0, 0};
    ~Data()
    {
        auto* ctx = QOpenGLContext::currentContext();
        if (!ctx) return;
        QOpenGLExtraFunctions* f = ctx->extraFunctions();
        if (params) f->glDeleteTextures(1, &params);
        for (unsigned& t : fields)
            if (t) f->glDeleteTextures(1, &t);
    }
};

namespace {

QMatrix4x4 toQt(const ON_Xform& m)
{
    float v[16];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) v[r * 4 + c] = float(m.m_xform[r][c]);
    return QMatrix4x4(v);
}

// The box round the tree, from its 36 corners' numbers (each face turning anticlockwise seen from outside); only the
// far faces are drawn, so a pixel is marched once, also with the eye inside the box.
const char* kVertex = R"(
        #version 330 core
        uniform mat4 clipTree;
        uniform vec3 boxLo, boxHi;
        const int corner[36] = int[36](0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
                                       1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7);
        void main() {
            int c = corner[gl_VertexID];
            vec3 p = vec3((c == 1 || c == 2 || c == 5 || c == 6) ? boxHi.x : boxLo.x,
                          (c == 2 || c == 3 || c == 6 || c == 7) ? boxHi.y : boxLo.y,
                          c >= 4 ? boxHi.z : boxLo.z);
            gl_Position = clipTree * vec4(p, 1.0);
        })";

const char* kFragmentHead = R"(
        #version 330 core
        uniform sampler2D sdfParams;
        uniform sampler3D sdfField0;
        uniform sampler3D sdfField1;
        uniform sampler3D sdfField2;
        uniform sampler3D sdfField3;
)";

// The march and the light (as GlShadedRenderer's mesh shader), after the tree's code.
const char* kFragmentMain = R"(
        uniform mat4 clipTree;     // the tree's space to clip space
        uniform mat4 invClipTree;  // and back
        uniform mat4 treeToWorld;
        uniform mat3 normalTurn;   // the tree's normals to the world's
        uniform vec4 vp;           // the GL viewport
        uniform vec3 boxLo, boxHi;
        uniform float stepK;
        uniform int maxSteps;
        uniform vec3 colour;
        uniform vec3 light;
        uniform vec2 shade;
        uniform float alpha;
        uniform float backShade;
        uniform int backTint;
        uniform vec3 backColour;
        uniform int glossy;
        uniform int persp;
        uniform vec3 eye;
        uniform vec3 camUp;
        uniform int shadowOn;
        uniform float shadowStrength;
        uniform sampler2D shadowMap;
        uniform mat4 sunClip;
        uniform float sunOffset;
        out vec4 fragColor;
        vec4 unproject(vec2 ndc, float z) {
            vec4 a = invClipTree * vec4(ndc, z, 1.0);
            return a / a.w;
        }
        float sunlit(vec3 n, vec4 sun) {
            vec3 p = sun.xyz / sun.w * 0.5 + 0.5;
            if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0 || p.z > 1.0) return 1.0;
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
            vec2 ndc = (gl_FragCoord.xy - vp.xy) / vp.zw * 2.0 - 1.0;
            vec4 a = unproject(ndc, -1.0), b = unproject(ndc, 1.0);
            vec2 next = ndc + vec2(2.0 / vp.z, 0.0);
            float f0 = distance(a.xyz, unproject(next, -1.0).xyz), f1 = distance(b.xyz, unproject(next, 1.0).xyz);
            vec3 ro = a.xyz;
            vec3 seg = b.xyz - a.xyz;
            float len = length(seg);
            if (!(len > 0.0)) discard;
            vec3 rd = seg / len;
            vec3 safe = vec3(abs(rd.x) > 1e-12 ? rd.x : 1e-12, abs(rd.y) > 1e-12 ? rd.y : 1e-12, abs(rd.z) > 1e-12 ? rd.z : 1e-12);
            vec3 t0 = (boxLo - ro) / safe, t1 = (boxHi - ro) / safe;
            vec3 tlo = min(t0, t1), thi = max(t0, t1);
            float tn = max(max(tlo.x, tlo.y), max(tlo.z, 0.0));
            float tf = min(min(thi.x, thi.y), min(thi.z, len));
            if (tn > tf) discard;
            float diag = distance(boxLo, boxHi);
            float t = tn;
            bool hit = false;
            bool through = false;  // marching inside (from a point the clipping planes cut away, or the eye inside)
            vec3 p = ro + rd * t;
            float eps = 0.0;
            float tPrev = t;
            for (int i = 0; i < maxSteps; ++i) {
                p = ro + rd * t;
                float d = sdfMap(p);
                eps = max(0.5 * (f0 + (f1 - f0) * (t / len)), 1e-6 * diag);
                if (i == 0 && d < 0.0) through = true;  // starts inside: the far side, as the mesh shows it
                if (through) d = abs(d);
                if (!through && i > 0 && d < -eps) {
                    // Card SDF-DISP: stepped past the surface (a value that overstated): the crossing between the
                    // last two points, halved down to under a pixel, not the point inside.
                    float a0 = tPrev, a1 = t;
                    for (int j = 0; j < 24 && a1 - a0 > eps; ++j) {
                        float m = 0.5 * (a0 + a1);
                        if (sdfMap(ro + rd * m) < 0.0) a1 = m; else a0 = m;
                    }
                    t = a1;
                    p = ro + rd * t;
                    d = 0.0;
                }
                if (d < eps) {
                    if (clippedAt(p)) {
                        through = true;
                        t += 2.0 * eps;
                        continue;
                    }
                    hit = true;
                    break;
                }
                tPrev = t;
                t += d * stepK;
                if (t > tf) break;
            }
            if (!hit) discard;
            // The normal from the field (four samples a little apart).
            float h = max(0.5 * eps, 1e-6 * diag);
            sdfSmoothFetch = true;  // card SDF-DISP: sampled parts' normals from a smooth (cubic) reading
            const vec2 k = vec2(1.0, -1.0);
            vec3 nt = k.xyy * sdfMap(p + k.xyy * h) + k.yyx * sdfMap(p + k.yyx * h) + k.yxy * sdfMap(p + k.yxy * h) +
                      k.xxx * sdfMap(p + k.xxx * h);
            vec3 n = normalTurn * nt;
            float nl = length(n);
            n = nl > 1e-20 ? n / nl : vec3(0.0, 0.0, 1.0);
            vec3 wp = (treeToWorld * vec4(p, 1.0)).xyz;
            vec3 v = -normalize(mat3(treeToWorld) * rd);  // towards the eye (the camera's own eye is not always given)
            bool front = dot(n, v) >= 0.0;
            if (!front) n = -n;
            vec4 c = clipTree * vec4(p, 1.0);
            gl_FragDepth = clamp(c.z / c.w * 0.5 + 0.5, 0.0, 1.0);
            float dl = max(0.0, dot(n, light));
            if (shadowOn != 0 && dl > 0.0) dl *= mix(1.0 - shadowStrength, 1.0, sunlit(n, sunClip * vec4(wp + n * sunOffset, 1.0)));
            float kk = (front ? 1.0 : backShade) * min(1.0, shade.x + shade.y * dl);
            vec3 col = (!front && backTint != 0) ? backColour : colour;
            if (glossy != 0) {
                vec3 r = reflect(-v, n);
                float up = dot(r, vec3(0.0, 0.0, 1.0));
                vec3 sky = mix(vec3(0.55, 0.58, 0.62), vec3(0.98, 0.99, 1.0), smoothstep(-0.05, 0.6, up));
                vec3 env = up < -0.02 ? mix(vec3(0.30, 0.31, 0.33), vec3(0.12, 0.12, 0.13), smoothstep(-0.02, -0.6, up)) : sky;
                float key = max(dot(r, light), 0.0);
                vec3 side = normalize(light - 2.0 * dot(light, camUp) * camUp);
                float fill = max(dot(r, side), 0.0);
                float fres = 0.04 + 0.96 * pow(1.0 - max(dot(n, v), 0.0), 5.0);
                vec3 lit = col * (0.30 + 0.62 * dl) + fres * env * 0.85;
                lit += vec3(1.0) * (0.55 * pow(key, 18.0) + 0.9 * pow(key, 220.0)) + vec3(0.9, 0.95, 1.0) * 0.25 * pow(fill, 12.0);
                fragColor = vec4(min(lit, vec3(1.0)), alpha);
                return;
            }
            fragColor = vec4(min(col * kk, vec3(1.0)), alpha);
        })";

}  // namespace

GlSdfRenderer::GlSdfRenderer() = default;
GlSdfRenderer::~GlSdfRenderer() = default;

QOpenGLShaderProgram* GlSdfRenderer::program(const std::string& code)
{
    if (m_failed.count(code)) return nullptr;
    auto it = m_programs.find(code);
    if (it != m_programs.end()) return it->second.get();
    if (m_programs.size() >= 24) m_programs.clear();  // shapes edited one after another: the old ones are not needed
    // One for all the views of the window (GlPrograms.h): a shape's program was compiled once for each view showing it.
    bool fresh = false;
    auto p = sharedGlProgram("sdf:" + code, fresh);
    const std::string fragment = std::string(kFragmentHead) + GlClip::kGlsl + "\n" + code + kFragmentMain;
    const bool ok = fresh ? p->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertex) &&
                                p->addShaderFromSourceCode(QOpenGLShader::Fragment, QByteArray::fromStdString(fragment)) && p->link()
                          : p->isLinked();
    if (!ok) {
        qWarning("SDF ray-marching shader: %s", qPrintable(p->log()));
        m_failed.insert(code);
        return nullptr;
    }
    return (m_programs[code] = std::move(p)).get();
}

GlSdfRenderer::Data* GlSdfRenderer::data(const std::shared_ptr<const dn::SdfGpu>& sdf)
{
    auto& slot = m_data[sdf.get()];
    if (slot && slot->owner.lock() == sdf) return slot.get();
    slot = std::make_unique<Data>();
    slot->owner = sdf;
    QOpenGLExtraFunctions* f = QOpenGLContext::currentContext()->extraFunctions();
    // The numbers: four floats a texel, rows of kSdfGlslRow.
    const auto& P = sdf->glsl.params;
    const int count = int(P.size() / 4);
    const int w = std::max(1, std::min(count, dn::kSdfGlslRow)), h = std::max(1, (count + dn::kSdfGlslRow - 1) / dn::kSdfGlslRow);
    std::vector<float> texels(size_t(w) * size_t(h) * 4, 0.f);
    std::copy(P.begin(), P.end(), texels.begin());
    f->glGenTextures(1, &slot->params);
    f->glBindTexture(GL_TEXTURE_2D, slot->params);
    f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    f->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, w, h, 0, GL_RGBA, GL_FLOAT, texels.data());
    // Sampled fields: one float a node, filtered linearly between the nodes (as ScalarGrid::sample).
    for (size_t i = 0; i < sdf->glsl.fields.size() && i < size_t(dn::kSdfGlslFields); ++i) {
        const dn::ScalarGrid& g = *sdf->glsl.fields[i];
        f->glGenTextures(1, &slot->fields[i]);
        f->glBindTexture(GL_TEXTURE_3D, slot->fields[i]);
        f->glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        f->glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        for (GLenum e : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R}) f->glTexParameteri(GL_TEXTURE_3D, e, GL_CLAMP_TO_EDGE);
        f->glTexImage3D(GL_TEXTURE_3D, 0, GL_R32F, GLsizei(g.nx), GLsizei(g.ny), GLsizei(g.nz), 0, GL_RED, GL_FLOAT, g.v.data());
    }
    f->glBindTexture(GL_TEXTURE_3D, 0);
    f->glBindTexture(GL_TEXTURE_2D, 0);
    return slot.get();
}

void GlSdfRenderer::prune()
{
    for (auto it = m_data.begin(); it != m_data.end();) it = it->second->owner.expired() ? m_data.erase(it) : std::next(it);
}

bool GlSdfRenderer::draw(const std::shared_ptr<const dn::SdfGpu>& sdf, const ON_Xform& move, const ON_Xform& clip,
                         const float colour[3], const Shading& s)
{
    if (!sdf || !sdf->box.IsValid()) return false;
    QOpenGLShaderProgram* prog = program(sdf->glsl.code);
    if (!prog) return false;
    QOpenGLExtraFunctions* f = QOpenGLContext::currentContext()->extraFunctions();
    if (!m_vao) {
        m_vao = std::make_unique<QOpenGLVertexArrayObject>();
        m_vao->create();
    }
    Data* d = data(sdf);
    const ON_Xform treeToWorld = move * sdf->toWorld;
    const ON_Xform clipTree = clip * treeToWorld;
    ON_Xform inv = clipTree;
    if (!inv.Invert()) return false;
    ON_Xform turn = treeToWorld;
    turn.Invert();
    turn.Transpose();
    float nt[9];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) nt[r * 3 + c] = float(turn.m_xform[r][c]);
    GLint vpv[4] = {0, 0, 1, 1};
    f->glGetIntegerv(GL_VIEWPORT, vpv);

    prog->bind();
    m_vao->bind();
    prog->setUniformValue("clipTree", toQt(clipTree));
    prog->setUniformValue("invClipTree", toQt(inv));
    prog->setUniformValue("treeToWorld", toQt(treeToWorld));
    prog->setUniformValue("normalTurn", QMatrix3x3(nt));
    prog->setUniformValue("vp", QVector4D(float(vpv[0]), float(vpv[1]), float(vpv[2]), float(vpv[3])));
    prog->setUniformValue("boxLo", QVector3D(float(sdf->box.m_min.x), float(sdf->box.m_min.y), float(sdf->box.m_min.z)));
    prog->setUniformValue("boxHi", QVector3D(float(sdf->box.m_max.x), float(sdf->box.m_max.y), float(sdf->box.m_max.z)));
    prog->setUniformValue("stepK", float(0.95 * sdf->glsl.stepScale));
    prog->setUniformValue("maxSteps", int(std::min(600.0, 160.0 / sdf->glsl.stepScale)));
    prog->setUniformValue("colour", QVector3D(colour[0], colour[1], colour[2]));
    prog->setUniformValue("light", QVector3D(float(s.light.x), float(s.light.y), float(s.light.z)));
    prog->setUniformValue("shade", QVector2D(s.ambient, s.diffuse));
    prog->setUniformValue("alpha", s.alpha);
    prog->setUniformValue("backShade", s.backShade);
    prog->setUniformValue("backTint", s.backTint ? 1 : 0);
    prog->setUniformValue("backColour", QVector3D(s.backColour[0], s.backColour[1], s.backColour[2]));
    prog->setUniformValue("glossy", s.glossy ? 1 : 0);
    prog->setUniformValue("persp", s.perspective ? 1 : 0);
    const ON_3dVector e = s.perspective ? ON_3dVector(s.eye) : s.forward;
    prog->setUniformValue("eye", QVector3D(float(e.x), float(e.y), float(e.z)));
    prog->setUniformValue("camUp", QVector3D(float(s.up.x), float(s.up.y), float(s.up.z)));
    prog->setUniformValue("shadowOn", s.shadowOn ? 1 : 0);
    prog->setUniformValue("shadowStrength", s.shadowStrength);
    prog->setUniformValue("shadowMap", 1);
    prog->setUniformValue("sunClip", toQt(s.sunClip));
    prog->setUniformValue("sunOffset", s.sunOffset);
    GlClip::apply(*prog, treeToWorld);
    prog->setUniformValue("sdfParams", 2);
    f->glActiveTexture(GL_TEXTURE2);
    f->glBindTexture(GL_TEXTURE_2D, d->params);
    for (int i = 0; i < dn::kSdfGlslFields; ++i) {
        const QByteArray name = QByteArray("sdfField") + QByteArray::number(i);
        prog->setUniformValue(name.constData(), 3 + i);
        f->glActiveTexture(GLenum(GL_TEXTURE3 + i));
        f->glBindTexture(GL_TEXTURE_3D, d->fields[i]);
    }
    f->glActiveTexture(GL_TEXTURE0);
    // The far faces only (a mirrored placing turns the faces' order round).
    const bool culling = f->glIsEnabled(GL_CULL_FACE);
    const double det = treeToWorld.Determinant();
    f->glEnable(GL_CULL_FACE);
    f->glCullFace(det < 0 ? GL_BACK : GL_FRONT);
    // Card SDF-DISP: the box is bigger than the object (a sampled part's room, half the blends, 2 %), and the view's
    // near and far planes are fitted to the objects: where its far faces lay past the far plane they were cut away and
    // those pixels were never marched (a hole with straight sides that moved with the camera). Not cut: each pixel's
    // depth is the hit's own (gl_FragDepth).
    const bool clamped = f->glIsEnabled(GL_DEPTH_CLAMP);
    f->glEnable(GL_DEPTH_CLAMP);
    f->glDrawArrays(GL_TRIANGLES, 0, 36);
    if (!clamped) f->glDisable(GL_DEPTH_CLAMP);
    f->glCullFace(GL_BACK);
    if (!culling) f->glDisable(GL_CULL_FACE);
    for (int i = 0; i < dn::kSdfGlslFields; ++i) {
        f->glActiveTexture(GLenum(GL_TEXTURE3 + i));
        f->glBindTexture(GL_TEXTURE_3D, 0);
    }
    f->glActiveTexture(GL_TEXTURE2);
    f->glBindTexture(GL_TEXTURE_2D, 0);
    f->glActiveTexture(GL_TEXTURE0);
    m_vao->release();
    ++dn::sdfGpuDrawn();
    return true;
}
