"""Скачивает CC0-модели и материалы Poly Haven в Art/PolyHaven (glTF, текстуры 1k/2k).
Запуск: python3 Art/scripts/fetch_polyhaven.py"""
import json, os, sys, urllib.request

ROOT = os.path.join(os.path.dirname(__file__), '..', 'PolyHaven')
MODELS = [
    'modular_urban_apartments_facade', 'modular_factory_facade', 'modular_fire_escape', 'rollershutter_door',
    'barrel_03', 'Barrel_01', 'Barrel_02', 'old_military_crate', 'wooden_military_crate', 'ammo_box',
    'concrete_road_barrier', 'concrete_road_barrier_02', 'coast_rocks_01', 'coast_rocks_02', 'coast_land_rocks_02',
    'old_tyre', 'street_lamp_01', 'metal_jerrycan_green', 'propane_tank', 'modular_electricity_poles',
    'ocean_buoy', 'lifebuoy', 'modular_wooden_pier', 'covered_car', 'utility_box_01', 'fire_hydrant',
    'old_military_compressor', 'exterior_aircon_unit',
]
TEXTURES = ['green_metal_rust', 'rusty_metal_02', 'brown_mud_02', 'asphalt_02', 'concrete_floor_worn_001',
            'aerial_grass_rock', 'dirty_concrete', 'box_profile_metal_sheet', 'road_damaged']
HDRIS = ['kloppenheim_06_puresky']

def get(url):
    req = urllib.request.Request(url, headers={'User-Agent': 'RustTide-asset-fetch/1.0'})
    with urllib.request.urlopen(req, timeout=60) as r:
        return r.read()

def save(url, path):
    if os.path.exists(path):
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    data = get(url)
    with open(path, 'wb') as f:
        f.write(data)

for name in MODELS:
    files = json.loads(get(f'https://api.polyhaven.com/files/{name}'))
    g = files['gltf']['1k']['gltf']
    base = os.path.join(ROOT, 'models', name)
    save(g['url'], os.path.join(base, os.path.basename(g['url'])))
    for rel, info in g.get('include', {}).items():
        save(info['url'], os.path.join(base, rel))
    print('модель  ', name, flush=True)

for name in TEXTURES:
    files = json.loads(get(f'https://api.polyhaven.com/files/{name}'))
    for m, file in {'Diffuse': 'color', 'nor_gl': 'normal', 'Rough': 'rough', 'AO': 'ao', 'arm': 'arm'}.items():
        url = files.get(m, {}).get('2k', {}).get('png', {}).get('url') or files.get(m, {}).get('2k', {}).get('jpg', {}).get('url')
        if url:
            save(url, os.path.join(ROOT, 'textures', name, f'{file}{os.path.splitext(url)[1]}'))
    print('текстура', name, flush=True)

for name in HDRIS:
    files = json.loads(get(f'https://api.polyhaven.com/files/{name}'))
    url = files['hdri']['4k']['exr']['url']
    save(url, os.path.join(ROOT, 'hdri', f'{name}_4k.exr'))
    print('небо    ', name, flush=True)
