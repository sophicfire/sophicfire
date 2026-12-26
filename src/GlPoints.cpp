// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "GlPrograms.h"
#include "GlPoints.h"
#include "GlShaded.h"

#include <QMatrix4x4>
#include <QOpenGLBuffer>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QVector3D>

struct GlPointCloudRenderer::Cached {
    std::weak_ptr<const ON_Geometry> geometry;
    QOpenGLBuffer buffer{QOpenGLBuffer::VertexBuffer};
    int count = 0;
    ON_3dPoint centre;  // the points are kept as floats relative to it (big coordinates keep their precision)
};

GlPointCloudRenderer::GlPointCloudRenderer() = default;
GlPointCloudRenderer::~GlPointCloudRenderer() = default;

void GlPointCloudRenderer::initialize()
{
    bool fresh1 = false;
    m_program = sharedGlProgram("points.1", fresh1);  // one for all the views of the window (GlPrograms.h)
    if (fresh1) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
    m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, R"(
        #version 330 core
        layout(location = 0) in vec3 pos;
        layout(location = 1) in vec3 own;
        uniform mat4 clip;
        uniform vec3 colour;
        uniform bool useOwn;
        uniform float size;
        uniform vec4 clipPlanes[8];  // clipping planes in the cloud's frame (GlClip)
        uniform int clipCount;
        out vec3 vColour;
        void main() {
            gl_Position = clip * vec4(pos, 1.0);
            for (int i = 0; i < clipCount; ++i)
                if (dot(clipPlanes[i], vec4(pos, 1.0)) > 0.0) gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
            gl_PointSize = size;
            vColour = useOwn ? own : colour;
        })");
    m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, R"(
        #version 330 core
        in vec3 vColour;
        out vec4 fragColor;
        void main() { fragColor = vec4(vColour, 1.0); })");
    if (!m_program->link()) qWarning("point cloud shader: %s", qPrintable(m_program->log()));
    }
    m_vao = std::make_unique<QOpenGLVertexArrayObject>();
    m_vao->create();
}

void GlPointCloudRenderer::draw(const std::vector<Item>& items, const ON_Xform& clip, float size)
{
    // Clouds no longer in the document let go.
    for (auto it = m_cache.begin(); it != m_cache.end();) it = it->second->geometry.expired() ? m_cache.erase(it) : std::next(it);
    if (!m_program || items.empty()) return;
    QOpenGLFunctions* f = QOpenGLContext::currentContext()->functions();
    f->glEnable(0x8642);  // GL_PROGRAM_POINT_SIZE: the shader sets the squares' size
    m_program->bind();
    m_vao->bind();
    m_program->setUniformValue("size", size);
    for (const Item& item : items) {
        const auto* cloud = ON_PointCloud::Cast(item.cloud.get());
        if (!cloud || cloud->m_P.Count() == 0) continue;
        auto& slot = m_cache[item.cloud.get()];
        if (!slot || slot->geometry.lock() != item.cloud) {
            // Made once: x, y, z relative to the middle, then r, g, b of each point.
            slot = std::make_unique<Cached>();
            slot->geometry = item.cloud;
            slot->centre = cloud->BoundingBox().Center();
            slot->count = cloud->m_P.Count();
            const bool colours = cloud->HasPointColors();
            std::vector<float> data(size_t(slot->count) * 6);
            for (int i = 0; i < slot->count; ++i) {
                const ON_3dVector p = cloud->m_P[i] - slot->centre;
                float* d = data.data() + size_t(i) * 6;
                d[0] = float(p.x), d[1] = float(p.y), d[2] = float(p.z);
                const ON_Color c = colours ? cloud->m_C[i] : ON_Color(0, 0, 0);
                d[3] = float(c.FractionRed()), d[4] = float(c.FractionGreen()), d[5] = float(c.FractionBlue());
            }
            slot->buffer.create();
            slot->buffer.setUsagePattern(QOpenGLBuffer::StaticDraw);
            slot->buffer.bind();
            slot->buffer.allocate(data.data(), int(data.size() * sizeof(float)));
            slot->buffer.release();
        }
        ON_Xform toCentre = ON_Xform::TranslationTransformation(ON_3dVector(slot->centre));
        const ON_Xform m = clip * item.move * toCentre;
        float values[16];
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) values[r * 4 + c] = float(m.m_xform[r][c]);
        m_program->setUniformValue("clip", QMatrix4x4(values));
        GlClip::apply(*m_program, item.move * toCentre);
        m_program->setUniformValue("colour", QVector3D(item.colour[0], item.colour[1], item.colour[2]));
        m_program->setUniformValue("useOwn", item.ownColours && cloud->HasPointColors());
        slot->buffer.bind();
        f->glEnableVertexAttribArray(0);
        f->glEnableVertexAttribArray(1);
        f->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * int(sizeof(float)), nullptr);
        f->glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * int(sizeof(float)), reinterpret_cast<void*>(3 * sizeof(float)));
        f->glDrawArrays(GL_POINTS, 0, slot->count);
        slot->buffer.release();
    }
    m_vao->release();
    m_program->release();
}
