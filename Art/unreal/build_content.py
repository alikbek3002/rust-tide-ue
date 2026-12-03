"""
Собирает контент «Ржавого прилива» внутри Unreal Editor (без окна):

    UnrealEditor-Cmd RustTide.uproject -run=pythonscript -script=Art/unreal/build_content.py -nullrhi -unattended

1. Импорт: танк (FBX), модели Poly Haven (glTF), фототекстуры, карта ряби воды.
2. Материалы: мастер PBR, рельеф из 4 слоёв, здания с окнами и следами потопа, вода с волнами, дым и огонь.
3. Экземпляры материалов для брони, стен, контейнеров, мишеней.
4. Звуки из Art/Sound (синтезирует Art/scripts/make_sounds.py), петли зациклены.
5. Пустой уровень L_Port: всё остальное строит код (ARTGameMode).
Формулы волн совпадают с RT::Wave в RTWorld.cpp.
"""
import glob
import os

import unreal

ART = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
PH = os.path.join(ART, 'PolyHaven')
MAT = '/Game/RustTide/Materials'
TEX = '/Game/RustTide/Textures'

tools = unreal.AssetToolsHelpers.get_asset_tools()
mel = unreal.MaterialEditingLibrary
eal = unreal.EditorAssetLibrary


def log(msg):
    unreal.log_warning(f'RT_BUILD: {msg}')


# ---------------------------------------------------------------- импорт

def import_files(files, dest):
    tasks = []
    for f in files:
        t = unreal.AssetImportTask()
        t.filename = f
        t.destination_path = dest
        t.automated = True
        t.replace_existing = True
        t.save = True
        tasks.append(t)
    if tasks:
        tools.import_asset_tasks(tasks)
    return [p for t in tasks for p in t.imported_object_paths]


def import_textures():
    out = {}
    for folder in sorted(glob.glob(os.path.join(PH, 'textures', '*'))):
        name = os.path.basename(folder)
        files = sorted(glob.glob(os.path.join(folder, '*.png')) + glob.glob(os.path.join(folder, '*.jpg')))
        files = [f for f in files if os.path.splitext(os.path.basename(f))[0] in ('color', 'normal', 'rough')]
        import_files(files, f'{TEX}/{name}')
        maps = {}
        for kind in ('color', 'normal', 'rough'):
            path = f'{TEX}/{name}/{kind}'
            tex = eal.load_asset(path)
            if not tex:
                continue
            if kind == 'normal':
                tex.set_editor_property('srgb', False)
                tex.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_NORMALMAP)
            elif kind == 'rough':
                tex.set_editor_property('srgb', False)
                tex.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_MASKS)
            eal.save_loaded_asset(tex)
            maps[kind] = tex
        out[name] = maps
        log(f'текстуры {name}: {sorted(maps)}')
    water = os.path.join(ART, 'Water', 'water_normal.jpg')
    import_files([water], f'{TEX}/water')
    wn = eal.load_asset(f'{TEX}/water/water_normal')
    if wn:
        wn.set_editor_property('srgb', False)
        wn.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_NORMALMAP)
        eal.save_loaded_asset(wn)
    out['water'] = {'normal': wn}
    return out


# ---------------------------------------------------------------- граф материала

