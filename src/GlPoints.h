// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Point clouds in the viewports (docs/commands/point_cloud.md): each cloud's points are put on the graphics card once
// (again only when the cloud changes) and drawn as small squares through one matrix from world to clip space, so a
// million points cost about as much to turn the view as none.

#include <map>
#include <memory>
#include <vector>

#include "opennurbs.h"

class QOpenGLShaderProgram;
class QOpenGLBuffer;
class QOpenGLVertexArrayObject;

class GlPointCloudRenderer {
public:
    struct Item {
        std::shared_ptr<const ON_Geometry> cloud;  // an ON_PointCloud
        ON_Xform move = ON_Xform::IdentityTransformation;  // where it is drawn (the gumball dragging it)
        bool ownColours = false;  // the cloud's own colour for each point, else `colour`
        float colour[3] = {0, 0, 0};
    };
    GlPointCloudRenderer();
    ~GlPointCloudRenderer();
    void initialize();
    // `clip`: world to clip space; `size`: the squares' side in device pixels.
    void draw(const std::vector<Item>& items, const ON_Xform& clip, float size);

private:
    struct Cached;
    std::unique_ptr<QOpenGLShaderProgram> m_program;
    std::unique_ptr<QOpenGLVertexArrayObject> m_vao;
    std::map<const ON_Geometry*, std::unique_ptr<Cached>> m_cache;
};
