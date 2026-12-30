// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Shaded surfaces and meshes kept on the graphics card (2026-11-14, the user: turning the view of an imported Rhino
// model was slow). Each display mesh is put on the card once (again only when it changes): its points relative to its
// middle, its normals and its triangles. A frame then sends only one matrix from world to clip space, the colour and
// the light for each object, so turning the view costs about the same however many faces there are.
// The light is worked out for each pixel, as in GlMeshRenderer (front or back from the triangle's own facing).

#include <QOpenGLBuffer>
#include <array>
#include <cstdint>
#include <map>
#include <unordered_set>
#include <memory>
#include <vector>

#include "opennurbs.h"

namespace dn {
struct DisplayMesh;
struct SdfGpu;
}
class GlSdfRenderer;
class QOpenGLShaderProgram;
class QOpenGLVertexArrayObject;

// Clipping planes (docs/commands/clipping_planes.md): what the renderers on the card leave out while set, as world plane
// equations (a point is kept where each is <= 0, openNURBS's way round). A viewport sets them before drawing its objects
// and clears them after; at most eight.
namespace GlClip {
void set(std::vector<ON_PlaneEquation> planes);
const std::vector<ON_PlaneEquation>& planes();
// Gives a program the planes in an item's own frame (`local`: the item's points to world) as the uniforms clipPlanes[8]
// and clipCount.
void apply(QOpenGLShaderProgram& program, const ON_Xform& local, bool on = true);
// The GLSL for them: the uniforms and clippedAt(vec3) (true where a point is cut away).
extern const char* const kGlsl;
}  // namespace GlClip

// Card 77M: in the ink modes (Pen and the like) lines are not hidden by the depth buffer, a pixel at a time, but by the
// faces' places (GlScreenEffects' second buffer: each pixel's face in the camera's frame and whose it is) read round
// the line's middle. The depth buffer hid half of a line wherever the faces beside it rise towards the viewer (a rim,
// an outline: thin or dashed), and let through a line lying exactly in another object's face (a wall's top in the roof's
// plane), both of whose own faces are hidden. A line shows here where a face of its own object seen beside it goes
// through it or lies behind it, or where it is in front of everything there. A curve (owner 0) takes any face for its own.
struct LineHide {
    unsigned places = 0;  // the texture; 0: the depth buffer hides lines
    unsigned normals = 0;  // the directions of the triangles there (the third buffer)
    ON_Xform view = ON_Xform::IdentityTransformation;  // world to camera, z away from the viewer (viewMatrix)
    float tolerance = 1e-3f;  // perspective: a part of the distance; parallel: model units
    float step[2] = {0, 0};   // across and up one device pixel, in the camera's frame (perspective: at distance 1)
    float ratio = 1;          // device pixels per widget pixel
};
// An object's id as the buffer keeps it: whole numbers a float holds exactly, never 0.
inline float ownerNumber(std::uint64_t id) { return float(id % 16000000u + 1u); }

