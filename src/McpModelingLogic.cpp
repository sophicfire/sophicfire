// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cards 35L-0 / 35L-A (docs/commands/ai_modeling_logic.md): modeling logic for MCP clients (see McpModelingLogic.h).
#include "McpModelingLogic.h"

#include <algorithm>
#include <cmath>

#include <QBuffer>
#include <QImage>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>

#include "McpCameraPairs.h"     // card 39Z
#include "core/PartStructure.h"  // card 39L
#include "core/PausedDomains.h"  // card PAUSEAI
#include "core/ViewProportions.h"

namespace dnmcp::logic {

namespace {

QJsonObject textResult(const QString& text, bool error = false)
{
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}

QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }

QJsonObject numberList(int n, const QString& description)
{
    return {{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"minItems", n}, {"maxItems", n}, {"description", description}};
}

QJsonObject levelProp(const QString& description)
{
    return {{"type", "string"}, {"enum", QJsonArray{"relations", "masses", "details", "commands"}}, {"description", description}};
}

QString errorOf(const QJsonObject& r) { return r.value(QStringLiteral("error")).toString(QStringLiteral("refused")); }

dn::json::Value toCore(const QJsonObject& o)
{
    const auto v = dn::json::parse(QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString());
    return v ? *v : dn::json::Value::object();
}

QJsonValue fromCore(const dn::json::Value& v)
{
    const QJsonDocument d = QJsonDocument::fromJson(QByteArray::fromStdString("[" + dn::json::write(v) + "]"));
    return d.array().at(0);
}

bool isCurveKind(const QString& kind) { return kind.contains(QStringLiteral("Curve")) || kind == u"Line" || kind == u"Arc" || kind == u"Circle"; }

QString num(double v, int digits = 3) { return QString::number(v, 'f', digits); }

// ---- reference_image op=camera: a photo's camera from two vanishing points, put on a viewport.
QJsonObject cameraFromVanishing(const Ask& ask, const QJsonObject& a)
{
    const QJsonArray vp = a.value(QStringLiteral("vanishing")).toArray();
    const QJsonArray size = a.value(QStringLiteral("image_size")).toArray();
    bool pointsOk = (vp.size() == 2 || vp.size() == 3) && size.size() == 2;
    for (const auto& v : vp) pointsOk = pointsOk && v.toArray().size() == 2;
    const QJsonArray pp = a.value(QStringLiteral("principal")).toArray();
    if (a.contains(QStringLiteral("principal")) && pp.size() != 2) pointsOk = false;
    if (!pointsOk)
        return textResult(QStringLiteral("op=camera needs vanishing=[[x1, y1], [x2, y2]] (the two vanishing points of square horizontal "
                                         "directions, pixels from the image's top left), or a third [x3, y3] for the verticals (three-point "
                                         "perspective), and image_size=[width, height]; principal=[x, y] when the photo's centre is off "
                                         "its middle (cropped). Nothing was done."), true);
    auto pt = [](const QJsonArray& v) { return ON_2dPoint(v.at(0).toDouble(), v.at(1).toDouble()); };
    const QString view = a.value(QStringLiteral("view")).toString(QStringLiteral("Perspective"));
    const QJsonObject cam = ask({{"cmd", "view"}, {"name", view}, {"action", "camera"}});
    if (!cam.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(cam), true);
    const QJsonArray vsize = cam.value(QStringLiteral("size")).toArray();
    const bool three = vp.size() == 3, given = pp.size() == 2;
    const ON_2dPoint third = three ? pt(vp.at(2).toArray()) : ON_2dPoint::Origin;
    const ON_2dPoint principal = given ? pt(pp) : ON_2dPoint::Origin;
    // Card 36B: level (two-point perspective) is the default only with two points and no principal point given.
    const bool level = !three && !given && a.value(QStringLiteral("level")).toBool(true);
    const dn::VanishingCamera c =
        dn::cameraFromVanishingPoints(pt(vp.at(0).toArray()), pt(vp.at(1).toArray()), size.at(0).toDouble(), size.at(1).toDouble(), level,
                                      vsize.at(0).toDouble(), vsize.at(1).toDouble(), three ? &third : nullptr, given ? &principal : nullptr);
    if (!c.ok) return textResult(QStringLiteral("op=camera: %1. Nothing was done.").arg(QString::fromStdString(c.why)), true);
    QStringList lines;
    QString looking;
    if (level) looking = QStringLiteral("level (two-point perspective: verticals stay vertical)");
    else if (c.pitch >= 0) looking = QStringLiteral("looking down %1 deg").arg(num(c.pitch, 1));
    else looking = QStringLiteral("looking up %1 deg").arg(num(-c.pitch, 1));
    if (!level && std::abs(c.roll) >= 0.05) looking += QStringLiteral("; tilted %1 deg about the line of sight (roll)").arg(num(c.roll, 1));
    lines << QStringLiteral("camera from the vanishing points%1: lens %2 mm (in %3, %4 x %5 px, the photo fitted), focal %6 px of the photo")
                 .arg(three ? QStringLiteral(" (three-point perspective)") : QString(), num(c.lens, 1), view)
                 .arg(vsize.at(0).toInt())
                 .arg(vsize.at(1).toInt())
                 .arg(num(c.focal, 0))
          << QStringLiteral("looking %1 deg from the first direction toward the second; %2").arg(num(c.yaw, 1), looking)
          << QStringLiteral("horizon at %1 of the photo's height from the top (at its middle): the eye is level with what lies on that line")
                 .arg(num(c.horizon, 2));
    if (!level) {
        const double w = size.at(0).toDouble(), h = size.at(1).toDouble();
        const QString how = c.principalGiven       ? QStringLiteral("as given")
                            : c.principalEstimated ? QStringLiteral("where the three points' altitudes cross")
                                                   : QStringLiteral("taken as the image's middle");
        lines << QStringLiteral("principal point [%1, %2] px (%3): %4 px right and %5 px down of the middle")
                     .arg(num(c.principal.x, 0), num(c.principal.y, 0), how, num(c.principal.x - w / 2, 0), num(c.principal.y - h / 2, 0));
        if (c.offCentre > 0.05)
            lines << QStringLiteral("the viewport has no lens shift: its camera looks through the photo's middle, %1 deg off the principal ray "
                                    "(the overlay lines up at the middle, and toward the edges to within a small part of that)")
                         .arg(num(c.offCentre, 1));
        if (three)
            lines << QStringLiteral("check: the third point's direction is %1 deg off the vertical worked out from the first two%2")
                         .arg(num(c.verticalCheck, 2), c.verticalCheck > 2 ? QStringLiteral(" (the points disagree: read them again)") : QString());
    }
    if (!c.why.empty()) lines << QStringLiteral("note: %1").arg(QString::fromStdString(c.why));
    // The first direction in the model. Card 37D: a vanishing point is where a family of lines meets, and the lines run
    // either way along their axis: the photo gives the camera only up to turning it half round the model (the model's +x
    // running away from the camera to the first point, or -x). axis says which (default +x); the other is told too.
    auto axisVector = [](const QString& name) {
        if (name == u"-x") return ON_3dVector(-1, 0, 0);
        if (name == u"+y") return ON_3dVector(0, 1, 0);
        if (name == u"-y") return ON_3dVector(0, -1, 0);
        return ON_3dVector(1, 0, 0);
    };
    QString axis = a.value(QStringLiteral("axis")).toString(QStringLiteral("+x")).trimmed().toLower();
    if (axis == u"y") axis = QStringLiteral("+y");
    if (axis != u"-x" && axis != u"+y" && axis != u"-y") axis = QStringLiteral("+x");
    const QString twin = (axis.startsWith(QLatin1Char('-')) ? QStringLiteral("+") : QStringLiteral("-")) + axis.mid(1);
    const ON_3dVector dir = dn::vanishingViewDirection(c, axisVector(axis));
    const ON_3dVector other = dn::vanishingViewDirection(c, axisVector(twin));
    lines << QStringLiteral("direction in the model (the model's %1 running away from the camera to the first vanishing point): [%2, %3, %4]")
                 .arg(axis, num(dir.x), num(dir.y), num(dir.z))
          << QStringLiteral("the same photo from half round the model (%1 running away to the first point): [%2, %3, %4]. The vanishing "
                            "points cannot tell these two apart: if the view then shows the model from its far side (the corner nearest "
                            "the camera is not the photo's), give axis=\"%1\"")
                 .arg(twin, num(other.x), num(other.y), num(other.z));
    const QJsonArray target = a.value(QStringLiteral("target")).toArray();
    if (target.size() != 3) {
        lines << QStringLiteral("Not put on the view: give target=[x, y, z] (the point the photo looks at; with level, on the horizon) and "
                                "distance to set the camera.");
        return textResult(lines.join(QLatin1Char('\n')));
    }
    const ON_3dPoint t(target.at(0).toDouble(), target.at(1).toDouble(), target.at(2).toDouble());
    double dist = a.value(QStringLiteral("distance")).toDouble();
    if (!(dist > 0)) dist = cam.value(QStringLiteral("distance")).toDouble();
    if (!(dist > 0)) return textResult(lines.join(QLatin1Char('\n')) + QStringLiteral("\nerror: give distance (from the target to the eye)."), true);
    const ON_3dPoint eye = t - dist * dir;
    QJsonObject req{{"cmd", "view"}, {"name", view}, {"action", "camera"}, {"eye", QJsonArray{eye.x, eye.y, eye.z}},
                    {"target", QJsonArray{t.x, t.y, t.z}}, {"lens", c.lens}, {"twopoint", level}};
    if (!level) req["roll"] = c.roll;
    const QJsonObject set = ask(req);
    if (!set.value(QStringLiteral("ok")).toBool()) return textResult(lines.join(QLatin1Char('\n')) + QStringLiteral("\n") + errorOf(set), true);
    QString extra;
    if (level) extra = QStringLiteral(", two-point");
    else if (std::abs(c.roll) >= 0.05) extra = QStringLiteral(", roll %1").arg(num(c.roll, 1));
    lines << QStringLiteral("%1's camera set: eye [%2, %3, %4], target [%5, %6, %7], lens %8%9 (set_camera fine-tunes it; "
                            "reference_image op=overlay shows the photo over the model)")
                 .arg(view, num(eye.x, 1), num(eye.y, 1), num(eye.z, 1), num(t.x, 1), num(t.y, 1), num(t.z, 1), num(c.lens, 1), extra);
    return textResult(lines.join(QLatin1Char('\n')));
}

// ---- Card 37D: reference_image op=camera for a round object (no vanishing points): the tilt from a horizontal circle's
// ellipse; the direction round the object (azimuth) and the lens are the view's unless given.
QJsonObject cameraFromEllipse(const Ask& ask, const QJsonObject& a)
{
    const QJsonArray e = a.value(QStringLiteral("ellipse")).toArray();
    const auto tilt = e.size() == 2 ? dn::tiltFromEllipse(e.at(0).toDouble(), e.at(1).toDouble()) : std::nullopt;
    if (!tilt)
        return textResult(QStringLiteral("op=camera with ellipse=[major, minor]: the two axes, in pixels, of the ellipse a horizontal circle "
                                         "(a rim, a base, a wheel's edge) makes in the image. Nothing was done."), true);
    const QString view = a.value(QStringLiteral("view")).toString(QStringLiteral("Perspective"));
    const QJsonObject cam = ask({{"cmd", "view"}, {"name", view}, {"action", "camera"}});
    if (!cam.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(cam), true);
    const double major = std::max(e.at(0).toDouble(), e.at(1).toDouble()), minor = std::min(e.at(0).toDouble(), e.at(1).toDouble());
    const double pitch = std::min(*tilt, 89.5) * M_PI / 180;
    double azimuth = 0;
    const QJsonArray nowDir = cam.value(QStringLiteral("direction")).toArray();
    if (a.value(QStringLiteral("azimuth")).isDouble()) azimuth = a.value(QStringLiteral("azimuth")).toDouble() * M_PI / 180;
    else if (nowDir.size() == 3 && std::hypot(nowDir.at(0).toDouble(), nowDir.at(1).toDouble()) > 1e-9)
        azimuth = std::atan2(nowDir.at(1).toDouble(), nowDir.at(0).toDouble());
    else azimuth = std::atan2(1.6, -1.0);  // DNURBS's own Perspective: from the front right
    const ON_3dVector dir(std::cos(pitch) * std::cos(azimuth), std::cos(pitch) * std::sin(azimuth), -std::sin(pitch));
    QStringList lines;
    lines << QStringLiteral("camera from the ellipse: minor/major %1 (%2 / %3 px): looking down %4 deg at that circle (asin of the ratio)")
                 .arg(num(minor / major), num(minor, 1), num(major, 1), num(*tilt, 1))
          << QStringLiteral("the angle is the one to that circle: a circle above the eye's aim looks flatter, one below rounder. Use the "
                            "ellipse at the height the camera aims at, or two (a base and a rim) and the angle between theirs.")
          << QStringLiteral("direction in the model (azimuth %1 deg from +x toward +y, %2): [%3, %4, %5]")
                 .arg(num(azimuth * 180 / M_PI, 1), a.value(QStringLiteral("azimuth")).isDouble() ? QStringLiteral("as given") : QStringLiteral("the view's"),
                      num(dir.x), num(dir.y), num(dir.z))
          << QStringLiteral("a round object gives no lens: lens= (default the view's, %1 mm) and distance set the scale; compare with "
                            "view_proportions image= after").arg(num(cam.value(QStringLiteral("lens")).toDouble(50), 1));
    const QJsonArray target = a.value(QStringLiteral("target")).toArray();
    if (target.size() != 3) {
        lines << QStringLiteral("Not put on the view: give target=[x, y, z] (the point the image looks at) and distance to set the camera.");
        return textResult(lines.join(QLatin1Char('\n')));
    }
    const ON_3dPoint t(target.at(0).toDouble(), target.at(1).toDouble(), target.at(2).toDouble());
    double dist = a.value(QStringLiteral("distance")).toDouble();
    if (!(dist > 0)) dist = cam.value(QStringLiteral("distance")).toDouble();
    if (!(dist > 0)) return textResult(lines.join(QLatin1Char('\n')) + QStringLiteral("\nerror: give distance (from the target to the eye)."), true);
    const ON_3dPoint eye = t - dist * dir;
    QJsonObject req{{"cmd", "view"}, {"name", view}, {"action", "camera"}, {"eye", QJsonArray{eye.x, eye.y, eye.z}}, {"target", QJsonArray{t.x, t.y, t.z}}};
    if (a.value(QStringLiteral("lens")).isDouble()) req["lens"] = a.value(QStringLiteral("lens"));
    const QJsonObject set = ask(req);
    if (!set.value(QStringLiteral("ok")).toBool()) return textResult(lines.join(QLatin1Char('\n')) + QStringLiteral("\n") + errorOf(set), true);
    lines << QStringLiteral("%1's camera set: eye [%2, %3, %4], target [%5, %6, %7], lens %8 (reference_image op=overlay shows the image over the model)")
                 .arg(view, num(eye.x, 1), num(eye.y, 1), num(eye.z, 1), num(t.x, 1), num(t.y, 1), num(t.z, 1),
                      num(set.value(QStringLiteral("lens")).toDouble(), 1));
    return textResult(lines.join(QLatin1Char('\n')));
}

QJsonObject imageResult(const QString& base64, int maxWidth, const QString& caption)
{
    QImage img;
    img.loadFromData(QByteArray::fromBase64(base64.toLatin1()), "PNG");
    if (img.isNull()) return textResult(QStringLiteral("No picture came back."), true);
    if (maxWidth > 0 && img.width() > maxWidth) img = img.scaledToWidth(maxWidth, Qt::SmoothTransformation);
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    QJsonArray content;
    if (!caption.isEmpty()) content.append(QJsonObject{{"type", "text"}, {"text", caption}});
    content.append(QJsonObject{{"type", "image"}, {"data", QString::fromLatin1(png.toBase64())}, {"mimeType", "image/png"}});
    return {{"content", content}};
}

}  // namespace

