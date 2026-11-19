"""Готовит небо для Unreal из HDR-панорамы Poly Haven:
  Art/Sky/sky_dome.jpg  — 4096×2048, тонмаппинг, для небесной сферы
  Art/Sky/sky_light.hdr — 1024×512, для SkyLight (свет от неба и отражения)
и печатает, где на панораме солнце. Запуск: blender -b -P Art/blender/make_sky.py"""
import math, os
import bpy
import numpy as np

ART = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
src = bpy.data.images.load(os.path.join(ART, 'PolyHaven', 'hdri', 'kloppenheim_06_puresky_4k.exr'))
w, h = src.size
px = np.empty(w * h * 4, dtype=np.float32)
src.pixels.foreach_get(px)
px = px.reshape(h, w, 4)[::-1]  # строка 0 — верх

lum = px[..., 0] * 0.2126 + px[..., 1] * 0.7152 + px[..., 2] * 0.0722
# солнце: центр масс самых ярких пикселей верхней полусферы
top = lum[: h // 2]
thr = np.quantile(top, 0.9995)
ys, xs = np.nonzero(top >= thr)
wgt = top[ys, xs]
u = float((xs * wgt).sum() / wgt.sum() + 0.5) / w
v = float((ys * wgt).sum() / wgt.sum() + 0.5) / h
print(f'SKY_SUN u={u:.4f} v={v:.4f} elevation_deg={(0.5 - v) * 180:.1f} peak={float(top.max()):.1f} thr={float(thr):.2f}')
hz = px[int(h * 0.48)].mean(axis=0)
print(f'SKY_HORIZON rgb={hz[0]:.3f},{hz[1]:.3f},{hz[2]:.3f} median_lum={float(np.median(top)):.3f}')

def save(arr, name, fmt, size):
    img = bpy.data.images.new(name, arr.shape[1], arr.shape[0], alpha=False, float_buffer=True)
    img.pixels.foreach_set(arr[::-1].astype(np.float32).ravel())
    img.scale(*size)
    s = bpy.context.scene
    s.render.image_settings.file_format = fmt
    if fmt == 'JPEG':
        s.render.image_settings.quality = 92
        s.view_settings.view_transform = 'Standard'
    img.save_render(os.path.join(ART, 'Sky', name), scene=s)

# Купол: мягкий тонмаппинг (Рейнхард по яркости), чтобы облака не выгорели
k = 0.9 / max(float(np.median(top)), 1e-3) * 0.35
rgb = px[..., :3] * k
l = lum * k
tm = rgb * ((1 + l / 16.0) / (1 + l))[..., None]
out = np.concatenate([np.clip(tm, 0, 1), np.ones((h, w, 1), np.float32)], axis=2)
save(out, 'sky_dome.jpg', 'JPEG', (4096, 2048))
# Свет: HDR, солнце приглушено (его даёт направленный свет)
hdr = px.copy()
hdr[..., :3] = np.minimum(hdr[..., :3], 8.0)
save(hdr, 'sky_light.hdr', 'HDR', (1024, 512))
print('SKY_OK')
