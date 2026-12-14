// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The commands DNURBS implements. Older ones are listed here; a new one registers itself from its own file with
// DN_COMMAND (core/Command.h) and needs no line here.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <functional>

#include "core/Command.h"
#include "core/commands/ArcCommand.h"
#include "core/commands/CircleCommand.h"
#include "core/commands/CurveCommand.h"
#include "core/commands/ExtendCommand.h"
#include "core/commands/ExtrudeCrvCommand.h"
#include "core/commands/ExtrudeSrfCommand.h"
#include "core/commands/OffsetSrfCommand.h"
#include "core/commands/RebuildCommand.h"
#include "core/commands/NetworkSrfCommand.h"
#include "core/commands/Sweep2Command.h"
#include "core/commands/FilletEdgeCommand.h"
#include "core/commands/FilletSrfCommand.h"
#include "core/commands/BlendCrvCommand.h"
#include "core/commands/MeasureCommands.h"
#include "core/commands/MeshCommand.h"
#include "core/commands/ZebraCommands.h"
#include "core/commands/CurvatureAnalysisCommands.h"
#include "core/commands/MergeSrfCommand.h"
#include "core/commands/KnotCommands.h"
#include "core/commands/CurvatureGraphCommands.h"
#include "core/commands/MatchCrvCommand.h"
#include "core/commands/FilletCornersCommand.h"
#include "core/commands/TweenCurvesCommand.h"
#include "core/commands/ConvertCommands.h"
#include "core/commands/CurveSeamCommands.h"
#include "core/commands/CurveFitCommands.h"
#include "core/commands/SoftEditCrvCommand.h"
#include "core/commands/ShrinkSrfCommand.h"
#include "core/commands/PlaneToolsCommands.h"
#include "core/commands/RailRevolveCommand.h"
#include "core/commands/FinRibbonCommands.h"
#include "core/commands/UnrollCommand.h"
#include "core/commands/SquishBackCommand.h"
#include "core/commands/FlattenSrfCommand.h"
#include "core/commands/DivideCreasesCommand.h"
#include "core/commands/SquishCommand.h"
#include "core/commands/MatchSrfCommand.h"
#include "core/commands/BlendSrfCommand.h"
#include "core/commands/ExtendSrfCommand.h"
#include "core/commands/PyramidCommand.h"
#include "core/commands/EllipsoidCommand.h"
#include "core/commands/PlaneCommand.h"
#include "core/commands/RoundSolidCommand.h"
#include "core/commands/FilletCommand.h"
#include "core/commands/JoinExplodeCommands.h"
#include "core/commands/LineCommand.h"
#include "core/commands/MoveCommand.h"
#include "core/commands/AlignCommands.h"
#include "core/commands/ContourCommands.h"
#include "core/commands/DirCommands.h"
#include "core/commands/DivideCommand.h"
#include "core/commands/DupCommands.h"
#include "core/commands/ExtractCommands.h"
#include "core/commands/EdgeSrfCommand.h"
#include "core/commands/EllipseCommand.h"
#include "core/commands/ExtractSrfCommand.h"
#include "core/commands/GroupCommands.h"
#include "core/commands/PointCommand.h"
#include "core/commands/ProjectCommand.h"
#include "core/commands/SrfPtCommand.h"
#include "core/commands/PointsCommands.h"
#include "core/commands/PolylineCommand.h"
#include "core/commands/RectangleCommand.h"
#include "core/commands/CapCommand.h"
#include "core/commands/IntersectCommand.h"
#include "core/commands/BooleanCommand.h"
#include "core/commands/BoxCommand.h"
#include "core/commands/CylinderCommand.h"
#include "core/commands/SphereCommand.h"
#include "core/commands/OffsetCommand.h"
#include "core/commands/MergeFacesCommand.h"
#include "core/commands/VisibilityCommands.h"
#include "core/commands/PolygonCommand.h"
#include "core/commands/ArrayCommand.h"
#include "core/commands/ArrayCrvCommand.h"
#include "core/commands/ArraySrfCommand.h"
#include "core/commands/HelixCommand.h"
#include "core/commands/CurveBooleanCommand.h"
#include "core/commands/TextObjectCommand.h"
#include "core/commands/AnnotationCommands.h"
#include "core/commands/HatchCommand.h"
#include "core/commands/Make2DCommand.h"
#include "core/commands/LinetypeCommands.h"
#include "core/commands/CPlaneCommand.h"
#include "core/commands/ViewCommands.h"
#include "core/commands/CurveEditCommands.h"
#include "core/commands/MoveFaceCommand.h"
#include "core/commands/FaceOpsCommands.h"  // batch 25B: OffsetFace, DraftFace, Thicken
#include "core/commands/HoleCommands.h"
#include "core/commands/SlotCommand.h"  // batch 32D
#include "core/commands/ExtrudeVariantCommands.h"
#include "core/commands/UntrimCommands.h"
#include "core/commands/HoleEditCommands.h"
#include "core/commands/FaceEditCommands.h"
#include "core/commands/PushPullCommand.h"
#include "core/commands/InsetCommand.h"
#include "core/commands/SlabCommand.h"
#include "core/commands/WireCutCommand.h"
#include "core/commands/CreateSolidCommand.h"
#include "core/commands/MoveEdgeCommand.h"
#include "core/commands/FoldFaceCommand.h"
#include "core/commands/SetPtCommand.h"
#include "core/commands/SelectByCommands.h"
#include "core/commands/OrientOnSrfCommand.h"
#include "core/commands/OrientOnCrvCommand.h"
#include "core/commands/BoundingBoxCommand.h"
#include "core/commands/ProjectToCPlaneCommand.h"
#include "core/commands/ShowEdgesCommand.h"
#include "core/commands/EdgeTrimRepairCommands.h"
#include "core/commands/EdgeRepairCommands.h"
#include "core/commands/ContinuityCommands.h"
#include "core/commands/PointCurvatureCommands.h"
#include "core/commands/QueryCommands.h"
#include "core/commands/DraftAngleCommands.h"
#include "core/commands/PointDeviationCommand.h"
#include "core/commands/PointCloudCommands.h"
#include "core/commands/ClashCommand.h"
#include "core/commands/ThicknessCommands.h"
#include "core/commands/AnalyzeSmallCommands.h"
#include "core/commands/CheckCommand.h"
#include "core/commands/DimCommand.h"
#include "core/commands/DimRadialAngleCommand.h"
#include "core/commands/PipeCommand.h"
#include "core/commands/LoftCommand.h"
#include "core/commands/Sweep1Command.h"
#include "core/commands/PlanarSrfCommand.h"
#include "core/commands/RevolveCommand.h"
#include "core/commands/SelectCommands.h"
#include "core/commands/SplitCommand.h"
#include "core/commands/TransformCommand.h"
#include "core/commands/DeformCommand.h"
#include "core/commands/FlowCommand.h"
#include "core/commands/FlowAlongSrfCommand.h"
#include "core/commands/OrientCommand.h"
#include "core/commands/TrimCommand.h"
#include "core/commands/UndoCommands.h"
#include "core/commands/PanelizeCommand.h"  // batch 34B
#include "core/commands/HardSurfaceCommands.h"  // card 34D

