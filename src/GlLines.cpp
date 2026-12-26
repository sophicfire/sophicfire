// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "GlPrograms.h"
#include "GlLines.h"

#include <QOpenGLBuffer>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>
#include <QOpenGLVertexArrayObject>
#include <QImage>
#include <QVector2D>
#include <algorithm>
#include <cmath>

void LineBatch::pen(const QColor& color, float width, bool dashed)
{
    m_color = color;
    m_width = width;
    m_dashed = dashed;
    const float unit = std::max(width, 1.0f);
    m_pattern = dashed ? std::array<float, 6>{4 * unit, 2 * unit, 0, 0, 0, 0} : std::array<float, 6>{};
}

void LineBatch::pen(const QColor& color, float width, const std::array<float, 6>& pattern)
{
    m_color = color;
    m_width = width;
    m_pattern = pattern;
    m_dashed = std::any_of(pattern.begin(), pattern.end(), [](float v) { return v > 0; });
}

void LineBatch::polyline(const std::vector<QPointF>& pts, const std::vector<float>& depth)
{
    double d = 0;
    for (size_t i = 1; i < pts.size(); ++i) {
        const bool z = depth.size() == pts.size();
        quad(pts[i - 1], pts[i], d, z ? depth[i - 1] : 0.f, z ? depth[i] : 0.f);
        d += std::hypot(pts[i].x() - pts[i - 1].x(), pts[i].y() - pts[i - 1].y());
    }
}

void LineBatch::dot(const QPointF& c, float diameter, const QColor& rim, float rimWidth, float depth)
{
    // A filled disc is a closed ring of radius R/2 drawn R wide: it covers everything from the centre
    // out to R. The rim first, then the dot a hair nearer so it wins at the same depth.
    const QColor fill = m_color;
    const float width = m_width;
    const bool dashed = m_dashed;
    const auto pattern = m_pattern;
    m_dashed = false;
    m_pattern = {};
    auto disc = [&](float radius, const QColor& color, float z) {
        m_color = color;
        m_width = radius;
        const int n = 16;
        for (int i = 0; i < n; ++i) {
            const double a0 = 2 * M_PI * i / n, a1 = 2 * M_PI * (i + 1) / n;
            const double r = 0.5 * radius;
            quad(QPointF(c.x() + r * std::cos(a0), c.y() + r * std::sin(a0)),
                 QPointF(c.x() + r * std::cos(a1), c.y() + r * std::sin(a1)), 0, z, z);
        }
    };
    if (rimWidth > 0) disc(0.5f * diameter + rimWidth, rim, depth);
    disc(0.5f * diameter, fill, depth - 1e-5f);
    m_color = fill;
    m_width = width;
    m_dashed = dashed;
    m_pattern = pattern;
}

void LineBatch::quad(const QPointF& a, const QPointF& b, double d0, float za, float zb)
{
    const double dx = b.x() - a.x(), dy = b.y() - a.y();
    const double len = std::hypot(dx, dy);
    if (!(len > 1e-9) || !std::isfinite(len)) return;
    const double ux = dx / len, uy = dy / len;
    const double half = std::max(0.5f * m_width, 0.5f);
    // Solid lines get square caps (half the width past each end) so joints close, as with QPainter.
    const double ext = m_dashed ? 0 : half;
    const double nx = -uy * half, ny = ux * half;
    const double ax = a.x() - ux * ext, ay = a.y() - uy * ext, bx = b.x() + ux * ext, by = b.y() + uy * ext;
    const float r = float(m_color.redF()), g = float(m_color.greenF()), bl = float(m_color.blueF()), al = float(m_color.alphaF());
    auto put = [&](double x, double y, float z, double dist) {
        for (float v : {float(x), float(y), z, r, g, bl, al, float(dist)}) m_data.push_back(v);
        for (float v : m_pattern) m_data.push_back(v);
    };
    const double ds = d0 - ext, de = d0 + len + ext;
    // The caps carry the depth on along the line, so depth along it does not depend on the line's width
    // (otherwise a wide line and a thin one on the same edge would disagree slightly).
    const float slope = float((double(zb) - double(za)) / len);
    const float zs = za - slope * float(ext), ze = zb + slope * float(ext);
    put(ax + nx, ay + ny, zs, ds);
    put(ax - nx, ay - ny, zs, ds);
    put(bx + nx, by + ny, ze, de);
    put(bx + nx, by + ny, ze, de);
    put(ax - nx, ay - ny, zs, ds);
    put(bx - nx, by - ny, ze, de);
}