const char* const kInstructions =
    "\n\nModeling logic (from a reference image or a brief): for anything non-trivial, read get_guide logic first and plan by "
    "levels before any command. First say what the thing is (its kind, or the few kinds it combines) and take that kind's "
    "generic structure: its parts, how they join, its symmetry and usual sizes. These hold by default; the image adjusts "
    "proportions and shape, and overrides the generic structure (an asymmetry, a part missing) only with clear evidence, "
    "written as the basis. A part the camera does not see follows the generic structure: hidden is not absent. Then choose "
    "the strategy for the whole, with its reason and 3-6 big steps: base surface + detail layer (the default for curved "
    "buildings, and for vehicles, products and organic bodies, whose base mesh is planned first as a table of sections "
    "(stations along the length, the same number of points each, a half mirrored) and made in one go with SectionCage, then "
    "FitBase and FormHandle: one lean continuous SubD base with the big form, proportions and "
    "a few through-running feature loops, checked with check base_surface; then the details in their own layer conformed "
    "onto it with ConformTo, so they follow it: get_guide topic=base_surface), SubD box modeling (one base surface or mass, limbs "
    "extruded from chosen faces, bridged or merged: one-piece organic or cast forms), NURBS parts joined (machined or "
    "assembled parts), pipes along a skeleton (frames, wire, tubes), solid cutting (blocks with holes, pockets, chamfers), "
    "revolve / extrude profiles (turned or prismatic parts). When the user gave a strategy (in chat, a sketch, or a markup "
    "note: get_markup), take it as given (source user) and only fill in the numbers. This is plan's structure level "
    "({level: structure, kind, symmetry, strategy: {approach, why, steps, source}, parts, relations}); plan shows the "
    "strategy first, and a run by levels needs the structure level. Then: "
    "relations (proportions measured on the image, axes and symmetry, how the big parts touch or "
    "sink into each other, which parts are the same part seen at another angle), masses (each block's forming method and why: "
    "revolve, extrude, loft, sweep, network, SubD, solid cutting), details (openings, grooves, panels, then fillets, large "
    "first), and only then commands. plan takes steps=[{level, name, what, inputs, params (\xE2\x98\x85 often changed), why, "
    "depends, calls}]: dry_run answers the layered table; until_level=masses runs up to that level, then check it against the "
    "image (reference_image puts the image in a view or over a screenshot, set_camera matches the view, view_proportions "
    "measures the model's proportions as the view shows them and compares them with yours) before from_level=details. "
    "With a generated mesh of it (image-to-3D, card 39Y) take the fast path first: reference_mesh op=import orient=true "
    "and the one size you know (level=450 a seat height, or height=), then a draft from the mesh (QuadRemesh Symmetry=X: "
    "an editable SubD of a one-piece form; or mesh_skeleton for frames, legs and bars: centre lines and section sizes, "
    "create=true makes the curves), check deviation against it, and the photo last, to judge what the generator got wrong. "
    "With a mesh in hand do not solve the camera from the photo first, and do not parse the mesh in run_code. "
    "Sophicfire does not read the image: you do.";

QJsonArray extendPlanTool(QJsonArray tools)
{
    for (qsizetype i = 0; i < tools.size(); ++i) {
        QJsonObject t = tools.at(i).toObject();
        if (t.value(QStringLiteral("name")).toString() != u"plan") continue;
        QJsonObject schema = t.value(QStringLiteral("inputSchema")).toObject();
        QJsonObject props = schema.value(QStringLiteral("properties")).toObject();
        QJsonObject stepProps{
            {"level", levelProp(QStringLiteral("relations, masses, details or commands (left out: the step before's)."))},
            {"name", prop("string", QStringLiteral("Its product's semantic name ('cup body', 'handle'): the product is named so, and \"$cup body\" in a later call is its id."))},
            {"what", prop("string", QStringLiteral("What it does, by its forming method ('revolve the profile', 'sweep along the rail')."))},
            {"inputs", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
                                   {"description", QStringLiteral("What it works on, as semantic selectors ('the cup's top edge', 'handle rail'), not indices.")}}},
            {"params", QJsonObject{{"type", "object"}, {"description", QStringLiteral("Its parameters; a name marked \xE2\x98\x85 ('\xE2\x98\x85height': 90) is one changed often later.")}}},
            {"why", prop("string", QStringLiteral("Why this method, here: what it keeps easy to change."))},
            {"depends", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
                                    {"description", QStringLiteral("The steps (names or numbers) it rests on (the handle on the body).")}}},
            {"ratios", QJsonObject{{"type", "object"}, {"description", QStringLiteral("Ratios measured on the image, as view_proportions compare takes them ({\"whole.w/whole.h\": 0.6}).")}}},
            {"unsure", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
                                   {"description", QStringLiteral("What the image does not show for sure, as options or questions.")}}},
            {"calls", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}},
                                  {"description", QStringLiteral("Its calls, written as plan's calls are (none for a step that only says how things are).")}}}};
        props["steps"] = QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}, {"properties", stepProps}}},
                                     {"description", QStringLiteral("Instead of calls: the plan as steps by level (cards 35L-0 / 35L-A), each with its calls. "
                                                                    "Refer to what a step made as \"$<its name>\" (safest; inside the step itself it is what the step has made so far); \"$N\" counts the calls of all steps in order.")}};
        props["until_level"] = levelProp(QStringLiteral("Run only the steps up to this level (then check them against the image)."));
        props["from_level"] = levelProp(QStringLiteral("Run only the steps from this level on (the earlier levels are in the model: their products are found by name)."));
        // Card 39J1: what one image cannot show, written down; a guess tried against the image without keeping it.
        props["assumptions"] = QJsonObject{
            {"type", "array"},
            {"items", QJsonObject{{"type", "object"},
                                  {"properties", QJsonObject{{"what", prop("string", QStringLiteral("What the image cannot show: \"inside\", \"depth\", \"underside\", \"wall height\"."))},
                                                             {"value", QJsonObject{{"description", QStringLiteral("What was taken: \"solid\", \"capped\", 120 ...")}}},
                                                             {"basis", prop("string", QStringLiteral("Why: the evidence seen, or \"no evidence: the conservative choice\"."))},
                                                             {"drop", prop("boolean", QStringLiteral("Takes out an earlier assumption of this what."))}}}}},
            {"description", QStringLiteral("Card 39J1: what this plan takes for what one image cannot show, each {what, value, basis}: said in the answer and, "
                                           "with mode=run, kept with the model (get_scene lists them), so a later change knows what was guessed.")}};
        props["overlay"] = QJsonObject{{"type", QJsonArray{"object", "boolean"}},
                                       {"description", QStringLiteral("Card 39J1, with a preview (mode=dry_run) only: reference_image op=overlay's arguments ({\"path\": "
                                                                      "\"<image>\", \"view\": \"Perspective\", \"camera\": {...}}; true: the view's placed image): "
                                                                      "the previewed model is drawn over the image with its overlap (intersection over union) and "
                                                                      "where they differ, then everything is taken back. Try a guess this way, not by building and undoing.")}};
        props["dry_run"] = prop("boolean", QStringLiteral("true: the same as mode=dry_run (a preview: nothing is kept)."));
        // A call may carry a step's fields too (the product's name as "product").
        QJsonObject calls = props.value(QStringLiteral("calls")).toObject();
        QJsonObject item = calls.value(QStringLiteral("items")).toObject();
        QJsonObject itemProps = item.value(QStringLiteral("properties")).toObject();
        for (const char* k : {"level", "what", "why", "params", "depends", "inputs", "ratios", "unsure"}) itemProps[QLatin1String(k)] = stepProps.value(QLatin1String(k));
        itemProps["product"] = prop("string", QStringLiteral("Starts a step making this product (as a step's name)."));
        item["properties"] = itemProps;
        calls["items"] = item;
        props["calls"] = calls;
        schema["properties"] = props;
        schema.remove(QStringLiteral("required"));  // calls or steps
        t["inputSchema"] = schema;
        t["description"] = t.value(QStringLiteral("description")).toString() +
                           QStringLiteral(" Steps by level (cards 35L-0 / 35L-A): steps=[{level: relations | masses | details | commands, "
                                          "name, what, inputs, params (\xE2\x98\x85 often changed), why, depends, ratios, unsure, calls}] "
                                          "instead of calls (or a call carrying level, product, why ...): the answer starts with the "
                                          "layered table; each step's product is named after the step; until_level stops after a level "
                                          "to check it against the image, from_level goes on. Keep all four levels: a step with nothing to do "
                                          "says so ({\"level\": \"details\", \"what\": \"none\"}). "
                                          "References (card 37D): \"$name\" is the object of that name (a step's product, or one name_object "
                                          "named): the safest way. \"$N\" is call N's first new object; a command that waits for input and "
                                          "makes its object on a later call (InterpCrv on its Enter, Pipe after its radius) gives it to \"$N\" of "
                                          "the call that started it too. A call's own arguments stay its own (name_object's name, nodes' params). "
                                          "Card 39B2: inside a step, \"$<its own name>\" is what the step has made so far (card 39G3: its first new "
                                          "object that is not a curve, else its first curve: the body, not a cutter made after it; the answer says "
                                          "which when there are several), so later calls of the same step can use it; the "
                                          "name lands on the product when the step ends: only on objects the step made (a step that only changed "
                                          "objects names none), and not on those of a call answered 'option ... was not used' when the step made "
                                          "anything else; such a call is a warning at the head of the answer. A call that deletes what an earlier call made and makes "
                                          "new objects in its place (ExtrudeCrv DeleteInput=Yes, a Boolean) moves that call's \"$N\" to the new "
                                          "object, and the answer says so. The params recorded for a step are the plan's as it ran: a value "
                                          "changed later on the object (a command, set_history_value) is not written back; to keep the record "
                                          "true, undo the run and plan again with the new value. "
                                          "intent runs inside a plan, as part of its one undo step (no dry_run there: the plan's mode says). "
                                          "A command left waiting when the next call is not send_input (or select, or a reading tool) stops the "
                                          "plan there, and the answer says which. "
                                          "Card 39J1: assumptions=[{what, value, basis}] writes down what one image cannot show (the inside, the "
                                          "depth, the underside) and what was taken: in the answer, and kept with the model by a run (get_scene). "
                                          "mode=dry_run (or dry_run=true) with overlay={path, view, camera} draws the previewed model over the "
                                          "reference image with its overlap and where they differ, then takes everything back: try a guess so.");
        tools[i] = t;
    }
    // Card 37D: set_camera and screenshot frame the model first, as ZoomExtents does (all, or given ids).
    const QJsonObject fit{{"type", QJsonArray{"boolean", "array"}}, {"items", QJsonObject{{"type", "integer"}}},
                          {"description", QStringLiteral("Frame the model first, as ZoomExtents: true every shown object, or a list of ids; "
                                                         "the view's direction and lens kept (card 37D).")}};
    for (qsizetype i = 0; i < tools.size(); ++i) {
        QJsonObject t = tools.at(i).toObject();
        const QString n = t.value(QStringLiteral("name")).toString();
        if (n != u"set_camera" && n != u"screenshot") continue;
        QJsonObject schema = t.value(QStringLiteral("inputSchema")).toObject();
        QJsonObject props = schema.value(QStringLiteral("properties")).toObject();
        props["fit"] = fit;
        // Card 48D (docs/commands/proportions.md section 10): framed so a thing lands on a root rectangle's eye
        props["compose"] = QJsonObject{
            {"type", "object"},
            {"properties",
             QJsonObject{{"object", prop("integer", QStringLiteral("The object to place (its box's middle)."))},
                         {"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("Several objects: their box's middle.")}}},
                         {"point", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("A world point to place instead [x, y, z].")}}},
                         {"at", prop("string", QStringLiteral("Where it lands: a named point of the armature (eye_UR default, eye_LL, centre, wc2a, x_LL_UR__recip_LR, "
                                                                "square_R.centre ...) or \"u,v\" fractions of the frame from its lower left."))},
                         {"root", prop("string", QStringLiteral("The frame's root rectangle (phi default, rootphi, root2 ... root9, 3:2, 5:4, 4:3, square, a ratio), "
                                                                  "fitted centred in the view; \"auto\": the view itself."))},
                         {"armature", prop("string", QStringLiteral("Whose named points at= reads (whirling default; basic, rebated, mad ...)."))},
                         {"eye", prop("string", QStringLiteral("Whirling: the eye the squares turn round (UR default)."))},
                         {"fill", prop("number", QStringLiteral("Size it first: the objects' height this share of the frame's height (0.3); left out: the distance kept."))},
                         {"crop", prop("boolean", QStringLiteral("screenshot: the picture cut to the root rectangle (default true)."))}}},
            {"description", QStringLiteral("Card 48D: frame the view so an object (or a point) lands on a root rectangle's eye or another named point of an "
                                           "armature, the direction and lens kept; the answer says where it landed (compose.landed against compose.pixel, "
                                           "compose.frame the root rectangle in the view's pixels).")}};
        if (n == u"screenshot")  // card 37E
            props["display"] = prop("string", QStringLiteral("Shoot one viewport in this display mode (shaded, wireframe, ghosted, xray, rendered ...; "
                                                             "the view keeps its own). Left out: a Perspective view set to Wireframe is "
                                                             "shot Shaded and the answer says so; \"as_is\": as the view is. rendered: the "
                                                             "objects' own colours, glass and water that have a material see-through."));
        // Card 59G: the side to look from in one word (scoring 59E-2's clients guessed camera="SW", direction=[...]).
        props["from"] = prop("string", QStringLiteral("Perspective: look from this side, about 30 degrees down, and frame the model: a compass word (SW, SE, NE, "
                                                      "NW, S, N, E, W), an elevation straight on (Front from -y, Back, Right, Left; card 62F) or \"top\" "
                                                      "(card 59G). One call for a view from a corner."));
        schema["properties"] = props;
        t["inputSchema"] = schema;
        t["description"] = t.value(QStringLiteral("description")).toString() +
                           (n == u"screenshot" ? QStringLiteral(" width= / height= draw one viewport again at that size (up to 4096), for details the window's own size does not show. "
                                                                "fit=true frames the model first (Modeling permission then); a view that shows nothing of the model is framed "
                                                                "and shot again, said in the answer (card 59G). from=\"SW\" looks from the south-west, framed. "
                                                                "A Perspective view in Wireframe is shot Shaded unless display= says otherwise. "
                                                                "compose={object, at: \"eye_UR\", root: \"phi\"} frames it on a root rectangle's eye and cuts the picture to that rectangle (card 48D).")
                                               : QStringLiteral(" fit=true (or a list of ids) frames them as ZoomExtents, keeping the direction and lens. "
                                                                "from=\"SW\" (a compass word, or \"top\") looks from that side about 30 degrees down and frames the model. "
                                                                "compose={object, at: \"eye_UR\", root: \"phi\", fill} puts an object on a root rectangle's eye (card 48D)."));
        tools[i] = t;
    }
    return tools;
}