namespace dn {

namespace {

struct Entry {
    const char* name;
    std::function<std::unique_ptr<Command>()> make;
};

// Commands registered from their own files (DN_COMMAND); made on first use, so it exists before any registers.
std::vector<Entry>& registered()
{
    static std::vector<Entry> r;
    return r;
}

// Card 71F: commands made while the program runs (node tools).
struct Runtime {
    std::function<std::unique_ptr<Command>(const std::string&)> make;
    std::function<std::vector<std::string>()> names;
};
Runtime& runtime()
{
    static Runtime r;
    return r;
}

const std::vector<Entry>& table()
{
    static const std::vector<Entry> t = {
        {"Line", [] { return std::make_unique<LineCommand>(); }},
        {"Polyline", [] { return std::make_unique<PolylineCommand>(false); }},
        {"Lines", [] { return std::make_unique<PolylineCommand>(true); }},
        {"Circle", [] { return std::make_unique<CircleCommand>(); }},
        {"Arc", [] { return std::make_unique<ArcCommand>(); }},
        {"Curve", [] { return std::make_unique<CurveCommand>(); }},
        {"InterpCrv", [] { return std::make_unique<CurveCommand>(true); }},
        {"Rectangle", [] { return std::make_unique<RectangleCommand>(); }},
        {"Fillet", [] { return std::make_unique<FilletCommand>(); }},
        {"Chamfer", [] { return std::make_unique<FilletCommand>(true); }},
        {"BlendCrv", [] { return std::make_unique<BlendCrvCommand>(); }},
        {"BlendCurves", [] { return std::make_unique<BlendCrvCommand>(); }},
        {"Blend", [] { return std::make_unique<BlendCrvCommand>(true); }},
        {"Mesh", [] { return std::make_unique<MeshCommand>(); }},
        {"Zebra", [] { return std::make_unique<ZebraCommand>(); }},
        {"ZebraOff", [] { return std::make_unique<ZebraOffCommand>(); }},
        {"CurvatureAnalysis", [] { return std::make_unique<CurvatureAnalysisCommand>(); }},
        {"CurvatureAnalysisOff", [] { return std::make_unique<CurvatureAnalysisOffCommand>(); }},
        {"MergeSrf", [] { return std::make_unique<MergeSrfCommand>(); }},
        {"InsertKnot", [] { return std::make_unique<InsertKnotCommand>(); }},
        {"RemoveKnot", [] { return std::make_unique<RemoveKnotCommand>(); }},
        {"ChangeDegree", [] { return std::make_unique<ChangeDegreeCommand>(); }},
        {"CurvatureGraph", [] { return std::make_unique<CurvatureGraphCommand>(); }},
        {"CurvatureGraphOff", [] { return std::make_unique<CurvatureGraphOffCommand>(); }},
        {"MatchSrf", [] { return std::make_unique<MatchSrfCommand>(); }},
        {"Match", [] { return std::make_unique<MatchCrvCommand>(); }},
        {"FilletCorners", [] { return std::make_unique<FilletCornersCommand>(); }},
        {"TweenCurves", [] { return std::make_unique<TweenCurvesCommand>(); }},
        {"Convert", [] { return std::make_unique<ConvertCommand>(); }},
        {"ConvertToArcs", [] { return std::make_unique<ConvertCommand>(true); }},
        {"SimplifyCrv", [] { return std::make_unique<SimplifyCrvCommand>(); }},
        {"MatchCrvDir", [] { return std::make_unique<MatchCrvDirCommand>(); }},
        {"CrvSeam", [] { return std::make_unique<CrvSeamCommand>(); }},
        {"FitCrv", [] { return std::make_unique<CurveFitCommand>(false); }},
        {"Fair", [] { return std::make_unique<CurveFitCommand>(true); }},
        {"SoftEditCrv", [] { return std::make_unique<SoftEditCrvCommand>(); }},
        {"SoftEditSrf", [] { return std::make_unique<SoftEditSrfCommand>(); }},
        {"ShrinkTrimmedSrf", [] { return std::make_unique<ShrinkSrfCommand>(false); }},
        {"ShrinkTrimmedSrfToEdge", [] { return std::make_unique<ShrinkSrfCommand>(true); }},
        {"CutPlane", [] { return std::make_unique<CutPlaneCommand>(); }},
        {"PlaneThroughPt", [] { return std::make_unique<PlaneThroughPtCommand>(); }},
        {"RailRevolve", [] { return std::make_unique<RailRevolveCommand>(); }},
        {"Fin", [] { return std::make_unique<FinCommand>(); }},
        {"Ribbon", [] { return std::make_unique<RibbonCommand>(); }},
        {"UnrollSrf", [] { return std::make_unique<UnrollSrfCommand>(); }},
        {"Squish", [] { return std::make_unique<SquishCommand>(SquishMode::Squish); }},
        {"Smash", [] { return std::make_unique<SquishCommand>(SquishMode::Smash); }},
        {"SquishBack", [] { return std::make_unique<SquishBackCommand>(); }},
        {"FlattenSrf", [] { return std::make_unique<FlattenSrfCommand>(); }},
        {"DivideAlongCreases", [] { return std::make_unique<DivideCreasesCommand>(); }},
        {"BlendSrf", [] { return std::make_unique<BlendSrfCommand>(); }},
        {"ExtendSrf", [] { return std::make_unique<ExtendSrfCommand>(); }},
        {"Pyramid", [] { return std::make_unique<PyramidCommand>(false); }},
        {"TruncatedPyramid", [] { return std::make_unique<PyramidCommand>(true); }},
        {"Ellipsoid", [] { return std::make_unique<EllipsoidCommand>(); }},
        {"Plane", [] { return std::make_unique<PlaneCommand>(); }},
        {"Cone", [] { return std::make_unique<RoundSolidCommand>(RoundSolidCommand::Kind::Cone); }},
        {"TruncatedCone", [] { return std::make_unique<RoundSolidCommand>(RoundSolidCommand::Kind::TruncatedCone); }},
        {"Tube", [] { return std::make_unique<RoundSolidCommand>(RoundSolidCommand::Kind::Tube); }},
        {"Torus", [] { return std::make_unique<RoundSolidCommand>(RoundSolidCommand::Kind::Torus); }},
        {"Length", [] { return std::make_unique<LengthCommand>(); }},
        {"Distance", [] { return std::make_unique<DistanceCommand>(); }},
        {"Angle", [] { return std::make_unique<AngleCommand>(); }},
        {"Area", [] { return std::make_unique<MassCommand>(false); }},
        {"Volume", [] { return std::make_unique<MassCommand>(true); }},
        {"Export", [] { return std::make_unique<ExportCommand>(false); }},
        {"-Export", [] { return std::make_unique<ExportCommand>(true); }},
        {"Trim", [] { return std::make_unique<TrimCommand>(); }},
        {"Split", [] { return std::make_unique<SplitCommand>(); }},
        {"Extend", [] { return std::make_unique<ExtendCommand>(); }},
        {"Align", [] { return std::make_unique<AlignCommand>(); }},
        {"Distribute", [] { return std::make_unique<DistributeCommand>(); }},
        {"Contour", [] { return std::make_unique<ContourCommand>(); }},
        {"Section", [] { return std::make_unique<SectionCommand>(); }},
        {"Dir", [] { return std::make_unique<DirCommand>(); }},
        {"Flip", [] { return std::make_unique<FlipCommand>(); }},
        {"ShowDir", [] { return std::make_unique<ShowDirCommand>(); }},
        {"ShowDirOff", [] { return std::make_unique<ShowDirOffCommand>(); }},
        {"Divide", [] { return std::make_unique<DivideCommand>(); }},
        {"DupEdge", [] { return std::make_unique<DupEdgeCommand>(); }},
        {"DupBorder", [] { return std::make_unique<DupBorderCommand>(); }},
        {"DupFaceBorder", [] { return std::make_unique<DupFaceBorderCommand>(); }},
        {"ExtractIsocurve", [] { return std::make_unique<ExtractIsocurveCommand>(); }},
        {"ExtractWireframe", [] { return std::make_unique<ExtractWireframeCommand>(); }},
        {"EdgeSrf", [] { return std::make_unique<EdgeSrfCommand>(); }},
        {"Ellipse", [] { return std::make_unique<EllipseCommand>(); }},
        {"ExtractSrf", [] { return std::make_unique<ExtractSrfCommand>(); }},
        {"Group", [] { return std::make_unique<GroupCommand>(); }},
        {"Ungroup", [] { return std::make_unique<UngroupCommand>(false); }},
        {"UngroupAll", [] { return std::make_unique<UngroupCommand>(true); }},
        {"AddToGroup", [] { return std::make_unique<AddToGroupCommand>(); }},
        {"RemoveFromGroup", [] { return std::make_unique<RemoveFromGroupCommand>(); }},
        {"SetGroupName", [] { return std::make_unique<SetGroupNameCommand>(); }},
        {"SelGroup", [] { return std::make_unique<SelGroupCommand>(); }},
        {"Point", [] { return std::make_unique<PointCommand>(); }},
        {"Project", [] { return std::make_unique<ProjectCommand>(); }},
        {"SrfPt", [] { return std::make_unique<SrfPtCommand>(); }},
        {"Points", [] { return std::make_unique<MultiPointCommand>(); }},
        {"PointsOn", [] { return std::make_unique<PointsOnCommand>(); }},
        {"SolidPtOn", [] { return std::make_unique<SolidPtOnCommand>(); }},
        {"ExtrudeCrv", [] { return std::make_unique<ExtrudeCrvCommand>(); }},
        {"ExtrudeSrf", [] { return std::make_unique<ExtrudeSrfCommand>(); }},
        {"ExtrudeCrvToPoint", [] { return std::make_unique<ExtrudeVariantCommand>(ExtrudeVariantCommand::Kind::ToPoint, false); }},
        {"ExtrudeCrvTapered", [] { return std::make_unique<ExtrudeVariantCommand>(ExtrudeVariantCommand::Kind::Tapered, false); }},
        {"ExtrudeCrvAlongCrv", [] { return std::make_unique<ExtrudeVariantCommand>(ExtrudeVariantCommand::Kind::AlongCrv, false); }},
        {"ExtrudeSrfToPoint", [] { return std::make_unique<ExtrudeVariantCommand>(ExtrudeVariantCommand::Kind::ToPoint, true); }},
        {"ExtrudeSrfTapered", [] { return std::make_unique<ExtrudeVariantCommand>(ExtrudeVariantCommand::Kind::Tapered, true); }},
        {"ExtrudeSrfAlongCrv", [] { return std::make_unique<ExtrudeVariantCommand>(ExtrudeVariantCommand::Kind::AlongCrv, true); }},
        {"OffsetSrf", [] { return std::make_unique<OffsetSrfCommand>(); }},
        {"Rebuild", [] { return std::make_unique<RebuildCommand>(); }},
        {"NetworkSrf", [] { return std::make_unique<NetworkSrfCommand>(); }},
        {"Sweep2", [] { return std::make_unique<Sweep2Command>(); }},
        {"FilletEdge", [] { return std::make_unique<FilletEdgeCommand>(); }},
        {"FilletSrf", [] { return std::make_unique<FilletSrfCommand>(); }},
        {"ChamferEdge", [] { return std::make_unique<FilletEdgeCommand>(true); }},
        {"BlendEdge", [] { return std::make_unique<FilletEdgeCommand>(false, true); }},
        {"ChamferSrf", [] { return std::make_unique<FilletSrfCommand>(true); }},
        {"Revolve", [] { return std::make_unique<RevolveCommand>(); }},
        {"PlanarSrf", [] { return std::make_unique<PlanarSrfCommand>(); }},
        {"Loft", [] { return std::make_unique<LoftCommand>(); }},
        {"Cap", [] { return std::make_unique<CapCommand>(); }},
        {"Intersect", [] { return std::make_unique<IntersectCommand>(); }},
        {"Box", [] { return std::make_unique<BoxCommand>(); }},
        {"Cylinder", [] { return std::make_unique<CylinderCommand>(); }},
        {"Sphere", [] { return std::make_unique<SphereCommand>(); }},
        {"Offset", [] { return std::make_unique<OffsetCommand>(); }},
        {"MergeAllCoplanarFaces", [] { return std::make_unique<MergeAllCoplanarFacesCommand>(); }},
        {"Polygon", [] { return std::make_unique<PolygonCommand>(); }},
        {"Array", [] { return std::make_unique<ArrayCommand>(ArrayCommand::Kind::Rect); }},
        {"ArrayPolar", [] { return std::make_unique<ArrayCommand>(ArrayCommand::Kind::Polar); }},
        {"ArrayLinear", [] { return std::make_unique<ArrayCommand>(ArrayCommand::Kind::Linear); }},
        {"ArrayCrv", [] { return std::make_unique<ArrayCrvCommand>(); }},
        {"Helix", [] { return std::make_unique<HelixCommand>(HelixCommand::Kind::Helix); }},
        {"CurveBoolean", [] { return std::make_unique<CurveBooleanCommand>(false); }},
        {"TextObject", [] { return std::make_unique<TextObjectCommand>(); }},
        {"Text", [] { return std::make_unique<TextCommand>(); }},
        {"-Text", [] { return std::make_unique<TextCommand>(true); }},  // typed on the command line, no window
        {"Leader", [] { return std::make_unique<LeaderCommand>(); }},
        {"Dot", [] { return std::make_unique<DotCommand>(); }},
        {"Hatch", [] { return std::make_unique<HatchCommand>(); }},
        {"Make2D", [] { return std::make_unique<Make2DCommand>(); }},
        {"SetLinetype", [] { return std::make_unique<SetLinetypeCommand>(); }},
        {"CPlane", [] { return std::make_unique<CPlaneCommand>(); }},
        {"Connect", [] { return std::make_unique<ConnectCommand>(); }},
        {"MoveFace", [] { return std::make_unique<MoveFaceCommand>(); }},
        {"Shell", [] { return std::make_unique<ShellCommand>(); }},
        // Batch 25B (docs/commands/offset_draft_thicken.md).
        {"OffsetFace", [] { return std::make_unique<FaceOpCommand>(FaceOpCommand::Kind::Offset); }},
        {"DraftFace", [] { return std::make_unique<FaceOpCommand>(FaceOpCommand::Kind::Draft); }},
        {"Thicken", [] { return std::make_unique<FaceOpCommand>(FaceOpCommand::Kind::Thicken); }},
        {"PushPull", [] { return std::make_unique<PushPullCommand>(); }},
        {"Inset", [] { return std::make_unique<InsetCommand>(); }},
        {"Slab", [] { return std::make_unique<SlabCommand>(); }},
        {"WireCut", [] { return std::make_unique<WireCutCommand>(); }},
        {"CreateSolid", [] { return std::make_unique<CreateSolidCommand>(); }},
        {"MoveEdge", [] { return std::make_unique<MoveEdgeCommand>(); }},
        {"MoveUntrimmedFace", [] { return std::make_unique<MoveUntrimmedFaceCommand>(); }},
        {"MoveUntrimmedEdge", [] { return std::make_unique<MoveEdgeCommand>(true); }},
        {"FoldFace", [] { return std::make_unique<FoldFaceCommand>(); }},
        {"SetPt", [] { return std::make_unique<SetPtCommand>(); }},
        {"OrientOnSrf", [] { return std::make_unique<OrientOnSrfCommand>(); }},
        {"OrientOnCrv", [] { return std::make_unique<OrientOnCrvCommand>(); }},
        {"BoundingBox", [] { return std::make_unique<BoundingBoxCommand>(); }},
        {"ProjectToCPlane", [] { return std::make_unique<ProjectToCPlaneCommand>(); }},
        {"ShowEdges", [] { return std::make_unique<ShowEdgesCommand>(); }},
        {"ShowEdgesOff", [] { return std::make_unique<ShowEdgesOffCommand>(); }},
        {"ZoomNaked", [] { return std::make_unique<ZoomNakedCommand>(); }},
        {"RemoveAllNakedMicroEdges", [] { return std::make_unique<RemoveMicroEdgesCommand>(); }},
        {"RefitTrim", [] { return std::make_unique<RefitTrimCommand>(); }},
        {"ReplaceEdge", [] { return std::make_unique<ReplaceEdgeCommand>(); }},
        {"EdgeTools", [] { return std::make_unique<EdgeToolsCommand>(); }},
        {"GCon", [] { return std::make_unique<GConCommand>(); }},
        {"EdgeContinuity", [] { return std::make_unique<EdgeContinuityCommand>(); }},
        {"CrvDeviation", [] { return std::make_unique<CrvDeviationCommand>(); }},
        {"PointDeviation", [] { return std::make_unique<PointDeviationCommand>(); }},
        {"PointCloud", [] { return std::make_unique<PointCloudCommand>(); }},
        {"Clash", [] { return std::make_unique<ClashCommand>(); }},
        {"ShowEnds", [] { return std::make_unique<ShowEndsCommand>(); }},
        {"CheckNewObjects", [] { return std::make_unique<CheckNewObjectsCommand>(); }},
        {"ClearAnalysisMeshes", [] { return std::make_unique<ClearAnalysisMeshesCommand>(); }},
        {"InvertandHide", [] { return std::make_unique<VisibilityCommand>(VisibilityCommand::Kind::InvertAndHide); }},
        {"ThicknessAnalysis", [] { return std::make_unique<ThicknessAnalysisCommand>(); }},
        {"ThicknessAnalysisOff", [] { return std::make_unique<ThicknessAnalysisOffCommand>(); }},
        {"ReducePointCloud", [] { return std::make_unique<ReducePointCloudCommand>(); }},
        {"DraftAngleAnalysis", [] { return std::make_unique<DraftAngleAnalysisCommand>(); }},
        {"DraftAngleAnalysisOff", [] { return std::make_unique<DraftAngleAnalysisOffCommand>(); }},
        {"Curvature", [] { return std::make_unique<CurvatureCommand>(); }},
        {"Radius", [] { return std::make_unique<RadiusCommand>(false); }},
        {"Diameter", [] { return std::make_unique<RadiusCommand>(true); }},
        {"What", [] { return std::make_unique<WhatCommand>(); }},
        {"AreaCentroid", [] { return std::make_unique<MassPropertiesCommand>(false, false); }},
        {"VolumeCentroid", [] { return std::make_unique<MassPropertiesCommand>(true, false); }},
        {"AreaMoments", [] { return std::make_unique<MassPropertiesCommand>(false, true); }},
        {"VolumeMoments", [] { return std::make_unique<MassPropertiesCommand>(true, true); }},
        {"List", [] { return std::make_unique<ListCommand>(); }},
        {"PointsFromUV", [] { return std::make_unique<PointsFromUVCommand>(); }},
        {"EvaluatePt", [] { return std::make_unique<EvaluatePtCommand>(); }},
        {"EvaluateUVPt", [] { return std::make_unique<EvaluateUVPtCommand>(); }},
        {"Domain", [] { return std::make_unique<DomainCommand>(); }},
        {"RebuildEdges", [] { return std::make_unique<EdgeObjectsCommand>(EdgeObjectsCommand::Kind::RebuildEdges); }},
        {"ExtractBadSrf", [] { return std::make_unique<EdgeObjectsCommand>(EdgeObjectsCommand::Kind::ExtractBadSrf); }},
        {"MergeAllEdges", [] { return std::make_unique<EdgeObjectsCommand>(EdgeObjectsCommand::Kind::MergeAllEdges); }},
        {"SplitEdge", [] { return std::make_unique<SplitEdgeCommand>(); }},
        {"MergeEdge", [] { return std::make_unique<MergeEdgeCommand>(); }},
        {"JoinEdge", [] { return std::make_unique<JoinEdgeCommand>(); }},
        {"Check", [] { return std::make_unique<CheckCommand>(); }},
        {"SelBadObjects", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::Bad); }},
        {"SelPt", [] { return std::make_unique<SelectByKindCommand>(SelectByKindCommand::Kind::Point); }},
        {"SelCrv", [] { return std::make_unique<SelectByKindCommand>(SelectByKindCommand::Kind::Curve); }},
        {"SelSrf", [] { return std::make_unique<SelectByKindCommand>(SelectByKindCommand::Kind::Surface); }},
        {"SelPolysrf", [] { return std::make_unique<SelectByKindCommand>(SelectByKindCommand::Kind::Polysurface); }},
        {"SelMesh", [] { return std::make_unique<SelectByKindCommand>(SelectByKindCommand::Kind::Mesh); }},
        {"SelPtCloud", [] { return std::make_unique<SelectByKindCommand>(SelectByKindCommand::Kind::PointCloud); }},
        {"SelText", [] { return std::make_unique<SelectByKindCommand>(SelectByKindCommand::Kind::Text); }},
        {"SelDim", [] { return std::make_unique<SelectByKindCommand>(SelectByKindCommand::Kind::Dimension); }},
        {"SelHatch", [] { return std::make_unique<SelectByKindCommand>(SelectByKindCommand::Kind::Hatch); }},
        {"SelDot", [] { return std::make_unique<SelectByKindCommand>(SelectByKindCommand::Kind::Dot); }},
        {"SelClosedCrv", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::ClosedCrv); }},
        {"SelOpenCrv", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::OpenCrv); }},
        {"SelPlanarCrv", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::PlanarCrv); }},
        {"SelShortCrv", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::ShortCrv); }},
        {"SelClosedSrf", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::ClosedSrf); }},
        {"SelOpenSrf", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::OpenSrf); }},
        {"SelPlanarSrf", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::PlanarSrf); }},
        {"SelTrimmedSrf", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::TrimmedSrf); }},
        {"SelUntrimmedSrf", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::UntrimmedSrf); }},
        {"SelClosedPolysrf", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::ClosedPolysrf); }},
        {"SelOpenPolysrf", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::OpenPolysrf); }},
        {"SelClosedMesh", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::ClosedMesh); }},
        {"SelOpenMesh", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::OpenMesh); }},
        {"SelSolid", [] { return std::make_unique<SelectByStateCommand>(SelectByStateCommand::State::Solid); }},  // card 58F
        {"SelDup", [] { return std::make_unique<SelDupCommand>(false); }},
        {"SelDupAll", [] { return std::make_unique<SelDupCommand>(true); }},
        {"SelColor", [] { return std::make_unique<SelectSameCommand>(false); }},
        {"SelLayer", [] { return std::make_unique<SelectSameCommand>(true); }},
        {"SelLast", [] { return std::make_unique<SelectRecallCommand>(SelectRecallCommand::Kind::Last); }},
        {"SelPrev", [] { return std::make_unique<SelectRecallCommand>(SelectRecallCommand::Kind::Previous); }},
        {"SelName", [] { return std::make_unique<SelectRecallCommand>(SelectRecallCommand::Kind::Name); }},
        {"DeleteFaces", [] { return std::make_unique<FaceEditCommand>(FaceEditCommand::Kind::DeleteFaces); }},
        {"UnjoinEdge", [] { return std::make_unique<FaceEditCommand>(FaceEditCommand::Kind::UnjoinEdge); }},
        {"MergeCoplanarFace", [] { return std::make_unique<FaceEditCommand>(FaceEditCommand::Kind::MergeTwo); }},
        {"SplitFace", [] { return std::make_unique<FaceEditCommand>(FaceEditCommand::Kind::SplitFace); }},
        {"MoveHole", [] { return std::make_unique<HoleEditCommand>(HoleEditCommand::Kind::Move); }},
        {"CopyHole", [] { return std::make_unique<HoleEditCommand>(HoleEditCommand::Kind::Copy); }},
        {"RotateHole", [] { return std::make_unique<HoleEditCommand>(HoleEditCommand::Kind::Rotate); }},
        {"ArrayHole", [] { return std::make_unique<HoleEditCommand>(HoleEditCommand::Kind::Array); }},
        {"ArrayHolePolar", [] { return std::make_unique<HoleEditCommand>(HoleEditCommand::Kind::Polar); }},
        {"Untrim", [] { return std::make_unique<UntrimCommand>(UntrimCommand::Kind::Untrim); }},
        {"UntrimHoles", [] { return std::make_unique<UntrimCommand>(UntrimCommand::Kind::Holes); }},
        {"UntrimAllHoles", [] { return std::make_unique<UntrimCommand>(UntrimCommand::Kind::AllHoles); }},
        {"UntrimBorder", [] { return std::make_unique<UntrimCommand>(UntrimCommand::Kind::Border); }},
        {"UntrimAll", [] { return std::make_unique<UntrimCommand>(UntrimCommand::Kind::All); }},
        {"RoundHole", [] { return std::make_unique<RoundHoleCommand>(); }},
        {"Slot", [] { return std::make_unique<SlotCommand>(); }},  // batch 32D (docs/commands/slot.md)
        {"Panelize", [] { return std::make_unique<PanelizeCommand>(); }},  // batch 34B (docs/commands/ai_freeform.md)
        {"Groove", [] { return std::make_unique<GrooveCommand>(); }},            // card 34D (docs/commands/ai_freeform.md)
        {"Recess", [] { return std::make_unique<RecessCommand>(); }},            // card 34D
        {"FilletChain", [] { return std::make_unique<FilletChainCommand>(); }},  // card 34D
        {"MirrorFeature", [] { return std::make_unique<MirrorFeatureCommand>(); }},  // card 34D
        {"MakeHole", [] { return std::make_unique<MakeHoleCommand>(); }},
        {"PlaceHole", [] { return std::make_unique<PlaceHoleCommand>(false); }},
        {"RevolvedHole", [] { return std::make_unique<PlaceHoleCommand>(true); }},
        {"CloseCrv", [] { return std::make_unique<CloseCrvCommand>(); }},
        {"SubCrv", [] { return std::make_unique<SubCrvCommand>(SubCrvCommand::Kind::Keep); }},
        {"ExtractSubCrv", [] { return std::make_unique<SubCrvCommand>(SubCrvCommand::Kind::Extract); }},
        {"DeleteSubCrv", [] { return std::make_unique<SubCrvCommand>(SubCrvCommand::Kind::Delete); }},
        {"UndoView", [] { return std::make_unique<ViewActionCommand>("UndoView", "undoview", "View: the one before."); }},
        {"RedoView", [] { return std::make_unique<ViewActionCommand>("RedoView", "redoview", "View: forward again."); }},
        {"Plan", [] { return std::make_unique<ViewActionCommand>("Plan", "plan", "Looking straight at the CPlane."); }},
        {"4View", [] { return std::make_unique<ViewActionCommand>("4View", "4view", "Four views."); }},
        {"4ViewthenZoomAllExtents", [] { return std::make_unique<ViewActionCommand>("4ViewthenZoomAllExtents", "4viewzoom", "Four views, all zoomed to everything."); }},
        {"4ViewZoom", [] { return std::make_unique<ViewActionCommand>("4ViewZoom", "4viewzoom", "Four views, all zoomed to everything."); }},
        {"MaxViewport", [] { return std::make_unique<ViewActionCommand>("MaxViewport", "maxviewport", std::string()); }},
        {"RotateView", [] { return std::make_unique<ViewActionCommand>("RotateView", "tool:rotate", "Drag in a view to turn it."); }},
        {"Pan", [] { return std::make_unique<ViewActionCommand>("Pan", "tool:pan", "Drag in a view to move it."); }},
        {"ZoomDynamic", [] { return std::make_unique<ViewActionCommand>("ZoomDynamic", "tool:zoomdynamic", "Drag up to zoom in, down to zoom out."); }},
        {"ZoomTarget", [] { return std::make_unique<ViewActionCommand>("ZoomTarget", "tool:zoomtarget", "Drag a window round the new target."); }},
        {"Zoom", [] { return std::make_unique<ViewChoiceCommand>("Zoom", ViewChoiceCommand::Kind::Zoom); }},
        {"Zoombyscalefactor", [] { return std::make_unique<ViewChoiceCommand>("Zoombyscalefactor", ViewChoiceCommand::Kind::ZoomFactor); }},
        {"SetView", [] { return std::make_unique<ViewChoiceCommand>("SetView", ViewChoiceCommand::Kind::SetView); }},
        {"RotateCamera", [] { return std::make_unique<ViewChoiceCommand>("RotateCamera", ViewChoiceCommand::Kind::RotateCamera); }},
        {"CPlaneTop", [] { return std::make_unique<WorldCPlaneCommand>("Top"); }},
        {"CPlaneBottom", [] { return std::make_unique<WorldCPlaneCommand>("Bottom"); }},
        {"CPlaneFront", [] { return std::make_unique<WorldCPlaneCommand>("Front"); }},
        {"CPlaneBack", [] { return std::make_unique<WorldCPlaneCommand>("Back"); }},
        {"CPlaneRight", [] { return std::make_unique<WorldCPlaneCommand>("Right"); }},
        {"CPlaneLeft", [] { return std::make_unique<WorldCPlaneCommand>("Left"); }},
        {"UndoCPlaneChange", [] { return std::make_unique<StepCPlaneCommand>(-1); }},
        {"RedoCPlaneChange", [] { return std::make_unique<StepCPlaneCommand>(1); }},
        {"UndoCPlane", [] { return std::make_unique<StepCPlaneCommand>(-1); }},
        {"NamedCPlane", [] { return std::make_unique<NamedCPlaneCommand>(); }},
        {"RedoCPlane", [] { return std::make_unique<StepCPlaneCommand>(1); }},
        {"Togglelinetypedisplay", [] { return std::make_unique<ToggleLinetypeDisplayCommand>(); }},
        {"EditText", [] { return std::make_unique<EditTextCommand>(); }},
        {"Dim", [] { return std::make_unique<DimCommand>("Dim", DimKind::Auto); }},
        {"Dimension", [] { return std::make_unique<DimCommand>("Dimension", DimKind::Auto); }},
        {"DimAligned", [] { return std::make_unique<DimCommand>("DimAligned", DimKind::Aligned); }},
        {"DimRadius", [] { return std::make_unique<DimRadiusCommand>(false); }},
        {"DimDiameter", [] { return std::make_unique<DimRadiusCommand>(true); }},
        {"DimAngle", [] { return std::make_unique<DimAngleCommand>(); }},
        {"CurveBooleanDeleteinputs", [] { return std::make_unique<CurveBooleanCommand>(true); }},
        {"Spiral", [] { return std::make_unique<HelixCommand>(HelixCommand::Kind::Spiral); }},
        {"ArraySrf", [] { return std::make_unique<ArraySrfCommand>(ArraySrfCommand::Kind::Grid); }},
        {"ArrayCrvOnSrf", [] { return std::make_unique<ArraySrfCommand>(ArraySrfCommand::Kind::Curve); }},
        {"Pipe", [] { return std::make_unique<PipeCommand>(); }},
        {"Hide", [] { return std::make_unique<VisibilityCommand>(VisibilityCommand::Kind::Hide); }},
        {"Show", [] { return std::make_unique<VisibilityCommand>(VisibilityCommand::Kind::Show); }},
        {"ShowSelected", [] { return std::make_unique<VisibilityCommand>(VisibilityCommand::Kind::ShowSelected); }},
        {"HideSwap", [] { return std::make_unique<VisibilityCommand>(VisibilityCommand::Kind::HideSwap); }},
        {"Isolate", [] { return std::make_unique<VisibilityCommand>(VisibilityCommand::Kind::Isolate); }},
        {"Unisolate", [] { return std::make_unique<VisibilityCommand>(VisibilityCommand::Kind::Unisolate); }},
        {"Lock", [] { return std::make_unique<VisibilityCommand>(VisibilityCommand::Kind::Lock); }},
        {"Unlock", [] { return std::make_unique<VisibilityCommand>(VisibilityCommand::Kind::Unlock); }},
        {"UnlockSelected", [] { return std::make_unique<VisibilityCommand>(VisibilityCommand::Kind::UnlockSelected); }},
        {"ZoomSelected", [] { return std::make_unique<ZoomSelectedCommand>(false); }},
        {"ZoomAllSelected", [] { return std::make_unique<ZoomSelectedCommand>(true); }},
        {"BooleanUnion", [] { return std::make_unique<BooleanCommand>(BooleanOp::Union); }},
        {"BooleanDifference", [] { return std::make_unique<BooleanCommand>(BooleanOp::Difference); }},
        {"BooleanIntersection", [] { return std::make_unique<BooleanCommand>(BooleanOp::Intersection); }},
        {"BooleanSplit", [] { return std::make_unique<BooleanSplitCommand>(); }},
        {"Boolean2Objects", [] { return std::make_unique<Boolean2ObjectsCommand>(); }},
        {"Sweep1", [] { return std::make_unique<Sweep1Command>(); }},
        {"PointsOff", [] { return std::make_unique<PointsOffCommand>(); }},
        {"SelU", [] { return std::make_unique<SelectPointLinesCommand>(true, false); }},
        {"SelV", [] { return std::make_unique<SelectPointLinesCommand>(false, true); }},
        {"SelUV", [] { return std::make_unique<SelectPointLinesCommand>(true, true); }},
        {"Undo", [] { return std::make_unique<UndoCommand>(); }},
        {"Redo", [] { return std::make_unique<RedoCommand>(); }},
        {"SelAll", [] { return std::make_unique<SelectionCommand>(SelectionCommand::Kind::All); }},
        {"SelNone", [] { return std::make_unique<SelectionCommand>(SelectionCommand::Kind::None); }},
        {"Invert", [] { return std::make_unique<SelectionCommand>(SelectionCommand::Kind::Invert); }},
        {"Cancel", [] { return std::make_unique<SelectionCommand>(SelectionCommand::Kind::Cancel); }},
        {"Delete", [] { return std::make_unique<DeleteCommand>(); }},
        {"Join", [] { return std::make_unique<JoinExplodeCommand>(JoinExplodeCommand::Kind::Join); }},
        {"JoinCopy", [] { return std::make_unique<JoinExplodeCommand>(JoinExplodeCommand::Kind::JoinCopy); }},
        {"Explode", [] { return std::make_unique<JoinExplodeCommand>(JoinExplodeCommand::Kind::Explode); }},
        {"ExplodeBlock", [] { return std::make_unique<ExplodeBlockCommand>(); }},  // card 58F
        {"Move", [] { return std::make_unique<MoveCommand>(false); }},
        {"Copy", [] { return std::make_unique<MoveCommand>(true); }},
        {"Rotate", [] { return std::make_unique<TransformCommand>(TransformCommand::Kind::Rotate); }},
        {"Rotate3D", [] { return std::make_unique<TransformCommand>(TransformCommand::Kind::Rotate3D); }},
        {"Scale", [] { return std::make_unique<TransformCommand>(TransformCommand::Kind::Scale); }},
        {"Scale2D", [] { return std::make_unique<TransformCommand>(TransformCommand::Kind::Scale2D); }},
        {"Mirror", [] { return std::make_unique<TransformCommand>(TransformCommand::Kind::Mirror); }},
        {"Scale1D", [] { return std::make_unique<TransformCommand>(TransformCommand::Kind::Scale1D); }},
        {"Shear", [] { return std::make_unique<TransformCommand>(TransformCommand::Kind::Shear); }},
        {"Orient", [] { return std::make_unique<OrientCommand>(2); }},
        {"Orient3Pt", [] { return std::make_unique<OrientCommand>(3); }},
        {"Bend", [] { return std::make_unique<DeformCommand>(DeformCommand::Kind::Bend); }},
        {"Twist", [] { return std::make_unique<DeformCommand>(DeformCommand::Kind::Twist); }},
        {"Taper", [] { return std::make_unique<DeformCommand>(DeformCommand::Kind::Taper); }},
        {"Stretch", [] { return std::make_unique<DeformCommand>(DeformCommand::Kind::Stretch); }},
        {"Flow", [] { return std::make_unique<FlowCommand>(); }},
        {"FlowAlongSrf", [] { return std::make_unique<FlowAlongSrfCommand>(); }},
    };
    return t;
}

