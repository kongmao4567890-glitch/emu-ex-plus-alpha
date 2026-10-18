#!/usr/bin/env python3
# Draws the on-screen controls skins for every system. Each system's button
# layout is read from its src/main/AppMeta.cc (the gpImageCoords() rects of
# vControllerAssetDesc()), and every style is drawn into an atlas of the same
# layout at twice the size: res/overlays/gpOverlay-<style>.png next to the
# system's own gpOverlay.png (NES & GBC share EmuFramework's NES-style one).
#
# usage: makeSkins.py <repo root> [preview.png]
# needs Pillow

import os, re, sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont

SS = 4      # supersampling
SCALE = 2   # output size vs the original atlas
FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'

LABELS = {
    'a': 'A', 'b': 'B', 'c': 'C', 'd': 'D', 'x': 'X', 'y': 'Y', 'z': 'Z', 'l': 'L', 'r': 'R',
    'ab': 'AB', 'abc': 'ABC', 'rb': 'RB', 'select': 'Select', 'start': 'Start', 'mode': 'Mode',
    'run': 'Run', 'test': 'Test', 'pause': 'Pause', 'option': 'Option', 'option1': 'Option 1',
    'option2': 'Option 2', 'kb': 'KB', 'space': 'Space', 'swapJsPorts': 'JS Port',
    'f1': 'F1', 'f3': 'F3', 'f5': 'F5', 'f7': 'F7', 'increaseLight': 'Luma+', 'decreaseLight': 'Luma-',
    'zero': '0', 'one': '1', 'two': '2', 'three': '3', 'four': '4', 'five': '5', 'six': '6',
    'seven': '7', 'eight': '8', 'nine': '9', 'star': '*', 'pound': '#',
    'jsBtn': '', 'jsBtn1': 'B1', 'jsBtn2': 'B2', 'jsBtn3': 'B3',
    'i': 'I', 'ii': 'II', 'iii': 'III', 'iv': 'IV', 'v': 'V', 'vi': 'VI',
    'd1': '1', 'd2': '2', 'd3': '3', 'd4': '4', 'p1Diff': 'Diff 1', 'p2Diff': 'Diff 2',
    'reset': 'Reset', 'colorBW': 'Color', 'blank': '',
}

# which of a style's four face colors a button takes
ROLE = {
    'a': 0, 'i': 0, 'jsBtn': 0, 'jsBtn1': 0, 'one': 0, 'd1': 0,
    'b': 1, 'ii': 1, 'jsBtn2': 1, 'two': 1, 'd2': 1,
    'c': 2, 'x': 2, 'iii': 2, 'three': 2, 'd3': 2, 'jsBtn3': 2, 'ab': 2, 'v': 2,
    'd': 3, 'y': 3, 'z': 3, 'iv': 3, 'four': 3, 'd4': 3, 'abc': 3, 'rb': 3, 'vi': 3,
}

def rgba(h, a=255):
    h = h.lstrip('#')
    return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), a)

def inset(b, d):
    return [b[0] + d, b[1] + d, b[2] - d, b[3] - d]

def radial(size, inner, outer, center=(0.42, 0.38)):
    w, h = size
    img = Image.new('RGBA', size)
    px = img.load()
    cx, cy = w * center[0], h * center[1]
    maxd = max(w, h) * 0.75
    for y in range(h):
        for x in range(w):
            t = min(1.0, (((x - cx) ** 2 + (y - cy) ** 2) ** 0.5) / maxd)
            px[x, y] = tuple(int(inner[i] + (outer[i] - inner[i]) * t) for i in range(4))
    return img