class Graph:
    """Маленький помощник: узлы раскладываются столбиком, числа сами становятся константами."""

    def __init__(self, material):
        self.m = material
        self.y = 0

    def node(self, cls, **props):
        e = mel.create_material_expression(self.m, cls, -900, self.y)
        self.y += 140
        for k, v in props.items():
            e.set_editor_property(k, v)
        return e

    def val(self, v):
        if isinstance(v, (int, float)):
            return self.node(unreal.MaterialExpressionConstant, r=float(v)), ''
        if isinstance(v, tuple):
            return v
        return v, ''

    def link(self, src, dst, pin):
        e, out = self.val(src)
        # у узлов с одним входом (Mask, Abs, Frac, Sine, Saturate) вход в Unreal безымянный
        if pin == 'Input':
            pin = ''
        ok = mel.connect_material_expressions(e, out, dst, pin)
        if not ok:
            raise RuntimeError(f'не подключился {e.get_name()} → {dst.get_name()}.{pin}')

    def op(self, cls, *args, pins=('A', 'B'), **props):
        e = self.node(cls, **props)
        for a, p in zip(args, pins):
            self.link(a, e, p)
        return e

    def add(self, a, b): return self.op(unreal.MaterialExpressionAdd, a, b)
    def sub(self, a, b): return self.op(unreal.MaterialExpressionSubtract, a, b)
    def mul(self, a, b): return self.op(unreal.MaterialExpressionMultiply, a, b)
    def div(self, a, b): return self.op(unreal.MaterialExpressionDivide, a, b)
    def lerp(self, a, b, t): return self.op(unreal.MaterialExpressionLinearInterpolate, a, b, t, pins=('A', 'B', 'Alpha'))
    def maxx(self, a, b): return self.op(unreal.MaterialExpressionMax, a, b)
    def sin(self, a): return self.op(unreal.MaterialExpressionSine, a, pins=('Input',), period=6.283185)
    def sat(self, a): return self.op(unreal.MaterialExpressionSaturate, a, pins=('Input',))
    def frac(self, a): return self.op(unreal.MaterialExpressionFrac, a, pins=('Input',))
    def floor(self, a): return self.op(unreal.MaterialExpressionFloor, a, pins=('Input',))
    def abs(self, a): return self.op(unreal.MaterialExpressionAbs, a, pins=('Input',))
    def step(self, edge, x): return self.op(unreal.MaterialExpressionStep, edge, x, pins=('Y', 'X'))
    def smooth(self, lo, hi, v): return self.op(unreal.MaterialExpressionSmoothStep, lo, hi, v, pins=('Min', 'Max', 'Value'))
    def append(self, a, b): return self.op(unreal.MaterialExpressionAppendVector, a, b)
    def power(self, a, b):
        # показатель-число задаём свойством узла: так он точно попадает в степень, а не в основание
        if isinstance(b, (int, float)):
            return self.op(unreal.MaterialExpressionPower, a, pins=('Base',), const_exponent=float(b))
        return self.op(unreal.MaterialExpressionPower, a, b, pins=('Base', 'Exponent'))

    def mask(self, a, r=False, g=False, b=False, al=False):
        return self.op(unreal.MaterialExpressionComponentMask, a, pins=('Input',), r=r, g=g, b=b, a=al)

    def scalar(self, name, default):
        return self.node(unreal.MaterialExpressionScalarParameter, parameter_name=name, default_value=default)

    def vector(self, name, rgba):
        return self.node(unreal.MaterialExpressionVectorParameter, parameter_name=name, default_value=unreal.LinearColor(*rgba))

    def color(self, rgb):
        return self.node(unreal.MaterialExpressionConstant3Vector, constant=unreal.LinearColor(rgb[0], rgb[1], rgb[2], 1))

    def mpc(self, collection, name):
        return self.node(unreal.MaterialExpressionCollectionParameter, collection=collection, parameter_name=name)

    def tex(self, uv, texture, normal=False, param=None):
        cls = unreal.MaterialExpressionTextureSampleParameter2D if param else unreal.MaterialExpressionTextureSample
        # тип выборки обязан совпадать со сжатием текстуры, иначе материал не скомпилируется на телефоне
        comp = texture.get_editor_property('compression_settings')
        if comp == unreal.TextureCompressionSettings.TC_NORMALMAP:
            sampler = unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL
        elif comp == unreal.TextureCompressionSettings.TC_MASKS:
            sampler = unreal.MaterialSamplerType.SAMPLERTYPE_MASKS
        elif texture.get_editor_property('srgb'):
            sampler = unreal.MaterialSamplerType.SAMPLERTYPE_COLOR
        else:
            sampler = unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR
        props = {'texture': texture, 'sampler_type': sampler}
        if param:
            props['parameter_name'] = param
        e = self.node(cls, **props)
        if uv is not None:
            self.link(uv, e, 'UVs')
        return e

    def out(self, src, prop):
        e, o = self.val(src)
        mel.connect_material_property(e, o, prop)


def new_material(name, **props):
    path = f'{MAT}/{name}'
    if eal.does_asset_exist(path):
        eal.delete_asset(path)
    m = tools.create_asset(name, MAT, unreal.Material, unreal.MaterialFactoryNew())
    for k, v in props.items():
        m.set_editor_property(k, v)
    return m, Graph(m)


def finish(m):
    mel.layout_material_expressions(m)
    mel.recompile_material(m)
    eal.save_loaded_asset(m)