class GlShadedRenderer {
public:
    struct Item {
        std::shared_ptr<const dn::DisplayMesh> mesh;
        ON_Xform move = ON_Xform::IdentityTransformation;  // where it is drawn (the gumball dragging it)
        float colour[3] = {0.8f, 0.8f, 0.8f};
        float alpha = 1;  // see-through (a SubD's smooth surface, the SubD panel's opacity), times Style::alpha
        // The display mode it is drawn in (ViewportWidget::DisplayMode; an object's own, docs/commands/display_modes_more.md),
        // -1 for the view's. Not used here: the viewport draws each mode's items with that mode's light.
        int mode = -1;
        // Batch 18, sculpt card (docs/commands/sculpt.md, 修正 2026-11-17): the faces' edges drawn over them (Sculpt's
        // frame display), from the same points as the faces.
        bool frame = false;
        // Card 37C (docs/commands/sdf.md): an SDF object's field, ray-marched on the card instead of the mesh (GlSdf.h)
        // where it can be; the mesh still casts shadows and feeds the screen effects.
        std::shared_ptr<const dn::SdfGpu> sdf;
        // Card 65D (docs/commands/batch65_arch_style_quality.md "65D"): the material's texture, made in the shader
        // (brick joints by bond, stone courses, slats, board grain, the formwork grid and tie holes, tile rows, seams),
        // in the Rendered mode; 0 none (core/DiagramMaterials.h patternCode). `metre`: model units a metre.
        int pattern = 0, variant = 0;
        float metre = 1000;
        // Card 77M: whose faces they are (ownerNumber of the object's id; 0: nobody's), for LineHide.
        float owner = 0;
        // Card 77M: the ink modes' outline in a colour of its own, the one its edges have (a selected object's, a node
        // result's); red below 0: ink.
        std::array<float, 3> outline = {-1, -1, -1};
    };
    GlShadedRenderer();
    ~GlShadedRenderer();
    void initialize();
    // Card MEM1: what is kept on the card (entries, about how many bytes); dropGone() lets go of the entries whose mesh
    // (or wire) is gone, as a frame does, for a view not drawn now (the GL context current). Returns the bytes let go.
    size_t cachedEntries() const { return m_cache.size(); }
    size_t cachedBytes() const;
    size_t dropGone();
    // Roadmap 15, item 3: views of one window share what is on the card, so the bytes of all views are counted once
    // each: adds the entries and bytes not in `seen` yet, and puts them there.
    void cardUse(std::unordered_set<const void*>& seen, size_t& entries, size_t& bytes) const;
    // How the faces look in the display modes (docs/commands/display_modes.md).
    struct Style {
        float alpha = 1;         // Ghosted: see-through faces
        float backShade = 0.8f;  // back faces this much darker (1: the same, Arctic and Pen)
        // Sketch: back faces in a colour of their own (blue-grey), so a surface's inside is told from its outside.
        bool backTint = false;
        float backColour[3] = {0.64f, 0.70f, 0.74f};
        // Ghosted: objects drawn from the farthest to the nearest, `forward` the way the camera looks.
        bool backToFront = false;
        ON_3dVector forward = ON_3dVector::ZAxis;
        // FlatShade (docs/commands/display_modes_more.md): each triangle lit by its own plane, so the mesh's faces show.
        bool flat = false;
        // Batch 18, balloon card (docs/commands/balloon.md): the Balloon display mode's gloss. A clear coat reflecting a
        // studio round the model (a bright sky, a dark floor, soft boxes by the light), more at grazing angles; display
        // only. The camera: its eye (perspective) or the way it looks (parallel), and its up.
        bool glossy = false;
        bool perspective = true;
        ON_3dPoint eye = ON_3dPoint::Origin;
        ON_3dVector up = ON_3dVector::ZAxis;
    };
    // `clip`: world to clip space (ViewportWidget::clipMatrix with depth); `light`: unit, world directions.
    void draw(const std::vector<Item>& items, const ON_Xform& clip, const ON_3dVector& light, float ambient, float diffuse,
              const Style& style);
    void draw(const std::vector<Item>& items, const ON_Xform& clip, const ON_3dVector& light, float ambient, float diffuse)
    {
        draw(items, clip, light, ambient, diffuse, Style());
    }
    // Arctic and Pen: each pixel's normal and position as the camera sees them (`view`: world to camera, x right, y up,
    // z away from the viewer) into the two colour buffers bound (see GlScreenEffects).
    void drawGeometry(const std::vector<Item>& items, const ON_Xform& clip, const ON_Xform& view);
    // Arctic and Pen: each item's outline as the camera sees it (where its faces turn from facing the camera to facing
    // away), found on the card in each triangle from the points' normals (the line runs where their facing is zero, so it
    // is smooth, not the triangles' zigzag) and drawn as lines `width` pixels wide, depth-tested against the faces drawn.
    struct Contour {
        bool perspective = true;
        ON_3dPoint eye;                         // perspective
        ON_3dVector forward = ON_3dVector::ZAxis;  // parallel: the way the camera looks
        float colour[4] = {0, 0, 0, 1};
        float width = 2;    // pixels
        // The depth lifted as GlWireRenderer::Depth.
        float a = 0, lift = 1, orthoShift = 0, minW = 0;
        // Artistic (docs/commands/display_modes_more.md): a pencil's wobble, this many pixels at most, and grain;
        // `seed` makes a second stroke wobble differently.
        float pencil = 0, seed = 0;
        // Technical and Artistic: the line moved this part of its half width away from the faces it outlines, so the
        // faces just inside do not hide half of it.
        float outward = 0;
        LineHide hide;
    };
    void drawContours(const std::vector<Item>& items, const ON_Xform& clip, int width, int height, const Contour& c);