QJsonArray tools()
{
    const QJsonObject view = prop("string", QStringLiteral("A viewport's name: Perspective, Top, Front, Right (or another shown); left out: the active one."));
    const QJsonObject point = numberList(3, QStringLiteral("A point in the model: x, y, z."));
    QJsonArray list;
    list.append(QJsonObject{
        {"name", "view_proportions"},
        {"description",
         QStringLiteral("The model's proportions as a viewport shows it, to compare with ratios measured on a reference image (cards "
                        "35L-0 / 35L-A): each part's outline in the view (its silhouette, from its display mesh), its box, width and "
                        "height as fractions of the whole's height, w/h, where it sits in the whole, its share of the whole's "
                        "silhouette; the gaps between parts as the view shows them; how symmetric the whole is about its vertical "
                        "middle. Parts: objects of one name are one part (name_object names them), others '#id'. compare={\"whole.w/"
                        "whole.h\": 0.6, \"ball.h/body.h\": 0.26, \"gap(ball,body)/whole.h\": 0} checks your ratios (A/B of a part's w, h, "
                        "cx, cy, left, right, top, bottom, area, or gap(a,b); 'symmetry'), each within tol. Match the view to the image "
                        "first (set_camera; Front / Right for elevations). image={\"whole\": [[x1, y1], [x2, y2]], \"shade\": [...]} "
                        "measures the reference image itself from the parts' boxes you read on it (pixels) and compares its ratios "
                        "with the model's, no arithmetic by hand (card 37D); the boxes' ratios need no image size (the image is taken as "
                        "fitted into the view, as a screen-fixed background image is). sections=[20000, 40000] (card 39B1) compares the "
                        "image's silhouette width with the model's at those heights (axis=x, y or [dx, dy, dz] for other directions), in "
                        "model units: 'at z=40000: image 2600 wide, model 2100: the model is 500 narrower (-19%); left edge 260 inside, "
                        "right edge 240 inside', and the model's own cut there (across x deep); the image is path= or the view's placed "
                        "one, read where it differs from its plain background inside image.whole's box (or the model's box grown by a "
                        "quarter), or give each section's edges yourself ({\"at\": 40000, \"image\": [x1, x2]}). In depth too (card "
                        "39F): at a height where the image shows the section's own outline (a top or bottom face, a rim), "
                        "{\"at\": 60000, \"ellipse\": \"auto\"} (or depth=true for all) fits the ellipse of the silhouette's upper "
                        "outline there (lower when the camera looks up; or {\"ellipse\": {\"points\": [...]}} / {\"box\", \"side\"}) "
                        "and answers 'the image's section at z=60000: 9000 across x 6900 deep (flat); the model's 9000 x 9000: the "
                        "model is 2100 deeper'. outline=true (card 39G1) gives one number for how well the model's silhouette matches the "
                        "image's from the same camera (2D outlines, intersection over union) and where they differ most: compare guesses "
                        "by it, and (card 39H1) lists where they differ, up to 5 pieces, the largest first: only on the image "
                        "(the model is short there) or only in the model, each with its box on the image, its size and how far "
                        "it reaches in model units, and the model part nearest it and on which side ('left wing (#3) is about 12 "
                        "short on its -x side'): fix those parts one by one. With an empty scene, sections= reads the image alone "
                        "(as reference_image op=widths). image= is the parts' boxes; the image file is path=. Card 39J1: sections "
                        "read from an image say plainly that the depth (along the line of sight) is not in it, with the clues there "
                        "are (the camera's target, symmetry, a slanted top face). Read Only.")},
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties",
                      QJsonObject{{"view", view},
                                  {"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}},
                                                      {"description", QStringLiteral("Only these objects, each a part (by its name when it has one).")}}},
                                  {"names", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
                                                        {"description", QStringLiteral("Only these parts: the objects of each name (whole name, any case).")}}},
                                  {"parts", QJsonObject{{"type", "object"},
                                                        {"description", QStringLiteral("Parts of your own: {\"body\": [3], \"balls\": [4, 5, 6]}.")}}},
                                  {"curves", prop("boolean", QStringLiteral("Curves count too (left out: only objects with faces)."))},
                                  {"compare", QJsonObject{{"type", QJsonArray{"object", "array"}},
                                                          {"description", QStringLiteral("Ratios you measured on the image: {\"whole.w/whole.h\": 0.6, ...}; with image=, "
                                                                                         "a list of expressions (or a value \"image\") takes them from the image.")}}},
                                  {"image", QJsonObject{{"type", QJsonArray{"object", "string"}},
                                                        {"description", QStringLiteral("Not the image file (that is path=). Card 37D: the parts' boxes on the reference image, pixels from its top left: "
                                                                                       "{\"whole\": [[x1, y1], [x2, y2]], \"shade\": [[x1, y1], [x2, y2]]} (two opposite "
                                                                                       "corners, or more points round the part); labels as the model's parts (their names). "
                                                                                       "Its ratios are worked out and compared with the model's: whole.w/whole.h and each "
                                                                                       "shared part's w, h, cx, cy (or the ones compare lists). A file path given here is read as path= (and said so).")}}},
                                  {"tol", prop("number", QStringLiteral("How far a ratio may be off, a fraction (default 0.05: 5%)."))},
                                  // Card 39B1
                                  {"sections", QJsonObject{{"type", "array"},
                                                           {"description", QStringLiteral("Card 39B1: heights (values along axis, default z) where the image's silhouette "
                                                                                          "width is compared with the model's, in model units: [20000, 40000], or "
                                                                                          "{\"at\": 40000, \"image\": [x1, x2]} with the image's edges on that row given "
                                                                                          "by you (pixels; or [[x1, y1], [x2, y2]]). Needs the view's camera to be the "
                                                                                          "image's.")}}},
                                  {"axis", QJsonObject{{"type", QJsonArray{"string", "array"}},
                                                       {"description", QStringLiteral("sections: the direction they are across: z (default), x, y or [dx, dy, dz]; "
                                                                                      "the widths are measured across the view, square to it.")}}},
                                  {"depth", prop("boolean", QStringLiteral("sections (card 39F): each section's depth too, from the ellipse of the image's outline at that height (as {\"ellipse\": \"auto\"})."))},
                                  // Card 39H1: sections on an empty scene read the image alone (as reference_image op=widths)
                                  {"known", QJsonObject{{"type", "object"},
                                                        {"description", QStringLiteral("sections on an empty scene (card 39H1): the image's scale, {\"height\": H} (the object's extent along the axis) "
                                                                                       "or {\"points\": [[x1, y1], [x2, y2]], \"length\": L}; the sections are then heights from its bottom in model units.")}}},
                                  {"units_per_px", prop("number", QStringLiteral("sections on an empty scene (card 39H1): the model length of one image pixel."))},
                                  {"path", prop("string", QStringLiteral("The reference image file (absolute path) that sections and outline read (default: the view's "
                                                                         "placed one, reference_image op=place). Not image=, which is the parts' boxes on it. "
                                                                         "Card 39J1: given without sections= or outline=, it is compared as outline=true (said so); "
                                                                         "on an empty scene without sections= it is an error naming sections= / reference_image op=widths."))},
                                  {"outline", prop("boolean", QStringLiteral("Card 39G1: how well the model's silhouette matches the image's, as 2D outlines under "
                                                                             "the view's camera (match it to the image first): overlap (intersection over union, 1 the "
                                                                             "same), the share each covers alone, and where the largest deviation is (pixels, about how "
                                                                             "much in model units, near which point of the model). Needs path= or a placed image."))},
                                  {"image_size", numberList(2, QStringLiteral("Not needed: boxes give ratios, and sections and reference_image op=measure read "
                                                                              "the size from the image file. Only for op=measure without a file."))}}}}}});
    list.append(QJsonObject{
        {"name", "reference_image"},
        {"description",
         QStringLiteral("A reference image (a photo, a rendering, a sketch: a file on this computer) and a viewport (cards 35L-0 / "
                        "35L-A). op=place puts it in the view as its background bitmap: mode=screen fixed to the screen and fitted "
                        "(a Perspective view: then match the camera to it), mode=plane on the view's construction plane at origin, "
                        "width model units wide (Front, Right, Top: trace and measure over it); opacity 0..1 fades it, gray. "
                        "op=remove takes it off. op=overlay answers a picture of the view and the image together: style=lines "
                        "(default, card 39B1) the image in its own colours on white at opacity (0..1, default 0.5: 1 the image "
                        "fully, 0 not at all) with the model's outlines and edges on top in magenta (colour=#rrggbb), so model and "
                        "image never look alike; style=blend the view's screenshot with the image over it at opacity (1: only the "
                        "image); side=side_by_side (or mode=side_by_side) puts them next to each other instead; region=[x1, y1, x2, "
                        "y2] (pixels of the image) shows only that part, drawn up to 4 times larger (a moulding's profile, a "
                        "joint); seams=true (default, card 39G2) also draws where faces join smoothly (a fillet's or a blend's "
                        "edges, thinner, in seam_colour, default #0a7de0) to compare radii line by line; the image given by path, "
                        "else the view's own. op=measure (card 39B1) turns pixels of the image "
                        "into model lengths: points=[[x1, y1], [x2, y2]] or segments=[{label, points, plane | at}], by the view's "
                        "camera (it must be the image's) onto plane=\"z=0\" (\"z=<h>\", \"x=..\", \"y=..\") or at=[x, y, z] "
                        "(the part's depth, facing the camera; default the view's target: it gives the length across the view, so "
                        "a thickness or a height seen at a slant comes out short; along=\"z\" (x, y, [dx, dy, dz]) measures it along "
                        "that direction instead, card 39G2), or by known={\"points\": [...], "
                        "\"length\": L} (units per pixel; with the camera too: how far its scale is off); silhouette=true gives the "
                        "box round what differs from the image's plain background (box= limits it) and its size in the model. "
                        "op=guess (card 39B1) estimates sizes the image hides from common proportions, each marked GUESS with its "
                        "usual range, or worked out from known={...} sizes you read (then not a guess): sizes=[\"wall_height\", "
                        "\"roof_pitch\", \"overhang\", \"depth\", ...]. op=ellipse (card 39F) reads depth: a circle or an "
                        "elliptical section seen in perspective is an ellipse on the image; it is fitted to points=[[x, y], ...] "
                        "(5 or more on its outline) or to the outline of what differs from the plain background inside box= "
                        "(side=top / bottom / left / right: only that side's outline, a silhouette's straight sides dropped), and "
                        "carried by the view's camera into space under one assumption: plane=\"z=<h>\" (it lies there), "
                        "normal=\"x\" | \"y\" | \"z\" (its plane is square to that axis) with touches=\"z=0\" (its lowest point "
                        "there: a wheel on the ground), radius=R or at=[x, y, z] for its depth, or circle=true (a true circle: "
                        "its normal worked out, two candidates in general); answers its centre, half axes (b/a: round or flat) "
                        "and directions, measured or from the assumption. ellipses=[{label, ...}, {...}] fits several and gives "
                        "the distance between the first two centres along the first's normal (a disc's thickness from its two "
                        "rims). Card 39H1: axis=[[x1, y1], [x2, y2]] (a revolved body's axis drawn on the image) holds the "
                        "ellipse's centre on that line and says how far along it the centre is (a rim's, a step's, a bowl "
                        "mouth's height, at once); centre_on=[[x1, y1, z1], [x2, y2, z2]] (the model's axis, e.g. [[0, 0, 0], "
                        "[0, 0, 1]]) fits a circle square to it with its centre on it through the view's camera and answers "
                        "its height along the axis and its radius in model units. op=widths (card 39H1) reads the object's "
                        "width from the image alone, before modelling (the scene may be empty): along axis=\"vertical\" "
                        "(default: heights from the object's bottom), \"horizontal\" or [[x1, y1], [x2, y2]] (from the first "
                        "point), at positions=[...] (model units with a scale, else pixels), fractions=[0.1, 0.5, ...] of its "
                        "extent, or count=N evenly; each width's edges, in pixels and, with known={\"height\": H} (the object's "
                        "extent along the axis) or known={\"points\": [...], \"length\": L} or units_per_px=, in model units; the "
                        "drawn outline lines' width is taken off (half each side: a thin rod otherwise reads a line too wide) "
                        "and every width has an estimated error (+- px, +- units). op=measure snap=true (or a radius in px) "
                        "moves each end to the nearest edge along its segment, the image sampled every quarter pixel (a local "
                        "zoom): a drawn line's middle, else the strongest step; every length gets +- an error estimate. op=camera works out "
                        "the photo's camera from two vanishing points of square horizontal directions (vanishing=[[x1, y1], "
                        "[x2, y2]], image_size=[w, h], pixels from the top left; level=true: verticals stay vertical), or three "
                        "with the verticals' point (three-point perspective: the principal point found too; principal=[x, y] "
                        "gives it for a cropped photo) and, given "
                        "target and distance, puts it on the view (axis: the model direction whose lines run away from the camera "
                        "to the first point, default +x; the answer gives the camera half round the model too, which the points "
                        "cannot tell apart). A round object (no vanishing points): ellipse=[major, minor], the two axes in pixels of a "
                        "horizontal circle's ellipse, gives the tilt (looking down asin(minor/major)); azimuth (degrees, the "
                        "looking direction from +x toward +y; default the view's) and lens complete it. overlay draws at the "
                        "view's size with its camera as set, or (card 39J1) with camera={\"eye\": [...], \"target\": [...], \"lens\": 50} "
                        "for this picture only (the view's own put back). Card 39J1: overlay also answers the numbers: the outlines' "
                        "overlap (intersection over union; holes the image shows its backdrop through are not the object's) and "
                        "where they differ (up to 5 pieces, as view_proportions outline=true), and the pixels on the image of the "
                        "camera's target, the model's box centre and the image's object's centre, with a WARNING when they are far "
                        "apart (the model placed off, or the camera not the image's); score=false leaves the numbers out. "
                        "op=measure snap=true takes only edges crossing the segment, on its line, no more than 45% of the way in "
                        "(a thin tube's near end never takes the far side's line or a seam along it); none: the end is kept and the "
                        "answer says why. Card 49F, op=style: a facade picture (path=, a straight elevation: your own drawing or rendering, or the "
                        "user's photo set square) read back into an architectural style: the wall (box=[x0, y0, x1, y1] pixels, else "
                        "found: what differs from the background, a roof above taken off), its openings (what differs from the wall's "
                        "colour; or rects= you read), their rows and columns: storeys, storey height and a taller ground storey, bays, the "
                        "window-to-wall ratio, the windows' kind (punched, french, ribbon, curtain) and shape, an axis, windows above each "
                        "other, and 48B's proportions (view_proportions' analysis); the scale from known={\"height\": H} or {\"width\": W} "
                        "(the wall, model units), units_per_px, or storeys=N (else a 3.2 m storey, said as a GUESS); words= adds what the "
                        "picture cannot say. Answers the numbers, the nearest library styles and a style of its own (parent: the nearest) "
                        "to keep with write_style style={...}, or keep=true keeps it at once (Modeling). Read Only otherwise. place, remove and camera with target: Modeling permission; overlay "
                        "and camera without target, measure, guess, ellipse, widths: Read Only. Card 61D, op=form_style: a picture of a product or a sculpture (path=, one "
                        "view on a plain background) read back into a form language: the outline's proportion (the third side from side=, depth= or "
                        "read=, else a GUESS said so), upright or lying, mirror symmetry, through holes, a taper, the outline corners (round or "
                        "chamfered, how many sizes: the fillet tiers seen on the outline), long thin dark lines across it (split lines, their "
                        "density), and the rough order of operations (relations -> masses -> details -> commands); what it could not read is said. "
                        "Answers the nearest library languages, a language of its own (parent the nearest) to keep with write_style kind=form or "
                        "keep=true, and a storyboard draft (storyboard=true writes it); read= gives your own readings over the picture's. "
                        ) + (dn::paused::referenceImageOpDomain("vehicle") ? QString() : QStringLiteral(  // card PAUSEAI: not while paused
                        "Card 67E, op=vehicle: a vehicle's side view (path=, square to the side on a plain background; front= a front view) read "
                        "back into its package: the wheels where the silhouette touches the ground (a circle fitted to each one's lower outline), "
                        "the scale from wheel_d= or length= (metres; else the category's wheel, said as ASSUMED), facing= left or right (else "
                        "guessed), category= (else the nearest by proportion); answers the wheelbase, wheel, overhangs, roof, ground clearance, "
                        "bonnet and deck heights, where the roof starts and ends, the width and track from the front view, the nearest "
                        "categories and the Vehicle line they come to; build=true runs it (Modeling; one undo step), language= shapes it. "))
                     + QStringLiteral("Sophicfire does not read the image's content: you do (measure's "
                        "silhouette and view_proportions sections only tell the object from a plain background).") +
                     QString::fromLatin1(kCameraPairsText)},  // card 39Z
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties",
                      QJsonObject{{"op", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"place", "remove", "overlay", "camera", "measure", "guess", "ellipse", "widths", "style", "form_style", "vehicle"}},
                                                     {"description", QStringLiteral("place, remove, overlay, camera, measure, guess, ellipse, widths or style (card 49F).")}}},
                                  {"view", view},
                                  {"views", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
                                                        {"description", QStringLiteral("overlay (card 39N): several views at once, [\"Front\", \"Right\", \"Top\"] (each with its own image placed by op=place view=...): each view's overlap and where it differs, one picture each.")}}},
                                  {"path", prop("string", QStringLiteral("The image file (PNG, JPEG ...), an absolute path."))},
                                  {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"screen", "plane", "side_by_side"}},
                                                       {"description", QStringLiteral("place: screen, fixed to the screen, fitted (default in Perspective); plane, on the view's construction plane (default in parallel views). overlay: side_by_side, as side=.")}}},
                                  {"origin", numberList(3, QStringLiteral("mode=plane: the image's lower left corner (default: centred on the view)."))},
                                  {"width", prop("number", QStringLiteral("mode=plane: its width in model units (default: the view's width); the height follows the image."))},
                                  {"opacity", prop("number", QStringLiteral("How strongly the image is drawn, 0..1: 1 fully, 0 not at all (place: default 1; overlay: default 0.5)."))},
                                  {"gray", prop("boolean", QStringLiteral("Shown in grays."))},
                                  {"camera", QJsonObject{{"type", "object"},
                                                         {"description", QStringLiteral("overlay (card 39J1): the camera to draw it with, {\"eye\": [x, y, z], \"target\": [x, y, z], "
                                                                                        "\"lens\": mm} as set_camera takes it; the view's own is put back after.")}}},
                                  {"score", prop("boolean", QStringLiteral("overlay (card 39J1): the overlap, the pieces that differ and the centres' pixels with the picture (default true)."))},
                                  {"side", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"overlay", "side_by_side"}},
                                                       {"description", QStringLiteral("overlay: the image over the screenshot (default); side_by_side: next to it, the same size.")}}},
                                  {"max_width", prop("integer", QStringLiteral("overlay: the picture's largest width in pixels (default 1400)."))},
                                  // Card 39B1
                                  {"style", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"lines", "blend"}},
                                                        {"description", QStringLiteral("overlay: lines (default), the model's lines in colour over the image on white; blend, the view's screenshot under the image.")}}},
                                  {"colour", prop("string", QStringLiteral("overlay, style=lines: the model's lines' colour, #rrggbb (default #e0147a, magenta)."))},
                                  {"region", QJsonObject{{"type", "array"}, {"description", QStringLiteral("overlay: [x1, y1, x2, y2], a box on the image (its pixels): only that part, drawn larger.")}}},
                                  // Card 39G2
                                  {"seams", prop("boolean", QStringLiteral("overlay, style=lines: also the seams where faces join smoothly (fillets, blends), in seam_colour (default true)."))},
                                  {"seam_colour", prop("string", QStringLiteral("overlay: the seams' colour, #rrggbb (default #0a7de0, blue)."))},
                                  {"along", QJsonObject{{"type", QJsonArray{"string", "array"}},
                                                        {"description", QStringLiteral("measure: the direction the length runs in the model, \"x\", \"y\", \"z\" or [dx, dy, dz] (a plate's thickness: its normal; a height: z): "
                                                                                       "the first point lands on plane / at, the length is taken along this from it (on a plane facing the camera a slanted length reads short). Also per segment.")}}},
                                  {"points", QJsonObject{{"type", "array"}, {"items", numberList(2, QStringLiteral("x, y"))},
                                                         {"description", QStringLiteral("measure: two points of the image, pixels from its top left; ellipse: 5 or more on the ellipse's outline.")}}},
                                  {"segments", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}},
                                                           {"description", QStringLiteral("measure: several lengths, each {\"label\": \"wing\", \"points\": [[x1, y1], [x2, y2]], \"plane\": \"z=0\"} (plane, at, along optional, per segment).")}}},
                                  {"plane", prop("string", QStringLiteral("measure, ellipse: where the points lie in the model: \"z=0\" (the ground), \"z=<height>\", \"x=<value>\", \"y=<value>\"."))},
                                  {"at", numberList(3, QStringLiteral("measure: a point of the model at the measured thing's depth; the points lie on the plane through it facing the camera. ellipse: a point its plane passes through."))},
                                  {"known", QJsonObject{{"type", "object"},
                                                        {"description", QStringLiteral("measure: {\"points\": [[x1, y1], [x2, y2]], \"length\": L}, a length you know on the image. "
                                                                                       "widths: the same, or {\"height\": H}, the object's extent along the axis. "
                                                                                       "guess: the sizes you read, {\"span\": 7000, \"ridge_height\": 5900} (model units; roof_pitch degrees, storeys a count).")}}},
                                  {"silhouette", prop("boolean", QStringLiteral("measure: the box round what differs from the image's background, in pixels and in the model."))},
                                  {"box", QJsonObject{{"type", "array"}, {"description", QStringLiteral("measure with silhouette, ellipse, widths: only inside this box of the image, [x1, y1, x2, y2].")}}},
                                  // Card 39F
                                  {"side", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"all", "top", "bottom", "left", "right"}},
                                                       {"description", QStringLiteral("ellipse: which side of the outline in box is the ellipse's (top: each column's highest point ...; default all).")}}},
                                  {"normal", QJsonObject{{"type", QJsonArray{"string", "array"}},
                                                         {"description", QStringLiteral("ellipse: its plane is square to x, y, z or [dx, dy, dz] (a wheel's axle; a table top: z).")}}},
                                  {"circle", prop("boolean", QStringLiteral("ellipse: it is a true circle (its normal is worked out when not given)."))},
                                  {"touches", prop("string", QStringLiteral("ellipse: its lowest point lies on this plane, \"z=0\" (a wheel on the ground): fixes its depth."))},
                                  {"edge_inset", prop("number", QStringLiteral("ellipse from box: how far (image pixels) the outline read from the pixels is taken in for the drawn edge line's width (default 1.5, for Sophicfire's own renders; 0 for a photo)."))},
                                  {"radius", prop("number", QStringLiteral("ellipse: its long half axis, when known: fixes its depth."))},
                                  {"ellipses", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}},
                                                           {"description", QStringLiteral("ellipse: several, each {\"label\": \"front rim\", \"box\" | \"points\", \"side\", ...} "
                                                                                          "(the other keys as given at the top unless set); the first two centres' distance follows. {\"along_first\": true, \"side\": ...}: this one is the first moved along its normal (a wheel's far rim, of which only a short arc shows): only how far is fitted.")}}},
                                  {"sizes", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
                                                        {"description", QStringLiteral("guess: the hidden sizes wanted: wall_height, ridge_height, roof_pitch, overhang, storey_height, depth, "
                                                                                       "wall_thickness, slab_thickness, parapet_height, door_height, door_width, window_sill, stair_riser, "
                                                                                       "stair_tread, table_height, seat_height.")}}},
                                  {"vanishing", QJsonObject{{"type", "array"}, {"items", numberList(2, QStringLiteral("x, y"))}, {"minItems", 2}, {"maxItems", 3},
                                                            {"description", QStringLiteral("camera: the two horizontal vanishing points, pixels from the image's top left; a third: the verticals' (three-point perspective).")}}},
                                  {"principal", numberList(2, QStringLiteral("camera: the photo's principal point in pixels, when off its middle (a cropped photo); found from three vanishing points when not given."))},
                                  {"image_size", numberList(2, QStringLiteral("camera: the image's width and height in pixels (measure: only when there is no file)."))},
                                  {"level", prop("boolean", QStringLiteral("camera: verticals stay vertical in the photo (default true with two points and no principal point)."))},
                                  {"axis", QJsonObject{{"type", QJsonArray{"string", "array"}},
                                                       {"description", QStringLiteral("camera: \"+x\", \"-x\", \"+y\" or \"-y\", the model direction going to the first vanishing point (default +x). "
                                                                                      "Card 39H1: widths: \"vertical\" (default), \"horizontal\" or [[x1, y1], [x2, y2]] (image pixels, from the base "
                                                                                      "toward the top); ellipse: [[x1, y1], [x2, y2]], a line of the image the ellipse's centre is held on.")}}},
                                  // Card 39H1
                                  {"centre_on", QJsonObject{{"type", "array"}, {"items", numberList(3, QStringLiteral("x, y, z"))},
                                                            {"description", QStringLiteral("ellipse: a model axis [[x1, y1, z1], [x2, y2, z2]]: a circle square to it with its centre on it is fitted "
                                                                                           "through the view's camera (match it to the image first): its height along the axis and radius.")}}},
                                  {"positions", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}},
                                                            {"description", QStringLiteral("widths: places along the axis, from the object's end (or axis's first point): model units with a scale, else pixels.")}}},
                                  {"fractions", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}},
                                                            {"description", QStringLiteral("widths: places as fractions of the object's extent along the axis (0 its bottom / start, 1 its top).")}}},
                                  {"count", prop("integer", QStringLiteral("widths: this many places evenly along the object (default 5)."))},
                                  {"units_per_px", prop("number", QStringLiteral("widths, ellipse with axis: the model length of one image pixel, when known."))},
                                  {"snap", QJsonObject{{"type", QJsonArray{"boolean", "number"}},
                                                       {"description", QStringLiteral("measure: move each end to the nearest edge along its segment (true: within 6 px; a number: that radius), "
                                                                                      "a drawn line's middle or the strongest step, read at a quarter pixel. widths: known.points are snapped unless false.")}}},
                                  {"lines", prop("boolean", QStringLiteral("widths: take off the drawn outline lines' width (default true; false: the mask's outer edges)."))},
                                  {"target", point},
                                  {"distance", prop("number", QStringLiteral("camera: from the target to the eye (default: the view's now)."))},
                                  {"ellipse", numberList(2, QStringLiteral("camera, a round object: a horizontal circle's ellipse, its two axes in pixels (the tilt from their ratio)."))},
                                  {"azimuth", prop("number", QStringLiteral("camera with ellipse: the looking direction in degrees from +x toward +y (default: the view's)."))},
                                  {"lens", prop("number", QStringLiteral("camera with ellipse: the lens in mm (default: the view's); camera with pairs: the lens when known (then only the place and direction are solved)."))},
                                  // Card 39Z
                                  {"pairs", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}},
                                                        {"description", QStringLiteral("camera: point pairs, [{\"point\": [x, y, z], \"pixel\": [px, py]}, ...] (4 or more): the camera solved from them.")}}},
                                  {"set", prop("boolean", QStringLiteral("camera with pairs: put the camera on the view (default true)."))},
                                  // Card 49F: op=style
                                  {"words", prop("string", QStringLiteral("style: what the picture cannot say, as a style is said ('pitched roof, red brick', 'looks Georgian')."))},
                                  {"storeys", prop("integer", QStringLiteral("style: how many storeys the wall has (the scale, with a 3.2 m storey), when no known= is given."))},
                                  {"rects", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "array"}}},
                                                        {"description", QStringLiteral("style: the openings read by you, [[x0, y0, x1, y1], ...] in pixels from the top left, with box= the wall (instead of reading the picture).")}}},
                                  {"id", prop("string", QStringLiteral("style: the id for the style made (default from-image)."))},
                                  {"keep", prop("boolean", QStringLiteral("style: keep the style made in the document at once (Modeling; one undo step). form_style: the same for the form language."))},
                                  // Card 61D: op=form_style
                                  {"side", prop("string", QStringLiteral("form_style: a second view at right angles (a whole path): its width gives the third side."))},
                                  {"depth", prop("number", QStringLiteral("form_style: the third side as a share of the picture's smaller side, when no side= view is given."))},
                                  {"read", QJsonObject{{"type", "object"},
                                                       {"description", QStringLiteral("form_style: your own readings, over the picture's: proportion [a, b, c], base (box, blob, cylinder), "
                                                                                      "upright, symmetry (mirror, none), holes, fillet_tiers, radii [shares], seams, taper, order [lines].")}}},
                                  {"storyboard", prop("boolean", QStringLiteral("form_style: also draft the storyboard (four frames by level, the lines on the picture) for the user to confirm."))},
                                  {"name", prop("string", QStringLiteral("form_style: the language's name (default: Read from <file>)."))},
                                  // Card 67E: op=vehicle
                                  {"front", prop("string", QStringLiteral("vehicle: a front (or rear) view, a whole path: its width and track, scaled by the roof read from the side."))},
                                  {"wheel_d", prop("number", QStringLiteral("vehicle: the wheel's diameter in metres, when known: the picture's scale."))},
                                  {"length", prop("number", QStringLiteral("vehicle: the vehicle's length in metres, when known (instead of wheel_d)."))},
                                  {"facing", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"left", "right"}}, {"description", QStringLiteral("vehicle: which way its front points on the picture (default: guessed).")}}},
                                  {"category", prop("string", QStringLiteral("vehicle: the category (sedan, suv ...; default: the nearest by the read proportions)."))},
                                  {"language", prop("string", QStringLiteral("vehicle: a form language the built vehicle is shaped by (with build=true)."))},
                                  {"build", prop("boolean", QStringLiteral("vehicle: run the Vehicle line the reading comes to (Modeling; one undo step)."))}}},
                     {"required", QJsonArray{"op"}}}}});
    return list;
}