bool sameName(const std::string& a, const char* b)
{
    std::string bb(b);
    return a.size() == bb.size() && std::equal(a.begin(), a.end(), bb.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

}  // namespace

PreviewPolyline arcGuide(const ON_3dPoint& center, const ON_3dVector& axis, const ON_3dVector& from, double radius,
                         double angle)
{
    ON_3dVector x = from, z = axis;
    z.Unitize();
    x -= (x * z) * z;
    PreviewPolyline out;
    if (!x.Unitize() || radius <= 0) return out;
    const ON_3dVector y = ON_CrossProduct(z, x);
    const int n = std::max(2, int(std::abs(angle) / (ON_PI / 48)) + 1);
    for (int i = 0; i <= n; ++i) {
        const double a = angle * i / n;
        out.push_back(center + radius * (std::cos(a) * x + std::sin(a) * y));
    }
    return out;
}

PreviewPolyline circleGuide(const ON_3dPoint& center, const ON_3dVector& axis, const ON_3dVector& from, double radius)
{
    return arcGuide(center, axis, from, radius, 2 * ON_PI);
}

std::string lengthText(const Document& doc, double length, int decimals)
{
    char buf[64];
    const char* unit = doc.units() == ON::LengthUnitSystem::Millimeters   ? " mm"
                       : doc.units() == ON::LengthUnitSystem::Centimeters ? " cm"
                       : doc.units() == ON::LengthUnitSystem::Meters      ? " m"
                       : doc.units() == ON::LengthUnitSystem::Inches      ? " in"
                                                                           : "";
    std::snprintf(buf, sizeof buf, "%.*f%s", decimals, length, unit);
    return buf;
}

std::unique_ptr<Command> createCommand(const std::string& typed)
{
    std::string name = typed;
    // Rhino-style prefixes: "_" (English name) and "-" (no dialog) do not change the command, except
    // where a command has its own no-dialog form listed with the dash (-Export: the file name is typed).
    while (!name.empty() && (name[0] == '_' || name[0] == '!')) name.erase(0, 1);
    for (const auto& e : table())
        if (e.name[0] == '-' && sameName(name, e.name)) return e.make();
    for (const auto& e : registered())
        if (e.name[0] == '-' && sameName(name, e.name)) return e.make();
    while (!name.empty() && (name[0] == '_' || name[0] == '-' || name[0] == '!')) name.erase(0, 1);
    for (const auto& e : table())
        if (sameName(name, e.name)) return e.make();
    for (const auto& e : registered())
        if (sameName(name, e.name)) return e.make();
    if (runtime().make) return runtime().make(name);  // card 71F
    return nullptr;
}

void setRuntimeCommands(std::function<std::unique_ptr<Command>(const std::string&)> make, std::function<std::vector<std::string>()> names)
{
    runtime().make = std::move(make);
    runtime().names = std::move(names);
}

bool isRuntimeCommand(const std::string& typed)
{
    std::string name = typed;
    while (!name.empty() && (name[0] == '_' || name[0] == '-' || name[0] == '!')) name.erase(0, 1);
    for (const auto& e : table())
        if (sameName(name, e.name)) return false;
    for (const auto& e : registered())
        if (sameName(name, e.name)) return false;
    if (!runtime().names) return false;
    for (const std::string& n : runtime().names())
        if (sameName(name, n.c_str())) return true;
    return false;
}

bool registerCommand(const char* name, std::function<std::unique_ptr<Command>()> make)
{
    for (const auto& e : table())
        if (sameName(name, e.name)) return false;
    for (const auto& e : registered())
        if (sameName(name, e.name)) return false;
    registered().push_back({name, std::move(make)});
    return true;
}

std::vector<std::string> implementedCommands()
{
    std::vector<std::string> out;
    for (const auto& e : table()) out.emplace_back(e.name);
    for (const auto& e : registered()) out.emplace_back(e.name);
    if (runtime().names)  // card 71F
        for (const std::string& n : runtime().names()) out.push_back(n);
    return out;
}

}  // namespace dn
