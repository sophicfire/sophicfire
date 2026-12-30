// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-RENDER: MCP's render_window tool (McpRenderWindow.h).
#include "McpRenderWindow.h"

#include <QBuffer>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

#include "core/RenderScene.h"

namespace dnmcp::renderwindow {

const char* const kInstructions =
    "\n\nRender window (card THREE-RENDER): render_window op=open scene=Studio|Daylight|Waterfront|Night|Coast|Island|Inland opens a window where the model is drawn "
    "by three.js in a scene, in real time, following the viewport's camera; the scene is an ES module you write (import * as THREE from "
    "'three'; addons from 'three/addons/...'; export default function setup(sf) {...}), kept in the document: render_window op=set_scene "
    "code=\"...\" sets it (one undo step) and answers its errors with line numbers and the frame rate; op=screenshot shows you the picture; "
    "op=record path=/Users/me/renders/walk.mp4 seconds=8 renders a video frame by frame (Full permission, as save_image). Metres, Y up. "
    "get_guide topic=render_window gives how to write a scene, and op=get_scene a built-in one to start from. Materials are automatic "
    "(three.js physical glass, metals, concrete, wood ... chosen from each object's building kind, the words in its name or layer, its "
    "opacity and metallic); op=materials shows which rule chose what and where it came from (scene, panel, automatic); op=material "
    "selection=selected material=copper (or ids=[..]) writes a ready material on the objects (user text material.Name, as the user's "
    "Materials panel does: saved, exported, seen by the panel; material=automatic takes it away); a three.js expression goes into the "
    "scene code instead, and sf.material(match, material) in scene code for any match (layer, name, kind, colour, ids, a function) wins "
    "over both. Glass casts light, tinted shadows in the sun (sf.glassShadows = false turns them off). The user's own images: op=material "
    "texture=/path/bricks.jpg tile=[0.24, 0.12] (normal_map=, roughness_map=, tile_rotation=) puts an image on the objects at its real "
    "size in metres (no UVs needed; user text material.Map, .TileSize); op=environment path=/path/sky.hdr intensity=1 rotation=0 "
    "background=false lights the scene with an .hdr / .exr / panorama of the user's (no downloads).";

const char* const kExampleArguments =
    "{\"op\": \"set_scene\", \"code\": \"import * as THREE from 'three';\\nexport default function setup(sf) {\\n  sf.scene.background = new THREE.Color(0xeeeeee);\\n"
    "  const sun = new THREE.DirectionalLight(0xffffff, 3);\\n  sun.castShadow = true;\\n  sf.scene.add(sun);\\n  sf.fitShadow(sun);\\n"
    "  sf.scene.add(new THREE.HemisphereLight(0xffffff, 0x888877, 1.2));\\n  sf.duration = 6;\\n  sf.onFrame((t) => sf.spin(2 * Math.PI * t / sf.duration));\\n}\"}";
const char* const kExampleNote =
    "A plain grey scene with the sun's light and shadow and a turntable over 6 seconds; the answer says whether it ran (an error's line "
    "if not) and the frame rate. Then render_window op=screenshot to look.";

const char* const kSfHelp =
    "A scene is an ES module: import * as THREE from 'three'; addons with import { Sky } from 'three/addons/objects/Sky.js' (any file "
    "of three.js 0.187's examples/jsm); export default function setup(sf) { ... } (it may be async). Metres, Y up. sf gives: sf.scene, "
    "sf.camera (follows the viewport while Follow viewport is on), sf.renderer (ACES tone mapping, sRGB, shadows on); sf.model, the "
    "model as a Group of meshes merged by material group (the automatic or sf.material choice; a fresh set of materials is "
    "made for each scene); sf.bounds (Box3), sf.center, sf.radius; sf.sun, a unit Vector3 toward the document's "
    "sun (the viewport's Shadows), or a presentation stop's; sf.onSun(fn(moving)) runs fn when it changed (a scene that copies sf.sun "
    "stays with that sun unless it copies it again there; moving: more changes follow at once), sf.bakeEnvironment(scene) draws a small scene of "
    "a sky into scene.environment again, as Daylight does; sf.views, the named views as {name, eye, target, up, fov}; sf.onFrame((t, dt) => ...) before each "
    "frame, t from 0 to sf.duration (a video renders t exactly, frame by frame); sf.duration (seconds; a recording of other length sets it); "
    "sf.fitShadow(light, {direction, radius, mapSize, bias, normalBias}) places a DirectionalLight round the model and fits its shadow "
    "(again when the model changes); sf.spin(angle) turns the model about its vertical middle line; sf.onModel(fn) runs fn again when the "
    "model changes; sf.onRender(fn) draws each frame itself, fn(camera) (post-processing: an EffectComposer with UnrealBloomPass, as the "
    "built-in Night scene does; pictures and videos use it too); sf.far, the far plane; sf.log(...). A Sky (three/addons/objects/Sky.js) is kept round the camera by the page. What "
    "the scene adds to sf.scene is taken away when another scene loads. An error leaves the model shown with plain lights; status and "
    "set_scene give the message and its line. Materials (card THREE-MAT): automatic by default (sf.autoMaterials = false turns it off); "
    "sf.material(match, material) gives the objects `match` picks any three.js material, later calls winning: match is a string (a layer "
    "name at any depth with its sublayers, a layer path 'Facade::Glass', an object name, or a building kind such as 'window'), "
    "{layer}, {name} (a string or a RegExp), {kind}, {color: '#rrggbb' or [r, g, b], tolerance: 12}, {ids: [..]}, {userText: {key: value}}, "
    "or a function (info) => bool with info {id, name, layer, userText, archKind, hex, rgb255, opacity, metallic, roughness, pane}; "
    "sf.preset(name) gives a ready material (glass, clear glass, tinted glass, frosted glass, steel, brushed steel, polished metal, "
    "stainless steel, aluminium, dark metal, copper, brass, gold, concrete, plaster, stone, marble, brick, wood, roof, water, light, "
    "plastic, rubber); sf.layers lists the layers {path, objects, triangles, color}; sf.objectsOn(match) the objects with their boxes. "
    "Merged meshes with a textured material get coordinates in metres along their surface (floors in plan, walls and curved surfaces "
    "unrolled: a texture's repeat of 1/w is one image every w metres). The user's own images (card THREE-TEX): "
    "sf.material(match, {preset: 'brick', map: '/path/bricks.jpg', normalMap, roughnessMap, aoMap, tile: [0.24, 0.12], rotation: 0}) "
    "or sf.texture(path, {tile: [w, h], rotation, colour: true}) for any material's map; sf.environment(path, {intensity, rotation, "
    "background, blur}) lights the scene with an .hdr / .exr / .jpg panorama (PMREM). Paths are the user's files (absolute, or from "
    "the 3dm's folder); the app serves only the files a material or the scene code names; one that is missing is noted and the "
    "material keeps its colour. "
    "Which material wins (card THREE-MAT2): the scene's sf.material, then the object's own (user text material.Name, a ready material's "
    "name, with its colour and material.Roughness / .Metallic / .Opacity: the Materials panel and op=material write it), then the "
    "automatic one. op=material with a ready material's name or images only writes on the objects, so it also works in a program "
    "run without windows, and an export (glTF, USD, OBJ) carries the material's pattern with it. Glass shadows: glass casts no dark shadow; the main sun's light through it is tinted by its colour (clear glass "
    "a little less light, tinted glass a coloured patch, frosted a lighter one); sf.glassShadows = false turns that off. "
    "Ready materials (card THREE-MAT3): 108 in 12 groups (op=materials lists them; sf.presets), e.g. 'low-e green glass', 'corten steel', "
    "'travertine', 'board-formed concrete', 'charred timber', 'etfe cushion', 'warm light'. "
    "Interactive mode (card THREE-PLAY): sf.play('walk' | 'scene' | {mode, at: [x, y, z] metres, yaw}) starts it, sf.play(false) ends it "
    "(Esc too; the toolbar's Walk, render_window op=play); sf.playing: 'walk', 'scene' or null. While on, OrbitControls are off and the "
    "keyboard and the mouse are the page's: sf.onKey((event, down) => ...) (event.code 'KeyW', 'Space', 'ArrowUp' ...), "
    "sf.onPointer((event) => ...) (pointerdown / pointermove / pointerup / wheel; event.locked when the pointer is captured, "
    "event.movementX then), sf.keys (a Set of the codes held), sf.onPlay((on, mode) => ...); sf.onFrame's t runs on from the start "
    "(seconds, not round sf.duration), dt the frame's seconds; keep a game's state in the module's own variables. In 'walk' "
    "sf.walker is the first-person walker (eye(), feet(), yaw, onFloor, floorBelow(point)): W A S D or the arrows, the mouse to look, "
    "Space to jump, Shift to run, steps up to 0.25 m and ramps walked, collisions with every shown object over 5 cm across. A video "
    "recorded while playing goes on from where it is.";

namespace {

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

// 2026-12-24: the scene option's values are the built-in scenes themselves (they were written out here, and Coast,
// Island and Inland, added by card ENV, were missing: a client that went by the tool's options never used them).
QJsonArray sceneNames()
{
    QJsonArray names;
    for (const std::string& n : dn::render::builtinScenes()) names.append(QString::fromStdString(n));
    return names;
}

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

QString errorLine(const QJsonObject& e)
{
    const int line = e.value(QStringLiteral("line")).toInt();
    const QString src = e.value(QStringLiteral("source")).toString();
    return e.value(QStringLiteral("text")).toString() +
           (line > 0 ? QStringLiteral(" (%1line %2)").arg(src.isEmpty() ? QString() : src + QStringLiteral(", ")).arg(line) : QString());
}

QString statusText(const QJsonObject& s)
{
    QStringList out;
    out << QStringLiteral("scene: %1").arg(s.value(QStringLiteral("scene_name")).toString().isEmpty() ? QStringLiteral("the document's code")
                                                                                                    : s.value(QStringLiteral("scene_name")).toString());
    out << QStringLiteral("fps: %1, objects: %2, triangles: %3, draw calls: %4")
               .arg(s.value(QStringLiteral("fps")).toDouble(), 0, 'f', 1)
               .arg(s.value(QStringLiteral("objects")).toInt())
               .arg(qint64(s.value(QStringLiteral("triangles")).toDouble()))
               .arg(s.value(QStringLiteral("drawCalls")).toInt());
    const QJsonObject loading = s.value(QStringLiteral("loading")).toObject();
    if (!loading.isEmpty()) out << QStringLiteral("loading: %1 of %2 objects").arg(loading.value(QStringLiteral("done")).toInt()).arg(loading.value(QStringLiteral("total")).toInt());
    out << QStringLiteral("camera: %1").arg(s.value(QStringLiteral("follow")).toBool() ? QStringLiteral("follows the viewport") : QStringLiteral("its own"));
    const QJsonObject se = s.value(QStringLiteral("sceneError")).toObject();
    out << (se.isEmpty() ? QStringLiteral("scene error: none") : QStringLiteral("scene error: %1").arg(errorLine(se)));
    const QJsonObject le = s.value(QStringLiteral("lastError")).toObject();
    if (!le.isEmpty()) out << QStringLiteral("last page error: %1").arg(errorLine(le));
    if (s.contains(QStringLiteral("first_picture"))) out << s.value(QStringLiteral("first_picture")).toString();
    QStringList missing;  // card THREE-TEX
    for (const auto& v : s.value(QStringLiteral("missingImages")).toArray()) missing << v.toString();
    if (!missing.isEmpty()) out << QStringLiteral("images not found (the material keeps its colour): ") + missing.join(QStringLiteral(", "));
    if (s.contains(QStringLiteral("live"))) out << s.value(QStringLiteral("live")).toString();
    const QJsonArray log = s.value(QStringLiteral("messages")).toArray();
    if (!log.isEmpty()) {
        out << QStringLiteral("messages (last %1):").arg(log.size());
        for (const auto& l : log) out << QStringLiteral("  ") + l.toString();
    }
    return out.join(QLatin1Char('\n'));
}

}  // namespace

QJsonObject tool()
{
    return {{"name", "render_window"},
            {"description",
             QStringLiteral("The render window: the model drawn by three.js in a scene, in real time, in the system web view (Mac). "
                            "op=open [scene=Studio|Daylight|Waterfront|Night (three.js scenes) | Coast|Island|Inland (environment scenes: a site round the "
                            "building with sea, waves, grass and trees (tropical, or temperate with a season: Inland), close views too; "
                            "get_guide topic=render_window, 'Environment scenes', says what can be set) "
                            "or code=...] opens it (the model sent by live sync, the camera following "
                            "the active viewport); op=set_scene code=\"<ES module>\" sets the document's scene (one undo step, saved in the "
                            "3dm), loads it and answers its errors with line numbers (none: 'no errors') and the frame rate; op=get_scene gives "
                            "the scene's code and what sf offers; op=screenshot [width= height=] the window's picture (not good enough? the look is "
                            "the scene's three.js code: get_scene, change it, set_scene, look again); op=camera follow=true|false "
                            "or view=\"named view\"; op=save_image path=.png [width= height=] and op=record path=.mp4 [seconds= (default the "
                            "scene's sf.duration) fps=30 width=1920 height=1080] write files frame by frame (Full permission, the user is asked); "
                            "op=status: frame rate, objects, triangles, errors and the page's log; op=close. Materials are automatic "
                            "(glass, metal, concrete, wood ... from each object's building kind, name, layer, opacity, metallic): op=materials "
                            "lists the groups (which rule chose each material, objects, triangles, example names and layers) and the layers; "
                            "op=material selection=selected|ids=[..] material=\"copper\" gives those objects a ready material, written on "
                            "the objects as user text material.Name (as the Materials panel does; material=automatic takes it away), or a "
                            "three.js expression written into the scene code (one undo step either way); op=materials says for each group "
                            "whether the scene, the panel or the automatic choice gave it. The user's own images: op=material texture=path "
                            "tile=[w, h] (metres one image covers; normal_map=, roughness_map=, ao_map=, tile_rotation= degrees; "
                            "texture=none takes it away) with or without material=NAME; op=environment path=.hdr|.exr|.jpg intensity= "
                            "rotation= background=true|false (path=none: none). Interactive mode (card THREE-PLAY): op=play starts a first-person "
                            "walk through the model with collisions (at=[x, y, z] the eyes, dropped onto the floor below, heading= degrees "
                            "from +x, or view=\"named view\"; default where the window's camera is), the user walking with W A S D, the "
                            "mouse, Space and Shift, Esc leaving; op=play seconds=3 keys=[\"forward\"] [turn=90] walks it for you (fixed "
                            "steps) and says where it got to (a wall stops it); op=play mode=scene gives the keyboard and the mouse to the "
                            "scene's own handlers (sf.onKey, sf.onPointer: small games); op=play on=false ends it. Presentation (card THREE-SHOW): "
                            "op=show action=list|add|update|remove|move|settings|play|goto|next|prev|state|stop|export: stops kept in the "
                            "document (one undo step each), each a named view (view=\"current\" saves the window's camera as one) with "
                            "title=, caption=, hold= seconds, transition=glide|cut|fade, glide= seconds, scene=, sun= hour (sun_to= with "
                            "animate=sun; Daylight, Waterfront and the environment follow it, Studio and Night have their own lights; the answer says when the sun is down then), layer_state= (its hidden layers hidden here only), materials={what: ready material}, animate="
                            "spin|dolly|sun, walk=true (walk here); index= is 1-based; play [from=] full screen (the user: → Space or a "
                            "click next, ← back, Esc end), goto index= [seconds= to wait] in the window, export folder= (a PNG of each "
                            "stop with its caption) and/or path=.mp4 (the whole show) or path=.pdf (storyboard sheets: each stop's picture with its "
                            "title, caption and time; paper=a4|a3|16x9 per_page=3|6|9 project= section_pages=; Full permission, the user is "
                            "asked); section= on a stop groups it with its neighbours of the same section (the user's Presentation Board shows "
                            "them so: command PresentationBoard). Physics (card THREE-PHYS, "
                            "Rapier): op=physics action=start makes every object a solid body under gravity (its mass from its volume and a "
                            "density by what it is: concrete, steel, glass, wood, brick ...), objects that touch glued (glue= strength, 0: "
                            "loose) so they come apart only when strained; the ground and objects named or on a layer like it (site, road ...) "
                            "stay fixed, or fixed=[ids or 'layer name' or {layer:, name:}]; [seconds= runs that much at once]. A model of more than 800 "
                            "objects is cut into about 200 chunks by place, each moving as one, and what stands on its lowest level is fixed "
                            "(card PHYS-FAST; bodies= sets the chunks, fast=false one body each: slow on a big model). Then action=tool "
                            "tool=remove|push|ball|blast objects=[ids] or at=[x,y,z] [direction=] [seconds=] (a wrecking ball "
                            "ball_radius= ball_speed= m/s; a blast blast_radius= blast_speed=), action=quake [amplitude= m frequency= Hz "
                            "seconds=], action=wind speed= m/s [direction=], action=run seconds= (fixed 1/60 s steps: the same every time), "
                            "pause, resume, reset (all back, made again), state, bake [layer= hide_originals=true] (a copy of each moved "
                            "object where it is now, on a new layer, one undo step), stop. Scene code is for the look (lights, materials, camera, "
                            "animation, staging: mark a ground or backdrop with sf.stage(obj)); forms the user asked for belong in the model: "
                            "build them with run_code (THREE + dn.addThree), not in the scene. Other meshes the scene adds are counted (card "
                            "SCENE-GEOM): open / set_scene / status say so, and the user sees a bar offering to add them to the model; ask the "
                            "user, then op=scene_geometry action=add (meshes on layer Render Scene, one undo step; the scene's copies hidden) or "
                            "action=keep (a scene-only prop: say so), action=list their names and sizes. Scenes: metres, Y up; "
                            "get_guide topic=render_window.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"},
                                                       {"enum", QJsonArray{"open", "set_scene", "get_scene", "materials", "material", "environment", "screenshot", "camera", "save_image", "record", "status", "close", "play", "show", "physics", "scene_geometry"}},
                                                       {"description", "What to do (default status)."}}},
                                      {"scene", QJsonObject{{"type", "string"}, {"enum", sceneNames()},
                                                          {"description", "open / set_scene: a built-in scene. Studio, Daylight, Waterfront, Night: three.js scenes. Coast, Island, "
                                                                          "Inland: environment scenes, a site round the building (sea and waves, grass, plants, weather); "
                                                                          "get_guide topic=render_window, 'Environment scenes'."}}},
                                      {"code", prop("string", QStringLiteral("open / set_scene: the scene, an ES module whose default export is setup(sf)."))},
                                      {"own_scene", prop("integer", QStringLiteral("open / set_scene: show one of the document's own scenes again, by its number (get_scene lists them; they are kept when a built-in scene is shown)."))},
                                      {"follow", prop("boolean", QStringLiteral("camera: follow the active viewport (true) or keep the window's own camera (false)."))},
                                      {"view", prop("string", QStringLiteral("camera: show this named view (it stops following); play: start the walk there; show add/update: the stop's named view ('current': the window's camera kept as a new one)."))},
                                      {"path", prop("string", QStringLiteral("save_image (.png) / record (.mp4) / show export (.mp4 or .pdf): the file's whole path; environment: the user's .hdr, .exr or .jpg / .png panorama ('none': no environment image)."))},
                                      {"intensity", prop("number", QStringLiteral("environment: how strong its light is (default 1)."))},
                                      {"rotation", prop("number", QStringLiteral("environment: turned about the vertical, degrees."))},
                                      {"background", prop("boolean", QStringLiteral("environment: also show the image as the background (default false)."))},
                                      {"texture", prop("string", QStringLiteral("material: the colour image (the user's .png / .jpg / .webp, absolute or from the 3dm's folder; 'none' takes it away)."))},
                                      {"normal_map", prop("string", QStringLiteral("material: a normal map image."))},
                                      {"roughness_map", prop("string", QStringLiteral("material: a roughness map image."))},
                                      {"ao_map", prop("string", QStringLiteral("material: an ambient occlusion image."))},
                                      {"tile", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}},
                                                         {"description", "material: [width, height] in metres one image covers (bricks [0.24, 0.12])."}}},
                                      {"tile_rotation", prop("number", QStringLiteral("material: the image turned, degrees."))},
                                      {"width", prop("integer", QStringLiteral("screenshot, save_image, record: pixels across."))},
                                      {"height", prop("integer", QStringLiteral("screenshot, save_image, record: pixels down."))},
                                      {"seconds", prop("number", QStringLiteral("record: the length (default the scene's sf.duration, else 10); play: walk this long with keys= held; physics: run this much time (quake: how long it shakes)."))},
                                      {"on", prop("boolean", QStringLiteral("play: false ends the interactive mode (true or nothing starts it)."))},
                                      {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"walk", "scene"}},
                                                         {"description", "play: walk (the first-person walk, default) or scene (the scene's own sf.onKey / sf.onPointer)."}}},
                                      {"at", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}},
                                                       {"description", "play: where the eyes start, [x, y, z] in the model's units (dropped onto the floor below); physics tool: the point it is used at."}}},
                                      {"heading", prop("number", QStringLiteral("play: the way the walker faces, degrees from +x (90: +y)."))},
                                      {"keys", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"forward", "back", "left", "right", "run", "jump"}}}},
                                                         {"description", "play with seconds=: the keys held while walking."}}},
                                      {"turn", prop("number", QStringLiteral("play with seconds=: turn this many degrees to the left first (negative: right)."))},
                                      {"action", QJsonObject{{"type", "string"},
                                                           {"enum", QJsonArray{"list", "add", "update", "remove", "move", "settings", "play", "goto", "next", "prev", "state", "stop", "export",
                                                                               "start", "pause", "resume", "run", "reset", "tool", "quake", "wind", "bake", "keep"}},
                                                           {"description", "show: what to do with the presentation (default list); scene_geometry: list, add or keep; physics: start, pause, resume, run, reset, tool, quake, wind, state, bake, stop (default state)."}}},
                                      {"tool", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"remove", "push", "ball", "blast"}},
                                                         {"description", "physics tool: take objects away, push them, a wrecking ball at them, a blast; with neither objects= nor at= it becomes what a click in the window does."}}},
                                      {"objects", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}},
                                                            {"description", "physics tool: the objects' ids (Sophicfire's get_scene) it is used on."}}},
                                      {"direction", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}},
                                                              {"description", "physics tool (push, ball) and wind: the way, [x, y, z] in the model (default: away from the window's camera; wind from its left)."}}},
                                      {"fixed", QJsonObject{{"type", "array"},
                                                          {"description", "physics start: what stays fixed: ids, layer names or names, or {layer:, name:} (default: the ground and what is named like it)."}}},
                                      {"paused", prop("boolean", QStringLiteral("physics start: nothing moves until action=run or resume (then the same every time); default false: it runs in real time."))},
                                      {"glue", prop("number", QStringLiteral("physics start: how strongly touching objects hold together (default 1; 0: loose, 3: much stronger)."))},
                                      {"gravity", prop("number", QStringLiteral("physics start: m/s2 (default 9.81)."))},
                                      {"density", QJsonObject{{"type", "object"},
                                                            {"description", "physics start: kg/m3 by layer or name, {\"Walls\": 1900}."}}},
                                      {"amplitude", prop("number", QStringLiteral("physics quake: metres the ground moves (default 0.15)."))},
                                      {"frequency", prop("number", QStringLiteral("physics quake: shakes a second (default 1.5)."))},
                                      {"speed", prop("number", QStringLiteral("physics wind: m/s (0 stops it; default 25)."))},
                                      {"ball_radius", prop("number", QStringLiteral("physics tool=ball: the ball's radius in the model's units (default 0.6 m)."))},
                                      {"ball_speed", prop("number", QStringLiteral("physics tool=ball: m/s (default 18)."))},
                                      {"blast_radius", prop("number", QStringLiteral("physics tool=blast: its reach in the model's units (default 4 m)."))},
                                      {"blast_speed", prop("number", QStringLiteral("physics tool=blast: m/s given at its centre (default 12)."))},
                                      {"layer", prop("string", QStringLiteral("physics bake: the layer for the result (default a new 'Physics result')."))},
                                      {"hide_originals", prop("boolean", QStringLiteral("physics bake: hide the objects that moved (default true)."))},
                                      {"index", prop("integer", QStringLiteral("show: the stop's number, 1-based (add: where it goes, default at the end)."))},
                                      {"to", prop("integer", QStringLiteral("show move: the stop's new number."))},
                                      {"from", prop("integer", QStringLiteral("show play: the stop to start at (default 1)."))},
                                      {"full_screen", prop("boolean", QStringLiteral("show play: full screen (default true) or in the window."))},
                                      {"title", prop("string", QStringLiteral("show add/update: the stop's title, shown at the stop."))},
                                      {"caption", prop("string", QStringLiteral("show add/update: a caption under the title."))},
                                      {"hold", prop("number", QStringLiteral("show add/update: seconds it stays once there (default 4)."))},
                                      {"transition", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"glide", "cut", "fade"}},
                                                               {"description", "show add/update: how the camera gets there (default glide)."}}},
                                      {"glide", prop("number", QStringLiteral("show add/update: seconds of the glide or the fade (default 2.5)."))},
                                      {"sun", prop("number", QStringLiteral("show add/update: the sun's hour at the stop (14.5 is 14:30; null: as set)."))},
                                      {"sun_to", prop("number", QStringLiteral("show add/update with animate=sun: the hour the sun goes to while it stays."))},
                                      {"layer_state", prop("string", QStringLiteral("show add/update: a saved layer state; the layers it turns off are hidden in the render window at this stop."))},
                                      {"materials", QJsonObject{{"type", "object"},
                                                              {"description", "show add/update: ready materials at this stop, {what: material}, what a layer, an object's name or a word (\"glass\": \"frosted glass\")."}}},
                                      {"animate", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"none", "spin", "dolly", "sun"}},
                                                            {"description", "show add/update: what moves while it stays: a slow turn, a slow walk in, the sun going round."}}},
                                      {"walk", prop("boolean", QStringLiteral("show add/update: walk here (the user walks from the view; Enter or PageDown goes on)."))},
                                      {"autoplay", prop("boolean", QStringLiteral("show settings/add/update: goes on by itself after each stop's time (default true)."))},
                                      {"loop", prop("boolean", QStringLiteral("show settings/add/update: after the last stop, the first again."))},
                                      {"folder", prop("string", QStringLiteral("show export: a folder for a PNG of each stop."))},
                                      {"section", prop("string", QStringLiteral("show add/update: the section the stop is in (\"Arrival\"); neighbours with the same one are together. Empty: none."))},
                                      {"paper", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"a4", "a3", "16x9"}}, {"description", "show export path=.pdf: the page, lying (default a3)."}}},
                                      {"per_page", QJsonObject{{"type", "integer"}, {"enum", QJsonArray{3, 6, 9}}, {"description", "show export path=.pdf: stops on a page (default 6; 3 has room for long captions)."}}},
                                      {"project", prop("string", QStringLiteral("show export path=.pdf: the name at the top (default the file's name)."))},
                                      {"section_pages", prop("boolean", QStringLiteral("show export path=.pdf: each section starts a page (default false)."))},
                                      {"show_transitions", prop("boolean", QStringLiteral("show export path=.pdf: also say how the camera gets there (default false)."))},
                                      {"name", prop("string", QStringLiteral("show add with view=current: the new named view's name."))},
                                      {"fps", prop("integer", QStringLiteral("record: frames per second (default 30)."))},
                                      {"selection", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"selected"}},
                                                              {"description", "material: the objects selected in Sophicfire's viewport (the default when no ids)."}}},
                                      {"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}},
                                                        {"description", "material: these objects' ids (get_scene of Sophicfire, or op=materials)."}}},
                                      {"material", prop("string", QStringLiteral("material: a ready material's name ('copper', 'brushed steel', 'frosted glass'; "
                                                                                 "op=materials lists them; written on the objects), 'automatic' (taken away) or a three.js expression, e.g. new THREE.MeshPhysicalMaterial("
                                                                                 "{ color: 0x88aacc, transmission: 1, roughness: 0.1 })."))}}},
                         {"required", QJsonArray{"op"}}}}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& a)
{
    if (name != u"render_window") return std::nullopt;
    QJsonObject req = a;
    req["cmd"] = QStringLiteral("render_window");
    const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("status")).toLower();
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("render_window: ") + r.value(QStringLiteral("error")).toString(), true);
    if (op == u"screenshot") {
        QImage img;
        img.loadFromData(QByteArray::fromBase64(r.value(QStringLiteral("png")).toString().toLatin1()), "PNG");
        if (img.isNull()) return textResult(QStringLiteral("render_window: no picture came back."), true);
        if (img.width() > 1600) img = img.scaledToWidth(1600, Qt::SmoothTransformation);
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        return QJsonObject{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", r.value(QStringLiteral("text")).toString()}},
                                                  QJsonObject{{"type", "image"}, {"data", QString::fromLatin1(png.toBase64())}, {"mimeType", "image/png"}}}}};
    }
    if (op == u"get_scene") {
        const QString n = r.value(QStringLiteral("name")).toString();
        QStringList own;
        for (const auto& v : r.value(QStringLiteral("own_scenes")).toArray()) {
            const QJsonObject s = v.toObject();
            const QString from = s.value(QStringLiteral("from")).toString();
            own << QString::number(s.value(QStringLiteral("number")).toInt()) + (from.isEmpty() ? QString() : QStringLiteral(" (from %1)").arg(from)) +
                       (s.value(QStringLiteral("shown")).toBool() ? QStringLiteral(" (shown now)") : QString());
        }
        const QString kept = own.isEmpty() ? QString()
                                           : QStringLiteral(" The document's own scenes: %1; op=set_scene own_scene=<number> shows one.").arg(own.join(QStringLiteral(", ")));
        return textResult(QStringLiteral("%1\n\n%2\n\n---- the scene's code ----\n%3")
                              .arg((n.isEmpty() ? QStringLiteral("The document's own scene (code).") : QStringLiteral("The built-in scene %1 (its code below; write your own from it with set_scene).").arg(n)) + kept,
                                   QString::fromLatin1(kSfHelp), r.value(QStringLiteral("code")).toString()));
    }
    if (op == u"status") {
        if (!r.value(QStringLiteral("open")).toBool()) return textResult(r.value(QStringLiteral("text")).toString());
        return textResult(statusText(r.value(QStringLiteral("status")).toObject()));
    }
    if (op == u"materials") {
        const QJsonObject m = r.value(QStringLiteral("materials")).toObject();
        QStringList out;
        out << QStringLiteral("Materials (%1; automatic choice %2). Groups, the most triangles first:")
                   .arg(r.value(QStringLiteral("scene")).toString().isEmpty() ? QStringLiteral("the document's scene code") : QStringLiteral("scene ") + r.value(QStringLiteral("scene")).toString(),
                        m.value(QStringLiteral("auto")).toBool() ? QStringLiteral("on") : QStringLiteral("off (sf.autoMaterials = false)"));
        for (const auto& gv : m.value(QStringLiteral("groups")).toArray()) {
            const QJsonObject g = gv.toObject();
            QStringList names, layers;
            for (const auto& v : g.value(QStringLiteral("names")).toArray()) names << v.toString();
            for (const auto& v : g.value(QStringLiteral("layers")).toArray()) layers << (v.toString().isEmpty() ? QStringLiteral("(no layer)") : v.toString());
            out << QStringLiteral("- %1 objects, %2 triangles, from %6: %3 (%4) -> %5")
                       .arg(g.value(QStringLiteral("objects")).toInt())
                       .arg(qint64(g.value(QStringLiteral("triangles")).toDouble()))
                       .arg(g.value(QStringLiteral("rule")).toString(), g.value(QStringLiteral("why")).toString(),
                            QString::fromUtf8(QJsonDocument(g.value(QStringLiteral("material")).toObject()).toJson(QJsonDocument::Compact)))
                       .arg(g.value(QStringLiteral("source")).toString() == u"scene"    ? QStringLiteral("the scene (sf.material)")
                            : g.value(QStringLiteral("source")).toString() == u"panel"  ? QStringLiteral("the panel (user text material.Name)")
                            : g.value(QStringLiteral("source")).toString() == u"colour" ? QStringLiteral("its colour")
                                                                                         : QStringLiteral("the automatic choice"));
            if (!layers.isEmpty()) out << QStringLiteral("    layers: ") + layers.join(QStringLiteral(", "));
            if (!names.isEmpty()) out << QStringLiteral("    names: ") + names.join(QStringLiteral(", "));
            if (g.contains(QStringLiteral("ids"))) {
                QStringList ids;
                for (const auto& v : g.value(QStringLiteral("ids")).toArray()) ids << QString::number(v.toInt());
                out << QStringLiteral("    ids: ") + ids.join(QStringLiteral(", "));
            }
        }
        // 2026-12-24 (docs/commands/feedback_0_4_0.md): the choices made only from what a part is (a floor, a wall, a
        // pool), not from a material's name: the ones to check before a final picture.
        if (const QJsonArray guessed = m.value(QStringLiteral("guessed")).toArray(); !guessed.isEmpty()) {
            out << QStringLiteral("Guessed (chosen from what a part is, not from a material's name: check these before a final picture; set what is "
                                  "wrong with op=material ids=[...] material=NAME, or name the material in the object's or the layer's name):");
            for (const auto& gv : guessed) {
                const QJsonObject g = gv.toObject();
                QStringList ex, ids;
                for (const auto& v : g.value(QStringLiteral("examples")).toArray()) ex << v.toString();
                for (const auto& v : g.value(QStringLiteral("ids")).toArray()) ids << QString::number(v.toInt());
                const int n = g.value(QStringLiteral("objects")).toInt();
                out << QStringLiteral("- %1 object(s) as %2, by %3: %4; ids %5%6")
                           .arg(n)
                           .arg(g.value(QStringLiteral("material")).toString(), g.value(QStringLiteral("by")).toString(), ex.join(QStringLiteral(", ")),
                                ids.join(QStringLiteral(", ")), n > ids.size() ? QStringLiteral(" ...") : QString());
            }
        }
        const QJsonArray ov = m.value(QStringLiteral("overrides")).toArray();
        if (!ov.isEmpty()) {
            out << QStringLiteral("Overrides (sf.material, later ones win):");
            for (const auto& v : ov) out << QStringLiteral("  ") + v.toString();
        }
        out << QStringLiteral("Layers:");
        for (const auto& lv : m.value(QStringLiteral("layers")).toArray()) {
            const QJsonObject l = lv.toObject();
            out << QStringLiteral("  %1: %2 objects, %3 triangles, colour %4")
                       .arg(l.value(QStringLiteral("path")).toString().isEmpty() ? QStringLiteral("(no layer)") : l.value(QStringLiteral("path")).toString())
                       .arg(l.value(QStringLiteral("objects")).toInt())
                       .arg(qint64(l.value(QStringLiteral("triangles")).toDouble()))
                       .arg(l.value(QStringLiteral("color")).toString());
        }
        QStringList presets;
        for (const auto& v : m.value(QStringLiteral("presets")).toArray()) presets << v.toString();
        out << QStringLiteral("Ready materials (op=material material=NAME, or sf.preset(NAME)): ") + presets.join(QStringLiteral(", "));
        // Card THREE-TEX: the user's images.
        QStringList missing;
        for (const auto& v : m.value(QStringLiteral("missingTextures")).toArray()) missing << v.toString();
        for (const auto& v : m.value(QStringLiteral("missingImages")).toArray())
            if (!missing.contains(v.toString())) missing << v.toString();
        const QJsonArray images = m.value(QStringLiteral("images")).toArray();
        if (!images.isEmpty()) {
            QStringList shown;
            for (const auto& v : images) shown << QStringLiteral("%1 (%2)").arg(v.toObject().value(QStringLiteral("path")).toString(), v.toObject().value(QStringLiteral("state")).toString());
            out << QStringLiteral("Images: ") + shown.join(QStringLiteral(", "));
        }
        if (!missing.isEmpty()) out << QStringLiteral("Images not found (those materials keep their colour): ") + missing.join(QStringLiteral(", "));
        const QJsonObject env = m.value(QStringLiteral("environment")).toObject();
        if (!env.isEmpty())
            out << QStringLiteral("Environment image: %1 (intensity %2, rotation %3, background %4)")
                       .arg(env.value(QStringLiteral("path")).toString()).arg(env.value(QStringLiteral("intensity")).toDouble())
                       .arg(env.value(QStringLiteral("rotation")).toDouble()).arg(env.value(QStringLiteral("background")).toBool() ? QStringLiteral("yes") : QStringLiteral("no"));
        return textResult(out.join(QLatin1Char('\n')));
    }
    if (op == u"open" || op == u"set_scene") {
        QString t = r.value(QStringLiteral("text")).toString();
        const QJsonObject s = r.value(QStringLiteral("status")).toObject();
        const QJsonArray log = s.value(QStringLiteral("messages")).toArray();
        QStringList errors;
        for (const auto& l : log)
            if (l.toString().startsWith(QStringLiteral("error"))) errors << QStringLiteral("  ") + l.toString();
        if (!errors.isEmpty()) t += QStringLiteral("\npage errors:\n") + errors.mid(std::max<qsizetype>(0, errors.size() - 8)).join(QLatin1Char('\n'));
        if (s.contains(QStringLiteral("first_picture"))) t += QStringLiteral("\n") + s.value(QStringLiteral("first_picture")).toString();
        return textResult(t, false);
    }
    return textResult(r.value(QStringLiteral("text")).toString());
}

}  // namespace dnmcp::renderwindow