const std::vector<Example>& examples()
{
    static const std::vector<Example> e = {
        {"view_proportions", "{\"view\": \"Front\", \"compare\": {\"whole.w/whole.h\": 0.6, \"body.h/whole.h\": 0.8}}",
         "The model's outline in the Front view: each part's box, w/h and share of the whole, the gaps between parts and the "
         "symmetry; your two ratios from the image checked within 5%."},
        {"reference_image", "{\"op\": \"place\", \"view\": \"Front\", \"path\": \"/Users/me/ref/front.png\", \"width\": 400, \"opacity\": 0.6}",
         "The image in the Front view, 400 wide on its construction plane, centred, at 60% opacity, to trace and measure over. "
         "Also op=overlay (a screenshot with the image over it), op=camera (vanishing points, an ellipse or point pairs to a camera), op=remove."},
    };
    return e;
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name == u"view_proportions") {
        QJsonObject req = a;
        req["cmd"] = QStringLiteral("proportions");
        // Card 39G1: image= is the parts' boxes on the image; a file given there is taken as path= (and said so).
        QString note;
        if (req.value(QStringLiteral("image")).isString()) {
            const QString file = req.value(QStringLiteral("image")).toString().trimmed();
            const QString path = req.value(QStringLiteral("path")).toString().trimmed();
            const QFileInfo fi(file);
            if (!fi.isFile() || QImageReader(file).size().isEmpty())
                return textResult(QStringLiteral("image= is the parts' boxes on the reference image ({\"whole\": [[x1, y1], [x2, y2]], ...}, pixels); "
                                                 "the image file itself goes in path= (\"%1\" is not an image file this computer can read). "
                                                 "Nothing was measured.").arg(file), true);
            if (!path.isEmpty() && QFileInfo(path).absoluteFilePath() != fi.absoluteFilePath())
                return textResult(QStringLiteral("image= is the parts' boxes on the reference image, not a file; the image file goes in path= "
                                                 "(you gave two files: image=\"%1\" and path=\"%2\"). Nothing was measured.").arg(file, path), true);
            req.remove(QStringLiteral("image"));
            req["path"] = file;
            note = QStringLiteral("(image= was given a file: read as path=\"%1\". image= is the parts' boxes on the image; the file goes in path=.)\n").arg(file);
        }
        const QJsonObject r = ask(req);
        if (!r.value(QStringLiteral("ok")).toBool()) return textResult(note + errorOf(r), true);
        QString text = note + r.value(QStringLiteral("text")).toString();
        text += QStringLiteral("\nnumbers: ") + QString::fromUtf8(QJsonDocument(r.value(QStringLiteral("numbers")).toObject()).toJson(QJsonDocument::Compact));
        return textResult(text);
    }
    if (name != u"reference_image") return std::nullopt;
    const QString op = a.value(QStringLiteral("op")).toString();
    if (op == u"camera" && a.contains(QStringLiteral("pairs"))) return cameraFromPairs(ask, a);  // card 39Z: point pairs
    if (op == u"camera") return a.contains(QStringLiteral("ellipse")) ? cameraFromEllipse(ask, a) : cameraFromVanishing(ask, a);  // 37D: ellipse
    if (op == u"place" || op == u"remove") {
        if (op == u"place" && a.value(QStringLiteral("path")).toString().trimmed().isEmpty())
            return textResult(QStringLiteral("op=place needs path (the image file). Nothing was done."), true);
        QJsonObject req = a;
        req.remove(QStringLiteral("op"));
        req["cmd"] = QStringLiteral("reference");
        req["action"] = op;
        const QJsonObject r = ask(req);
        if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
        return textResult(r.value(QStringLiteral("text")).toString());
    }
    if (op == u"measure" || op == u"guess" || op == u"ellipse" || op == u"widths") {  // cards 39B1, 39F, 39H1: read only, through the window's proportions request
        QJsonObject req = a;
        req.remove(QStringLiteral("op"));
        req["cmd"] = QStringLiteral("proportions");
        req["action"] = op;
        const QJsonObject r = ask(req);
        if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
        return textResult(r.value(QStringLiteral("text")).toString() + QStringLiteral("\nnumbers: ") +
                          QString::fromUtf8(QJsonDocument(r.value(QStringLiteral("numbers")).toObject()).toJson(QJsonDocument::Compact)));
    }
    if (op == u"overlay" && a.value(QStringLiteral("views")).isArray()) {
        // Card 39N: several views at once (front, side, top references, each placed in its view with its camera): each
        // view's overlap (intersection over union) and where it differs, then the pictures.
        const QJsonArray views = a.value(QStringLiteral("views")).toArray();
        if (views.isEmpty()) return textResult(QStringLiteral("views is a list of view names, [\"Front\", \"Right\", \"Top\"]. Nothing was done."), true);
        QStringList head, body;
        QJsonArray content;
        QJsonObject all;
        const int maxWidth = a.value(QStringLiteral("max_width")).toInt(views.size() > 1 ? 900 : 1400);
        std::function<double(const QJsonValue&)> findIou = [&](const QJsonValue& v) -> double {
            if (v.isObject()) {
                const QJsonObject o = v.toObject();
                if (o.value(QStringLiteral("iou")).isDouble()) return o.value(QStringLiteral("iou")).toDouble();
                for (auto it = o.begin(); it != o.end(); ++it)
                    if (const double x = findIou(it.value()); x >= 0) return x;
            }
            return -1;
        };
        for (const QJsonValue& v : views) {
            const QString view = v.toString();
            QJsonObject req = a;
            req.remove(QStringLiteral("op"));
            req.remove(QStringLiteral("max_width"));
            req.remove(QStringLiteral("views"));
            req["view"] = view;
            req["cmd"] = QStringLiteral("overlay");
            const QJsonObject r = ask(req);
            if (!r.value(QStringLiteral("ok")).toBool()) {
                head << QStringLiteral("%1: %2").arg(view, errorOf(r));
                continue;
            }
            const QJsonObject numbers = r.value(QStringLiteral("numbers")).toObject();
            const double iou = findIou(numbers);
            all[view] = numbers;
            head << (iou >= 0 ? QStringLiteral("%1: overlap %2").arg(view).arg(iou, 0, 'f', 3)
                              : QStringLiteral("%1: no overlap measured (is an image placed there? reference_image op=place view=%1)").arg(view));
            body << QStringLiteral("---- %1\n%2").arg(view, r.value(QStringLiteral("text")).toString());
            const QJsonObject pic = imageResult(r.value(QStringLiteral("png")).toString(), maxWidth, QString());
            for (const auto& c : pic.value(QStringLiteral("content")).toArray()) content.append(c);
        }
        QJsonArray out;
        out.append(QJsonObject{{"type", "text"},
                               {"text", QStringLiteral("Overlay in %1 views (intersection over union each; 1 the same outline):\n%2\n\n%3\nnumbers: %4")
                                            .arg(views.size())
                                            .arg(head.join(QLatin1Char('\n')), body.join(QLatin1Char('\n')),
                                                 QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact)))}});
        for (const auto& c : content) out.append(c);
        return QJsonObject{{"content", out}};
    }
    if (op == u"overlay") {
        QJsonObject req = a;
        req.remove(QStringLiteral("op"));
        req.remove(QStringLiteral("max_width"));
        req["cmd"] = QStringLiteral("overlay");
        const QJsonObject r = ask(req);
        if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
        QString caption = r.value(QStringLiteral("text")).toString();
        if (!r.value(QStringLiteral("numbers")).toObject().isEmpty())  // card 39J1: the overlap and the centres, as numbers too
            caption += QStringLiteral("\nnumbers: ") + QString::fromUtf8(QJsonDocument(r.value(QStringLiteral("numbers")).toObject()).toJson(QJsonDocument::Compact));
        return imageResult(r.value(QStringLiteral("png")).toString(), a.value(QStringLiteral("max_width")).toInt(1400), caption);
    }
    if (op == u"style") {  // card 49F: a facade read back into a style (MainWindowStyles.cpp)
        QJsonObject req = a;
        req.remove(QStringLiteral("op"));
        req["cmd"] = QStringLiteral("style_image");
        const QJsonObject r = ask(req);
        if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("reference_image op=style: ") + errorOf(r), true);
        return textResult(r.value(QStringLiteral("text")).toString());
    }
    if (op == u"vehicle") {  // card 67E: a vehicle's side view read back into its package (MainWindowVehicle.cpp)
        QJsonObject req = a;
        req.remove(QStringLiteral("op"));
        req["cmd"] = QStringLiteral("vehicle_image");
        const QJsonObject r = ask(req);
        if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("reference_image op=vehicle: ") + errorOf(r), true);
        return textResult(r.value(QStringLiteral("text")).toString());
    }
    if (op == u"form_style") {  // card 61D: a product or sculpture picture read back into a form language (MainWindowFormStyles.cpp)
        QJsonObject req = a;
        req.remove(QStringLiteral("op"));
        req["cmd"] = QStringLiteral("form_image");
        const QJsonObject r = ask(req);
        if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("reference_image op=form_style: ") + errorOf(r), true);
        return textResult(r.value(QStringLiteral("text")).toString());
    }
    return textResult(QStringLiteral("reference_image: op is place, remove, overlay, camera, measure, guess, ellipse, widths, style, form_style or vehicle. Nothing was done."), true);
}