def instance(name, parent, scalars=None, vectors=None, textures=None):
    path = f'{MAT}/{name}'
    if eal.does_asset_exist(path):
        eal.delete_asset(path)
    mi = tools.create_asset(name, MAT, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    mel.set_material_instance_parent(mi, parent)
    for k, v in (scalars or {}).items():
        mel.set_material_instance_scalar_parameter_value(mi, k, v)
    for k, v in (vectors or {}).items():
        mel.set_material_instance_vector_parameter_value(mi, k, unreal.LinearColor(*v))
    for k, v in (textures or {}).items():
        if v:
            mel.set_material_instance_texture_parameter_value(mi, k, v)
    eal.save_loaded_asset(mi)
    return mi


# ---------------------------------------------------------------- материалы

def build_mpc():
    path = f'{MAT}/MPC_RT_Tide'
    if eal.does_asset_exist(path):
        return eal.load_asset(path)
    mpc = tools.create_asset('MPC_RT_Tide', MAT, unreal.MaterialParameterCollection, unreal.MaterialParameterCollectionFactoryNew())
    params = []
    for name, default in (('WaterLevel', 0.0), ('WetLine', 0.0), ('Storm', 0.0), ('WaveAmp', 1.0), ('WaveTime', 0.0)):
        p = unreal.CollectionScalarParameter()
        p.set_editor_property('parameter_name', name)
        p.set_editor_property('default_value', default)
        params.append(p)
    mpc.set_editor_property('scalar_parameters', params)
    eal.save_loaded_asset(mpc)
    return mpc


def build_master(T):
    """Мастер PBR: текстуры-параметры, оттенок, металл, масштаб UV и сдвиг U (бегущие траки)."""
    m, g = new_material('M_RT_Master')
    tc = g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=0)
    uv = g.add(g.mul(tc, g.scalar('UVScale', 1.0)), g.append(g.scalar('UOffset', 0.0), 0.0))
    col = g.tex(uv, T['rusty_metal_02']['color'], param='BaseColorTex')
    nrm = g.tex(uv, T['rusty_metal_02']['normal'], normal=True, param='NormalTex')
    rgh = g.tex(uv, T['rusty_metal_02']['rough'], param='RoughTex')
    g.out(g.mul(col, g.vector('Tint', (1, 1, 1, 1))), unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(nrm, unreal.MaterialProperty.MP_NORMAL)
    g.out(g.mul(g.mask(rgh, r=True), g.scalar('RoughnessScale', 1.0)), unreal.MaterialProperty.MP_ROUGHNESS)
    g.out(g.scalar('Metallic', 0.0), unreal.MaterialProperty.MP_METALLIC)
    g.out(g.vector('Emissive', (0, 0, 0, 1)), unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    finish(m)
    return m


def build_terrain(T, mpc):
    """Рельеф: веса слоёв в цвете вершины (R грязь, G асфальт, B бетон, A трава), мокрая полоса после отлива."""
    m, g = new_material('M_RT_Terrain', float_precision_mode=unreal.MaterialFloatPrecisionMode.MFPM_FULL)
    vc = g.node(unreal.MaterialExpressionVertexColor)
    tc = g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=0)  # метры
    layers = [('brown_mud_02', 0.2, (vc, 'R'), 0.95), ('asphalt_02', 0.18, (vc, 'G'), 0.82),
              ('concrete_floor_worn_001', 0.16, (vc, 'B'), 0.9), ('aerial_grass_rock', 0.075, (vc, 'A'), 0.97)]
    albedo = nrm = rough = None
    for name, scale, w, r in layers:
        uv = g.mul(tc, scale)
        c = g.mul(g.tex(uv, T[name]['color']), w)
        n = g.mul(g.tex(uv, T[name]['normal'], normal=True), w)
        rr = g.mul(r, w)
        albedo = c if albedo is None else g.add(albedo, c)
        nrm = n if nrm is None else g.add(nrm, n)
        rough = rr if rough is None else g.add(rough, rr)
    macro = g.mask(g.tex(g.mul(tc, 0.011), T['aerial_grass_rock']['color']), g=True)
    albedo = g.mul(albedo, g.lerp(0.3, 0.46, macro))
    wz = g.mask(g.node(unreal.MaterialExpressionWorldPosition), b=True)
    level = g.mpc(mpc, 'WaterLevel')
    wet = g.sub(1.0, g.smooth(g.add(level, 2.0), g.add(g.maxx(g.mpc(mpc, 'WetLine'), level), 30.0), wz))
    under = g.sub(1.0, g.smooth(g.sub(level, 5.0), g.add(level, 5.0), wz))
    albedo = g.mul(albedo, g.lerp(1.0, 0.5, wet))
    albedo = g.lerp(albedo, g.mul(albedo, g.color((0.75, 0.9, 0.85))), under)
    g.out(albedo, unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(g.lerp(nrm, g.color((0, 0, 1)), g.mul(wet, 0.65)), unreal.MaterialProperty.MP_NORMAL)
    g.out(g.lerp(rough, 0.5, g.mul(wet, 0.9)), unreal.MaterialProperty.MP_ROUGHNESS)
    g.out(0.25, unreal.MaterialProperty.MP_SPECULAR)
    finish(m)


def build_building(T, mpc):
    """Стены и коробки с UV по миру (без растяжения), окна по сетке 4 × 3,5 м, следы потопа на высоте шторма."""
    m, g = new_material('M_RT_Building', used_with_instanced_static_meshes=True, float_precision_mode=unreal.MaterialFloatPrecisionMode.MFPM_FULL)
    wp = g.node(unreal.MaterialExpressionWorldPosition)
    op = g.node(unreal.MaterialExpressionObjectPositionWS)
    n = g.node(unreal.MaterialExpressionVertexNormalWS)
    rel = g.div(g.sub(wp, op), 100.0)  # метры от центра объекта
    nx = g.step(0.5, g.abs(g.mask(n, r=True)))
    nz = g.step(0.5, g.abs(g.mask(n, b=True)))
    u = g.lerp(g.mask(rel, r=True), g.mask(rel, g=True), nx)
    v = g.lerp(g.mask(rel, b=True), g.mask(rel, g=True), nz)
    tile = g.scalar('TileSize', 3.0)
    uv = g.div(g.append(u, v), tile)
    col = g.tex(uv, T['dirty_concrete']['color'], param='BaseColorTex')
    nrm = g.tex(uv, T['dirty_concrete']['normal'], normal=True, param='NormalTex')
    rgh = g.tex(uv, T['dirty_concrete']['rough'], param='RoughTex')
    albedo = g.mul(col, g.vector('Tint', (1, 1, 1, 1)))

    # Крупные пятна поверх плитки, чтобы стена не выглядела обоями
    macro = g.mask(g.tex(g.mul(uv, 0.19), T['dirty_concrete']['color']), g=True)
    albedo = g.mul(albedo, g.lerp(0.78, 1.14, macro))

    # Окна: только на стенах; ячейка 4 м по горизонтали и 3,5 м по этажам от земли.
    # У каждой ячейки свой номер: по нему окно целое, выбитое или заколоченное досками.
    wall = g.mul(g.sub(1.0, nz), g.scalar('Windows', 1.0))
    floor_z = g.div(g.mask(wp, b=True), 100.0)
    uq = g.add(g.div(u, 4.0), 0.5)
    vq = g.div(floor_z, 3.5)
    uc = g.frac(uq)
    vc = g.frac(vq)
    seed = g.add(g.mul(g.mask(op, r=True), 0.00137), g.mul(g.mask(op, g=True), 0.00071))
    h = g.frac(g.add(g.add(g.mul(g.floor(uq), 0.618), g.mul(g.floor(vq), 0.371)), seed))

    def rect(u0, u1, v0, v1):
        return g.mul(g.mul(g.step(u0, uc), g.step(uc, u1)), g.mul(g.step(v0, vc), g.step(vc, v1)))

    win = g.mul(rect(0.3, 0.7, 0.3, 0.8), wall)
    frame = g.mul(rect(0.27, 0.73, 0.27, 0.83), wall)
    sill = g.mul(rect(0.25, 0.75, 0.24, 0.28), wall)
    band = g.mul(g.step(vc, 0.035), wall)
    boarded = g.step(h, 0.22)
    glassy = g.step(0.6, h)
    broken = g.sub(1.0, g.sat(g.add(boarded, glassy)))
    bars = g.mul(g.sat(g.add(rect(0.49, 0.51, 0.3, 0.8), rect(0.3, 0.7, 0.545, 0.565))), glassy)

    trim = g.color((0.42, 0.4, 0.36))
    albedo = g.mul(albedo, g.lerp(1.0, 0.7, band))
    albedo = g.lerp(albedo, trim, g.mul(g.sat(g.add(frame, sill)), 0.65))
    planks = g.mul(g.color((0.2, 0.13, 0.08)), g.lerp(0.7, 1.0, g.step(0.5, g.frac(g.mul(vc, 9.0)))))
    inside = g.add(g.add(g.mul(planks, boarded), g.mul(g.color((0.004, 0.005, 0.005)), broken)),
                   g.mul(g.lerp(g.color((0.015, 0.022, 0.03)), trim, bars), glassy))
    albedo = g.lerp(albedo, inside, win)
    win_rough = g.add(g.add(g.mul(boarded, 0.85), g.mul(broken, 0.95)), g.mul(glassy, g.lerp(0.05, 0.7, bars)))

    # Следы потопа: светлая муть ниже 4,6 м, тёмная полоса водорослей у кромки, мокрая стена ниже линии прилива
    wz = g.mask(wp, b=True)
    below = g.sub(1.0, g.smooth(455.0, 495.0, wz))
    line = g.mul(g.smooth(435.0, 470.0, wz), g.sub(1.0, g.smooth(470.0, 495.0, wz)))
    stain = g.scalar('FloodStain', 1.0)
    albedo = g.mul(albedo, g.lerp(g.color((1, 1, 1)), g.color((0.72, 0.78, 0.7)), g.mul(below, stain)))
    albedo = g.mul(albedo, g.lerp(g.color((1, 1, 1)), g.color((0.45, 0.52, 0.4)), g.mul(line, stain)))
    wet = g.sub(1.0, g.smooth(g.sub(g.mpc(mpc, 'WetLine'), 5.0), g.add(g.mpc(mpc, 'WetLine'), 15.0), wz))
    albedo = g.mul(albedo, g.lerp(1.0, 0.6, wet))

    g.out(albedo, unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(g.lerp(nrm, g.color((0, 0, 1)), win), unreal.MaterialProperty.MP_NORMAL)
    g.out(g.lerp(g.lerp(g.mask(rgh, r=True), win_rough, win), 0.25, g.mul(wet, g.sub(1.0, win))), unreal.MaterialProperty.MP_ROUGHNESS)
    g.out(g.scalar('Metallic', 0.0), unreal.MaterialProperty.MP_METALLIC)
    finish(m)
    return m


def build_water(T, mpc):
    """Вода: уровень прилива и волны (как RT::Wave), рябь, мутная толща, пена у берега, барашки в шторм."""
    # Без освещения (Unlit): цвет воды собираем сами из толщи, отражения неба и блика.
    # На телефоне (Adreno 610) освещённая полупрозрачная вода на весь экран стоила около 11 мс кадра.
    m, g = new_material('M_RT_Water',
                        blend_mode=unreal.BlendMode.BLEND_TRANSLUCENT,
                        shading_model=unreal.MaterialShadingModel.MSM_UNLIT,
                        two_sided=True, float_precision_mode=unreal.MaterialFloatPrecisionMode.MFPM_FULL)
    wp = g.node(unreal.MaterialExpressionWorldPosition)
    x = g.div(g.mask(wp, r=True), 100.0)
    z = g.div(g.mask(wp, g=True), 100.0)
    t = g.mpc(mpc, 'WaveTime')
    amp = g.mpc(mpc, 'WaveAmp')
    level = g.mpc(mpc, 'WaterLevel')
    storm = g.mpc(mpc, 'Storm')
    w1 = g.mul(g.sin(g.add(g.mul(x, 0.18), g.mul(t, 1.1))), 0.22)
    w2 = g.mul(g.sin(g.sub(g.mul(z, 0.23), g.mul(t, 0.9))), 0.18)
    w3 = g.mul(g.sin(g.add(g.mul(g.add(x, z), 0.37), g.mul(t, 1.7))), 0.08)
    wave = g.mul(g.add(g.add(w1, w2), w3), amp)  # м
    g.out(g.append(g.append(0.0, 0.0), g.add(level, g.mul(wave, 100.0))), unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)

    # Рябь: две бегущие карты нормалей
    xz = g.append(x, z)
    p1 = g.op(unreal.MaterialExpressionPanner, g.mul(xz, 0.045), t, pins=('Coordinate', 'Time'), speed_x=0.018, speed_y=0.012)
    p2 = g.op(unreal.MaterialExpressionPanner, g.mul(xz, 0.11), t, pins=('Coordinate', 'Time'), speed_x=-0.014, speed_y=0.021)
    wn = T['water']['normal']
    n1 = g.tex(p1, wn, normal=True)
    n2 = g.tex(p2, wn, normal=True)
    flat = g.lerp(0.4, 0.85, storm)
    # Вода горизонтальна, поэтому нормаль из карты можно считать мировой (x, y — наклон ряби, z — вверх)
    nrm = g.op(unreal.MaterialExpressionNormalize, g.lerp(g.color((0, 0, 1)), g.add(n1, n2), flat), pins=('Input',))

    # Глубина: в альфе вершины лежит высота дна (0,5 − дно/12)
    vc = g.node(unreal.MaterialExpressionVertexColor)
    ground = g.mul(g.sub(0.5, (vc, 'A')), 12.0)
    depth = g.sub(g.add(g.div(level, 100.0), wave), ground)
    body = g.lerp(g.color((0.035, 0.085, 0.075)), g.color((0.004, 0.026, 0.04)), g.smooth(0.0, 3.5, depth))
    noise = g.mask(g.tex(g.op(unreal.MaterialExpressionPanner, g.mul(xz, 0.21), t, pins=('Coordinate', 'Time'), speed_x=0.03, speed_y=0.0), wn), r=True)
    shore = g.mul(g.sub(1.0, g.smooth(0.0, 0.3, depth)), g.smooth(0.4, 0.7, g.add(noise, 0.15)))
    crest = g.mul(g.smooth(0.55, 0.95, g.add(g.div(wave, g.maxx(amp, 0.001)), g.mul(noise, 0.3))), storm)
    foam = g.sat(g.add(shore, crest))
    # Толща воды и пена, уже «освещённые» (яркость подобрана под солнце и небо сцены)
    base = g.lerp(g.mul(body, 1.6), g.color((0.72, 0.74, 0.72)), g.mul(foam, 0.7))
    # Отражение неба считаем сами (на телефоне нет отражений в кадре): у горизонта небо светлое, в зените тёмное.
    # Рябь наклоняет отражённый луч, поэтому вода не ровно-серая, а в тёмных и светлых полосах.
    view = g.node(unreal.MaterialExpressionCameraVectorWS)                       # от точки к камере
    ndv = g.op(unreal.MaterialExpressionDotProduct, nrm, view)
    fres = g.add(0.02, g.mul(0.98, g.power(g.sat(g.sub(1.0, g.abs(ndv))), 5.0)))  # формула Шлика
    refl = g.sub(g.mul(nrm, g.mul(ndv, 2.0)), view)                              # отражённый луч
    up = g.sat(g.mul(g.mask(refl, b=True), 2.2))
    sky = g.lerp(g.color((0.30, 0.27, 0.24)), g.color((0.035, 0.07, 0.12)), up)
    # Солнечная дорожка: блик там, где отражённый луч смотрит на солнце (направление как у света в RTIsland)
    to_sun = g.color((-0.672, -0.672, 0.309))
    glint = g.mul(g.power(g.sat(g.op(unreal.MaterialExpressionDotProduct, refl, to_sun)), 90.0), g.color((2.6, 1.7, 0.9)))
    g.out(g.add(base, g.mul(g.add(g.mul(sky, fres), glint), g.sub(1.0, foam))), unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    g.out(g.maxx(g.lerp(0.6, 0.97, g.smooth(0.0, 1.8, depth)), g.mul(foam, 0.85)), unreal.MaterialProperty.MP_OPACITY)
    finish(m)


def build_fx():
    """Дым (полупрозрачный) и огонь (свечение) для плоских клубов, повёрнутых к камере.
    Пятно мягкое: плотное в центре квадрата и тает к краям (по UV). Сила и цвет каждой частицы — из Per-Instance Custom Data."""
    def soft_spot(g, power):
        tc = g.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=0)
        c = g.sub(tc, g.append(0.5, 0.5))
        d2 = g.op(unreal.MaterialExpressionDotProduct, c, c)       # 0 в центре, 0,25 у середины края
        return g.power(g.sat(g.sub(1.0, g.mul(d2, 4.0))), power)

    m, g = new_material('M_RT_FX_Smoke', blend_mode=unreal.BlendMode.BLEND_TRANSLUCENT, shading_model=unreal.MaterialShadingModel.MSM_UNLIT,
                        two_sided=True, used_with_instanced_static_meshes=True)
    alpha = g.node(unreal.MaterialExpressionPerInstanceCustomData, data_index=0)
    col = g.node(unreal.MaterialExpressionPerInstanceCustomData3Vector, data_index=1)
    g.out(col, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    g.out(g.sat(g.mul(alpha, soft_spot(g, 1.6))), unreal.MaterialProperty.MP_OPACITY)
    finish(m)

    m, g = new_material('M_RT_FX_Fire', blend_mode=unreal.BlendMode.BLEND_ADDITIVE, shading_model=unreal.MaterialShadingModel.MSM_UNLIT,
                        two_sided=True, used_with_instanced_static_meshes=True)
    alpha = g.node(unreal.MaterialExpressionPerInstanceCustomData, data_index=0)
    col = g.node(unreal.MaterialExpressionPerInstanceCustomData3Vector, data_index=1)
    g.out(g.mul(g.mul(col, alpha), g.mul(soft_spot(g, 2.2), 1.6)), unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    finish(m)


def build_sky():
    """Небо: закатная фотопанорама Poly Haven на сфере (материал IsSky) и кубическая карта для SkyLight.
    Панорама повёрнута так, чтобы солнце стояло по азимуту −135° (спереди-слева от старта танка)."""
    import_files([os.path.join(ART, 'Sky', 'sky_dome.jpg')], '/Game/RustTide/Sky')
    import_files([os.path.join(ART, 'Sky', 'sky_light.hdr')], '/Game/RustTide/Sky')
    dome = eal.load_asset('/Game/RustTide/Sky/sky_dome')
    dome.set_editor_property('srgb', True)
    dome.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    dome.set_editor_property('lod_group', unreal.TextureGroup.TEXTUREGROUP_SKYBOX)
    dome.set_editor_property('never_stream', True)
    eal.save_loaded_asset(dome)
    log(f'небо: купол {dome.get_class().get_name()}, свет {eal.load_asset("/Game/RustTide/Sky/sky_light").get_class().get_name()}')

    m, g = new_material('M_RT_Sky', shading_model=unreal.MaterialShadingModel.MSM_UNLIT, two_sided=True, is_sky=True, float_precision_mode=unreal.MaterialFloatPrecisionMode.MFPM_FULL)
    cam = g.node(unreal.MaterialExpressionCameraPositionWS)
    wp = g.node(unreal.MaterialExpressionWorldPosition)
    d = g.op(unreal.MaterialExpressionNormalize, g.sub(wp, cam), pins=('VectorInput',))
    lon = g.op(unreal.MaterialExpressionArctangent2Fast, g.mask(d, g=True), g.mask(d, r=True), pins=('Y', 'X'))
    u = g.add(g.div(lon, 6.283185), 0.97)  # 0,5 + сдвиг, который ставит солнце на −135°
    lat = g.op(unreal.MaterialExpressionArcsineFast, g.mask(d, b=True), pins=('Input',))
    v = g.sub(0.5, g.div(lat, 3.141593))
    sky = g.tex(g.append(u, v), dome)
    g.out(g.mul(sky, g.scalar('Brightness', 2.6)), unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    finish(m)


def build_instances(T, master, building):
    def pbr(name):
        t = T[name]
        return {'BaseColorTex': t['color'], 'NormalTex': t['normal'], 'RoughTex': t['rough']}

    # Танк «Краб» (UV в FBX — примерно метры)
    instance('MI_Krab_Armor', master, {'Metallic': 0.2, 'UVScale': 0.6}, {'Tint': (0.82, 0.85, 0.74, 1)}, pbr('green_metal_rust'))
    instance('MI_Krab_Pontoon', master, {'Metallic': 0.2, 'UVScale': 0.6}, {'Tint': (1.0, 0.86, 0.5, 1)}, pbr('green_metal_rust'))
    instance('MI_Krab_Steel', master, {'Metallic': 0.6}, {'Tint': (0.45, 0.43, 0.4, 1)}, pbr('rusty_metal_02'))
    instance('MI_Krab_DarkSteel', master, {'Metallic': 0.7}, {'Tint': (0.22, 0.21, 0.2, 1)}, pbr('rusty_metal_02'))
    instance('MI_Krab_Track', master, {'Metallic': 0.7}, {'Tint': (0.18, 0.17, 0.15, 1)}, pbr('rusty_metal_02'))
    instance('MI_Krab_Olive', master, {'RoughnessScale': 0.6}, {'Tint': (0.06, 0.07, 0.03, 1)}, pbr('rusty_metal_02'))
    instance('MI_Krab_Rubber', master, {'RoughnessScale': 0.95}, {'Tint': (0.02, 0.02, 0.018, 1)}, pbr('rusty_metal_02'))
    instance('MI_Krab_Canvas', master, {'RoughnessScale': 1.0}, {'Tint': (0.08, 0.075, 0.045, 1)}, pbr('dirty_concrete'))
    instance('MI_Krab_Glass', master, {'RoughnessScale': 0.1}, {'Tint': (1, 0.92, 0.75, 1), 'Emissive': (6, 5.2, 4, 1)}, pbr('rusty_metal_02'))

    # Город и мишени
    tints = [(1.0, 0.96, 0.9, 1), (0.86, 0.9, 0.88, 1), (0.98, 0.86, 0.74, 1), (0.82, 0.83, 0.8, 1)]
    for i, tint in enumerate(tints):
        instance(f'MI_RT_Building_{i}', building, {'TileSize': 3.0, 'Windows': 1.0}, {'Tint': tint}, pbr('dirty_concrete'))
    instance('MI_RT_Roof', building, {'TileSize': 4.0, 'Windows': 0.0}, {'Tint': (0.62, 0.6, 0.56, 1)}, pbr('concrete_floor_worn_001'))
    for i, tint in enumerate([(1, 1, 1, 1), (0.85, 0.75, 0.66, 1), (0.6, 0.72, 0.74, 1), (0.95, 0.82, 0.55, 1)]):
        instance(f'MI_RT_Container_{i}', building, {'TileSize': 2.6, 'Windows': 0.0}, {'Tint': tint}, pbr('box_profile_metal_sheet'))
    instance('MI_RT_Rust', building, {'TileSize': 2.0, 'Windows': 0.0, 'Metallic': 0.6}, {'Tint': (1, 1, 1, 1)}, pbr('rusty_metal_02'))
    instance('MI_RT_Burnt', building, {'TileSize': 2.0, 'Windows': 0.0, 'FloodStain': 0.0, 'Metallic': 0.5}, {'Tint': (0.3, 0.26, 0.22, 1)}, pbr('rusty_metal_02'))
    instance('MI_RT_Flag', master, {'RoughnessScale': 0.9}, {'Tint': (0.7, 0.05, 0.03, 1)}, pbr('dirty_concrete'))
    instance('MI_RT_Tracer', master, {}, {'Tint': (0, 0, 0, 1), 'Emissive': (60, 32, 12, 1)}, pbr('rusty_metal_02'))


# ---------------------------------------------------------------- танк и модели

def import_tank():
    dest = '/Game/RustTide/Vehicles/Krab'
    import_files(sorted(glob.glob(os.path.join(ART, 'Export', 'Krab', '*.fbx'))), dest)
    for path in eal.list_assets(dest, recursive=True, include_folder=False):
        asset = eal.load_asset(path)
        if not isinstance(asset, unreal.StaticMesh):
            continue
        # Имя сетки = имя файла: SM_Krab_Hull и т. д.
        mats = asset.get_editor_property('static_materials')
        done = []
        for i, sm in enumerate(mats):
            slot = str(sm.get_editor_property('material_slot_name'))
            key = slot.replace('M_Krab_', '').split('.')[0]
            mi = eal.load_asset(f'{MAT}/MI_Krab_{key}')
            if mi:
                asset.set_material(i, mi)
        for i in range(len(mats)):
            cur = asset.get_material(i)
            done.append(cur.get_name() if cur else None)
        eal.save_loaded_asset(asset)
        log(f'танк {asset.get_name()}: материалы {done}')


def import_props():
    for folder in sorted(glob.glob(os.path.join(PH, 'models', '*'))):
        name = os.path.basename(folder)
        dest = f'/Game/RustTide/Props/{name}'
        if eal.list_assets(dest, recursive=True, include_folder=False):
            continue
        import_files(glob.glob(os.path.join(folder, '*.gltf')), dest)
        meshes = [p for p in eal.list_assets(dest, recursive=True, include_folder=False) if isinstance(eal.load_asset(p), unreal.StaticMesh)]
        log(f'модель {name}: {len(meshes)} сеток')


def build_sounds():
    """Звуки из Art/Sound (их синтезирует Art/scripts/make_sounds.py) → /Game/RustTide/Sound.
    Две петли (мотор и фон) помечаются как зацикленные; остальные — разовые."""
    dest = '/Game/RustTide/Sound'
    files = sorted(glob.glob(os.path.join(ART, 'Sound', '*.wav')))
    if not files:
        log('звуки: нет WAV в Art/Sound — запусти Art/scripts/make_sounds.py')
        return
    import_files(files, dest)
    done = []
    for f in files:
        name = os.path.splitext(os.path.basename(f))[0]
        wave = eal.load_asset(f'{dest}/{name}')
        if not isinstance(wave, unreal.SoundWave):
            log(f'звук {name}: не импортировался')
            continue
        wave.set_editor_property('looping', name.endswith('_loop'))
        eal.save_loaded_asset(wave)
        done.append(name)
    log(f'звуки: {done}')


def build_map():
    path = '/Game/RustTide/Maps/L_Port'
    if eal.does_asset_exist(path):
        return
    world = unreal.EditorLoadingAndSavingUtils.new_blank_map(False)
    unreal.EditorLoadingAndSavingUtils.save_map(world, path)
    log('уровень L_Port создан')


def main():
    T = import_textures()
    mpc = build_mpc()
    master = build_master(T)
    build_terrain(T, mpc)
    building = build_building(T, mpc)
    build_water(T, mpc)
    build_fx()
    build_sky()
    build_instances(T, master, building)
    import_tank()
    import_props()
    build_sounds()
    build_map()
    log('ГОТОВО')


main()
