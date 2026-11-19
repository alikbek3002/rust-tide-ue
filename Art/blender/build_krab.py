"""
Строит танк «Краб» в Blender и экспортирует части для Unreal Engine.

Запуск (без окна):
    blender -b -P Art/blender/build_krab.py -- --render

Оси: вперёд +X, вверх +Z, метры. Так модель приходит в Unreal носом по +X.
Части с отдельной точкой вращения: корпус, башня, пушка, каток, ведущее колесо, ленивец, гусеницы.
"""
import math
import os
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.normpath(os.path.join(HERE, '..'))
TEX = os.path.join(ART, 'PolyHaven', 'textures')
HDRI = os.path.join(ART, 'PolyHaven', 'hdri', 'kloofendal_misty_morning_puresky_4k.exr')
EXPORT = os.path.join(ART, 'Export', 'Krab')
RENDERS = os.path.join(ART, 'Renders')

# Размеры, м
HULL_W = 2.1
TRACK_Y = 1.38
TRACK_W = 0.62
WHEEL_R = 0.37
WHEEL_Z = 0.43
WHEEL_XS = [-1.88 + i * 0.95 for i in range(5)]
SPROCKET = (2.42, 0.66, 0.34)  # x, z, радиус
IDLER = (-2.48, 0.62, 0.32)
TURRET_POS = Vector((-0.25, 0.0, 1.4))
GUN_POS = Vector((1.0, 0.0, 0.36))  # относительно башни


# ---------------------------------------------------------------- служебное

def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def link(obj):
    bpy.context.scene.collection.objects.link(obj)
    return obj


def mesh_obj(name, bm):
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    return link(bpy.data.objects.new(name, me))


def select_only(objs):
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]


def bevel(obj, width=0.03, segments=2, angle=35):
    m = obj.modifiers.new('Bevel', 'BEVEL')
    m.width = width
    m.segments = segments
    m.limit_method = 'ANGLE'
    m.angle_limit = math.radians(angle)
    m.harden_normals = False
    return obj


def apply_all(obj):
    select_only([obj])
    bpy.ops.object.convert(target='MESH')
    return obj


def smooth(obj, angle=40):
    select_only([obj])
    try:
        bpy.ops.object.shade_auto_smooth(angle=math.radians(angle))
        apply_all(obj)
    except Exception:
        bpy.ops.object.shade_flat()


def cube_uv(obj, size=1.5):
    select_only([obj])
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.cube_project(cube_size=size, correct_aspect=True, scale_to_bounds=False)
    bpy.ops.object.mode_set(mode='OBJECT')


def box(name, size, loc, mat, rot=(0, 0, 0), bev=0.02):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    bmesh.ops.scale(bm, vec=Vector(size), verts=bm.verts)
    o = mesh_obj(name, bm)
    o.location = loc
    o.rotation_euler = rot
    o.data.materials.append(mat)
    if bev:
        bevel(o, bev, 2)
    return o


def cylinder(name, r, depth, loc, mat, axis='Y', verts=24, r2=None, bev=0.015):
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, segments=verts, radius1=r, radius2=r if r2 is None else r2, depth=depth)
    rot = {'X': Matrix.Rotation(math.pi / 2, 4, 'Y'), 'Y': Matrix.Rotation(math.pi / 2, 4, 'X'), 'Z': Matrix.Identity(4)}[axis]
    bmesh.ops.transform(bm, matrix=rot, verts=bm.verts)
    o = mesh_obj(name, bm)
    o.location = loc
    o.data.materials.append(mat)
    if bev:
        bevel(o, bev, 2, 30)
    return o


def prism(name, pts, depth, axis, mat, bev=0.05, seg=3):
    """Многоугольник pts (2D) выдавливается на depth вдоль оси axis, по центру."""
    bm = bmesh.new()
    vs = []
    for a, b in pts:
        if axis == 'Y':  # профиль в плоскости XZ
            vs.append(bm.verts.new((a, -depth / 2, b)))
        else:  # axis == 'Z', план в плоскости XY
            vs.append(bm.verts.new((a, b, 0)))
    face = bm.faces.new(vs)
    vec = Vector((0, depth, 0)) if axis == 'Y' else Vector((0, 0, depth))
    ext = bmesh.ops.extrude_face_region(bm, geom=[face])
    bmesh.ops.translate(bm, vec=vec, verts=[e for e in ext['geom'] if isinstance(e, bmesh.types.BMVert)])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    o = mesh_obj(name, bm)
    o.data.materials.append(mat)
    bevel(o, bev, seg, 30)
    return o