// ---- plan's steps by level

std::optional<QString> PlanLevels::read(const QJsonObject& given, QJsonObject& out)
{
    QJsonObject in = given;
    if (const auto said = readStructure(in)) return said;  // card 39L: an error, or a plan of the structure alone
    const auto r = readSteps(in, out);
    // Card 39X: a plan by levels that builds starts from what the thing is. A run (with or without until_level) needs a
    // structure level, in this plan or kept with the model by an earlier one; a preview only says so.
    if (!r && !m_structure && m_plan.layered && !m_plan.calls.items.empty()) {
        QString mode = in.value(QStringLiteral("mode")).toString(QStringLiteral("dry_run"));
        if (in.value(QStringLiteral("dry_run")).toBool()) mode = QStringLiteral("dry_run");
        bool kept = false;
        if (m_record) {
            const QJsonObject k = m_record({{"cmd", "logic"}, {"action", "structure"}, {"op", "get"}});
            kept = k.value(QStringLiteral("ok")).toBool() && !k.value(QStringLiteral("none")).toBool();
        }
        const dn::StructureNeed need = dn::layeredPlanStructureNeed(m_plan, mode == u"run", false, kept);
        if (!need.error.empty()) return QStringLiteral("error: plan: %1").arg(QString::fromStdString(need.error));
        m_structureHint = QString::fromStdString(need.hint);
    }
    if (!r && m_structure) {  // card 39L: an inferred part is an assumption of the plan (39J1)
        QJsonArray assumed = out.value(QStringLiteral("assumptions")).toArray();
        for (const auto& v : m_structure->value(QStringLiteral("parts")).toArray()) {
            const QJsonObject p = v.toObject();
            const QJsonValue inf = p.value(QStringLiteral("inferred"));
            if (!(inf.isString() || inf.toBool() || p.value(QStringLiteral("seen")) == QJsonValue(false))) continue;
            const QString basis = inf.isString() ? inf.toString() : p.value(QStringLiteral("basis")).toString();
            const int count = p.value(QStringLiteral("count")).toInt(1);
            assumed.append(QJsonObject{{"what", QStringLiteral("part '%1'").arg(p.value(QStringLiteral("name")).toString())},
                                       {"value", QStringLiteral("inferred%1%2").arg(count > 1 ? QStringLiteral(" x%1").arg(count) : QString(),
                                                                                  p.contains(QStringLiteral("role")) ? QStringLiteral(": ") + p.value(QStringLiteral("role")).toString() : QString())},
                                       {"basis", basis}});
        }
        if (!assumed.isEmpty()) out["assumptions"] = assumed;
    }
    return r;
}

std::optional<QString> PlanLevels::readSteps(const QJsonObject& in, QJsonObject& out)
{
    out = in;
    std::string why;
    dn::ToolTakesArgument takes;
    if (m_toolTakes)
        takes = [this](const std::string& tool, const std::string& key) { return m_toolTakes(QString::fromStdString(tool), QString::fromStdString(key)); };
    const auto plan = dn::readLayeredPlan(toCore(in), &why, takes);
    if (!plan) return QStringLiteral("error: plan: %1. Nothing was run.").arg(QString::fromStdString(why));
    m_plan = *plan;
    if (!m_plan.layered) return std::nullopt;
    if (m_record) {  // card 35L-D: the steps as given, for the eval's judge (levels, forming methods, order)
        QJsonArray steps;
        for (size_t i = 0; i < m_plan.steps.size(); ++i) {
            const dn::PlanStep& st = m_plan.steps[i];
            QStringList commands, params;
            for (int c = st.firstCall; c < st.firstCall + st.calls && c < int(m_plan.calls.items.size()); ++c) {
                const QJsonObject call = fromCore(m_plan.calls.items[size_t(c)]).toObject();
                const QJsonObject args = call.value(QStringLiteral("arguments")).isObject() ? call.value(QStringLiteral("arguments")).toObject() : call;
                const QString tool = call.value(QStringLiteral("tool")).toString(call.value(QStringLiteral("name")).toString());
                commands << (tool == u"run_command" ? args.value(QStringLiteral("command")).toString().simplified().section(u' ', 0, 0)
                             : tool == u"intent" ? QStringLiteral("intent ") + args.value(QStringLiteral("op")).toString()
                                                 : tool);
            }
            for (const auto& pm : st.params) params << QString::fromStdString((pm.often ? "\xE2\x98\x85" : "") + pm.name);
            steps.append(QJsonObject{{"number", st.number}, {"level", QString::fromLatin1(dn::modelingLevelName(dn::levelOf(m_plan, i)))},
                                     {"name", QString::fromStdString(st.name)}, {"what", QString::fromStdString(st.what)},
                                     {"why", QString::fromStdString(st.why)}, {"calls", st.calls},
                                     {"commands", QJsonArray::fromStringList(commands)}, {"params", QJsonArray::fromStringList(params)}});
        }
        QJsonObject plan{{"steps", steps}, {"mode", in.value(QStringLiteral("mode")).toString(QStringLiteral("dry_run"))}};
        if (m_plan.from) plan["from_level"] = QString::fromLatin1(dn::modelingLevelName(*m_plan.from));
        if (m_plan.until) plan["until_level"] = QString::fromLatin1(dn::modelingLevelName(*m_plan.until));
        m_record({{"cmd", "logic"}, {"action", "plan"}, {"plan", plan}});
    }
    m_made.assign(m_plan.steps.size(), {});
    m_changed.assign(m_plan.steps.size(), {});
    for (const char* k : {"steps", "from_level", "until_level"}) out.remove(QLatin1String(k));
    out["calls"] = fromCore(m_plan.calls).toArray();
    if (m_plan.calls.items.empty())  // only steps that say how things are: the table is the answer
        return QString::fromStdString(dn::layeredPlanTable(m_plan)) +
               QStringLiteral("\nNo step has calls: nothing was run. Add each step's calls (the commands) to preview or run them.");
    return std::nullopt;
}

std::map<std::string, long long> PlanLevels::namesNow()
{
    std::map<std::string, long long> names;
    const QHash<qint64, QJsonObject> rows = m_rows();
    for (auto it = rows.begin(); it != rows.end(); ++it) {
        const std::string n = it->value(QStringLiteral("name")).toString().toStdString();
        if (!n.empty()) names[n] = std::max(names.count(n) ? names[n] : 0LL, (long long)it.key());
    }
    for (const auto& [n, id] : m_named)
        if (rows.contains(id)) names[n] = id;
    return names;
}

std::vector<long long> PlanLevels::skippedMade(size_t call)
{
    std::vector<long long> ids;
    const int s = call < m_plan.stepOfCall.size() ? m_plan.stepOfCall[call] : -1;
    if (s < 0 || m_plan.steps[size_t(s)].name.empty()) return ids;
    const QString want = QString::fromStdString(m_plan.steps[size_t(s)].name);
    const QHash<qint64, QJsonObject> rows = m_rows();
    for (auto it = rows.begin(); it != rows.end(); ++it)
        if (it->value(QStringLiteral("name")).toString() == want) ids.push_back(it.key());
    std::sort(ids.begin(), ids.end());
    return ids;
}

QString PlanLevels::skippedLine(size_t call) const
{
    const int s = call < m_plan.stepOfCall.size() ? m_plan.stepOfCall[call] : -1;
    const dn::ModelingLevel lv = s < 0 ? dn::ModelingLevel::Commands : dn::levelOf(m_plan, size_t(s));
    return QStringLiteral("call %1: not run (step %2, level %3: outside from_level .. until_level)")
        .arg(call + 1)
        .arg(s < 0 ? 0 : m_plan.steps[size_t(s)].number)
        .arg(QString::fromLatin1(dn::modelingLevelName(lv)));
}

QJsonObject PlanLevels::resolve(const QJsonObject& args, size_t call)
{
    const QByteArray text = QJsonDocument(args).toJson(QJsonDocument::Compact);
    bool named = false;
    for (qsizetype i = text.indexOf('$'); i >= 0 && i + 1 < text.size(); i = text.indexOf('$', i + 1))
        named = named || !(text[i + 1] >= '0' && text[i + 1] <= '9');
    if (!named) return args;
    std::map<std::string, long long> names = namesNow();
    // Card 39B2: the step's own name inside it (the 13 wheel's "$spoke" in the step making the spoke rolled the plan back).
    const int s = m_plan.layered && call < m_plan.stepOfCall.size() ? m_plan.stepOfCall[call] : -1;
    if (s >= 0 && size_t(s) < m_made.size() && !m_plan.steps[size_t(s)].name.empty() && !names.count(m_plan.steps[size_t(s)].name)) {
        // Card 39G3: the first of them (39B2 took the last: a cutter made after the body took the body's name).
        const std::vector<long long> product = productsOf(size_t(s));
        const std::string& stepName = m_plan.steps[size_t(s)].name;
        if (!product.empty() && text.contains(QByteArray("$") + QByteArray::fromStdString(stepName))) {
            names[stepName] = product.front();
            if (product.size() > 1) {
                QStringList rest;
                for (size_t j = 1; j < product.size(); ++j) rest << QStringLiteral("#%1").arg(product[j]);
                m_inStepNote = QStringLiteral("  (\"$%1\" inside its step is #%2, the first object the step made; %3 too: give \"$N\" for another)")
                                   .arg(QString::fromStdString(stepName)).arg(product.front()).arg(rest.join(QStringLiteral(", ")));
            }
        }
    }
    return fromCore(dn::resolveProductNames(toCore(args), names)).toObject();
}