    // Shadows (docs/commands/shadows.md). renderShadowMap draws the items' depth as the sun sees them (`sunClip`: world
    // to the sun's clip space) into a texture of its own; while setShadows is on, draw() darkens what the sun does not
    // reach and lights the faces from `toSun`. drawGroundShadow lays the shadows on the ground (z = 0) over `area`,
    // blended, writing no depth. itemsBox: the box round the items as drawn.
    bool renderShadowMap(const std::vector<Item>& items, const ON_Xform& sunClip);
    void setShadows(bool on, const ON_Xform& sunClip = ON_Xform::IdentityTransformation, float strength = 0.5f);
    void drawGroundShadow(const ON_Xform& clip, const ON_BoundingBox& area);
    ON_BoundingBox itemsBox(const std::vector<Item>& items);

    // Card 77K: items of one mesh (a cloner's clones, a block's instances) drawn in one instanced draw. What the last
    // draw() did: draw calls made, instanced batches among them, and the items those batches drew.
    struct DrawStats {
        int calls = 0, batches = 0, instanced = 0;
        int merged = 0, mergedItems = 0;  // 2026-12-15: merged buffers drawn, and the items in them
    };
    const DrawStats& lastStats() const { return m_stats; }
    // Off: every item on its own (DNURBS_NO_INSTANCING=1 too), to compare.
    static bool& instancingOn();

private:
    struct Cached;
    Cached* cached(const Item& item);  // the item's mesh on the card (put there when it is not yet)
    // Card SCULPT-AI-P: a mesh of a Sculpt stroke (DisplayMesh::liveSeries): one place on the card for the whole stroke,
    // where each move sends only the points it changed (the faces sent once).
    Cached* liveCached(const Item& item);
    std::unique_ptr<Cached> makeCached(const Item& item, bool live);
    bool frameEdges(Cached& slot);     // its faces' edges on the card too (made once a mesh); false: none
    std::unique_ptr<GlSdfRenderer> m_sdf;                // card 37C: SDF objects ray-marched
    std::shared_ptr<QOpenGLShaderProgram> m_depthOnly;   // the shadow map
    std::shared_ptr<QOpenGLShaderProgram> m_ground;      // shadows on the ground
    unsigned m_shadowFbo = 0, m_shadowTex = 0;
    int m_shadowSize = 2048;
    bool m_shadowOn = false;
    float m_shadowStrength = 0.5f;
    float m_sunOffset = 0.f;  // a shadow-map texel in model units
    ON_Xform m_sunClip = ON_Xform::IdentityTransformation;
    std::shared_ptr<QOpenGLShaderProgram> m_program;
    std::shared_ptr<QOpenGLShaderProgram> m_geometry;
    std::shared_ptr<QOpenGLShaderProgram> m_contours;
    std::unique_ptr<QOpenGLVertexArrayObject> m_vao;
    std::map<const dn::DisplayMesh*, std::shared_ptr<Cached>> m_cache;  // roadmap 15, item 3: shared by a window's views
    std::map<std::uint64_t, std::unique_ptr<Cached>> m_live;  // by DisplayMesh::liveSeries
    long m_draws = 0;  // draw() calls: a live place not used for a while is let go
    struct EdgeCache {
        std::uint64_t key = 0;  // a fingerprint of the faces
        QOpenGLBuffer buffer{QOpenGLBuffer::IndexBuffer};
        int count = 0;
    };
    std::vector<EdgeCache> m_edgeCache;  // frame edges of the last few sets of faces, the most recent first
    // 2026-12-15: plain items (not moved, opaque, no frame, a mesh of no more than some thousands of points) merged into
    // a few buffers on the card, each holding a few hundred items' faces with their colours, so a model of thousands of
    // separate solids draws in tens of calls, not thousands (a bridge of 7770 solids: 7770 calls, 16 ms a frame). A
    // merged buffer is found again by what it holds; one whose items changed (a colour on selecting, an object edited)
    // is made again, and one not drawn for a while let go.
    struct Merged;
    std::map<std::uint64_t, std::unique_ptr<Merged>> m_merged;
    std::uint64_t m_drawNumber = 0;
    QOpenGLBuffer m_instances{QOpenGLBuffer::VertexBuffer};  // card 77K: each instance's matrix and colour, rewritten per batch
    DrawStats m_stats;
};

