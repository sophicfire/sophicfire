// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card document_settings (docs/commands/document_settings.md): the file's settings as one value, changed as one undo step,
// and where each is kept in the 3dm.
#include "core/DocSettings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>

#include "core/Document.h"
#include "core/Units.h"

namespace dn {

namespace {
ON_wString wideOf(const char* s) { return ON_wString(s); }

double positiveOr(double v, double fallback) { return std::isfinite(v) && v > 0 ? v : fallback; }
}  // namespace

DocSettings Document::settings() const
{
    DocSettings s;
    s.units = m_units;
    s.absoluteTolerance = m_absTol;
    s.modelSpaceScaling = m_annotationScaling;
    s.linetypeScale = m_named.linetypeScale;
    s.notes = m_named.notes.text;
    s.notesOnOpen = m_named.notes.showOnOpen;
    s.extras = m_docExtras;
    return s;
}

void Document::putSettings(const DocSettings& s)
{
    m_units = s.units;
    m_absTol = s.absoluteTolerance;
    m_annotationScaling = s.modelSpaceScaling;
    m_named.linetypeScale = s.linetypeScale;
    m_named.notes.text = s.notes;
    m_named.notes.showOnOpen = s.notesOnOpen;
    m_docExtras = s.extras;
    notify();
}

void Document::changeSettings(const DocSettings& s)
{
    const DocSettings before = settings();
    if (before == s) return;
    if (m_recording && !m_replaying) {
        Change c{Change::Kind::Settings};
        c.settingsBefore = std::make_shared<const DocSettings>(before);
        c.settingsAfter = std::make_shared<const DocSettings>(s);
        m_current.changes.push_back(std::move(c));
    }
    putSettings(s);
}

int applyDocumentSettings(Document& doc, const DocSettings& s, bool scale)
{
    DocSettings to = s;
    const DocSettings was = doc.settings();
    const double f = scale && to.units != was.units ? ON::UnitScale(was.units, to.units) : 1.0;
    if (f != 1.0 && to.absoluteTolerance == was.absoluteTolerance) to.absoluteTolerance *= f;
    doc.beginUndo("DocumentProperties");
    doc.changeSettings(to);
    const int n = scaleAllObjects(doc, f);
    doc.endUndo();
    return n;
}

const char* distanceDisplayName(int mode)
{
    switch (mode) {
    case 1: return "Fractional";
    case 2: return "Feet & Inches";
    default: return "Decimal";
    }
}

const char* meshPrecisionName(MeshPrecision p)
{
    switch (p) {
    case MeshPrecision::Coarse: return "Coarse";
    case MeshPrecision::Custom: return "Custom";
    default: return "Smooth";
    }
}

std::string formatDistance(const DocExtras& e, double value)
{
    char buf[64];
    const int places = std::clamp(e.displayPrecision, 0, 8);
    if (e.distanceDisplay == 0 || !std::isfinite(value)) {
        std::snprintf(buf, sizeof buf, "%.*f", places, value);
        return buf;
    }
    // Fractional (and feet and inches, whose inches are fractional): the nearest 1/2^n.
    const bool feet = e.distanceDisplay == 2;
    const bool negative = value < 0;
    double v = std::fabs(value);
    std::string out = negative ? "-" : "";
    if (feet) {
        const long ft = long(std::floor(v / 12.0 + 1e-9));
        v -= 12.0 * double(ft);
        if (ft) out += std::to_string(ft) + "'-";
    }
    const long den = 1L << std::clamp(places, 0, 8);
    long num = std::lround(v * double(den));
    const long whole = num / den;
    num %= den;
    const long g = std::gcd(num, den);
    out += std::to_string(whole);
    if (num) out += " " + std::to_string(num / g) + "/" + std::to_string(den / g);
    if (feet) out += "\"";
    return out;
}

// ---- batch 20, render_leftovers card (docs/commands/render_leftovers.md)
FrameRect safeFrameRect(double viewWidth, double viewHeight, int width, int height)
{
    FrameRect r;
    if (viewWidth <= 0 || viewHeight <= 0 || width < 1 || height < 1) return r;
    const double aspect = double(width) / height;
    r.width = std::min(viewWidth, viewHeight * aspect);
    r.height = r.width / aspect;
    r.x = (viewWidth - r.width) / 2;
    r.y = (viewHeight - r.height) / 2;
    return r;
}

double parseAspect(const std::string& text)
{
    std::string t;
    for (char c : text)
        if (c != ' ') t.push_back(c == 'x' || c == 'X' || c == '/' ? ':' : c);
    const auto colon = t.find(':');
    char* end = nullptr;
    if (colon == std::string::npos) {
        const double v = std::strtod(t.c_str(), &end);
        return end && *end == 0 && std::isfinite(v) && v > 0.01 && v < 100 ? v : 0;
    }
    const std::string a = t.substr(0, colon), b = t.substr(colon + 1);
    const double w = std::strtod(a.c_str(), &end);
    if (a.empty() || *end) return 0;
    const double h = std::strtod(b.c_str(), &end);
    if (b.empty() || *end || !(w > 0) || !(h > 0)) return 0;
    const double v = w / h;
    return std::isfinite(v) && v > 0.01 && v < 100 ? v : 0;
}

ON_MeshParameters renderMeshParameters(const DisplayPrecision& p)
{
    if (p.style == MeshPrecision::Coarse) return ON_MeshParameters::FastRenderMesh;
    if (p.style == MeshPrecision::Smooth) return ON_MeshParameters::QualityRenderMesh;
    ON_MeshParameters custom = ON_MeshParameters::QualityRenderMesh;
    custom.SetRefineAngleDegrees(p.maxAngle);
    custom.SetTolerance(std::max(0.0, p.maxDeviation));
    custom.SetMaximumEdgeLength(std::max(0.0, p.maxEdge));
    custom.SetMinimumEdgeLength(std::max(0.0, p.minEdge));
    return custom;
}

DisplayPrecision precisionOfRenderMesh(const ON_MeshParameters& mp)
{
    DisplayPrecision p;
    if (ON_MeshParameters::CompareGeometrySettings(mp, ON_MeshParameters::FastRenderMesh) == 0) {
        p.style = MeshPrecision::Coarse;
    } else if (ON_MeshParameters::CompareGeometrySettings(mp, ON_MeshParameters::QualityRenderMesh) == 0) {
        p.style = MeshPrecision::Smooth;
    } else {
        p.style = MeshPrecision::Custom;
        p.maxAngle = mp.RefineAngleDegrees() > 0 ? mp.RefineAngleDegrees() : 10;
        p.maxDeviation = std::max(0.0, mp.Tolerance());
        p.maxEdge = std::max(0.0, mp.MaximumEdgeLength());
        p.minEdge = std::max(0.0, mp.MinimumEdgeLength());
    }
    return p;
}

void writeDocSettings(const Document& doc, ONX_Model& model)
{
    const DocExtras& e = doc.docExtras();
    ON_3dmUnitsAndTolerances& ut = model.m_settings.m_ModelUnitsAndTolerances;
    ut.m_angle_tolerance = std::clamp(e.angleTolerance, 1e-6, 180.0) * ON_PI / 180.0;
    ut.SetDistanceDisplayMode(e.distanceDisplay == 1   ? ON::OBSOLETE_DistanceDisplayMode::Fractional
                              : e.distanceDisplay == 2 ? ON::OBSOLETE_DistanceDisplayMode::FeetInches
                                                       : ON::OBSOLETE_DistanceDisplayMode::Decimal);
    ut.SetDistanceDisplayPrecision(std::clamp(e.displayPrecision, 0, 7));

    // Display mesh: Rhino's render mesh settings (Coarse as its fast mesh, Smooth as its quality mesh, Custom in the
    // custom slot), and DNURBS's own name for it.
    DisplayPrecision asCustom = e.mesh;
    asCustom.style = MeshPrecision::Custom;
    const ON_MeshParameters custom = renderMeshParameters(asCustom);
    model.m_settings.m_CustomRenderMeshSettings = custom;
    model.m_settings.m_RenderMeshSettings = e.mesh.style == MeshPrecision::Coarse   ? ON_MeshParameters::FastRenderMesh
                                            : e.mesh.style == MeshPrecision::Custom ? custom
                                                                                    : ON_MeshParameters::QualityRenderMesh;
    model.SetDocumentUserString(wideOf(kMeshPrecisionKey), wideOf(meshPrecisionName(e.mesh.style)));

    model.m_settings.m_AnnotationSettings.EnableLayoutSpaceAnnotationScaling(e.layoutSpaceScaling);
    model.m_settings.m_linetype_display_scale = positiveOr(doc.named().linetypeScale, 1.0);
    if (e.pageLinetypeScale != 1.0) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.17g", e.pageLinetypeScale);
        model.SetDocumentUserString(wideOf(kPageLinetypeScaleKey), wideOf(buf));
    }

