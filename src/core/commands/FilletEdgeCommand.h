// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FilletEdge (docs/commands/fillet_edge.md), ChamferEdge (chamfer.md) and BlendEdge (blend_edge.md): round chosen edges
// of polysurfaces. FilletEdge and ChamferEdge preview as soon as an edge is picked, with an arrow to drag for the size
// (batch 16, docs/commands/fillet_drag.md); BlendEdge keeps its typed size and Enter to preview.

#include <future>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "core/Command.h"
#include "core/FilletDrag.h"
#include "core/SolidKernel.h"

namespace dn {

class FilletEdgeCommand : public Command {
public:
    // `chamfer`: ChamferEdge (docs/commands/chamfer.md), a flat face cut Distance from the edge.
    // `blend`: BlendEdge (docs/commands/blend_edge.md), a smooth section as wide as a chamfer of Distance.
    explicit FilletEdgeCommand(bool chamfer = false, bool blend = false)
        : m_chamfer(chamfer || blend), m_startChamfer(chamfer || blend), m_blend(blend) {}
    ~FilletEdgeCommand() override;
    const char* name() const override { return m_blend ? "BlendEdge" : m_startChamfer ? "ChamferEdge" : "FilletEdge"; }
    Step start(CommandContext& ctx, const std::string& args) override;
    Step input(CommandContext& ctx, const Input& in) override;
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override;
    bool poll(std::string& message) override;

    // The preview computed on another thread while the size is dragged (the window turns it on); off: computed at once
    // (tests, typed input).
    static void setBackground(bool on);
    // Batch 25D: the remembered options (Variable, Style, Flip, Distance2, Angle) back to how the program starts.
    static void resetOptions();
    // Card SK-ROUND: the remembered radius (or ChamferEdge's distance), as SketchFilletEdge / SketchChamferEdge set it
    // from the picked edges before handing them on.
    static double rememberedSize(bool chamfer);
    static void setRememberedSize(bool chamfer, double size);

    // What one computation asks for and what it gave (each piece of it runs on any thread).
    struct Request {
        std::map<ObjectId, std::shared_ptr<const ON_Brep>> breps;
        std::map<ObjectId, std::vector<int>> edges;
        double size = 1;
        bool chamfer = false, blend = false;
        double tol = 0.001;
        SolidKernel kernel = SolidKernel::Auto;
        // Batch 25D (docs/commands/fillet_variable.md): variable radii or a chamfer with two distances / an angle, each
        // object's edges as OCCT shapes them (shapeEdges); `order`: the edges as chosen, to name those that fail.
        bool shaped = false;
        std::map<ObjectId, std::vector<EdgeShape>> shapes;
        std::vector<std::pair<ObjectId, int>> order;
    };
    struct Outcome {
        std::map<ObjectId, std::shared_ptr<const ON_Brep>> results;
        std::vector<std::pair<ObjectId, int>> failed;
        std::string message;  // "3 edges filleted (OCCT, 12 ms)." ...
        std::string kernel;   // "OCCT", "DNURBS", or both ("OCCT+DNURBS") over several objects
        bool good = false;    // every edge done
        double ms = 0;
        double size = 0;
        bool chamfer = false;
    };
    static Outcome compute(const Request& r);

private:
    std::string previewLine() const;  // batch 31C
    enum class Stage { Edges, Radius, Confirm, AddPoint };
    bool live() const { return !m_blend; }
    // Batch 25D: FilletEdge Variable=Yes; ChamferEdge Style (0 Equal, 1 TwoDistances, 2 DistanceAngle).
    bool variable() const;
    int chamferStyle() const;
    bool shaped() const { return variable() || (live() && m_chamfer && chamferStyle() != 0); }
    // The ends of the chosen edges (one per brep vertex) and the points added, kept in step with the edges.
    void syncPoints(const CommandContext& ctx);
    double radiusAt(const CommandContext& ctx, ObjectId id, int edge, double t) const;
    Step option(CommandContext& ctx, const std::string& name, const std::string& value, bool& handled);
    Prompt prompt() const;
    Request request(const CommandContext& ctx) const;
    // Live: computes the preview for the edges and size now (in the background while dragging); `say`: the line goes to
    // the history. BlendEdge: computes at once.
    std::string refresh(CommandContext& ctx, bool say);
    void adopt(Outcome o) const;
    void wait() const;  // until the background work is done (and adopted)
    Step apply(CommandContext& ctx);
    void updateHandle(const CommandContext& ctx);
    void addEdges(const CommandContext& ctx, const std::vector<std::pair<ObjectId, int>>& edges);
    // Card 39H3 (docs/commands/batch39_plan.md): the size given while the edges are still the ones picked before the
    // command: the step that finishes it (no Enter more), nothing when it should go on waiting.
    std::optional<Step> finishIfReady(CommandContext& ctx);