// Arctic and Pen (docs/commands/display_modes.md): the faces are drawn once more into buffers of their own (normals and
// positions), and a pass over the whole view then darkens the hollows (ambient occlusion, Arctic) and draws the outline
// and the sharp edges found from those buffers (depth jumps, the edge of the faces, normals turning by more than 30
// degrees), blended over what was drawn.
class GlScreenEffects {
public:
    GlScreenEffects();
    ~GlScreenEffects();
    void initialize();
    // Binds its own buffers, the size of the present GL viewport, cleared; false when they cannot be made.
    bool begin();
    // Binds back the framebuffer that was bound at begin().
    void end();
    struct Params {
        bool occlusion = false;
        float strength = 0.6f;       // how dark a fully closed hollow gets
        float radius = 16;           // device pixels
        bool perspective = true;
        float worldPerPixel = 0.01f; // perspective: per unit of depth (1 / focal in device pixels); parallel: plain
        bool edges = false;
        float outlineWidth = 1;      // device pixels (outline and depth jumps)
        float creaseWidth = 1;       // device pixels (sharp edges)
        float creaseCos = 0.866f;    // cos 30 degrees
        float depthRange = 1;        // parallel views: the depth of the scene, for the jump threshold
        float edgeColour[4] = {0, 0, 0, 1};
    };
    // The buffer drawGeometry fills second: places (xyz, the camera's frame) and whose face it is (w); card 77M.
    unsigned places() const { return m_positions; }
    unsigned flats() const { return m_flats; }
    // Draws over the bound framebuffer (blended, no depth test).
    void compose(const Params& p);
    // Artistic (docs/commands/display_modes_more.md): paper over the whole view, multiplied into the picture: `tint` with
    // a fibrous grain `grain` deep (0..1), fixed to the screen.
    void paper(const float tint[3], float grain);

private:
    std::shared_ptr<QOpenGLShaderProgram> m_program;
    std::shared_ptr<QOpenGLShaderProgram> m_paper;
    std::unique_ptr<QOpenGLVertexArrayObject> m_vao;
    unsigned m_fbo = 0, m_normals = 0, m_positions = 0, m_flats = 0, m_depth = 0;
    int m_w = 0, m_h = 0;
    int m_previous = 0;
    int m_viewport[4] = {0, 0, 0, 0};
};

