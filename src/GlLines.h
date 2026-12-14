// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Drawing thick, optionally dashed lines with OpenGL. Points are in widget pixels (logical); each
// segment becomes a thin quad (two triangles), so widths and dashes look like the QPainter pens the
// viewports used before. Antialiasing comes from multisampling.

#include <array>

#include <QColor>
#include <QVector3D>
#include <QPointF>
#include <memory>
#include <vector>

class QOpenGLShaderProgram;
class QOpenGLBuffer;
class QOpenGLVertexArrayObject;

class LineBatch {
public:
    // Like a QPen: colour, width in pixels, solid or dashed (4 on, 2 off, in units of the width).
    void pen(const QColor& color, float width, bool dashed = false);
    // The same with a linetype's dashes (docs/commands/linetypes.md): pixels of dash, gap, dash, gap, dash, gap (all
    // zero: solid).
    void pen(const QColor& color, float width, const std::array<float, 6>& pattern);
    // A connected line; dashes run on along it. `depth` (optional, one per point) is the normalised
    // depth (-1 near to 1 far) used when depth testing is on.
    void polyline(const std::vector<QPointF>& pts, const std::vector<float>& depth = {});
    void segment(const QPointF& a, const QPointF& b) { polyline({a, b}); }
    // A round dot `diameter` pixels across centred on `c` in the current colour, inside a ring of
    // `rim` (a point object); `rimWidth` 0 leaves the ring out.
    void dot(const QPointF& c, float diameter, const QColor& rim, float rimWidth, float depth = 0.f);
    const std::vector<float>& data() const { return m_data; }
    int vertexCount() const { return int(m_data.size() / kFloats); }
    static constexpr int kFloats = 14;  // x, y, depth, r, g, b, a, distance, then the dashes: on, off, on, off, on, off

private:
    void quad(const QPointF& a, const QPointF& b, double d0, float za, float zb);
    std::vector<float> m_data;
    QColor m_color = Qt::black;
    float m_width = 1;
    bool m_dashed = false;
    std::array<float, 6> m_pattern{};  // pixels; all zero: solid (or the plain dashes when m_dashed)
};

// Shaded triangles: positions in widget pixels with a normalised depth, a colour per vertex.
struct MeshBatch {
    // Per vertex: x, y, depth, r, g, b, a, then a normal and a shade factor for lighting each pixel; three vertices per
    // triangle. A vertex with a zero normal is drawn in its colour as it is (fills, analysis colours).
    static constexpr int kFloats = 11;
    std::vector<float> data;
    // The light (world directions, unit) for the lit vertices: shade = factor * min(1, ambient + diffuse * max(0, n.light)).
    float light[3] = {0.f, 0.f, 1.f};
    float ambient = 0.45f, diffuse = 0.6f;
    void vertex(const QPointF& p, float depth, const QColor& c)
    {
        for (float v : {float(p.x()), float(p.y()), depth, float(c.redF()), float(c.greenF()), float(c.blueF()), float(c.alphaF()),
                        0.f, 0.f, 0.f, 1.f})
            data.push_back(v);
    }
    // The same without a QColor, for many vertices (big meshes): opaque, components 0..1, drawn as it is.
    void vertex(float x, float y, float depth, float r, float g, float b) { lit(x, y, depth, r, g, b, 0.f, 0.f, 0.f, 1.f); }
    // A vertex lit for each pixel: its base colour, its normal (turned towards the viewer) and a factor (the back side
    // is a little darker); the normal is interpolated across the triangle and the light worked out per pixel.
    void lit(float x, float y, float depth, float r, float g, float b, float nx, float ny, float nz, float factor)
    {
        const size_t n = data.size();
        data.resize(n + kFloats);
        float* d = data.data() + n;
        d[0] = x, d[1] = y, d[2] = depth, d[3] = r, d[4] = g, d[5] = b, d[6] = 1.f;
        d[7] = nx, d[8] = ny, d[9] = nz, d[10] = factor;
    }
    int vertexCount() const { return int(data.size() / kFloats); }
};

// Zebra stripes (docs/commands/zebra.md): worked out for each pixel from the interpolated normal.
struct ZebraBatch {
    std::vector<float> data;  // x, y, depth, world x, y, z, normal x, y, z per vertex; three vertices per triangle
    void vertex(float x, float y, float depth, float wx, float wy, float wz, float nx, float ny, float nz)
    {
        for (float v : {x, y, depth, wx, wy, wz, nx, ny, nz}) data.push_back(v);
    }
    int vertexCount() const { return int(data.size() / 9); }
};

class GlZebraRenderer {
public:
    GlZebraRenderer();
    ~GlZebraRenderer();
    void initialize();
    // `view`: from the eye through the scene when `perspective` is false; otherwise `eye` is used for each point.
    // `emap` (batch 19, docs/commands/analysis_annotation.md): 0 stripes; 1 the Studio environment, 2 the Horizon one,
    // reflected (EMap).
    void draw(const ZebraBatch& batch, int width, int height, const QVector3D& eye, const QVector3D& view, bool perspective,
              bool horizontal, float stripes, int emap = 0);

private:
    std::unique_ptr<QOpenGLShaderProgram> m_program;
    std::unique_ptr<QOpenGLBuffer> m_buffer;
    std::unique_ptr<QOpenGLVertexArrayObject> m_vao;
};

class GlMeshRenderer {
public:
    GlMeshRenderer();
    ~GlMeshRenderer();
    void initialize();
    void draw(const MeshBatch& batch, int width, int height);

private:
    std::unique_ptr<QOpenGLShaderProgram> m_program;
    std::unique_ptr<QOpenGLBuffer> m_buffer;
    std::unique_ptr<QOpenGLVertexArrayObject> m_vao;
};

class QImage;
class QOpenGLTexture;

// Lays an image (the QPainter overlay: titles, markers, labels) over the whole viewport.
class GlImageOverlay {
public:
    GlImageOverlay();
    ~GlImageOverlay();
    void initialize();
    void draw(const QImage& image);  // premultiplied ARGB, the viewport's size in device pixels

private:
    std::unique_ptr<QOpenGLShaderProgram> m_program;
    std::unique_ptr<QOpenGLVertexArrayObject> m_vao;
    std::unique_ptr<QOpenGLTexture> m_texture;
};

class GlLineRenderer {
public:
    GlLineRenderer();
    ~GlLineRenderer();
    void initialize();  // with the widget's GL context current
    // Draws the batch over a viewport of `width` x `height` logical pixels.
    void draw(const LineBatch& batch, int width, int height);

private:
    std::unique_ptr<QOpenGLShaderProgram> m_program;
    std::unique_ptr<QOpenGLBuffer> m_buffer;
    std::unique_ptr<QOpenGLVertexArrayObject> m_vao;
};