    // Batch 20, render_leftovers card: the safe frame, and its size as the render size (only when it was ever set).
    if (e.safeFrame != SafeFrame{}) {
        ON_3dmRenderSettings& rs = model.m_settings.m_RenderSettings;
        rs.SafeFrame().SetEnabled(e.safeFrame.on);
        rs.SafeFrame().SetPerspectiveOnly(e.safeFrame.perspectiveOnly);
        rs.SafeFrame().SetLiveFrameOn(true);
        rs.m_bCustomImageSize = true;
        rs.m_image_width = e.safeFrame.width;
        rs.m_image_height = e.safeFrame.height;
    }

    if (e.location.set) {
        ON_EarthAnchorPoint& a = model.m_settings.m_earth_anchor_point;
        a.SetEarthLocation(ON::EarthCoordinateSystem::MeanSeaLevel, ON::LengthUnitSystem::Meters, e.location.latitude, e.location.longitude, e.location.elevation);
        const double r = e.location.north * ON_PI / 180.0;
        const ON_3dVector north(std::cos(r), std::sin(r), 0);
        a.SetModelLocation(e.location.modelPoint, north, ON_3dVector(north.y, -north.x, 0));
    }
}

void readDocSettings(Document& doc, const ONX_Model& model)
{
    DocExtras e;
    const ON_3dmUnitsAndTolerances& ut = model.m_settings.m_ModelUnitsAndTolerances;
    if (std::isfinite(ut.m_angle_tolerance) && ut.m_angle_tolerance > 0) e.angleTolerance = ut.m_angle_tolerance * 180.0 / ON_PI;
    switch (ut.DistanceDisplayMode()) {
    case ON::OBSOLETE_DistanceDisplayMode::Fractional: e.distanceDisplay = 1; break;
    case ON::OBSOLETE_DistanceDisplayMode::FeetInches: e.distanceDisplay = 2; break;
    default: e.distanceDisplay = 0; break;
    }
    e.displayPrecision = std::clamp(ut.DistanceDisplayPrecision(), 0, 7);

    // Display mesh: DNURBS's own name when the file has it. A file from elsewhere: its custom mesh when it uses one,
    // otherwise Smooth (Rhino's own default is its fast mesh, which DNURBS's mesher would show much coarser than Rhino).
    const ON_MeshParameters& c = model.m_settings.m_CustomRenderMeshSettings;
    e.mesh.maxAngle = c.RefineAngleDegrees() > 0 ? c.RefineAngleDegrees() : 10;
    e.mesh.maxDeviation = std::max(0.0, c.Tolerance());
    e.mesh.maxEdge = std::max(0.0, c.MaximumEdgeLength());
    e.mesh.minEdge = std::max(0.0, c.MinimumEdgeLength());
    ON_wString text;
    if (model.GetDocumentUserString(wideOf(kMeshPrecisionKey), text)) {
        if (text.EqualOrdinal(L"Coarse", true)) e.mesh.style = MeshPrecision::Coarse;
        else if (text.EqualOrdinal(L"Custom", true)) e.mesh.style = MeshPrecision::Custom;
        else e.mesh.style = MeshPrecision::Smooth;
    } else {
        e.mesh.style = model.m_settings.RenderMeshStyle(ON_MeshParameters::MESH_STYLE::render_mesh_quality) ==
                               ON_MeshParameters::MESH_STYLE::render_mesh_custom
                           ? MeshPrecision::Custom
                           : MeshPrecision::Smooth;
    }

    e.layoutSpaceScaling = model.m_settings.m_AnnotationSettings.IsLayoutSpaceAnnotationScalingEnabled();
    if (model.GetDocumentUserString(wideOf(kPageLinetypeScaleKey), text)) {
        const double v = std::atof(ON_String(text).Array());
        if (std::isfinite(v) && v > 0) e.pageLinetypeScale = v;
    }
    // The model's linetype scale: DNURBS's own key (read with the named items) wins; otherwise the file's.
    if (doc.named().linetypeScale == 1.0) doc.named().linetypeScale = positiveOr(model.m_settings.m_linetype_display_scale, 1.0);

    // Batch 20, render_leftovers card: the safe frame and the render size.
    {
        const ON_3dmRenderSettings& rs = model.m_settings.m_RenderSettings;
        e.safeFrame.on = rs.SafeFrame().Enabled();
        // openNURBS's own default is Perspective only: taken from a file only where its frame was set up (on, or a size).
        if (e.safeFrame.on || rs.m_bCustomImageSize) e.safeFrame.perspectiveOnly = rs.SafeFrame().PerspectiveOnly();
        if (rs.m_bCustomImageSize && rs.m_image_width > 0 && rs.m_image_height > 0 && rs.m_image_width <= 10000 &&
            rs.m_image_height <= 10000)
            e.safeFrame.width = rs.m_image_width, e.safeFrame.height = rs.m_image_height;
    }

    const ON_EarthAnchorPoint& a = model.m_settings.m_earth_anchor_point;
    if (a.EarthLocationIsSet()) {
        e.location.set = true;
        e.location.latitude = a.Latitude();
        e.location.longitude = a.Longitude();
        e.location.elevation = a.ElevationInMeters();
        const ON_3dVector n = a.ModelNorth();
        if (n.IsValid() && (n.x != 0 || n.y != 0)) e.location.north = std::atan2(n.y, n.x) * 180.0 / ON_PI;
        if (a.ModelPoint().IsValid()) e.location.modelPoint = a.ModelPoint();  // batch 19 (EarthAnchorPoint)
    }
    doc.setDocExtras(e);
}

}  // namespace dn