GlLineRenderer::GlLineRenderer() = default;
GlLineRenderer::~GlLineRenderer() = default;

void GlLineRenderer::initialize()
{
    bool fresh1 = false;
    m_program = sharedGlProgram("lines.1", fresh1);  // one for all the views of the window (GlPrograms.h)
    if (fresh1) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
    m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, R"(
        #version 330 core
        layout(location = 0) in vec3 pos;
        layout(location = 1) in vec4 color;
        layout(location = 2) in float dist;
        layout(location = 3) in vec3 dashA;
        layout(location = 4) in vec3 dashB;
        uniform vec2 size;
        out vec4 vColor;
        out float vDist;
        flat out vec3 vDashA;
        flat out vec3 vDashB;
        void main() {
            vColor = color;
            vDist = dist;
            vDashA = dashA;
            vDashB = dashB;
            gl_Position = vec4(pos.x / size.x * 2.0 - 1.0, 1.0 - pos.y / size.y * 2.0, pos.z, 1.0);
        })");
    m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, R"(
        #version 330 core
        in vec4 vColor;
        in float vDist;
        flat in vec3 vDashA;  // dash, gap, dash
        flat in vec3 vDashB;  // gap, dash, gap
        out vec4 fragColor;
        void main() {
            float total = vDashA.x + vDashA.y + vDashA.z + vDashB.x + vDashB.y + vDashB.z;
            if (total > 0.0) {
                float m = mod(vDist, total);
                float e1 = vDashA.x, e2 = e1 + vDashA.y, e3 = e2 + vDashA.z, e4 = e3 + vDashB.x, e5 = e4 + vDashB.y;
                bool on = m < e1 || (m >= e2 && m < e3) || (m >= e4 && m < e5);
                if (!on) discard;
            }
            fragColor = vColor;
        })");
    m_program->link();
    }
    m_vao = std::make_unique<QOpenGLVertexArrayObject>();
    m_vao->create();
    m_buffer = std::make_unique<QOpenGLBuffer>(QOpenGLBuffer::VertexBuffer);
    m_buffer->create();
    m_buffer->setUsagePattern(QOpenGLBuffer::StreamDraw);
}

void GlLineRenderer::draw(const LineBatch& batch, int width, int height)
{
    if (!m_program || batch.vertexCount() == 0) return;
    QOpenGLFunctions* f = QOpenGLContext::currentContext()->functions();
    m_program->bind();
    m_program->setUniformValue("size", QVector2D(float(std::max(width, 1)), float(std::max(height, 1))));
    m_vao->bind();
    m_buffer->bind();
    m_buffer->allocate(batch.data().data(), int(batch.data().size() * sizeof(float)));
    const int stride = LineBatch::kFloats * int(sizeof(float));
    f->glEnableVertexAttribArray(0);
    f->glEnableVertexAttribArray(1);
    f->glEnableVertexAttribArray(2);
    f->glEnableVertexAttribArray(3);
    f->glEnableVertexAttribArray(4);
    f->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);
    f->glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(3 * sizeof(float)));
    f->glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(7 * sizeof(float)));
    f->glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(8 * sizeof(float)));
    f->glVertexAttribPointer(4, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(11 * sizeof(float)));
    f->glEnable(GL_BLEND);
    f->glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);  // the picture stays opaque
    f->glDrawArrays(GL_TRIANGLES, 0, batch.vertexCount());
    m_buffer->release();
    m_vao->release();
    m_program->release();
}