// Solid wires (curves, surface edges and structure lines, mesh edges) kept on the card the same way: each object's
// wire as segments (both ends, relative to its middle), sampled once finely for its size. A frame sends the matrix,
// colour and width; each segment is widened on screen in the shader (square caps, as LineBatch), clipped at the near
// plane. Dashed linetypes, hatches and points stay with LineBatch.
namespace dn {
struct WireSamples;
}
class GlWireRenderer {
public:
    struct Item {
        std::shared_ptr<const std::vector<dn::WireSamples>> wire;
        ON_Xform move = ON_Xform::IdentityTransformation;
        float colour[4] = {0, 0, 0, 1};
        float width = 1;     // pixels
        float bias = 0;      // taken off the depth (selected lines a little nearer)
        bool clipped = true; // cut by the clipping planes (GlClip); a clipping plane's own lines are not
        // Artistic (docs/commands/display_modes_more.md): a pencil line, wobbling this many pixels at most (screen space)
        // with grain along it; `seed` gives a second stroke its own wobble.
        float pencil = 0, seed = 0;
        // Card 39S: a mesh's face edges: a segment shorter on screen than `fadeBelow` pixels drawn fainter (its opacity
        // times its length over that, no less than `fadeFloor`), so a dense mesh greys instead of going black; `caps`
        // off: a segment ends at its points (no half width past them, which piles up where many short ones meet).
        float fadeBelow = 0, fadeFloor = 0.2f;
        bool caps = true;
        float owner = 0;  // card 77M: as GlShadedRenderer::Item::owner (a curve: 0)
        // 2026-12-30: a wireframe view: 0 by depth among the others; below or above 0: under or over them whatever the
        // depth (sent to the back, brought to the front, selected).
        int order = 0;
    };
    // How depth is lifted for lines lying on faces (as ViewportWidget::depthOf with m_lineLift).
    struct Depth {
        bool on = false;           // depth tested (Shaded); else z = 0
        bool perspective = false;
        float a = 0;               // perspective: z = a - k / d, so a lifted z is a - (a - z) / lift
        float lift = 1;            // perspective: 0.999
        float orthoShift = 0;      // parallel: taken off z
        float minW = 0;            // perspective: the near plane (w below it is clipped)
        float fade = 1;            // every colour's opacity times this (X-Ray and Ghosted: lines behind faces)
        LineHide hide;             // card 77M
    };
    GlWireRenderer();
    ~GlWireRenderer();
    void initialize();
    // Card MEM1: what is kept on the card (entries, about how many bytes); dropGone() lets go of the entries whose mesh
    // (or wire) is gone, as a frame does, for a view not drawn now (the GL context current). Returns the bytes let go.
    size_t cachedEntries() const { return m_cache.size(); }
    size_t cachedBytes() const;
    size_t dropGone();
    void cardUse(std::unordered_set<const void*>& seen, size_t& entries, size_t& bytes) const;  // as GlShadedRenderer's
    void draw(const std::vector<Item>& items, const ON_Xform& clip, int width, int height, const Depth& depth);

private:
    struct Cached;
    // Card PERF-DWG: plain lines (no pencil, no fading, square caps) of many objects are drawn together: consecutive items
    // gathered into batches, each one buffer on the card holding its items' segments placed in the model with their
    // colour, width and bias. A batch is found again by what it holds (its items' wires, moves and looks), so a change
    // to some objects remakes only the batches they are in, and a still view draws a large drawing in a few calls.
    // Each batch also keeps coarser copies of its lines (points snapped to grids of a few sizes), and a frame draws the
    // coarsest whose grid is well under a pixel where the batch is seen: a whole drawing in view draws a few segments
    // per curve, not hundreds. What a batch holds is worked out once for all views (they share it), and so is its buffer
    // on the card for the views of one window (roadmap 15, item 3).
    struct Batch;
    void drawBatch(const std::vector<const Item*>& items, size_t from, size_t to, std::uint64_t key, const ON_Xform& clip, int width,
                   int height, const Depth& depth);
    std::shared_ptr<QOpenGLShaderProgram> m_program;
    std::unique_ptr<QOpenGLVertexArrayObject> m_vao;
    std::map<const std::vector<dn::WireSamples>*, std::shared_ptr<Cached>> m_cache;
    std::map<std::uint64_t, std::unique_ptr<Batch>> m_batches;
    std::uint64_t m_drawCount = 0;
};