    double& size() const;  // the radius, or the chamfer's distance (each kept on its own)
    const char* verb() const { return m_blend ? "blend" : m_chamfer ? "chamfer" : "fillet"; }
    const char* sizeName() const { return m_chamfer ? "Distance" : "Radius"; }

    bool m_chamfer = false;
    bool m_startChamfer = false;
    bool m_blend = false;
    std::unique_ptr<Command> m_editSub;  // card B-A: FilletEdge, edit (a fillet made again with another radius)
    Stage m_stage = Stage::Edges;
    std::vector<std::pair<ObjectId, int>> m_edges;
    EdgeHandle m_handle;
    // Batch 25D: FilletEdge Variable's points (an end of a chosen edge: `vertex` its brep vertex, shared by the edges
    // ending there; or a point added on `edge` at `t`, 0-1 along it) with their radii.
    struct VarPoint {
        ObjectId id = 0;
        int edge = -1;
        int vertex = -1;
        double t = 0;
        double r = 1;
    };
    std::vector<VarPoint> m_points;
    // The arrows drawn when shaped(): on point `point` (Variable), or ChamferEdge's distance `which` (0 Distance,
    // 1 Distance2) along a face of `edge`.
    struct Arrow {
        ON_3dPoint base;
        ON_3dVector dir;
        ObjectId id = 0;
        int edge = -1;
        int point = -1;
        int which = 0;
    };
    std::vector<Arrow> m_arrows;
    bool m_variable = false, m_flip = false;
    // Card 39H3: started on edges picked before it (and none changed since): a size given finishes the command at once.
    // `m_deferFinish`: options were typed with the name, so it waits for all of them (the runner's Enter after them).
    bool m_prepicked = false, m_deferFinish = false, m_sizeGiven = false;
    int m_style = 0;
    int m_active = -1;     // the arrow a typed number goes to (-1: all of Variable's points)
    int m_dragArrow = -1;  // the arrow being dragged (-1: the single one)
    enum class Asking { Size, Distance2, Angle };
    Asking m_asking = Asking::Size;
    double arrowValue(const Arrow& a) const;
    void setArrowValue(const Arrow& a, double v);
    std::string arrowText(const Arrow& a) const;
    // Drag state.
    bool m_dragging = false;
    double m_grabAlong = 0, m_grabSize = 0;
    // The last preview that could be made, and the state of the latest one asked for (`mutable`: background results are
    // taken in while drawing).
    mutable std::map<ObjectId, std::shared_ptr<const ON_Brep>> m_results;
    mutable std::vector<std::pair<ObjectId, int>> m_failed;
    mutable bool m_bad = false;
    mutable bool m_haveOutcome = false;
    mutable std::string m_lastMessage, m_kernel;
    mutable double m_lastMs = 0;
    // Background work: the computation running and the request waiting for it to finish (the latest only).
    mutable std::optional<std::future<Outcome>> m_running;
    mutable std::optional<Request> m_pending;
    mutable bool m_sayWhenDone = false;
    mutable std::string m_toSay;
};

}  // namespace dn