def shape(d, b, kind, **kw):
    # circle (ellipse in its box), pill (fully round ends) or rrect (shoulder buttons)
    if kind == 'circle':
        d.ellipse(b, **kw)
    elif kind == 'pill':
        d.rounded_rectangle(b, radius=min(b[2] - b[0], b[3] - b[1]) // 2, **kw)
    else:
        d.rounded_rectangle(b, radius=min(b[2] - b[0], b[3] - b[1]) // 4, **kw)

def shape_mask(size, kind):
    m = Image.new('L', size)
    shape(ImageDraw.Draw(m), [0, 0, size[0] - 1, size[1] - 1], kind, fill=255)
    return m

def paste_masked(base, img, b, mask):
    base.alpha_composite(Image.composite(img, Image.new('RGBA', img.size), mask), (int(b[0]), int(b[1])))

def glow(base, draw_fn, color, radius):
    # blur only the coverage, then fill it with the color (no dark fringes)
    mask = Image.new('L', base.size)
    draw_fn(ImageDraw.Draw(mask), 255)
    mask = mask.filter(ImageFilter.GaussianBlur(radius))
    layer = Image.new('RGBA', base.size, color[:3] + (0,))
    layer.putalpha(mask)
    base.alpha_composite(layer)

def text(d, b, s, size, fill, shadow=None):
    if not s:
        return
    font = ImageFont.truetype(FONT, max(4, int(size)))
    l, t, r, btm = d.textbbox((0, 0), s, font=font)
    # shrink long labels to fit the button
    maxw = (b[2] - b[0]) * 0.8
    if r - l > maxw:
        font = ImageFont.truetype(FONT, max(4, int(size * maxw / (r - l))))
        l, t, r, btm = d.textbbox((0, 0), s, font=font)
    x = (b[0] + b[2]) / 2 - (r - l) / 2 - l
    y = (b[1] + b[3]) / 2 - (btm - t) / 2 - t
    if shadow:
        d.text((x + size * 0.04, y + size * 0.05), s, font=font, fill=shadow)
    d.text((x, y), s, font=font, fill=fill)

def label_size(b, label, kind):
    w, h = b[2] - b[0], b[3] - b[1]
    if kind == 'pill':
        return min(h * 0.46, w * 0.5)
    return min(w, h) * (0.44 if len(label) <= 1 else 0.36 if len(label) == 2 else 0.28)

def plus_points(b, arm):
    cx, cy = (b[0] + b[2]) / 2, (b[1] + b[3]) / 2
    hw, hh = arm / 2, arm / 2 * (b[3] - b[1]) / (b[2] - b[0])
    return [(cx - hw, b[1]), (cx + hw, b[1]), (cx + hw, cy - hh), (b[2], cy - hh), (b[2], cy + hh), (cx + hw, cy + hh),
        (cx + hw, b[3]), (cx - hw, b[3]), (cx - hw, cy + hh), (b[0], cy + hh), (b[0], cy - hh), (cx - hw, cy - hh)]

def cross(d, b, arm, fill, outline=None, width=0, radius=0):
    cx, cy = (b[0] + b[2]) / 2, (b[1] + b[3]) / 2
    hw, hh = arm / 2, arm / 2 * (b[3] - b[1]) / (b[2] - b[0])
    if fill is not None:
        for r in ([b[0], cy - hh, b[2], cy + hh], [cx - hw, b[1], cx + hw, b[3]]):
            d.rounded_rectangle(r, radius=radius, fill=fill)
    if outline is not None:
        pts = plus_points(b, arm)
        d.line(pts + [pts[0]], fill=outline, width=width, joint='curve')

def arrows(d, b, arm, fill):
    cx, cy = (b[0] + b[2]) / 2, (b[1] + b[3]) / 2
    s = arm * 0.22
    offx = (b[2] - b[0]) / 2 - arm * 0.55
    offy = (b[3] - b[1]) / 2 - arm * 0.55 * (b[3] - b[1]) / (b[2] - b[0])
    for dx, dy in ((0, -1), (1, 0), (0, 1), (-1, 0)):
        tx, ty = cx + dx * offx, cy + dy * offy
        if dx == 0:
            pts = [(tx, ty + dy * s), (tx - s, ty - dy * s * 0.4), (tx + s, ty - dy * s * 0.4)]
        else:
            pts = [(tx + dx * s, ty), (tx - dx * s * 0.4, ty - s), (tx - dx * s * 0.4, ty + s)]
        d.polygon(pts, fill=fill)

class Skin:
    faces = ['#888888'] * 4
    blank = '#888888'

    def __init__(self, size):
        self.img = Image.new('RGBA', (size[0] * SS, size[1] * SS))
        self.d = ImageDraw.Draw(self.img)

    def face_color(self, name):
        return self.blank if name == 'blank' else self.faces[ROLE.get(name, 2)]

    def save(self, path, size):
        self.img.resize(size, Image.LANCZOS).save(path, optimize=True)

def lighten(h, t):
    c = rgba(h)
    return '#%02x%02x%02x' % tuple(int(c[i] + (255 - c[i]) * t) for i in range(3))

def darken(h, t):
    c = rgba(h)
    return '#%02x%02x%02x' % tuple(int(c[i] * (1 - t)) for i in range(3))

# 经典红白机: grey body, black cross, red buttons like the Famicom pad
class Classic(Skin):
    faces = ['#d7263d', '#d7263d', '#c0392b', '#a93226']
    blank = '#6d6d6d'

    def dpad(self, b):
        d = self.d
        d.ellipse(b, fill=rgba('#cfc9bd', 235), outline=rgba('#8d877c'), width=5 * SS)
        c = inset(b, (b[2] - b[0]) * 0.09)
        arm = (c[2] - c[0]) * 0.36
        cross(d, c, arm, rgba('#111111'), radius=8 * SS)
        arrows(d, c, arm, rgba('#5a5a5a'))

    def button(self, b, kind, name, label):
        d = self.d
        if kind == 'pill':
            shape(d, b, kind, fill=rgba('#1c1c1c'), outline=rgba('#8d877c'), width=4 * SS)
            text(d, b, label, label_size(b, label, kind), rgba('#d8d2c6'))
            return
        col = self.face_color(name)
        shape(d, b, kind, fill=rgba(darken(col, 0.55)))
        inner = inset(b, 4 * SS)
        img = radial((int(inner[2] - inner[0]), int(inner[3] - inner[1])), rgba(lighten(col, 0.35)), rgba(col))
        paste_masked(self.img, img, inner, shape_mask(img.size, kind))
        text(d, b, label, label_size(b, label, kind), rgba('#ffffff'), rgba('#00000080'))

# 透明线框: only outlines, the game stays visible
class Outline(Skin):
    line = rgba('#ffffff', 230)
    fill = rgba('#ffffff', 28)

    def dpad(self, b):
        d = self.d
        d.ellipse(b, fill=self.fill, outline=self.line, width=5 * SS)
        c = inset(b, (b[2] - b[0]) * 0.1)
        arm = (c[2] - c[0]) * 0.34
        cross(d, c, arm, rgba('#ffffff', 36), outline=self.line, width=4 * SS)
        arrows(d, c, arm, self.line)

    def button(self, b, kind, name, label):
        shape(self.d, b, kind, fill=self.fill, outline=self.line, width=(4 if kind == 'pill' else 5) * SS)
        text(self.d, b, label, label_size(b, label, kind), self.line)

# 霓虹: dark buttons with glowing colored rims
class Neon(Skin):
    faces = ['#ff2bd6', '#2bf0ff', '#b46bff', '#ff8a2b']
    blank = '#7a8cff'

    def dpad(self, b):
        d = self.d
        col = rgba('#39ff88')
        glow(self.img, lambda dd, c: dd.ellipse(b, outline=c, width=10 * SS), col, 9 * SS)
        d.ellipse(b, fill=rgba('#0a0f1e', 200), outline=col, width=4 * SS)
        c = inset(b, (b[2] - b[0]) * 0.11)
        arm = (c[2] - c[0]) * 0.34
        glow(self.img, lambda dd, cc: cross(dd, c, arm, None, outline=cc, width=8 * SS), col, 7 * SS)
        cross(d, c, arm, rgba('#0f1a2c', 230), outline=col, width=4 * SS)
        arrows(d, c, arm, col)

    def button(self, b, kind, name, label):
        d = self.d
        col = rgba('#ffd23f') if kind == 'pill' else rgba(self.face_color(name))
        w = (8 if kind == 'pill' else 10) * SS
        glow(self.img, lambda dd, c: shape(dd, b, kind, outline=c, width=w), col, (6 if kind == 'pill' else 9) * SS)
        shape(d, inset(b, 2 * SS), kind, fill=rgba('#0a0f1e', 210), outline=col, width=(3 if kind == 'pill' else 4) * SS)
        size = label_size(b, label, kind)
        if label and kind != 'pill':
            glow(self.img, lambda dd, c: text(dd, b, label, size, c), col, 5 * SS)
        text(d, b, label, size, rgba('#fff4c2') if kind == 'pill' else rgba('#ffffff'))

# 糖果: soft pastel colors
class Candy(Skin):
    faces = ['#ff6f9c', '#4fb3f0', '#9b6bf0', '#4cc38a']
    blank = '#b8b8b8'

    def dpad(self, b):
        d = self.d
        d.ellipse(b, fill=rgba('#fff7ef', 235), outline=rgba('#f2d5c4'), width=5 * SS)
        c = inset(b, (b[2] - b[0]) * 0.09)
        arm = (c[2] - c[0]) * 0.36
        cross(d, inset(c, -2 * SS), arm + 6 * SS, rgba('#5fb98f'), radius=16 * SS)
        cross(d, c, arm, rgba('#8de0b8'), radius=14 * SS)
        arrows(d, c, arm, rgba('#ffffff'))

    def button(self, b, kind, name, label):
        d = self.d
        if kind == 'pill':
            shape(d, b, kind, fill=rgba('#ffe08a'), outline=rgba('#f2b84b'), width=4 * SS)
            text(d, b, label, label_size(b, label, kind), rgba('#8a5a00'))
            return
        lo = self.face_color(name)
        shape(d, b, kind, fill=rgba(lo))
        inner = inset(b, 5 * SS)
        img = radial((int(inner[2] - inner[0]), int(inner[3] - inner[1])), rgba(lighten(lo, 0.55)), rgba(lo))
        paste_masked(self.img, img, inner, shape_mask(img.size, kind))
        text(d, b, label, label_size(b, label, kind), rgba('#ffffff'), rgba(darken(lo, 0.2)))

# 磨砂玻璃: frosted translucent white
class Glass(Skin):
    def frosted(self, b, kind):
        w, h = int(b[2] - b[0]), int(b[3] - b[1])
        img = radial((w, h), rgba('#ffffff', 120), rgba('#ffffff', 40), center=(0.35, 0.25))
        paste_masked(self.img, img, b, shape_mask((w, h), kind))
        shape(self.d, b, kind, outline=rgba('#ffffff', 170), width=3 * SS)

    def dpad(self, b):
        self.frosted(b, 'circle')
        c = inset(b, (b[2] - b[0]) * 0.1)
        arm = (c[2] - c[0]) * 0.34
        cross(self.d, c, arm, rgba('#ffffff', 90), outline=rgba('#ffffff', 200), width=3 * SS, radius=10 * SS)
        arrows(self.d, c, arm, rgba('#ffffff', 230))

    def button(self, b, kind, name, label):
        self.frosted(b, kind)
        text(self.d, b, label, label_size(b, label, kind), rgba('#ffffff', 240), rgba('#00000050'))

# 金属: brushed silver
class Metal(Skin):
    def disc(self, b, kind):
        shape(self.d, b, kind, fill=rgba('#3c4048'))
        inner = inset(b, 4 * SS)
        img = radial((int(inner[2] - inner[0]), int(inner[3] - inner[1])), rgba('#f4f6f8'), rgba('#7d838c'), center=(0.35, 0.3))
        paste_masked(self.img, img, inner, shape_mask(img.size, kind))

    def dpad(self, b):
        self.disc(b, 'circle')
        c = inset(b, (b[2] - b[0]) * 0.1)
        arm = (c[2] - c[0]) * 0.35
        cross(self.d, inset(c, -3 * SS), arm + 6 * SS, rgba('#2a2d33'), radius=10 * SS)
        cross(self.d, c, arm, rgba('#4b5059'), radius=8 * SS)
        arrows(self.d, c, arm, rgba('#c9ced6'))

    def button(self, b, kind, name, label):
        self.disc(b, kind)
        text(self.d, b, label, label_size(b, label, kind), rgba('#2a2d33'), rgba('#ffffff90'))

# 超任彩色: the Super Famicom's colored face buttons
class SuperColor(Skin):
    faces = ['#d62828', '#f2b705', '#2f6fdb', '#2a9d4b']
    blank = '#8f8f9a'

    def dpad(self, b):
        d = self.d
        d.ellipse(b, fill=rgba('#c9c9d1', 225), outline=rgba('#8e8e99'), width=5 * SS)
        c = inset(b, (b[2] - b[0]) * 0.09)
        arm = (c[2] - c[0]) * 0.36
        cross(d, c, arm, rgba('#3b3b45'), radius=8 * SS)
        arrows(d, c, arm, rgba('#9a9aa6'))

    def button(self, b, kind, name, label):
        d = self.d
        if kind == 'pill' or name in ('l', 'r'):
            shape(d, b, kind, fill=rgba('#7d7d88'), outline=rgba('#55555e'), width=4 * SS)
            text(d, b, label, label_size(b, label, kind), rgba('#f0f0f4'))
            return
        lo = self.face_color(name)
        shape(d, b, kind, fill=rgba(darken(lo, 0.25)))
        inner = inset(b, 4 * SS)
        img = radial((int(inner[2] - inner[0]), int(inner[3] - inner[1])), rgba(lighten(lo, 0.4)), rgba(lo))
        paste_masked(self.img, img, inner, shape_mask(img.size, kind))
        text(d, b, label, label_size(b, label, kind), rgba('#ffffff'), rgba('#00000060'))

STYLES = {
    'classic': Classic, 'outline': Outline, 'neon': Neon, 'candy': Candy,
    'glass': Glass, 'metal': Metal, 'super': SuperColor,
}

# system dir -> where its gpOverlay.png lives
def overlay_dir(root, system):
    target = os.path.realpath(os.path.join(root, system, 'res/android/assets/gpOverlay.png'))
    return os.path.dirname(target)

def read_layout(path):
    src = open(path, encoding='utf-8').read()
    size = re.search(r'imageSize\{(\d+),\s*(\d+)\}', src)
    cell = re.search(r'cellSize\s*=\s*(\d+)', src)
    entries = re.findall(r'(\w+)\{AssetFileID::gamepadOverlay,\s*gpImageCoords\(\{\{([\d,\s]*)\},\s*\{(\d+),\s*(\d+)\}\}\)', src)
    buttons = []
    for name, pos, w, h in entries:
        p = [int(v) for v in pos.split(',') if v.strip()] or [0, 0]
        buttons.append((name, p[0], p[1], int(w), int(h)))
    return (int(size.group(1)), int(size.group(2))), int(cell.group(1)), buttons

def draw_system(layout, style):
    (iw, ih), cell, buttons = layout
    out = (iw * SCALE, ih * SCALE)
    skin = STYLES[style]((out[0], out[1]))
    unit = cell * SCALE * SS
    pad = 3 * SCALE * SS
    for name, x, y, w, h in buttons:
        b = inset([x * unit, y * unit, (x + w) * unit, (y + h) * unit], pad)
        if name == 'dpad':
            skin.dpad(b)
            continue
        kind = 'pill' if w > h else 'rrect' if name in ('l', 'r') else 'circle'
        skin.button(b, kind, name, LABELS.get(name, name.upper()))
    return skin, out

def main():
    root = sys.argv[1]
    systems = sorted(d for d in os.listdir(root) if os.path.isfile(os.path.join(root, d, 'src/main/AppMeta.cc')))
    done = {}
    previews = []
    for system in systems:
        ovdir = overlay_dir(root, system)
        layout = read_layout(os.path.join(root, system, 'src/main/AppMeta.cc'))
        if not layout[2]:
            continue
        if ovdir not in done:
            for style in STYLES:
                skin, out = draw_system(layout, style)
                skin.save(os.path.join(ovdir, f'gpOverlay-{style}.png'), out)
            done[ovdir] = system
            print('drew', system, '->', os.path.relpath(ovdir, root))
            previews.append((system, ovdir))
        # the system's assets link to its skins
        assets = os.path.join(root, system, 'res/android/assets')
        for style in STYLES:
            link = os.path.join(assets, f'gpOverlay-{style}.png')
            rel = os.path.relpath(os.path.join(ovdir, f'gpOverlay-{style}.png'), assets)
            if os.path.lexists(link):
                os.remove(link)
            os.symlink(rel, link)
    if len(sys.argv) > 2:
        make_preview(previews, sys.argv[2])

def make_preview(previews, path):
    rows = []
    for system, ovdir in previews:
        imgs = [Image.open(os.path.join(ovdir, 'gpOverlay.png')).convert('RGBA')]
        imgs += [Image.open(os.path.join(ovdir, f'gpOverlay-{s}.png')).convert('RGBA') for s in STYLES]
        th = 160
        row = Image.new('RGBA', (th * 2 * len(imgs) + 10, th + 24), (30, 60, 90, 255))
        d = ImageDraw.Draw(row)
        d.text((4, 2), system, fill=(255, 255, 255, 255))
        for i, im in enumerate(imgs):
            w = int(im.size[0] * th / im.size[1])
            row.alpha_composite(im.resize((w, th), Image.LANCZOS), (i * th * 2 + 5, 22))
        rows.append(row)
    sheet = Image.new('RGBA', (max(r.size[0] for r in rows), sum(r.size[1] for r in rows)))
    y = 0
    for r in rows:
        sheet.alpha_composite(r, (0, y))
        y += r.size[1]
    sheet.convert('RGB').save(path)

if __name__ == '__main__':
    main()