QString PlanLevels::unresolved(const QJsonObject& args) const
{
    // A whole value "$name", or a word "$name" in a command's text, its first letter not a digit.
    QString left;
    std::function<void(const QJsonValue&, bool)> walk = [&](const QJsonValue& v, bool text) {
        if (!left.isEmpty()) return;
        if (v.isString()) {
            const QString s = v.toString();
            const QStringList words = text ? s.split(QLatin1Char(' '), Qt::SkipEmptyParts) : QStringList{s};
            for (const QString& w : words)
                if (w.size() > 1 && w.startsWith(QLatin1Char('$')) && !w.at(1).isDigit()) {
                    left = w;
                    return;
                }
        } else if (v.isArray()) {
            for (const auto& i : v.toArray()) walk(i, false);
        } else if (v.isObject()) {
            const QJsonObject o = v.toObject();
            for (auto it = o.begin(); it != o.end(); ++it) walk(it.value(), it.key() == u"command" || it.key() == u"text");
        }
    };
    walk(args, false);
    if (left.isEmpty()) return {};
    return QStringLiteral("%1: no step's product and no object is named '%2' (a step's name names its product when the step "
                          "ends; inside that step \"%1\" is what the step has made so far, so it works only after the step's first call "
                          "that makes something; name_object names one; \"$N\" is call N's new object)").arg(left, left.mid(1));
}

QString followReplaced(size_t call, const std::vector<long long>& deleted, std::vector<std::vector<long long>>& made)
{
    if (call >= made.size() || made[call].empty() || deleted.empty()) return {};
    const std::vector<long long>& now = made[call];
    QStringList said;
    size_t k = 0;  // the deleted ids in order
    for (long long gone : deleted) {
        const long long to = deleted.size() == now.size() ? now[k] : now.front();
        ++k;
        for (size_t c = 0; c < call; ++c)
            for (long long& id : made[c])
                if (id == gone) {
                    id = to;
                    said << QStringLiteral("\"$%1\" #%2 -> #%3").arg(c + 1).arg(gone).arg(to);
                }
    }
    if (said.isEmpty()) return {};
    return QStringLiteral("  (this call deleted what earlier calls made and made new objects in their place: %1)").arg(said.join(QStringLiteral(", ")));
}

QString PlanWaiting::after(size_t call, const QString& tool, const QString& running, std::vector<std::vector<long long>>& made)
{
    QString line;
    const int open = m_open;
    if (open >= 0 && size_t(open) < call && size_t(open) < made.size() && made[size_t(open)].empty() && call < made.size() && !made[call].empty()) {
        made[size_t(open)] = made[call];
        QStringList ids;
        for (long long id : made[call]) ids << QString::number(id);
        line = QStringLiteral("  (the command call %1 started made #%2 now: \"$%1\" is it too, as is \"$%3\")").arg(open + 1).arg(ids.join(QStringLiteral(", #"))).arg(call + 1);
    }
    // Waiting now: started by this call (none was waiting, or run_command started another), else still the same one.
    if (running.isEmpty()) m_open = -1;
    else if (m_open < 0 || tool == u"run_command" || tool == u"intent" || tool == u"nodes") m_open = int(call);
    return line;
}

bool PlanWaiting::continues(const QString& tool)
{
    static const QStringList going = {QStringLiteral("send_input"), QStringLiteral("select"), QStringLiteral("select_parts"), QStringLiteral("set_camera"),
                                      QStringLiteral("get_state"), QStringLiteral("get_scene"), QStringLiteral("get_object"), QStringLiteral("list_faces"),
                                      QStringLiteral("list_edges"), QStringLiteral("list_vertices"), QStringLiteral("get_history"),
                                      QStringLiteral("list_features"), QStringLiteral("find_objects"), QStringLiteral("relations"),
                                      QStringLiteral("read_building"), QStringLiteral("view_proportions")};
    return going.contains(tool);
}

QString PlanWaiting::stops(const QString& running, const QString& prompt, int n, const QString& nextTool) const
{
    if (running.isEmpty() || nextTool.isEmpty() || continues(nextTool)) return {};
    return QStringLiteral("%1 is still waiting for input (%2) and call %3 (%4) would cancel it: give it its input first (send_input "
                          "text= / object= / key=Enter)").arg(running, prompt.isEmpty() ? QStringLiteral("no prompt") : prompt).arg(n + 1).arg(nextTool);
}

QString PlanWaiting::stuck(const QString& running, const QString& prompt, const QStringList& next, const QString& said) const
{
    if (running.isEmpty()) return {};
    QString cancels;  // the first later call that would cancel it, with its number after this one
    int at = 0;
    for (qsizetype k = 0; k < next.size(); ++k) {
        if (next.at(k) == u"send_input") return {};  // it may get its input there
        if (!continues(next.at(k))) {
            cancels = next.at(k), at = int(k) + 1;
            break;
        }
    }
    // What the command said on this call (after its "Command: NAME" line): why it asks again, when it says.
    QStringList told;
    bool inHistory = false;
    for (const QString& line : said.split(QLatin1Char('\n'))) {
        const QString t = line.trimmed();
        if (t == u"history:") inHistory = true;
        else if (inHistory && !t.isEmpty() && !t.startsWith(QStringLiteral("Command:"))) told << t;
    }
    const QString why = told.isEmpty() ? QString() : QStringLiteral(" (it said: %1)").arg(told.join(QLatin1Char(' ')).left(200));
    const QString then = cancels.isEmpty() ? QStringLiteral("the plan ends with it waiting")
                                           : QStringLiteral("the %1 call after it (%2) would cancel it").arg(at).arg(cancels);
    return QStringLiteral("%1 stopped and waits for input at '%2'%3; no later call gives it its input (send_input) and %4. "
                          "Fix this call: give the command every input on its line (a point, a distance that is not 0), or add "
                          "send_input text=... / key=Enter right after it, or send_input key=Escape to drop it. The calls after it "
                          "were not run")
        .arg(running, prompt.isEmpty() ? QStringLiteral("no prompt") : prompt, why, then);
}

std::vector<long long> PlanLevels::productsOf(size_t step) const
{
    std::vector<long long> clean, cleanCurves, odd, oddCurves;
    if (step >= m_made.size()) return clean;
    const QHash<qint64, QJsonObject> rows = m_rows();
    auto seen = [&](long long id) {
        for (const auto* v : {&clean, &cleanCurves, &odd, &oddCurves})
            if (std::find(v->begin(), v->end(), id) != v->end()) return true;
        return false;
    };
    for (long long id : m_made[step]) {
        if (!rows.contains(id) || seen(id)) continue;
        const bool curve = isCurveKind(rows.value(id).value(QStringLiteral("kind")).toString());
        (m_suspect.count(id) ? (curve ? oddCurves : odd) : (curve ? cleanCurves : clean)).push_back(id);
    }
    // Not curves first (clean, then those of a call with an option not used); curves only when the step left none.
    clean.insert(clean.end(), odd.begin(), odd.end());
    if (!clean.empty()) return clean;
    cleanCurves.insert(cleanCurves.end(), oddCurves.begin(), oddCurves.end());
    return cleanCurves;
}

QStringList PlanLevels::after(size_t call, const std::vector<long long>& made, const std::vector<long long>& changed, const CallTool& callTool)
{
    QStringList lines;
    if (!m_inStepNote.isEmpty()) lines << m_inStepNote, m_inStepNote.clear();  // card 39G3
    const int s = m_plan.layered && call < m_plan.stepOfCall.size() ? m_plan.stepOfCall[call] : -1;
    if (s < 0) return lines;
    if (m_unused.count(call)) m_suspect.insert(made.begin(), made.end());  // card 39G3
    m_ranAny = true;
    auto& mk = m_made[size_t(s)];
    auto& ch = m_changed[size_t(s)];
    mk.insert(mk.end(), made.begin(), made.end());
    ch.insert(ch.end(), changed.begin(), changed.end());
    const dn::PlanStep& st = m_plan.steps[size_t(s)];
    if (int(call) != st.firstCall + st.calls - 1 || st.name.empty()) return lines;
    const QHash<qint64, QJsonObject> rows = m_rows();
    std::vector<long long> product = productsOf(size_t(s));
    const QString name = QString::fromStdString(st.name);
    if (product.empty()) {
        // Card 39G3: a step's name goes only to objects it made; one that only changed objects names none, and its
        // "$name" is the (first) changed object, as before.
        long long changedOne = 0;
        for (long long id : ch)
            if (rows.contains(id)) {
                changedOne = id;
                break;
            }
        if (!changedOne) {
            lines << QStringLiteral("  step %1 '%2': no product to name (it made or changed nothing that is left)").arg(st.number).arg(name);
            return lines;
        }
        m_named[st.name] = changedOne;
        lines << QStringLiteral("  step %1 '%2': made nothing new, so nothing is named '%2' (a step names only what it made); \"$%2\" is #%3, the object it changed")
                     .arg(st.number).arg(name).arg(changedOne);
        return lines;
    }
    // Card 39G3: objects of a call with an option not used are named only when the step made nothing else.
    std::vector<long long> unnamed;
    if (std::any_of(product.begin(), product.end(), [&](long long id) { return !m_suspect.count(id); })) {
        for (long long id : product)
            if (m_suspect.count(id)) unnamed.push_back(id);
        product.erase(std::remove_if(product.begin(), product.end(), [&](long long id) { return m_suspect.count(id) != 0; }), product.end());
    }
    QStringList named, kept;
    for (long long id : product) {
        const QString has = rows.value(id).value(QStringLiteral("name")).toString();
        if (!has.isEmpty()) {
            kept << QStringLiteral("#%1 '%2'").arg(id).arg(has);
            continue;
        }
        const QJsonObject r = callTool(QStringLiteral("name_object"), {{"id", id}, {"name", name}});
        if (!r.value(QStringLiteral("isError")).toBool()) named << QStringLiteral("#%1").arg(id);
    }
    m_named[st.name] = product.front();  // card 39G3: the first (the body), not the last
    QString line = QStringLiteral("  step %1 '%2': product").arg(st.number).arg(name);
    if (!named.isEmpty()) line += QStringLiteral(" %1 named '%2'").arg(named.join(QStringLiteral(", ")), name);
    if (!kept.isEmpty()) line += QStringLiteral("%1 %2 (its name kept)").arg(named.isEmpty() ? QString() : QStringLiteral(";")).arg(kept.join(QStringLiteral(", ")));
    line += QStringLiteral("; \"$%1\" is #%2").arg(name).arg(product.front());
    if (!unnamed.empty()) {
        QStringList u;
        for (long long id : unnamed) u << QStringLiteral("#%1").arg(id);
        line += QStringLiteral("; %1 not named (made by a call with an option not used: check it)").arg(u.join(QStringLiteral(", ")));
    }
    lines << line;
    return lines;
}

QString PlanLevels::strategyHead() const
{
    if (!m_structure) return {};
    const auto s = dn::readPartStructure(toCore(*m_structure), nullptr);
    if (!s || !s->strategy.given) return {};
    QStringList out;
    for (const std::string& l : dn::strategyLines(s->strategy)) out << QString::fromStdString(l);
    out << QStringLiteral("  kind: %1; symmetry: %2").arg(QString::fromStdString(s->kind),
                                                          s->symmetry.axis < 0 ? QStringLiteral("none") : QString(QChar(u'x' + s->symmetry.axis)));
    return out.join(QLatin1Char('\n')) + QStringLiteral("\n\n");
}

QString PlanLevels::text(bool dry, bool failed) const
{
    if (!m_plan.layered) return {};
    QString s = QStringLiteral("\n\n") + QString::fromStdString(dn::layeredPlanTable(m_plan)).trimmed();
    if (!m_structureHint.isEmpty() && dry) s += QStringLiteral("\n\n") + m_structureHint;  // card 39X
    const auto next = dn::nextLevelAfterStop(m_plan);
    if (next && !failed) {
        const QString until = QString::fromLatin1(dn::modelingLevelName(*m_plan.until));
        const QString from = QString::fromLatin1(dn::modelingLevelName(*next));
        const QString ratios = QString::fromStdString(dn::layeredPlanRatios(m_plan));
        if (dry)
            s += QStringLiteral("\n\nPreviewed up to %1. Run it (mode=run, until_level=%1), check it against the image, then plan the same steps "
                                "with from_level=%2.").arg(until, from);
        else
            s += QStringLiteral("\n\nStopped after %1 as asked. Check it against the image now: set_camera to the image's view, then "
                                "view_proportions%2 and reference_image op=overlay; fix the relations and masses that are off (undo "
                                "takes this run back), then plan the same steps with from_level=%3: the products are found by name.")
                     .arg(until, ratios.isEmpty() ? QString() : QStringLiteral(" compare=") + ratios, from);
    }
    return s;
}

QString intentOpDescription(const QString& tool, const QJsonObject& d, const QString& op, QJsonObject& out)
{
    if (tool.compare(QStringLiteral("intent"), Qt::CaseInsensitive) != 0) return QStringLiteral("op= is for describe_tool name=intent (one intent op).");
    QStringList names;
    for (const auto& v : d.value(QStringLiteral("ops")).toArray()) {
        const QJsonObject e = v.toObject();
        const QString o = e.value(QStringLiteral("op")).toString(e.value(QStringLiteral("name")).toString());
        names << o;
        if (o.compare(op, Qt::CaseInsensitive) != 0) continue;
        QStringList mine{QStringLiteral("op"), QStringLiteral("dry_run")};
        for (const auto& x : e.value(QStringLiteral("arguments")).toArray())
            mine << (x.isObject() ? x.toObject().value(QStringLiteral("name")).toString() : x.toString());
        QJsonArray args;
        for (const auto& x : d.value(QStringLiteral("arguments")).toArray())
            if (mine.contains(x.toObject().value(QStringLiteral("name")).toString())) args.append(x);
        out = e;
        out["tool"] = QStringLiteral("intent");
        out["arguments_described"] = args;
        out["shapes"] = QStringLiteral("Arguments go beside op (\"op\": \"window\", \"width\": 1500); sizes the same way in every op. The "
                                       "architecture ops also take them in params={...}, as set does, and set takes them beside id= too.");
        return {};
    }
    return QStringLiteral("intent has no op %1 (its ops: %2).").arg(op, names.join(QStringLiteral(", ")));
}

QJsonObject seamListShort(QJsonObject row, QStringList& cut)
{
    for (const char* k : {"seam_list", "stripes_by_seam"}) {
        const QJsonArray list = row.value(QLatin1String(k)).toArray();
        if (list.size() <= 3) continue;
        QJsonArray worst;
        for (int i = 0; i < 3; ++i) worst.append(list.at(i));
        row[QLatin1String(k)] = worst;
        row.remove(QStringLiteral("seam_list_note"));
        cut << QStringLiteral("%1 of object %2: the 3 worst of %3").arg(QLatin1String(k), row.value(QStringLiteral("id")).toVariant().toString()).arg(list.size());
    }
    return row;
}

// ---- Card 39J1: plan assumptions= and a preview against the image.