GlImageOverlay::GlImageOverlay() = default;
GlImageOverlay::~GlImageOverlay() = default;

void GlImageOverlay::initialize()
{
    bool fresh2 = false;
    m_program = sharedGlProgram("lines.2", fresh2);  // one for all the views of the window (GlPrograms.h)
    if (fresh2) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
    m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, R"(
        #version 330 core
        out vec2 uv;
        void main() {
            // A full-screen triangle pair from the vertex index alone.
            vec2 p = vec2((gl_VertexID == 1 || gl_VertexID == 2 || gl_VertexID == 4) ? 1.0 : 0.0,
                          (gl_VertexID == 2 || gl_VertexID == 4 || gl_VertexID == 5) ? 1.0 : 0.0);
            uv = vec2(p.x, 1.0 - p.y);
            gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
        })");
    m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, R"(
        #version 330 core
        in vec2 uv;
        uniform sampler2D image;
        out vec4 fragColor;
        void main() { fragColor = texture(image, uv); })");
    m_program->link();
    }
    m_vao = std::make_unique<QOpenGLVertexArrayObject>();
    m_vao->create();
}

void GlImageOverlay::draw(const QImage& image)
{
    if (!m_program || image.isNull()) return;
    QOpenGLFunctions* f = QOpenGLContext::currentContext()->functions();
    if (!m_texture || m_texture->width() != image.width() || m_texture->height() != image.height()) {
        m_texture = std::make_unique<QOpenGLTexture>(QOpenGLTexture::Target2D);
        m_texture->setFormat(QOpenGLTexture::RGBA8_UNorm);
        m_texture->setSize(image.width(), image.height());
        m_texture->setMinMagFilters(QOpenGLTexture::Nearest, QOpenGLTexture::Nearest);
        m_texture->setWrapMode(QOpenGLTexture::ClampToEdge);
        m_texture->allocateStorage();
    }
    m_texture->setData(QOpenGLTexture::BGRA, QOpenGLTexture::UInt8, image.constBits());
    m_program->bind();
    m_program->setUniformValue("image", 0);
    m_texture->bind(0);
    m_vao->bind();
    f->glEnable(GL_BLEND);
    f->glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);  // the image is premultiplied
    f->glDrawArrays(GL_TRIANGLES, 0, 6);
    f->glDisable(GL_BLEND);
    m_vao->release();
    m_texture->release();
    m_program->release();
}

GlZebraRenderer::GlZebraRenderer() = default;
GlZebraRenderer::~GlZebraRenderer() = default;

