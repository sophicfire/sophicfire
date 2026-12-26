# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
# Card USD-IN: a small scene written by Blender as USD, for the reading test tests/mcp/test_usd_import_live.py. Run by
# that test in a Blender of its own, in the background, never in a Blender the user has open:
#   Blender -b --factory-startup --python tests/mcp/usd_blender_scene.py -- <folder>
# Every size is known on paper (metres, Z up).
import bpy, sys, math
out = sys.argv[sys.argv.index("--") + 1]
bpy.ops.wm.read_factory_settings(use_empty=True)
def mat(name, rgba, metallic=0.0, rough=0.5):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes.get("Principled BSDF")
    b.inputs["Base Color"].default_value = rgba
    b.inputs["Metallic"].default_value = metallic
    b.inputs["Roughness"].default_value = rough
    return m
red, blue = mat("Red", (0.8, 0.1, 0.1, 1)), mat("BlueMetal", (0.1, 0.2, 0.8, 1), 1.0, 0.2)
# A cube 2 x 4 x 6 m centred at (10, 0, 3)
bpy.ops.mesh.primitive_cube_add(size=2, location=(10, 0, 3))
cube = bpy.context.object
cube.name = "Block"
cube.scale = (1, 2, 3)
cube.data.materials.append(red)
# A cylinder radius 1, height 4, 32 sides, standing at (0, 5, 2), turned 90 degrees about Z, under an empty moved by (1, 0, 0)
bpy.ops.object.empty_add(location=(1, 0, 0))
group = bpy.context.object
group.name = "Group"
bpy.ops.mesh.primitive_cylinder_add(vertices=32, radius=1, depth=4, location=(0, 5, 2), rotation=(0, 0, math.radians(90)))
cyl = bpy.context.object
cyl.name = "Post"
cyl.parent = group
cyl.data.materials.append(blue)
# Two linked copies of a small cube (one mesh, two objects)
bpy.ops.mesh.primitive_cube_add(size=1, location=(0, -5, 0.5))
a = bpy.context.object
a.name = "TileA"
b = a.copy()
b.name = "TileB"
b.location = (3, -5, 0.5)
bpy.context.collection.objects.link(b)
# A face of many sides (a disc of 12 sides)
bpy.ops.mesh.primitive_circle_add(vertices=12, radius=1, fill_type='NGON', location=(-5, 0, 0))
bpy.context.object.name = "Disc"
# A cube of 2 with a subdivision surface modifier: written as a subdivision cage of 6 faces
bpy.ops.mesh.primitive_cube_add(size=2, location=(5, 5, 1))
soft = bpy.context.object
soft.name = "Soft"
soft.modifiers.new("Subdivision", 'SUBSURF').levels = 2
# A light and a camera: not geometry
bpy.ops.object.light_add(type='SUN', location=(0, 0, 10))
bpy.ops.object.camera_add(location=(20, -20, 10))
# A curve: a Bezier arc
bpy.ops.curve.primitive_bezier_curve_add(location=(-5, 5, 0))
bpy.context.object.name = "Arc"
kw = dict(export_materials=True, selected_objects_only=False)
for ext in (".usda", ".usdc", ".usdz"):
    bpy.ops.wm.usd_export(filepath=out + "/scene" + ext, **kw)
print("WROTE", out)