QString planExtras(QJsonObject& a)
{
    if (a.contains(QStringLiteral("dry_run"))) {
        const QJsonValue d = a.value(QStringLiteral("dry_run"));
        if (!d.isBool()) return QStringLiteral("plan: dry_run is true (a preview: mode=dry_run) or left out. Nothing was run.");
        const QString mode = a.value(QStringLiteral("mode")).toString();
        if (d.toBool() && !mode.isEmpty() && mode != u"dry_run")
            return QStringLiteral("plan: dry_run=true and mode=%1 say different things: give one. Nothing was run.").arg(mode);
        if (!d.toBool() && mode.isEmpty())
            return QStringLiteral("plan: dry_run=false: give mode=run to run the plan for real. Nothing was run.");
        if (d.toBool()) a["mode"] = QStringLiteral("dry_run");
        a.remove(QStringLiteral("dry_run"));
    }
    if (a.contains(QStringLiteral("assumptions"))) {
        const QJsonValue v = a.value(QStringLiteral("assumptions"));
        if (!v.isArray())
            return QStringLiteral("plan: assumptions is a list of {\"what\": \"the cup's inside\", \"value\": \"solid\", \"basis\": \"no light through it, "
                                  "no inner wall seen\"}. Nothing was run.");
        int i = 0;
        for (const auto& e : v.toArray()) {
            ++i;
            const QJsonObject o = e.toObject();
            if (!e.isObject() || o.value(QStringLiteral("what")).toString().trimmed().isEmpty())
                return QStringLiteral("plan: assumption %1 has no \"what\" (what one image cannot show: \"depth\", \"inside\", \"underside\", \"wall height\"). "
                                      "Nothing was run.").arg(i);
            if (o.value(QStringLiteral("drop")).toBool()) continue;
            if (!o.contains(QStringLiteral("value")) || o.value(QStringLiteral("value")).isNull())
                return QStringLiteral("plan: assumption %1 (%2) has no \"value\" (what was taken: \"solid\", 40, \"capped\"). Nothing was run.")
                    .arg(i).arg(o.value(QStringLiteral("what")).toString());
            if (o.value(QStringLiteral("basis")).toString().trimmed().isEmpty())
                return QStringLiteral("plan: assumption %1 (%2) has no \"basis\" (why: the evidence, or \"no evidence: the conservative choice\"). Nothing was run.")
                    .arg(i).arg(o.value(QStringLiteral("what")).toString());
            for (auto it = o.begin(); it != o.end(); ++it)
                if (it.key() != u"what" && it.key() != u"value" && it.key() != u"basis" && it.key() != u"drop")
                    return QStringLiteral("plan: assumption %1 has %2: each is {what, value, basis} (drop=true takes an earlier one out). Nothing was run.")
                        .arg(i).arg(it.key());
        }
    }
    if (a.contains(QStringLiteral("overlay"))) {
        const QJsonValue v = a.value(QStringLiteral("overlay"));
        if (!v.isObject() && !(v.isBool() && v.toBool()))
            return QStringLiteral("plan: overlay is {\"path\": \"<the reference image>\", \"view\": \"Perspective\", \"camera\": {...}} (reference_image "
                                  "op=overlay's arguments), or true (the view's placed image). Nothing was run.");
        if (a.value(QStringLiteral("mode")).toString(QStringLiteral("dry_run")) != u"dry_run")
            return QStringLiteral("plan: overlay= is for a preview (mode=dry_run): it shows the guess against the image, then takes everything back. "
                                  "In a run, check with reference_image op=overlay after it. Nothing was run.");
    }
    return {};
}

namespace {
QString valueText(const QJsonValue& v)
{
    if (v.isString()) return v.toString();
    if (v.isDouble()) return QString::number(v.toDouble(), 'g', 8);
    if (v.isBool()) return v.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    return QString::fromUtf8(v.isObject() ? QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact) : QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
}
QString assumptionLines(const QJsonArray& list)
{
    QStringList s;
    for (const auto& e : list) {
        const QJsonObject o = e.toObject();
        s << QStringLiteral("- %1: %2 (basis: %3)").arg(o.value(QStringLiteral("what")).toString(), valueText(o.value(QStringLiteral("value"))),
                                                        o.value(QStringLiteral("basis")).toString());
    }
    return s.join(QLatin1Char('\n'));
}
}  // namespace

QString recordAssumptions(const Ask& ask, const QJsonObject& a, bool dry, bool failed)
{
    if (!a.value(QStringLiteral("assumptions")).isArray()) return {};
    const QJsonArray given = a.value(QStringLiteral("assumptions")).toArray();
    const QJsonObject r = ask({{"cmd", "logic"}, {"action", "assumptions"}, {"set", given}});
    if (!r.value(QStringLiteral("ok")).toBool()) return QStringLiteral("assumptions: not kept (%1)").arg(errorOf(r));
    QJsonArray taken;
    for (const auto& e : given)
        if (!e.toObject().value(QStringLiteral("drop")).toBool()) taken.append(e);
    QString head = dry ? QStringLiteral("assumptions (what one image cannot show, taken so here; a preview keeps nothing: mode=run keeps them with the model, "
                                        "get_scene shows them):")
                 : failed ? QStringLiteral("assumptions (not kept: the plan was taken back):")
                          : QStringLiteral("assumptions kept with the model (get_scene shows them; plan assumptions=[{\"what\": ..., \"drop\": true}] takes one out):");
    return head + QLatin1Char('\n') + (taken.isEmpty() ? QStringLiteral("- (none given: only dropped)") : assumptionLines(taken));
}

std::optional<QJsonObject> tryOverlay(const CallTool& call, const QJsonObject& a, bool dry, bool failed)
{
    if (!dry || !a.contains(QStringLiteral("overlay"))) return std::nullopt;
    if (failed) return textResult(QStringLiteral("overlay: not drawn (the preview failed before its end)."));
    QJsonObject o = a.value(QStringLiteral("overlay")).isObject() ? a.value(QStringLiteral("overlay")).toObject() : QJsonObject();
    o["op"] = QStringLiteral("overlay");
    o.remove(QStringLiteral("style"));  // lines: drawn alone, whatever the window shows while the preview runs
    QJsonObject r = call(QStringLiteral("reference_image"), o);
    QJsonArray content = r.value(QStringLiteral("content")).toArray();
    for (qsizetype i = 0; i < content.size(); ++i) {
        QJsonObject c = content.at(i).toObject();
        if (c.value(QStringLiteral("type")).toString() == u"text") {
            c["text"] = QStringLiteral("The preview's model against the image (drawn before everything was taken back):\n") + c.value(QStringLiteral("text")).toString();
            content[i] = c;
            break;
        }
    }
    r["content"] = content;
    r.remove(QStringLiteral("isError"));  // the plan's own outcome says whether it failed
    return r;
}

QJsonObject withOverlay(QJsonObject result, const std::optional<QJsonObject>& overlay)
{
    if (!overlay) return result;
    QJsonArray content = result.value(QStringLiteral("content")).toArray();
    for (const auto& c : overlay->value(QStringLiteral("content")).toArray()) content.append(c);
    result["content"] = content;
    return result;
}

QString sceneAssumptions(const Ask& ask)
{
    const QJsonObject r = ask({{"cmd", "logic"}, {"action", "assumptions"}});
    const QJsonArray list = r.value(QStringLiteral("assumptions")).toArray();
    if (list.isEmpty()) return {};
    return QStringLiteral("\nassumptions kept with the model (what the image could not show, taken so; change them when evidence turns up):\n") + assumptionLines(list);
}

QStringList lostFaceNameLines(const QJsonObject& lost, qint64 since)
{
    QStringList lines;
    for (const auto& v : lost.value(QStringLiteral("lost")).toArray()) {
        const QJsonObject l = v.toObject();
        if (l.value(QStringLiteral("serial")).toInteger() <= since) continue;
        if (l.value(QStringLiteral("what")).toString().startsWith(QStringLiteral("part '"))) {  // card 39L: an object of the structure gone
            lines << QStringLiteral("warning: object %1 (%2 of the structure) was removed by %3 with nothing made from it: the part has one object fewer "
                                    "(relations declared=true says what no longer holds; if it was meant, change the structure: plan steps=[{level: structure ...}])")
                         .arg(l.value(QStringLiteral("id")).toInteger())
                         .arg(l.value(QStringLiteral("what")).toString(), l.value(QStringLiteral("step")).toString());
            continue;
        }
        lines << QStringLiteral("warning: face name %1 of object %2 was lost in %3: no face of the result lies where it was (it was not "
                                "given to another face; name the face again with name_object if it is still there)")
                     .arg(l.value(QStringLiteral("what")).toString())
                     .arg(l.value(QStringLiteral("id")).toInteger())
                     .arg(l.value(QStringLiteral("step")).toString());
    }
    return lines;
}

QStringList planReferenceLines(const std::vector<std::vector<long long>>& made, const std::map<std::string, long long>& named,
                               const QHash<qint64, QJsonObject>& rows)
{
    auto object = [&](long long id) {
        const auto it = rows.constFind(id);
        if (it == rows.cend()) return QStringLiteral("#%1 (no longer there)").arg(id);
        QStringList size;
        for (const auto& v : it->value(QStringLiteral("size")).toArray()) size << QString::number(v.toDouble(), 'g', 6);
        QString s = QStringLiteral("#%1 %2").arg(id).arg(it->value(QStringLiteral("kind")).toString());
        if (size.size() == 3) s += QLatin1Char(' ') + size.join(QStringLiteral(" x "));
        if (it->contains(QStringLiteral("name"))) s += QStringLiteral(" '%1'").arg(it->value(QStringLiteral("name")).toString());
        return s;
    };
    QStringList lines;
    std::set<long long> mine;
    for (size_t c = 0; c < made.size(); ++c) {
        if (made[c].empty()) continue;
        mine.insert(made[c].begin(), made[c].end());
        QStringList objs;
        for (size_t k = 0; k < made[c].size() && k < 4; ++k)
            objs << (k ? QStringLiteral("\"$%1.%2\" %3").arg(c + 1).arg(k).arg(object(made[c][k])) : object(made[c][k]));
        if (made[c].size() > 4) objs << QStringLiteral("... %1 in all").arg(made[c].size());
        lines << QStringLiteral("  \"$%1\" = %2").arg(c + 1).arg(objs.join(QStringLiteral("; ")));
    }
    for (const auto& [name, id] : named)
        if (mine.count(id))  // the objects the plan made (not every named object in the model)
            lines << QStringLiteral("  \"$%1\" = %2").arg(QString::fromStdString(name), object(id));
    if (lines.isEmpty()) return lines;
    lines.prepend(QStringLiteral("references (what each stands for after the calls; \"$name\" is the safest in later calls, \"$N\" counts calls):"));
    return lines;
}

// ---- Card 39L: the part structure (McpStructure.h on the window's side, core/PartStructure.h).

namespace {

QStringList strings(const QJsonValue& v)
{
    QStringList out;
    for (const auto& e : v.toArray()) out << e.toString();
    return out;
}

QString idList(const QJsonArray& ids)
{
    QStringList s;
    for (const auto& v : ids) s << QStringLiteral("#%1").arg(v.toInteger());
    return s.join(QLatin1Char(' '));
}

// The parts' objects, the objects in no part and those whose part the structure does not have.
QStringList mappingLines(const QJsonObject& mapping)
{
    QStringList out;
    const QJsonObject parts = mapping.value(QStringLiteral("parts")).toObject();
    for (auto it = parts.begin(); it != parts.end(); ++it) {
        const QJsonObject p = it.value().toObject();
        const QJsonArray ids = p.value(QStringLiteral("ids")).toArray();
        out << QStringLiteral("  part '%1' (%2 of %3): %4")
                   .arg(it.key())
                   .arg(ids.size())
                   .arg(p.value(QStringLiteral("count")).toInt(1))
                   .arg(ids.isEmpty() ? QStringLiteral("no object yet") : idList(ids));
    }
    const QJsonArray none = mapping.value(QStringLiteral("unparted")).toArray();
    if (!none.isEmpty()) out << QStringLiteral("  in no part: %1").arg(idList(none));
    for (const QString& s : strings(mapping.value(QStringLiteral("stray")))) out << QStringLiteral("  does not fit: ") + s;
    return out;
}

QStringList checkLines(const QJsonObject& check, bool all)
{
    QStringList out;
    QString head = check.value(QStringLiteral("summary")).toString();
    if (const qsizetype cut = head.indexOf(QStringLiteral(")")); cut > 0) head = head.left(cut + 1);  // "structure check: n relations, ... (within t)"
    out << head;
    for (const QString& s : strings(check.value(QStringLiteral("fails")))) out << QStringLiteral("  does not hold: ") + s;
    for (const QString& s : strings(check.value(QStringLiteral("counts")))) out << QStringLiteral("  count: ") + s;
    if (all)
        for (const QString& s : strings(check.value(QStringLiteral("holds")))) out << QStringLiteral("  ") + s;
    return out;
}

// Up to 3 inferred parts asked about as "AI asks" callouts on their first object: those marked ask first, then the
// larger (more of the shape rides on them). One already asked (an open callout of the same words) is not asked again.
QStringList askAbout(const Ask& ask, const QJsonObject& mapping, bool allowed)
{
    struct Cand {
        QString name, basis;
        bool marked;
        double size;
        QJsonArray ids;
    };
    std::vector<Cand> cands;
    const QJsonObject parts = mapping.value(QStringLiteral("parts")).toObject();
    for (auto it = parts.begin(); it != parts.end(); ++it) {
        const QJsonObject p = it.value().toObject();
        if (!p.value(QStringLiteral("inferred")).toBool()) continue;
        cands.push_back({it.key(), p.value(QStringLiteral("basis")).toString(), p.value(QStringLiteral("ask")).toBool(), p.value(QStringLiteral("size")).toDouble(),
                         p.value(QStringLiteral("ids")).toArray()});
    }
    if (cands.empty()) return {};
    if (!allowed)
        return {QStringLiteral("questions: none placed (ask=false); %1 inferred part%2.").arg(cands.size()).arg(cands.size() == 1 ? QString() : QStringLiteral("s"))};
    std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.marked != b.marked ? a.marked : a.size > b.size; });
    QStringList open;
    for (const auto& v : ask({{"cmd", "callouts"}, {"op", "list"}}).value(QStringLiteral("callouts")).toArray())
        if (v.toObject().value(QStringLiteral("status")).toString() != u"done") open << v.toObject().value(QStringLiteral("text")).toString();
    QStringList out{QStringLiteral("questions to the user (callouts kind ask on the part; callouts op=list reads their replies):")};
    int placed = 0;
    QStringList later;
    for (const Cand& c : cands) {
        const QString text = QStringLiteral("Part '%1' is a guess: %2. Is that right?").arg(c.name, c.basis);
        if (placed >= 3) {
            later << QStringLiteral("'%1'").arg(c.name);
            continue;
        }
        if (open.contains(text)) {
            out << QStringLiteral("  part '%1': already asked (an open callout says so)").arg(c.name);
            ++placed;
            continue;
        }
        if (c.ids.isEmpty()) {
            out << QStringLiteral("  part '%1': not asked, no object is it yet").arg(c.name);
            continue;
        }
        const QJsonObject r = ask({{"cmd", "callouts"}, {"op", "add"}, {"kind", "ask"}, {"id", c.ids.first()}, {"text", text}});
        if (!r.value(QStringLiteral("ok")).toBool()) {
            out << QStringLiteral("  part '%1': not asked (%2)").arg(c.name, errorOf(r));
            continue;
        }
        ++placed;
        out << QStringLiteral("  callout %1 on #%2: %3").arg(r.value(QStringLiteral("number")).toInt()).arg(c.ids.first().toInteger()).arg(text);
    }
    if (!later.isEmpty()) out << QStringLiteral("  not asked (3 at most): %1").arg(later.join(QStringLiteral(", ")));
    return out;
}

QJsonArray inferredAssumptions(const QJsonObject& structure)
{
    QJsonArray assumed;
    std::string why;
    const auto s = dn::readPartStructure(toCore(structure), &why);
    if (!s) return assumed;
    for (const dn::StructPart& p : s->parts) {
        if (!p.inferred) continue;
        assumed.append(QJsonObject{{"what", QStringLiteral("part '%1'").arg(QString::fromStdString(p.name))},
                                   {"value", QStringLiteral("inferred x%1%2").arg(p.count).arg(p.role.empty() ? QString() : QStringLiteral(": ") + QString::fromStdString(p.role))},
                                   {"basis", QString::fromStdString(p.basis)}});
    }
    return assumed;
}

}  // namespace