void GlZebraRenderer::initialize()
{
    bool fresh3 = false;
    m_program = sharedGlProgram("lines.3", fresh3);  // one for all the views of the window (GlPrograms.h)
    if (fresh3) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
    m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, R"(
        #version 330 core
        layout(location = 0) in vec3 pos;
        layout(location = 1) in vec3 world;
        layout(location = 2) in vec3 normal;
        uniform vec2 size;
        out vec3 vWorld;
        out vec3 vNormal;
        void main() {
            vWorld = world;
            vNormal = normal;
            gl_Position = vec4(pos.x / size.x * 2.0 - 1.0, 1.0 - pos.y / size.y * 2.0, pos.z, 1.0);
        })");
    m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, R"(
        #version 330 core
        in vec3 vWorld;
        in vec3 vNormal;
        uniform vec3 eye;
        uniform vec3 view;
        uniform int perspective;
        uniform int horizontal;
        uniform float stripes;
        uniform int emap;
        out vec4 fragColor;
        // Batch 19 (docs/commands/analysis_annotation.md), EMap: an environment fixed in the world (Z up), looked up in
        // the reflected direction. Edges are softened by their own screen-space change, as the stripes are.
        float band(float x, float lo, float hi) {
            float w = max(fwidth(x), 1e-4);
            return smoothstep(lo - w, lo + w, x) * (1.0 - smoothstep(hi - w, hi + w, x));
        }
        vec3 studio(vec3 r) {
            float g = 0.22 + 0.5 * smoothstep(-0.6, 0.8, r.z);
            vec3 c = vec3(g * 0.97, g * 0.98, g);
            float a = atan(r.y, r.x);
            float light = band(r.z, 0.78, 1.01);                               // a soft box overhead
            light = max(light, band(a, 0.35, 0.65) * band(r.z, -0.25, 0.65));    // tall strips at the sides
            light = max(light, band(a, 2.45, 2.65) * band(r.z, -0.25, 0.65));
            light = max(light, band(a, -1.75, -1.35) * band(r.z, 0.05, 0.45));  // a low wide one behind
            return mix(c, vec3(1.0), light * 0.95);
        }
        vec3 horizon(vec3 r) {
            float w = max(fwidth(r.z), 1e-4);
            vec3 sky = mix(vec3(0.93, 0.95, 0.97), vec3(0.36, 0.52, 0.78), smoothstep(0.0, 0.7, r.z));
            vec3 ground = mix(vec3(0.30, 0.27, 0.24), vec3(0.07, 0.07, 0.07), smoothstep(0.0, -0.5, r.z));
            return mix(ground, sky, smoothstep(-w, w, r.z));
        }
        void main() {
            vec3 n = normalize(vNormal);
            vec3 v = perspective == 1 ? normalize(vWorld - eye) : view;
            vec3 r = reflect(v, n);
            if (emap != 0) {
                fragColor = vec4(emap == 2 ? horizon(normalize(r)) : studio(normalize(r)), 1.0);
                return;
            }
            // Bands across a horizontal axis at right angles to the view (or the axis at right angles to both). An angle
            // around a fixed axis would squeeze every stripe into a star wherever the reflection points along that axis.
            vec3 right = cross(view, vec3(0.0, 0.0, 1.0));
            right = dot(right, right) < 1e-6 ? vec3(1.0, 0.0, 0.0) : normalize(right);
            vec3 axis = horizontal == 1 ? normalize(cross(right, view)) : right;
            float a = 2.0 * asin(clamp(dot(r, axis), -1.0, 1.0));
            float s = sin(a * stripes);
            float w = max(fwidth(s), 1e-4);
            float c = smoothstep(-w, w, s);
            fragColor = vec4(vec3(0.05 + 0.9 * c), 1.0);
        })");
    if (!m_program->link()) qWarning("zebra shader: %s", qPrintable(m_program->log()));
    }
    m_vao = std::make_unique<QOpenGLVertexArrayObject>();
    m_vao->create();
    m_buffer = std::make_unique<QOpenGLBuffer>(QOpenGLBuffer::VertexBuffer);
    m_buffer->create();
    m_buffer->setUsagePattern(QOpenGLBuffer::StreamDraw);
}

void GlZebraRenderer::draw(const ZebraBatch& batch, int width, int height, const QVector3D& eye, const QVector3D& view, bool perspective,
                           bool horizontal, float stripes, int emap)
{
    if (!m_program || batch.vertexCount() == 0) return;
    QOpenGLFunctions* f = QOpenGLContext::currentContext()->functions();
    m_program->bind();
    m_program->setUniformValue("size", QVector2D(float(std::max(width, 1)), float(std::max(height, 1))));
    m_program->setUniformValue("eye", eye);
    m_program->setUniformValue("view", view);
    m_program->setUniformValue("perspective", perspective ? 1 : 0);
    m_program->setUniformValue("horizontal", horizontal ? 1 : 0);
    m_program->setUniformValue("stripes", stripes);
    m_program->setUniformValue("emap", emap);
    m_vao->bind();
    m_buffer->bind();
    m_buffer->allocate(batch.data.data(), int(batch.data.size() * sizeof(float)));
    const int stride = 9 * int(sizeof(float));
    for (int i = 0; i < 3; ++i) {
        f->glEnableVertexAttribArray(GLuint(i));
        f->glVertexAttribPointer(GLuint(i), 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(size_t(3 * i) * sizeof(float)));
    }
    f->glDrawArrays(GL_TRIANGLES, 0, batch.vertexCount());
    m_buffer->release();
    m_vao->release();
    m_program->release();
}

