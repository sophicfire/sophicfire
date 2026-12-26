// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19, views_windows card (docs/commands/views_windows.md): see GlPictures.h.
#include "GlPrograms.h"
#include "GlPictures.h"

#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QMatrix4x4>
#include <QOpenGLBuffer>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>
#include <QOpenGLVertexArrayObject>
#include <QPainter>
#include <QStringList>

#include "GlShaded.h"  // GlClip

namespace {
constexpr int kLargest = 4096;  // pixels on a side kept on the card

QOpenGLTexture* upload(const QImage& source)
{
    QImage img = source.convertToFormat(QImage::Format_RGBA8888);
    auto* t = new QOpenGLTexture(QOpenGLTexture::Target2D);
    t->setFormat(QOpenGLTexture::RGBA8_UNorm);
    t->setSize(img.width(), img.height());
    t->setMipLevels(t->maximumMipLevels());
    t->allocateStorage();
    t->setData(QOpenGLTexture::RGBA, QOpenGLTexture::UInt8, img.constBits());  // row 0 (the top) at t = 0
    t->generateMipMaps();
    t->setMinMagFilters(QOpenGLTexture::LinearMipMapLinear, QOpenGLTexture::Linear);
    t->setWrapMode(QOpenGLTexture::ClampToEdge);
    return t;
}
}  // namespace

GlPictureRenderer::GlPictureRenderer() = default;
GlPictureRenderer::~GlPictureRenderer() = default;

QImage GlPictureRenderer::read(const QString& path)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (size.isValid() && std::max(size.width(), size.height()) > kLargest)
        reader.setScaledSize(size.scaled(kLargest, kLargest, Qt::KeepAspectRatio));
    return reader.read();
}

void GlPictureRenderer::initialize()
{
    bool fresh1 = false;
    m_program = sharedGlProgram("pictures.1", fresh1);  // one for all the views of the window (GlPrograms.h)
    if (fresh1) {  // (what is inside is not moved in, so that the shaders' text stays as it was)
    m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, R"(
        #version 330 core
        layout(location = 0) in vec3 pos;
        layout(location = 1) in vec2 uv;
        uniform mat4 clip;
        out vec2 vUv;
        out vec3 vWorld;
        void main() {
            vUv = uv;
            vWorld = pos;
            gl_Position = clip * vec4(pos, 1.0);
        })");
    m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, QByteArray(R"(
        #version 330 core
        in vec2 vUv;
        in vec3 vWorld;
        uniform sampler2D image;
        uniform bool gray;
        uniform float opacity;
        uniform bool clipped;
        out vec4 fragColor;
        )") + GlClip::kGlsl + R"(
        void main() {
            if (clipped && clippedAt(vWorld)) discard;
            vec4 c = texture(image, vUv);
            if (gray) c.rgb = vec3(dot(c.rgb, vec3(0.299, 0.587, 0.114)));
            c.a *= opacity;
            fragColor = vec4(c.rgb * c.a, c.a);
        })");
    m_program->link();
    }
    m_vao = std::make_unique<QOpenGLVertexArrayObject>();
    m_vao->create();
    m_buffer = std::make_unique<QOpenGLBuffer>(QOpenGLBuffer::VertexBuffer);
    m_buffer->create();
}

void GlPictureRenderer::forget(const QString& path)
{
    m_textures.erase(path);
}

QOpenGLTexture* GlPictureRenderer::texture(const QString& path)
{
    auto it = m_textures.find(path);
    if (it == m_textures.end()) {
        const QImage img = read(path);
        it = m_textures.emplace(path, img.isNull() ? nullptr : upload(img)).first;
    }
    if (it->second) return it->second.get();
    m_missing << path;
    if (!m_placeholder) {
        QImage img(64, 64, QImage::Format_RGBA8888);
        img.fill(QColor(200, 200, 200));
        QPainter p(&img);
        p.setPen(QPen(QColor(120, 120, 120), 3));
        p.drawRect(1, 1, 61, 61);
        p.drawLine(0, 0, 63, 63);
        p.drawLine(63, 0, 0, 63);
        p.end();
        m_placeholder.reset(upload(img));
    }
    return m_placeholder.get();
}

void GlPictureRenderer::draw(const std::vector<Quad>& quads, const ON_Xform& clip, bool clipped)
{
    m_missing.clear();
    if (!m_program || quads.empty()) return;
    QOpenGLFunctions* f = QOpenGLContext::currentContext()->functions();
    float values[16];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) values[r * 4 + c] = float(clip.m_xform[r][c]);
    m_program->bind();
    m_program->setUniformValue("clip", QMatrix4x4(values));
    m_program->setUniformValue("image", 0);
    m_program->setUniformValue("clipped", clipped && !GlClip::planes().empty());
    GlClip::apply(*m_program, ON_Xform::IdentityTransformation, clipped);
    m_vao->bind();
    m_buffer->bind();
    f->glEnable(GL_BLEND);
    f->glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);  // premultiplied; the picture stays opaque
    static const float uv[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    for (const Quad& q : quads) {
        QOpenGLTexture* t = texture(q.path);
        if (!t) continue;
        float data[6 * 5];
        static const int order[6] = {0, 1, 2, 0, 2, 3};
        for (int k = 0; k < 6; ++k) {
            const ON_3dPoint& p = q.corners[size_t(order[k])];
            float* d = data + k * 5;
            d[0] = float(p.x), d[1] = float(p.y), d[2] = float(p.z), d[3] = uv[order[k]][0], d[4] = uv[order[k]][1];
        }
        m_buffer->allocate(data, int(sizeof data));
        m_program->enableAttributeArray(0);
        m_program->setAttributeBuffer(0, GL_FLOAT, 0, 3, 5 * sizeof(float));
        m_program->enableAttributeArray(1);
        m_program->setAttributeBuffer(1, GL_FLOAT, 3 * sizeof(float), 2, 5 * sizeof(float));
        m_program->setUniformValue("gray", q.gray);
        m_program->setUniformValue("opacity", q.opacity);
        t->bind(0);
        f->glDrawArrays(GL_TRIANGLES, 0, 6);
        t->release();
    }
    f->glDisable(GL_BLEND);
    m_buffer->release();
    m_vao->release();
    m_program->release();
    m_missing.removeDuplicates();
}