std::optional<QString> PlanLevels::readStructure(QJsonObject& in)
{
    QJsonValue found;
    int n = 0;
    if (in.contains(QStringLiteral("structure"))) found = in.take(QStringLiteral("structure")), ++n;
    bool anyCalls = !in.value(QStringLiteral("calls")).toArray().isEmpty(), otherSteps = false;
    if (in.value(QStringLiteral("steps")).isArray()) {
        QJsonArray kept;
        for (const auto& v : in.value(QStringLiteral("steps")).toArray()) {
            const QJsonObject st = v.toObject();
            if (st.value(QStringLiteral("level")).toString().trimmed().compare(QStringLiteral("structure"), Qt::CaseInsensitive) == 0) {
                found = st, ++n;
                continue;
            }
            kept.append(v);
            otherSteps = true;
            if (!st.value(QStringLiteral("calls")).toArray().isEmpty()) anyCalls = true;
        }
        if (n) {
            if (kept.isEmpty()) in.remove(QStringLiteral("steps"));
            else in["steps"] = kept;
        }
    }
    if (!n) return std::nullopt;
    if (n > 1) return QStringLiteral("error: plan: give one structure level (%1 given). Nothing was run.").arg(n);
    std::string why;
    if (!found.isObject() || !dn::readPartStructure(toCore(found.toObject()), &why))
        return QStringLiteral("error: plan: structure: %1. Nothing was run. A structure level is {\"level\": \"structure\", \"what\": \"...\", \"parts\": "
                              "[{\"name\": \"leg\", \"role\": \"...\", \"count\": 4, \"seen\": true}, {\"name\": \"...\", \"inferred\": true, \"basis\": \"why\"}], "
                              "\"relations\": [{\"type\": \"symmetric\", \"parts\": [\"leg\"], \"plane\": \"x\"}]}.")
            .arg(found.isObject() ? QString::fromStdString(why) : QStringLiteral("it is an object"));
    if (const std::string lacks = dn::partStructureLacks(*dn::readPartStructure(toCore(found.toObject()), nullptr)); !lacks.empty())  // card 39X
        return QStringLiteral("error: plan: %1. Nothing was run.").arg(QString::fromStdString(lacks));
    m_structure = found.toObject();
    if (anyCalls) return std::nullopt;
    // Card 39L: the structure alone: it is changed (a run) or shown (a preview); the model is not touched.
    if (!m_record) return QStringLiteral("error: plan: the structure cannot be read here.");
    QString mode = in.value(QStringLiteral("mode")).toString();
    if (in.value(QStringLiteral("dry_run")).isBool()) {
        if (!in.value(QStringLiteral("dry_run")).toBool() && mode.isEmpty())
            return QStringLiteral("error: plan: dry_run=false: give mode=run to keep the structure. Nothing was changed.");
        if (in.value(QStringLiteral("dry_run")).toBool()) mode = QStringLiteral("dry_run");
    }
    const bool run = mode == u"run";
    const QJsonObject r = m_record({{"cmd", "logic"}, {"action", "structure"}, {"op", "set"}, {"structure", *m_structure}, {"keep", run}});
    if (!r.value(QStringLiteral("ok")).toBool()) return QStringLiteral("error: plan: %1 Nothing was changed.").arg(errorOf(r));
    QStringList out;
    if (const QString head = strategyHead(); !head.isEmpty()) out << head.trimmed() << QString();  // card 39X: the strategy first
    out << (run ? QStringLiteral("structure only: kept with the model; the model was not touched (get_scene lists the structure, relations declared=true checks it).")
                : QStringLiteral("structure only, preview: nothing kept (mode=run keeps it); the model was not touched."));
    if (otherSteps) out << QStringLiteral("(the other steps have no calls: nothing was run)");
    out << QStringLiteral("what changed from the structure kept before:");
    const QStringList changes = strings(r.value(QStringLiteral("changes")));
    for (const QString& c : changes) out << QStringLiteral("  ") + c;
    if (changes.isEmpty()) out << QStringLiteral("  nothing");
    out << QStringLiteral("the structure:");
    for (const QString& l : strings(r.value(QStringLiteral("lines")))) out << QStringLiteral("  ") + l;
    out << QStringLiteral("the objects built so far, by part:") << mappingLines(r.value(QStringLiteral("mapping")).toObject());
    const QJsonObject check = r.value(QStringLiteral("check")).toObject();
    if (check.value(QStringLiteral("counts_off")).toInt() || check.value(QStringLiteral("failing")).toInt() ||
        !r.value(QStringLiteral("mapping")).toObject().value(QStringLiteral("stray")).toArray().isEmpty())
        out << QStringLiteral("built objects that do not match this structure (change the model to match it, or the structure back):");
    out << checkLines(check, false);
    if (run) {
        const QJsonArray assumed = inferredAssumptions(*m_structure);
        if (!assumed.isEmpty()) m_record({{"cmd", "logic"}, {"action", "assumptions"}, {"set", assumed}});
        out << askAbout(m_record, r.value(QStringLiteral("mapping")).toObject(), in.value(QStringLiteral("ask")).toBool(true));
    }
    return out.join(QLatin1Char('\n'));
}

QString PlanLevels::finishStructure(const Ask& ask, const QJsonObject& args, const std::vector<std::vector<long long>>& made, bool dry, bool failed)
{
    if (!m_structure) {
        if (dry || failed) return {};
        const QJsonObject r = ask({{"cmd", "logic"}, {"action", "structure"}, {"op", "check"}});
        if (!r.value(QStringLiteral("ok")).toBool() || r.value(QStringLiteral("none")).toBool()) return {};
        return QStringLiteral("the structure kept with the model, after this plan: ") +
               checkLines(r.value(QStringLiteral("check")).toObject(), false).join(QLatin1Char('\n'));
    }
    if (failed) return QStringLiteral("structure: not kept (the plan was taken back).");
    // The parts' own object lists: ids, "$name" (a step's product or a named object), "$N" (call N's objects).
    QJsonObject map;
    const auto names = namesNow();
    for (const auto& v : m_structure->value(QStringLiteral("parts")).toArray()) {
        const QJsonObject p = v.toObject();
        QJsonArray ids;
        for (const auto& o : p.value(QStringLiteral("objects")).toArray()) {
            if (o.isDouble()) ids.append(o.toInteger());
            const QString ref = o.toString();
            if (!ref.startsWith(u'$')) continue;
            bool isNum = false;
            const int call = ref.mid(1).toInt(&isNum);
            if (isNum && call >= 1 && size_t(call) <= made.size())
                for (long long id : made[size_t(call - 1)]) ids.append(id);
            for (const auto& [name, id] : names)
                if (QString::fromStdString(name).compare(ref.mid(1), Qt::CaseInsensitive) == 0) ids.append(id);
        }
        if (!ids.isEmpty()) map[p.value(QStringLiteral("name")).toString()] = ids;
    }
    const QJsonObject r =
        ask({{"cmd", "logic"}, {"action", "structure"}, {"op", "set"}, {"structure", *m_structure}, {"map", map}, {"keep", !dry}, {"tag", !dry}});
    if (!r.value(QStringLiteral("ok")).toBool()) return QStringLiteral("structure: not kept (%1)").arg(errorOf(r));
    QStringList out;
    out << (dry ? QStringLiteral("structure (preview: checked on the preview's model, nothing kept; mode=run keeps it):")
                : QStringLiteral("structure kept with the model (get_scene lists it; relations declared=true checks it again; each object carries its part "
                                 "through booleans and DeleteInput):"));
    if (!dry && r.value(QStringLiteral("had")).toBool()) {
        const QStringList changes = strings(r.value(QStringLiteral("changes")));
        if (!changes.isEmpty()) out << QStringLiteral("  changed from the one kept before: ") + changes.join(QStringLiteral("; "));
    }
    out << mappingLines(r.value(QStringLiteral("mapping")).toObject());
    out << checkLines(r.value(QStringLiteral("check")).toObject(), false);
    if (!dry) out << askAbout(ask, r.value(QStringLiteral("mapping")).toObject(), args.value(QStringLiteral("ask")).toBool(true));
    return out.join(QLatin1Char('\n'));
}

QString sceneStructure(const Ask& ask)
{
    const QJsonObject r = ask({{"cmd", "logic"}, {"action", "structure"}, {"op", "get"}});
    if (!r.value(QStringLiteral("ok")).toBool() || r.value(QStringLiteral("none")).toBool()) return {};
    QStringList out{QStringLiteral("\nstructure kept with the model (plan's structure level; relations declared=true checks it):")};
    for (const QString& l : strings(r.value(QStringLiteral("lines")))) out << QStringLiteral("  ") + l;
    out << QStringLiteral("objects by part:") << mappingLines(r.value(QStringLiteral("mapping")).toObject());
    out << checkLines(r.value(QStringLiteral("check")).toObject(), false).first();
    return out.join(QLatin1Char('\n'));
}

std::optional<QJsonObject> structureTool(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"relations" || !a.value(QStringLiteral("declared")).toBool()) return std::nullopt;
    const QJsonObject r = ask({{"cmd", "logic"}, {"action", "structure"}, {"op", "check"}});
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
    if (r.value(QStringLiteral("none")).toBool())
        return textResult(QStringLiteral("relations declared=true: no structure is kept with the model. A plan's structure level declares the parts and "
                                         "their relations ({\"level\": \"structure\", \"parts\": [...], \"relations\": [...]}, mode=run)."),
                          true);
    QStringList out = checkLines(r.value(QStringLiteral("check")).toObject(), true);
    out << QStringLiteral("objects by part:") << mappingLines(r.value(QStringLiteral("mapping")).toObject());
    return textResult(out.join(QLatin1Char('\n')));
}

QString takeStructureCheck(const Ask& ask, QJsonObject& req)
{
    QJsonArray checks = req.value(QStringLiteral("checks")).toArray();
    bool asked = false;
    for (qsizetype i = checks.size() - 1; i >= 0; --i)
        if (checks.at(i).toString() == u"structure") checks.removeAt(i), asked = true;
    if (!asked) return {};
    req["checks"] = checks;
    const QJsonObject r = ask({{"cmd", "logic"}, {"action", "structure"}, {"op", "check"}});
    if (!r.value(QStringLiteral("ok")).toBool()) return QStringLiteral("structure: %1\n").arg(errorOf(r));
    if (r.value(QStringLiteral("none")).toBool()) return QStringLiteral("structure: fail (no structure is kept with the model: a plan's structure level makes one)\n");
    const QJsonObject c = r.value(QStringLiteral("check")).toObject();
    const bool pass = !c.value(QStringLiteral("failing")).toInt() && !c.value(QStringLiteral("counts_off")).toInt();
    return QStringLiteral("structure: %1\n").arg(pass ? QStringLiteral("pass") : QStringLiteral("fail")) + checkLines(c, false).join(QLatin1Char('\n')) +
           QLatin1Char('\n');
}

QStringList structureChangedLines(const Ask& ask, bool touched)
{
    if (!touched) return {};
    const QJsonObject r = ask({{"cmd", "logic"}, {"action", "structure"}, {"op", "changed"}});
    if (!r.value(QStringLiteral("check")).isObject()) return {};
    return {r.value(QStringLiteral("check")).toObject().value(QStringLiteral("summary")).toString() + QStringLiteral(" (relations declared=true for all)")};
}

QJsonArray extendStructureTools(QJsonArray tools)
{
    for (qsizetype i = 0; i < tools.size(); ++i) {
        QJsonObject t = tools.at(i).toObject();
        const QString n = t.value(QStringLiteral("name")).toString();
        QJsonObject schema = t.value(QStringLiteral("inputSchema")).toObject();
        QJsonObject props = schema.value(QStringLiteral("properties")).toObject();
        if (n == u"relations") {
            props["declared"] = prop("boolean", QStringLiteral("Card 39L: check the relations the structure kept with the model declares (plan's structure level) "
                                                               "instead: whether each holds, by how much it fails and which objects; and each part's count."));
            t["description"] = t.value(QStringLiteral("description")).toString() +
                               QStringLiteral(" declared=true checks the relations of the structure kept with the model (symmetric, array, on, attached, inside, "
                                              "aligned, same_size).");
        } else if (n == u"check") {
            QJsonObject checks = props.value(QStringLiteral("checks")).toObject();
            QJsonObject items = checks.value(QStringLiteral("items")).toObject();
            QJsonArray en = items.value(QStringLiteral("enum")).toArray();
            en.append(QStringLiteral("structure"));
            items["enum"] = en;
            checks["items"] = items;
            props["checks"] = checks;
            t["description"] = t.value(QStringLiteral("description")).toString() +
                               QStringLiteral(" structure (card 39L): the relations and part counts of the structure kept with the model.");
        } else if (n == u"plan") {
            props["ask"] = prop("boolean", QStringLiteral("Card 39L: false: no questions about the structure's inferred parts (default: up to 3, as callouts kind ask)."));
            props["structure"] = QJsonObject{{"type", "object"}, {"description", QStringLiteral("Card 39L: the structure level given apart from steps (the same fields).")}};
            // A step's level may be "structure", with its parts and relations.
            QJsonObject steps = props.value(QStringLiteral("steps")).toObject();
            QJsonObject item = steps.value(QStringLiteral("items")).toObject();
            QJsonObject itemProps = item.value(QStringLiteral("properties")).toObject();
            QJsonObject level = itemProps.value(QStringLiteral("level")).toObject();
            QJsonArray levels = level.value(QStringLiteral("enum")).toArray();
            levels.prepend(QStringLiteral("structure"));
            level["enum"] = levels;
            level["description"] = level.value(QStringLiteral("description")).toString() + QStringLiteral(" structure (card 39L): the parts and their relations, first.");
            itemProps["level"] = level;
            itemProps["kind"] = prop("string", QStringLiteral("Card 39X, structure level: what kind of thing it is (\"armchair\", \"desk lamp\"), said first; "
                                                              "its generic parts, joints, symmetry and sizes hold unless the image clearly shows otherwise."));
            itemProps["symmetry"] = QJsonObject{{"type", QJsonArray{"string", "object"}},
                                                {"description", QStringLiteral("Card 39X, structure level: the whole's default mirror plane: \"x\" (across the YZ plane "
                                                                               "through the middle), \"x=0\", or {\"plane\": \"none\", \"basis\": \"<clear evidence>\"}. "
                                                                               "relations declared=true reports a model clearly not symmetric about it.")}};
            itemProps["strategy"] = QJsonObject{
                {"type", "object"},
                {"description", QStringLiteral("Card 39X, structure level: how the whole is formed: {approach: base surface + detail layer (the default for curved buildings, and for vehicles, products and organic bodies: their base mesh a section table made with SectionCage, then FitBase / FormHandle) | SubD box modeling | NURBS parts joined | pipes "
                                               "along a skeleton | solid cutting | revolve / extrude profiles (or a mix), why, steps: [3 to 6 big steps], "
                                               "source: \"user\" when the user gave it (then taken as given; only the numbers are yours)}. plan shows it first.")}};
            itemProps["parts"] = QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}},
                                             {"description", QStringLiteral("Structure level: [{name, role, count, seen: true | inferred: true, basis, ask, objects}].")}};
            itemProps["relations"] = QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}},
                                                 {"description", QStringLiteral("Structure level: [{type: symmetric | array | on | attached | inside | aligned | same_size, ...}].")}};
            item["properties"] = itemProps;
            steps["items"] = item;
            props["steps"] = steps;
            t["description"] = t.value(QStringLiteral("description")).toString() +
                               QStringLiteral(" Card 39L: a step {level: \"structure\", what, parts: [{name, role, count, seen: true | inferred: true, basis, ask, objects}], "
                                              "relations: [{type: symmetric | array | on | attached | inside | aligned | same_size, ...}]} before relations says what the "
                                              "parts are and how they sit together. It is checked strictly (nothing runs when it is wrong), its inferred parts are "
                                              "assumptions, and a run keeps it with the model (get_scene lists it, each object carries its part through booleans; "
                                              "relations declared=true checks it) and asks the user about up to 3 inferred parts (ask=false: none). A plan with only "
                                              "the structure level changes the structure, not the model, and lists the objects that no longer match. "
                                              "Card 39X: the structure level also says kind (what the thing is), symmetry (\"x\", or {plane: none, basis}) "
                                              "and strategy ({approach, why, steps: 3 to 6, source: ai | user}; shown as the answer's first lines), "
                                              "and a run by levels (mode=run, until_level too) is refused without one, in the plan or kept with the model; "
                                              "a preview says so.");
        } else {
            continue;
        }
        schema["properties"] = props;
        t["inputSchema"] = schema;
        tools[i] = t;
    }
    return tools;
}

}  // namespace dnmcp::logic
