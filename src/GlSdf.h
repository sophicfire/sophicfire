// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 37C (docs/commands/batch37_plan.md, docs/commands/sdf.md): SDF objects drawn by ray marching their distance
// field on the graphics card. The box round the tree is drawn (its far faces, so each pixel once, from inside it too);
// each pixel walks its ray through the field (sphere tracing, core/SdfGlsl.h's code), lights the point it reaches as
// the shaded meshes are lit (GlShadedRenderer), and writes that point's depth, so NURBS and mesh objects hide it and are
// hidden by it correctly. Picking and everything else still use the object's mesh. When the program cannot be made the
// object is drawn as its mesh.

#include <map>
#include <memory>
#include <set>
#include <string>

#include "opennurbs.h"

namespace dn {
struct SdfGpu;
}
class QOpenGLShaderProgram;
class QOpenGLVertexArrayObject;

class GlSdfRenderer {
public:
    GlSdfRenderer();
    ~GlSdfRenderer();
    // How the faces are lit (GlShadedRenderer::draw's light and style).
    struct Shading {
        ON_3dVector light = ON_3dVector::ZAxis;
        float ambient = 0.3f, diffuse = 0.7f;
        float alpha = 1;
        float backShade = 0.8f;
        bool backTint = false;
        float backColour[3] = {0.64f, 0.70f, 0.74f};
        bool glossy = false;
        bool perspective = true;
        ON_3dPoint eye = ON_3dPoint::Origin;       // perspective
        ON_3dVector forward = ON_3dVector::ZAxis;  // parallel
        ON_3dVector up = ON_3dVector::ZAxis;
        bool shadowOn = false;  // the shadow map on texture unit 1
        float shadowStrength = 0.5f;
        float sunOffset = 0;
        ON_Xform sunClip = ON_Xform::IdentityTransformation;  // world to the sun's clip space
    };
    // Draws one SDF object moved by `move` (the gumball's drag) through `clip` (world to clip space). False when it
    // could not be drawn this way (its program did not compile): draw its mesh instead. Leaves its own program bound.
    bool draw(const std::shared_ptr<const dn::SdfGpu>& sdf, const ON_Xform& move, const ON_Xform& clip, const float colour[3], const Shading& s);
    // Programs and textures of objects no longer drawn let go (once a frame).
    void prune();

private:
    struct Data;
    QOpenGLShaderProgram* program(const std::string& code);
    Data* data(const std::shared_ptr<const dn::SdfGpu>& sdf);
    std::map<std::string, std::shared_ptr<QOpenGLShaderProgram>> m_programs;
    std::set<std::string> m_failed;
    std::map<const dn::SdfGpu*, std::unique_ptr<Data>> m_data;
    std::unique_ptr<QOpenGLVertexArrayObject> m_vao;
};
