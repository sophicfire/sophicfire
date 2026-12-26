// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 19, views_windows card (docs/commands/views_windows.md): pictures drawn on the graphics card, each spanning four
// corners. Picture objects (depth-tested, with the model) and background bitmaps (behind everything) both go through it.
// Each file is read once and kept as a texture; a file that cannot be read shows as a grey square crossed out.

#include <array>
#include <map>
#include <memory>
#include <vector>

#include <QString>
#include <QStringList>

#include "opennurbs.h"

class QOpenGLShaderProgram;
class QOpenGLVertexArrayObject;
class QOpenGLBuffer;
class QOpenGLTexture;
class QImage;

class GlPictureRenderer {
public:
    GlPictureRenderer();
    ~GlPictureRenderer();
    void initialize();  // with the widget's GL context current
    struct Quad {
        std::array<ON_3dPoint, 4> corners;  // lower left, lower right, upper right, upper left (the picture's)
        QString path;
        bool gray = false;
        float opacity = 1.0f;  // cards 35L-0 / 35L-A: a reference image faded
    };
    // `clip`: world to clip space (corners already in clip space: the identity). Clipping planes (GlClip) apply when
    // `clipped`.
    void draw(const std::vector<Quad>& quads, const ON_Xform& clip, bool clipped);
    // The picture as read (to scale), or a null image when it cannot be read; kept until the file changes.
    static QImage read(const QString& path);
    // The file read again at the next draw (BackgroundBitmap Refresh); with the GL context current.
    void forget(const QString& path);
    // Whether the last draw met a file it could not read (the window says so once).
    const QStringList& missing() const { return m_missing; }

private:
    QOpenGLTexture* texture(const QString& path);
    std::shared_ptr<QOpenGLShaderProgram> m_program;
    std::unique_ptr<QOpenGLVertexArrayObject> m_vao;
    std::unique_ptr<QOpenGLBuffer> m_buffer;
    std::map<QString, std::unique_ptr<QOpenGLTexture>> m_textures;
    std::unique_ptr<QOpenGLTexture> m_placeholder;
    QStringList m_missing;
};