def join(name, objs):
    for o in objs:
        apply_all(o)
    select_only(objs)
    bpy.ops.object.join()
    o = bpy.context.view_layer.objects.active
    o.name = name
    o.data.name = name
    return o


def set_origin(obj, point):
    """Переносит точку вращения объекта в point (мировые координаты), меш остаётся на месте."""
    mw = obj.matrix_world.copy()
    local = mw.inverted() @ Vector(point)
    obj.data.transform(Matrix.Translation(-local))
    obj.matrix_world = mw @ Matrix.Translation(local)


# ---------------------------------------------------------------- материалы

def image(path, colorspace):
    if not os.path.exists(path):
        return None
    img = bpy.data.images.load(path, check_existing=True)
    img.colorspace_settings.name = colorspace
    return img


def pbr(name, tex, tint=(1, 1, 1), metal=0.0, rough=None, scale=1.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes.get('Principled BSDF')
    bsdf.inputs['Metallic'].default_value = metal
    folder = os.path.join(TEX, tex) if tex else None
    if folder:
        coord = nt.nodes.new('ShaderNodeTexCoord')
        mapping = nt.nodes.new('ShaderNodeMapping')
        mapping.inputs['Scale'].default_value = (scale, scale, scale)
        nt.links.new(coord.outputs['UV'], mapping.inputs['Vector'])

        def tex_node(file, cs):
            for ext in ('.png', '.jpg'):
                img = image(os.path.join(folder, file + ext), cs)
                if img:
                    n = nt.nodes.new('ShaderNodeTexImage')
                    n.image = img
                    nt.links.new(mapping.outputs['Vector'], n.inputs['Vector'])
                    return n
            return None

        col = tex_node('color', 'sRGB')
        if col:
            mix = nt.nodes.new('ShaderNodeMix')
            mix.data_type = 'RGBA'
            mix.blend_type = 'MULTIPLY'
            sock = lambda coll, name: next(x for x in coll if x.name == name and x.type == 'RGBA')
            mix.inputs['Factor'].default_value = 1.0
            sock(mix.inputs, 'B').default_value = (*tint, 1)
            nt.links.new(col.outputs['Color'], sock(mix.inputs, 'A'))
            nt.links.new(sock(mix.outputs, 'Result'), bsdf.inputs['Base Color'])
        r = tex_node('rough', 'Non-Color')
        if r and rough is None:
            nt.links.new(r.outputs['Color'], bsdf.inputs['Roughness'])
        n = tex_node('normal', 'Non-Color')
        if n:
            nm = nt.nodes.new('ShaderNodeNormalMap')
            nt.links.new(n.outputs['Color'], nm.inputs['Color'])
            nt.links.new(nm.outputs['Normal'], bsdf.inputs['Normal'])
    else:
        bsdf.inputs['Base Color'].default_value = (*tint, 1)
    if rough is not None:
        bsdf.inputs['Roughness'].default_value = rough
    return m


def emissive(name, color, strength):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    bsdf = m.node_tree.nodes.get('Principled BSDF')
    bsdf.inputs['Base Color'].default_value = (*color, 1)
    bsdf.inputs['Emission Color'].default_value = (*color, 1)
    bsdf.inputs['Emission Strength'].default_value = strength
    bsdf.inputs['Roughness'].default_value = 0.1
    return m


# ---------------------------------------------------------------- части танка

def build_hull(M):
    parts = []
    profile = [(-2.7, 0.42), (2.3, 0.42), (2.88, 0.86), (2.2, 1.38), (-2.5, 1.38), (-2.82, 1.02)]
    parts.append(prism('hull_core', profile, HULL_W, 'Y', M['armor'], bev=0.05, seg=3))
    for s in (-1, 1):
        parts.append(box('fender', (5.5, TRACK_W + 0.12, 0.05), (-0.1, s * TRACK_Y, 1.36), M['armor'], bev=0.01))
        parts.append(box('mudguard', (0.6, TRACK_W + 0.12, 0.05), (2.78, s * TRACK_Y, 1.22), M['armor'], rot=(0, math.radians(32), 0), bev=0.01))
        parts.append(box('toolbox', (1.2, 0.5, 0.35), (-1.2, s * TRACK_Y, 1.56), M['armor'], bev=0.03))
        # фары и крюки
        parts.append(cylinder('headlight', 0.13, 0.16, (2.32, s * 0.78, 1.3), M['dark'], axis='X', verts=20))
        parts.append(cylinder('lens', 0.105, 0.02, (2.41, s * 0.78, 1.3), M['glass'], axis='X', verts=20, bev=0))
        parts.append(box('hook', (0.2, 0.12, 0.18), (2.62, s * 0.6, 0.62), M['dark'], bev=0.02))
        # понтон: цилиндр со скруглёнными торцами
        pont = cylinder('pontoon', 0.43, 4.6, (-0.05, s * 2.08, 1.02), M['pontoon'], axis='X', verts=32, bev=0)
        b = pont.modifiers.new('Round', 'BEVEL')
        b.width = 0.38
        b.segments = 8
        b.limit_method = 'ANGLE'
        parts.append(pont)
        for x in (-1.5, 0.0, 1.5):
            parts.append(box('arm', (0.18, 0.5, 0.1), (x, s * 1.78, 1.3), M['dark'], bev=0.01))
            bm = bmesh.new()
            bmesh.ops.create_circle(bm, cap_ends=False, segments=24, radius=0.45)
            strap = mesh_obj('strap', bm)
            strap.rotation_euler = (0, math.pi / 2, 0)
            strap.location = (x, s * 2.08, 1.02)
            strap.data.materials.append(M['dark'])
            sc = strap.modifiers.new('Band', 'SCREW')
            sc.angle = 0
            sc.screw_offset = 0.06
            sc.steps = 1
            sc.render_steps = 1
            sc.axis = 'Z'
            sk = strap.modifiers.new('Thickness', 'SOLIDIFY')
            sk.thickness = 0.03
            parts.append(strap)
    # запасные траки на лобовом листе
    for i in range(4):
        parts.append(box('spare_link', (0.16, 0.42, 0.05), (2.47, -0.75 + i * 0.5, 1.2), M['dark'], rot=(0, math.radians(-49), 0), bev=0.008))
    # канистры, выхлоп
    for y in (-0.55, 0.55):
        parts.append(box('jerrycan', (0.18, 0.42, 0.55), (-2.86, y, 1.12), M['olive'], bev=0.03))
        parts.append(cylinder('exhaust', 0.1, 0.5, (-2.45, y * 1.36, 1.45), M['dark'], axis='Z', verts=16))
    # трос по борту
    for s in (-1, 1):
        cu = bpy.data.curves.new('cable', 'CURVE')
        cu.dimensions = '3D'
        cu.bevel_depth = 0.035
        cu.bevel_resolution = 2
        sp = cu.splines.new('NURBS')
        pts = [(1.9, s * 1.07, 1.3), (0.6, s * 1.08, 1.2), (-0.8, s * 1.08, 1.24), (-2.2, s * 1.07, 1.32)]
        sp.points.add(len(pts) - 1)
        for p, c in zip(sp.points, pts):
            p.co = (*c, 1)
        sp.use_endpoint_u = True
        sp.order_u = 3
        o = link(bpy.data.objects.new('cable', cu))
        o.data.materials.append(M['dark'])
        parts.append(o)
    hull = join('SM_Krab_Hull', parts)
    cube_uv(hull, 2.0)
    smooth(hull)
    return hull


def build_turret(M):
    parts = []
    plan = [(-1.15, -0.92), (-1.15, 0.92), (0.1, 1.08), (1.02, 0.62), (1.02, -0.62), (0.1, -1.08)]
    t = prism('turret_core', plan, 0.62, 'Z', M['armor'], bev=0.09, seg=4)
    t.location.z = 0.05
    parts.append(t)
    parts.append(box('basket', (0.55, 1.7, 0.42), (-1.48, 0, 0.38), M['canvas'], bev=0.04))
    parts.append(box('basket_rim', (0.62, 1.8, 0.04), (-1.48, 0, 0.6), M['dark'], bev=0.005))
    parts.append(cylinder('cupola', 0.36, 0.26, (-0.35, 0.42, 0.85), M['armor'], axis='Z', verts=28, r2=0.33))
    hatch = cylinder('hatch', 0.3, 0.05, (-0.62, 0.42, 1.15), M['armor'], axis='Z', verts=28)
    hatch.rotation_euler = (0, math.radians(-68), 0)
    parts.append(hatch)
    for i in range(6):
        a = i / 6 * math.tau
        parts.append(box('periscope', (0.07, 0.1, 0.07), (-0.35 + math.cos(a) * 0.33, 0.42 + math.sin(a) * 0.33, 0.92), M['glass'], rot=(0, 0, a), bev=0))
    parts.append(cylinder('mg_barrel', 0.03, 1.1, (0.1, 0.42, 1.1), M['dark'], axis='X', verts=10, bev=0))
    parts.append(box('mg_body', (0.4, 0.12, 0.14), (-0.3, 0.42, 1.08), M['dark'], bev=0.01))
    parts.append(cylinder('gunner_hatch', 0.26, 0.06, (-0.5, -0.42, 0.7), M['armor'], axis='Z', verts=24))
    parts.append(box('sight', (0.3, 0.22, 0.2), (0.55, -0.52, 0.75), M['dark'], bev=0.02))
    for s in (-1, 1):
        for i in range(3):
            tube = cylinder('smoke', 0.055, 0.3, (0.55 - i * 0.12, s * (0.86 + i * 0.07), 0.55 + i * 0.03), M['dark'], axis='X', verts=12, bev=0)
            tube.rotation_euler = (s * 0.4, math.radians(-25), 0)
            parts.append(tube)
    parts.append(cylinder('antenna_base', 0.07, 0.12, (-0.9, -0.68, 0.7), M['dark'], axis='Z', verts=12))
    parts.append(cylinder('antenna', 0.012, 3.0, (-0.9, -0.68, 2.2), M['dark'], axis='Z', verts=6, r2=0.006, bev=0))
    turret = join('SM_Krab_Turret', parts)
    cube_uv(turret, 2.0)
    smooth(turret)
    turret.location = TURRET_POS
    return turret


def build_gun(M):
    parts = []
    parts.append(box('mantlet', (0.4, 0.95, 0.5), (0.12, 0, 0), M['armor'], bev=0.06))
    # ствол: профиль (x, радиус) вращается вокруг оси X
    prof = [(0.25, 0.15), (0.7, 0.15), (0.8, 0.12), (1.7, 0.115), (1.8, 0.165), (2.3, 0.165), (2.4, 0.11), (3.35, 0.1)]
    bm = bmesh.new()
    vs = [bm.verts.new((x, 0, r)) for x, r in prof]
    for a, b in zip(vs, vs[1:]):
        bm.edges.new((a, b))
    barrel = mesh_obj('barrel', bm)
    sc = barrel.modifiers.new('Lathe', 'SCREW')
    sc.axis = 'X'
    sc.steps = 32
    sc.render_steps = 32
    sc.use_merge_vertices = True
    sc.use_normal_calculate = True
    barrel.data.materials.append(M['armor'])
    parts.append(barrel)
    parts.append(box('brake', (0.38, 0.34, 0.2), (3.55, 0, 0), M['dark'], bev=0.02))
    for x in (3.47, 3.62):
        parts.append(box('slot', (0.06, 0.36, 0.08), (x, 0, 0), M['rubber'], bev=0))
    gun = join('SM_Krab_Gun', parts)
    cube_uv(gun, 1.0)
    smooth(gun, 50)
    gun.location = TURRET_POS + GUN_POS
    return gun


def build_wheel(M):
    parts = [
        cylinder('tyre', WHEEL_R, 0.22, (0, 0, 0), M['rubber'], axis='Y', verts=36, bev=0.03),
        cylinder('rim', WHEEL_R * 0.78, 0.24, (0, 0, 0), M['steel'], axis='Y', verts=36, bev=0.01),
        cylinder('hub', 0.13, 0.3, (0, 0, 0), M['dark'], axis='Y', verts=20, bev=0.02),
    ]
    for i in range(6):
        a = i / 6 * math.tau
        parts.append(cylinder('bolt', 0.025, 0.32, (math.cos(a) * 0.19, 0, math.sin(a) * 0.19), M['dark'], axis='Y', verts=8, bev=0))
    w = join('SM_Krab_RoadWheel', parts)
    cube_uv(w, 0.8)
    smooth(w)
    return w


def build_sprocket(M, name, r, teeth):
    bm = bmesh.new()
    pts = []
    n = teeth * 2
    for i in range(n):
        a = i / n * math.tau
        rr = r if i % 2 == 0 else r * 0.86
        pts.append(bm.verts.new((math.cos(a) * rr, -0.21, math.sin(a) * rr)))
    face = bm.faces.new(pts)
    ext = bmesh.ops.extrude_face_region(bm, geom=[face])
    bmesh.ops.translate(bm, vec=Vector((0, 0.42, 0)), verts=[e for e in ext['geom'] if isinstance(e, bmesh.types.BMVert)])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    gear = mesh_obj('gear', bm)
    gear.data.materials.append(M['dark'])
    bevel(gear, 0.012, 1)
    parts = [gear, cylinder('hub', r * 0.4, 0.5, (0, 0, 0), M['steel'], axis='Y', verts=20)]
    o = join(name, parts)
    cube_uv(o, 0.8)
    smooth(o)
    return o


def stadium_points(x0, x1, zc, r, n_arc=20):
    """Контур ленты гусеницы: нижняя прямая, передняя дуга, верхняя прямая, задняя дуга."""
    pts = []
    for i in range(n_arc + 1):
        a = -math.pi / 2 + i / n_arc * math.pi
        pts.append((x1 + math.cos(a) * r, zc + math.sin(a) * r))
    for i in range(n_arc + 1):
        a = math.pi / 2 + i / n_arc * math.pi
        pts.append((x0 + math.cos(a) * r, zc + math.sin(a) * r))
    return pts


def build_track(M, side):
    """Лента гусеницы. U идёт вдоль ленты (1 = 1 м), чтобы в Unreal траки бежали сдвигом текстуры."""
    pts = stadium_points(-2.48, 2.42, 0.47, 0.47)
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new('UVMap')
    half = TRACK_W / 2
    ring_out, ring_in = [], []
    for x, z in pts:
        ring_out.append((bm.verts.new((x, -half, z)), bm.verts.new((x, half, z))))
    # длина вдоль ленты
    lengths = [0.0]
    for (a, b) in zip(pts, pts[1:] + pts[:1]):
        lengths.append(lengths[-1] + math.dist(a, b))
    n = len(pts)
    for i in range(n):
        j = (i + 1) % n
        a0, a1 = ring_out[i]
        b0, b1 = ring_out[j]
        # порядок вершин даёт нормаль наружу от контура
        f = bm.faces.new((a0, a1, b1, b0))
        u0, u1 = lengths[i], lengths[i + 1]
        for loop, (u, v) in zip(f.loops, ((u0, 0), (u0, 1), (u1, 1), (u1, 0))):
            loop[uv].uv = (u, v)
    o = mesh_obj(f'SM_Krab_Track_{side}', bm)
    o.data.materials.append(M['track'])
    sol = o.modifiers.new('Thickness', 'SOLIDIFY')
    sol.thickness = 0.08
    sol.offset = -1
    apply_all(o)
    return o


# ---------------------------------------------------------------- сцена

def materials():
    return {
        'armor': pbr('M_Krab_Armor', 'green_metal_rust', tint=(0.82, 0.85, 0.74), metal=0.2, scale=0.6),
        'pontoon': pbr('M_Krab_Pontoon', 'green_metal_rust', tint=(1.0, 0.86, 0.5), metal=0.2, scale=0.6),
        'steel': pbr('M_Krab_Steel', 'rusty_metal_02', tint=(0.45, 0.43, 0.4), metal=0.6, scale=1.0),
        'dark': pbr('M_Krab_DarkSteel', 'rusty_metal_02', tint=(0.22, 0.21, 0.2), metal=0.7, scale=1.0),
        'olive': pbr('M_Krab_Olive', None, tint=(0.035, 0.045, 0.015), rough=0.6),
        'rubber': pbr('M_Krab_Rubber', None, tint=(0.02, 0.02, 0.018), rough=0.9),
        'canvas': pbr('M_Krab_Canvas', None, tint=(0.05, 0.045, 0.022), rough=0.95),
        'track': pbr('M_Krab_Track', 'rusty_metal_02', tint=(0.18, 0.17, 0.15), metal=0.7, scale=1.0),
        'glass': emissive('M_Krab_Glass', (1.0, 0.92, 0.75), 3.0),
    }


def export(objs):
    os.makedirs(EXPORT, exist_ok=True)
    for o in objs:
        select_only([o])
        loc = o.location.copy()
        o.location = (0, 0, 0)  # каждая часть в своей точке вращения
        bpy.ops.export_scene.fbx(
            filepath=os.path.join(EXPORT, o.name + '.fbx'),
            use_selection=True,
            apply_unit_scale=True,
            object_types={'MESH'},
            use_mesh_modifiers=True,
            mesh_smooth_type='FACE',
            add_leaf_bones=False,
            path_mode='STRIP',
        )
        o.location = loc
    # целиком для браузерной версии и быстрого просмотра
    select_only(objs)
    bpy.ops.export_scene.gltf(filepath=os.path.join(EXPORT, 'Krab.glb'), use_selection=True, export_format='GLB', export_apply=True)


def preview(objs):
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = 96
    scene.cycles.use_denoising = True
    try:
        prefs = bpy.context.preferences.addons['cycles'].preferences
        prefs.compute_device_type = 'METAL'
        prefs.get_devices()
        for d in prefs.devices:
            d.use = True
        scene.cycles.device = 'GPU'
    except Exception:
        pass
    scene.render.resolution_x = 1600
    scene.render.resolution_y = 900
    try:
        scene.view_settings.view_transform = 'AgX'
        scene.view_settings.look = 'AgX - Medium High Contrast'
    except Exception:
        pass

    world = bpy.data.worlds.new('World')
    scene.world = world
    world.use_nodes = True
    env = world.node_tree.nodes.new('ShaderNodeTexEnvironment')
    if os.path.exists(HDRI):
        env.image = bpy.data.images.load(HDRI)
    world.node_tree.links.new(env.outputs['Color'], world.node_tree.nodes['Background'].inputs['Color'])

    ground = bpy.data.meshes.new('ground')
    bm = bmesh.new()
    bmesh.ops.create_grid(bm, x_segments=1, y_segments=1, size=40)
    bm.to_mesh(ground)
    g = link(bpy.data.objects.new('Ground', ground))
    g.data.materials.append(pbr('M_Ground', 'brown_mud_02', scale=6))
    select_only([g])
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.unwrap()
    bpy.ops.object.mode_set(mode='OBJECT')

    sun = bpy.data.lights.new('Sun', 'SUN')
    sun.energy = 2.5
    sun.angle = math.radians(3)
    s = link(bpy.data.objects.new('Sun', sun))
    s.rotation_euler = (math.radians(50), math.radians(10), math.radians(140))

    cam_data = bpy.data.cameras.new('Cam')
    cam_data.lens = 45
    cam = link(bpy.data.objects.new('Cam', cam_data))
    scene.camera = cam
    os.makedirs(RENDERS, exist_ok=True)
    shots = {
        'krab_front34': ((8.5, -6.5, 3.2), (0.2, 0, 1.0)),
        'krab_rear34': ((-8.0, 6.0, 4.2), (0, 0, 1.0)),
    }
    for name, (pos, target) in shots.items():
        cam.location = pos
        d = Vector(target) - Vector(pos)
        cam.rotation_euler = d.to_track_quat('-Z', 'Y').to_euler()
        scene.render.filepath = os.path.join(RENDERS, name + '.png')
        bpy.ops.render.render(write_still=True)


def main():
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    reset()
    M = materials()
    hull = build_hull(M)
    turret = build_turret(M)
    gun = build_gun(M)
    wheel = build_wheel(M)
    sprocket = build_sprocket(M, 'SM_Krab_Sprocket', SPROCKET[2], 11)
    idler = build_sprocket(M, 'SM_Krab_Idler', IDLER[2], 8)
    tracks = [build_track(M, 'L'), build_track(M, 'R')]
    tracks[0].location.y = -TRACK_Y
    tracks[1].location.y = TRACK_Y

    export([hull, turret, gun, wheel, sprocket, idler, *tracks])

    if '--render' in argv:
        # Собираем танк целиком для превью: копии катков по местам
        for s in (-1, 1):
            for x in WHEEL_XS:
                for off in (-0.14, 0.14):
                    c = wheel.copy()
                    link(c)
                    c.location = (x, s * TRACK_Y + off, WHEEL_Z)
            for src, (x, z, _) in ((sprocket, SPROCKET), (idler, IDLER)):
                c = src.copy()
                link(c)
                c.location = (x, s * TRACK_Y, z)
        wheel.location = (0, 0, -50)
        sprocket.location = (0, 0, -50)
        idler.location = (0, 0, -50)
        gun.rotation_euler = (0, math.radians(-4), 0)
        preview([hull, turret, gun])
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(ART, 'blender', 'Krab.blend'))
    print('KRAB_OK')


main()