GlMeshRenderer::GlMeshRenderer() = default;
GlMeshRenderer::~GlMeshRenderer() = default;

void GlMeshRenderer::initialize()
{
    bool fresh4 = false;
    m_program = sharedGlProgram("lines.4", fresh4);  // one for all the views of the window (GlPrograms.h)
    if (fresh4) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
    m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, R"(
        #version 330 core
        layout(location = 0) in vec3 pos;
        layout(location = 1) in vec4 color;
        layout(location = 2) in vec4 normalFactor;
        uniform vec2 size;
        out vec4 vColor;
        out vec3 vNormal;
        out float vFactor;
        void main() {
            vColor = color;
            vNormal = normalFactor.xyz;
            vFactor = normalFactor.w;
            gl_Position = vec4(pos.x / size.x * 2.0 - 1.0, 1.0 - pos.y / size.y * 2.0, pos.z, 1.0);
        })");
    // Lit vertices: the light worked out for each pixel from the interpolated normal, so a big face is shaded evenly and
    // a quad drawn as two triangles shows no seam along its diagonal (2026-11-14, the user: mesh shading).
    m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, R"(
        #version 330 core
        in vec4 vColor;
        in vec3 vNormal;
        in float vFactor;
        uniform vec3 light;
        uniform vec2 shade;  // ambient, diffuse
        out vec4 fragColor;
        void main() {
            float len = length(vNormal);
            if (len < 1e-4) { fragColor = vColor; return; }
            // The side seen: the triangle's own facing (its corners run anticlockwise seen from the front), so a
            // triangle on the outline is not split between its two sides; the back is a little darker.
            vec3 n = gl_FrontFacing ? vNormal / len : -vNormal / len;
            float d = max(0.0, dot(n, light));
            float k = vFactor * (gl_FrontFacing ? 1.0 : 0.8) * min(1.0, shade.x + shade.y * d);
            fragColor = vec4(min(vColor.rgb * k, vec3(1.0)), vColor.a);
        })");
    if (!m_program->link()) qWarning("mesh shader: %s", qPrintable(m_program->log()));
    }
    m_vao = std::make_unique<QOpenGLVertexArrayObject>();
    m_vao->create();
    m_buffer = std::make_unique<QOpenGLBuffer>(QOpenGLBuffer::VertexBuffer);
    m_buffer->create();
    m_buffer->setUsagePattern(QOpenGLBuffer::StreamDraw);
}

void GlMeshRenderer::draw(const MeshBatch& batch, int width, int height)
{
    if (!m_program || batch.vertexCount() == 0) return;
    QOpenGLFunctions* f = QOpenGLContext::currentContext()->functions();
    m_program->bind();
    m_program->setUniformValue("size", QVector2D(float(std::max(width, 1)), float(std::max(height, 1))));
    m_vao->bind();
    m_buffer->bind();
    m_buffer->allocate(batch.data.data(), int(batch.data.size() * sizeof(float)));
    m_program->setUniformValue("light", QVector3D(batch.light[0], batch.light[1], batch.light[2]));
    m_program->setUniformValue("shade", QVector2D(batch.ambient, batch.diffuse));
    const int stride = MeshBatch::kFloats * int(sizeof(float));
    f->glEnableVertexAttribArray(0);
    f->glEnableVertexAttribArray(1);
    f->glEnableVertexAttribArray(2);
    f->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);
    f->glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(3 * sizeof(float)));
    f->glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(7 * sizeof(float)));
    f->glDrawArrays(GL_TRIANGLES, 0, batch.vertexCount());
    f->glDisableVertexAttribArray(2);
    m_buffer->release();
    m_vao->release();
    m_program->release();
}
