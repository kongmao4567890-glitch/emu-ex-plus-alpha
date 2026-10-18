# Draws the on-screen controls skins: a 512x512 atlas in the layout of
# gpOverlay.png (cells of 64px): d-pad (0,0 4x4), A (4,0 2x2), B (6,0 2x2),
# Select (4,2 2x1), Start (4,3 2x1), AB (6,2 2x2), blank (0,4 2x2)
import sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont

SS = 4            # supersampling
SIZE = 512
CELL = 64
FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'

def rgba(h, a=255):
    h = h.lstrip('#')
    return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), a)

def box(cx, cy, w, h):
    return [cx * CELL * SS, cy * CELL * SS, (cx + w) * CELL * SS, (cy + h) * CELL * SS]

def inset(b, d):
    return [b[0] + d, b[1] + d, b[2] - d, b[3] - d]

def radial(size, inner, outer, center=(0.42, 0.38)):
    # a soft radial gradient disc of the given colors
    w, h = size
    img = Image.new('RGBA', size)
    px = img.load()
    cx, cy = w * center[0], h * center[1]
    maxd = (max(w, h) * 0.75)
    for y in range(h):
        for x in range(w):
            d = min(1.0, (((x - cx) ** 2 + (y - cy) ** 2) ** 0.5) / maxd)
            px[x, y] = tuple(int(inner[i] + (outer[i] - inner[i]) * d) for i in range(4))
    return img

def paste_masked(base, img, b, mask):
    base.alpha_composite(Image.composite(img, Image.new('RGBA', img.size), mask), (b[0], b[1]))

def ellipse_mask(size):
    m = Image.new('L', size)
    ImageDraw.Draw(m).ellipse([0, 0, size[0] - 1, size[1] - 1], fill=255)
    return m

def pill_mask(size):
    m = Image.new('L', size)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, size[0] - 1, size[1] - 1], radius=size[1] // 2, fill=255)
    return m

def glow(base, shape_draw, color, radius):
    # blur only the coverage, then fill it with the color (no dark fringes)
    mask = Image.new('L', base.size)
    shape_draw(ImageDraw.Draw(mask), 255)
    mask = mask.filter(ImageFilter.GaussianBlur(radius))
    layer = Image.new('RGBA', base.size, color[:3] + (0,))
    layer.putalpha(mask)
    base.alpha_composite(layer)

def text(d, b, s, size, fill, shadow=None):
    font = ImageFont.truetype(FONT, size)
    l, t, r, btm = d.textbbox((0, 0), s, font=font)
    x = (b[0] + b[2]) / 2 - (r - l) / 2 - l
    y = (b[1] + b[3]) / 2 - (btm - t) / 2 - t
    if shadow:
        d.text((x + size * 0.04, y + size * 0.05), s, font=font, fill=shadow)
    d.text((x, y), s, font=font, fill=fill)

def cross(d, b, arm, fill, outline=None, width=0, radius=0):
    # a plus shape inside box b, arm = arm thickness
    cx, cy = (b[0] + b[2]) / 2, (b[1] + b[3]) / 2
    h = arm / 2
    rects = [[b[0], cy - h, b[2], cy + h], [cx - h, b[1], cx + h, b[3]]]
    for r in rects:
        d.rounded_rectangle(r, radius=radius, fill=fill)
    if outline:
        # outline only the outer edge of the plus
        pts = [(cx - h, b[1]), (cx + h, b[1]), (cx + h, cy - h), (b[2], cy - h), (b[2], cy + h), (cx + h, cy + h),
            (cx + h, b[3]), (cx - h, b[3]), (cx - h, cy + h), (b[0], cy + h), (b[0], cy - h), (cx - h, cy - h)]
        d.line(pts + [pts[0]], fill=outline, width=width, joint='curve')

def arrows(d, b, arm, fill):
    # little direction triangles on the arms
    cx, cy = (b[0] + b[2]) / 2, (b[1] + b[3]) / 2
    s = arm * 0.22
    off = (b[2] - b[0]) / 2 - arm * 0.55
    for dx, dy in ((0, -1), (1, 0), (0, 1), (-1, 0)):
        tx, ty = cx + dx * off, cy + dy * off
        if dx == 0:
            pts = [(tx, ty + dy * s), (tx - s, ty - dy * s * 0.4), (tx + s, ty - dy * s * 0.4)]
        else:
            pts = [(tx + dx * s, ty), (tx - dx * s * 0.4, ty - s), (tx - dx * s * 0.4, ty + s)]
        d.polygon(pts, fill=fill)

class Skin:
    def __init__(self, name):
        self.name = name
        self.img = Image.new('RGBA', (SIZE * SS, SIZE * SS))
        self.d = ImageDraw.Draw(self.img)

    def save(self, path):
        self.img.resize((SIZE, SIZE), Image.LANCZOS).save(path)

    # each skin fills these
    def dpad(self, b): pass
    def round_button(self, b, label, color): pass
    def pill(self, b, label): pass

    def draw(self):
        S = SS
        self.dpad(inset(box(0, 0, 4, 4), 6 * S))
        self.round_button(inset(box(4, 0, 2, 2), 6 * S), 'A', 'a')
        self.round_button(inset(box(6, 0, 2, 2), 6 * S), 'B', 'b')
        self.pill(inset(box(4, 2, 2, 1), 6 * S), 'Select')
        self.pill(inset(box(4, 3, 2, 1), 6 * S), 'Start')
        self.round_button(inset(box(6, 2, 2, 2), 6 * S), 'AB', 'ab')
        self.round_button(inset(box(0, 4, 2, 2), 6 * S), '', 'blank')
        return self

# 经典红白机: grey body, black cross, red A/B like the Famicom pad
class Classic(Skin):
    def dpad(self, b):
        d = self.d
        d.ellipse(b, fill=rgba('#cfc9bd', 235), outline=rgba('#8d877c', 255), width=5 * SS)
        c = inset(b, 22 * SS)
        arm = (c[2] - c[0]) * 0.36
        cross(d, inset(c, 4 * SS), arm, rgba('#2b2b2b'), radius=6 * SS)
        cross(d, c, arm, rgba('#111111'), radius=8 * SS)
        arrows(d, c, arm, rgba('#5a5a5a'))
        d.ellipse([(c[0] + c[2]) / 2 - arm * 0.22, (c[1] + c[3]) / 2 - arm * 0.22, (c[0] + c[2]) / 2 + arm * 0.22, (c[1] + c[3]) / 2 + arm * 0.22], fill=rgba('#2a2a2a'))

    def round_button(self, b, label, kind):
        d = self.d
        d.ellipse(b, fill=rgba('#5a0a12'))
        inner = inset(b, 4 * SS)
        col = rgba('#d7263d') if kind != 'blank' else rgba('#6d6d6d')
        img = radial((inner[2] - inner[0], inner[3] - inner[1]), rgba('#ff6b7a') if kind != 'blank' else rgba('#a0a0a0'), col)
        paste_masked(self.img, img, inner, ellipse_mask(img.size))
        if label:
            text(d, b, label, int((b[2] - b[0]) * (0.36 if len(label) > 1 else 0.46)), rgba('#ffffff'), rgba('#00000080'))

    def pill(self, b, label):
        d = self.d
        d.rounded_rectangle(b, radius=(b[3] - b[1]) // 2, fill=rgba('#1c1c1c'), outline=rgba('#8d877c'), width=4 * SS)
        text(d, b, label, int((b[3] - b[1]) * 0.42), rgba('#d8d2c6'))

# 透明线框: only outlines, the game stays visible
class Outline(Skin):
    line = rgba('#ffffff', 230)
    fill = rgba('#ffffff', 28)

    def dpad(self, b):
        d = self.d
        d.ellipse(b, fill=self.fill, outline=self.line, width=5 * SS)
        c = inset(b, 26 * SS)
        arm = (c[2] - c[0]) * 0.34
        cross(d, c, arm, rgba('#ffffff', 36), outline=self.line, width=4 * SS)
        arrows(d, c, arm, self.line)

    def round_button(self, b, label, kind):
        d = self.d
        d.ellipse(b, fill=self.fill, outline=self.line, width=5 * SS)
        if label:
            text(d, b, label, int((b[2] - b[0]) * (0.34 if len(label) > 1 else 0.44)), self.line)

    def pill(self, b, label):
        d = self.d
        d.rounded_rectangle(b, radius=(b[3] - b[1]) // 2, fill=self.fill, outline=self.line, width=4 * SS)
        text(d, b, label, int((b[3] - b[1]) * 0.42), self.line)

# 霓虹: dark buttons with glowing colored rims
class Neon(Skin):
    colors = {'a': '#ff2bd6', 'b': '#2bf0ff', 'ab': '#b46bff', 'blank': '#7a8cff'}

    def dpad(self, b):
        d = self.d
        col = rgba('#39ff88')
        glow(self.img, lambda dd, c: dd.ellipse(b, outline=c, width=10 * SS), col, 9 * SS)
        d.ellipse(b, fill=rgba('#0a0f1e', 200), outline=col, width=4 * SS)
        c = inset(b, 28 * SS)
        arm = (c[2] - c[0]) * 0.34
        glow(self.img, lambda dd, cc: cross(dd, c, arm, None, outline=cc, width=8 * SS), col, 7 * SS)
        cross(d, c, arm, rgba('#0f1a2c', 230), outline=col, width=4 * SS)
        arrows(d, c, arm, col)

    def round_button(self, b, label, kind):
        d = self.d
        col = rgba(self.colors[kind])
        glow(self.img, lambda dd, c: dd.ellipse(b, outline=c, width=10 * SS), col, 9 * SS)
        d.ellipse(inset(b, 2 * SS), fill=rgba('#0a0f1e', 210), outline=col, width=4 * SS)
        if label:
            size = int((b[2] - b[0]) * (0.34 if len(label) > 1 else 0.44))
            glow(self.img, lambda dd, c: text(dd, b, label, size, c), col, 5 * SS)
            text(d, b, label, size, rgba('#ffffff'))

    def pill(self, b, label):
        d = self.d
        col = rgba('#ffd23f')
        glow(self.img, lambda dd, c: dd.rounded_rectangle(b, radius=(b[3] - b[1]) // 2, outline=c, width=8 * SS), col, 6 * SS)
        d.rounded_rectangle(b, radius=(b[3] - b[1]) // 2, fill=rgba('#0a0f1e', 210), outline=col, width=3 * SS)
        text(d, b, label, int((b[3] - b[1]) * 0.42), rgba('#fff4c2'))

# 糖果: soft pastel colors
class Candy(Skin):
    colors = {'a': ('#ffb3c7', '#ff6f9c'), 'b': ('#b3e5ff', '#4fb3f0'), 'ab': ('#d9c2ff', '#9b6bf0'), 'blank': ('#e6e6e6', '#b8b8b8')}

    def dpad(self, b):
        d = self.d
        d.ellipse(b, fill=rgba('#fff7ef', 235), outline=rgba('#f2d5c4'), width=5 * SS)
        c = inset(b, 22 * SS)
        arm = (c[2] - c[0]) * 0.36
        cross(d, inset(c, -2 * SS), arm + 6 * SS, rgba('#5fb98f'), radius=16 * SS)
        cross(d, c, arm, rgba('#8de0b8'), radius=14 * SS)
        arrows(d, c, arm, rgba('#ffffff'))

    def round_button(self, b, label, kind):
        d = self.d
        hi, lo = self.colors[kind]
        d.ellipse(b, fill=rgba(lo))
        inner = inset(b, 5 * SS)
        img = radial((inner[2] - inner[0], inner[3] - inner[1]), rgba(hi), rgba(lo))
        paste_masked(self.img, img, inner, ellipse_mask(img.size))
        if label:
            text(d, b, label, int((b[2] - b[0]) * (0.34 if len(label) > 1 else 0.44)), rgba('#ffffff'), rgba(lo))

    def pill(self, b, label):
        d = self.d
        d.rounded_rectangle(b, radius=(b[3] - b[1]) // 2, fill=rgba('#ffe08a'), outline=rgba('#f2b84b'), width=4 * SS)
        text(d, b, label, int((b[3] - b[1]) * 0.42), rgba('#8a5a00'))

# 磨砂玻璃: frosted translucent white
class Glass(Skin):
    def frosted(self, b, shape='ellipse'):
        w, h = b[2] - b[0], b[3] - b[1]
        img = radial((w, h), rgba('#ffffff', 120), rgba('#ffffff', 40), center=(0.35, 0.25))
        mask = ellipse_mask((w, h)) if shape == 'ellipse' else pill_mask((w, h))
        paste_masked(self.img, img, b, mask)

    def dpad(self, b):
        d = self.d
        self.frosted(b)
        d.ellipse(b, outline=rgba('#ffffff', 170), width=3 * SS)
        c = inset(b, 26 * SS)
        arm = (c[2] - c[0]) * 0.34
        cross(d, c, arm, rgba('#ffffff', 90), outline=rgba('#ffffff', 200), width=3 * SS, radius=10 * SS)
        arrows(d, c, arm, rgba('#ffffff', 230))

    def round_button(self, b, label, kind):
        d = self.d
        self.frosted(b)
        d.ellipse(b, outline=rgba('#ffffff', 170), width=3 * SS)
        if label:
            text(d, b, label, int((b[2] - b[0]) * (0.34 if len(label) > 1 else 0.44)), rgba('#ffffff', 240), rgba('#00000050'))

    def pill(self, b, label):
        d = self.d
        self.frosted(b, 'pill')
        d.rounded_rectangle(b, radius=(b[3] - b[1]) // 2, outline=rgba('#ffffff', 170), width=3 * SS)
        text(d, b, label, int((b[3] - b[1]) * 0.42), rgba('#ffffff', 240), rgba('#00000050'))

# 金属: brushed silver
class Metal(Skin):
    def disc(self, b):
        d = self.d
        d.ellipse(b, fill=rgba('#3c4048'))
        inner = inset(b, 4 * SS)
        img = radial((inner[2] - inner[0], inner[3] - inner[1]), rgba('#f4f6f8'), rgba('#7d838c'), center=(0.35, 0.3))
        paste_masked(self.img, img, inner, ellipse_mask(img.size))

    def dpad(self, b):
        d = self.d
        self.disc(b)
        c = inset(b, 24 * SS)
        arm = (c[2] - c[0]) * 0.35
        cross(d, inset(c, -3 * SS), arm + 6 * SS, rgba('#2a2d33'), radius=10 * SS)
        cross(d, c, arm, rgba('#4b5059'), radius=8 * SS)
        arrows(d, c, arm, rgba('#c9ced6'))

    def round_button(self, b, label, kind):
        self.disc(b)
        if label:
            text(self.d, b, label, int((b[2] - b[0]) * (0.34 if len(label) > 1 else 0.44)), rgba('#2a2d33'), rgba('#ffffff90'))

    def pill(self, b, label):
        d = self.d
        w, h = b[2] - b[0], b[3] - b[1]
        d.rounded_rectangle(b, radius=h // 2, fill=rgba('#3c4048'))
        inner = inset(b, 3 * SS)
        img = radial((inner[2] - inner[0], inner[3] - inner[1]), rgba('#eef0f3'), rgba('#8a9099'), center=(0.4, 0.2))
        paste_masked(self.img, img, inner, pill_mask(img.size))
        text(d, b, label, int(h * 0.42), rgba('#2a2d33'))

# 超任彩色: the Super Famicom's colored face buttons
class SuperColor(Skin):
    colors = {'a': ('#ff5a5a', '#c81e1e'), 'b': ('#ffe066', '#d4a106'), 'ab': ('#6be08a', '#1f9e4a'), 'blank': ('#8fb4ff', '#3d6bd6')}

    def dpad(self, b):
        d = self.d
        d.ellipse(b, fill=rgba('#c9c9d1', 225), outline=rgba('#8e8e99'), width=5 * SS)
        c = inset(b, 22 * SS)
        arm = (c[2] - c[0]) * 0.36
        cross(d, c, arm, rgba('#3b3b45'), radius=8 * SS)
        arrows(d, c, arm, rgba('#9a9aa6'))

    def round_button(self, b, label, kind):
        d = self.d
        hi, lo = self.colors[kind]
        d.ellipse(b, fill=rgba(lo))
        inner = inset(b, 4 * SS)
        img = radial((inner[2] - inner[0], inner[3] - inner[1]), rgba(hi), rgba(lo))
        paste_masked(self.img, img, inner, ellipse_mask(img.size))
        if label:
            text(d, b, label, int((b[2] - b[0]) * (0.34 if len(label) > 1 else 0.44)), rgba('#ffffff'), rgba('#00000060'))

    def pill(self, b, label):
        d = self.d
        d.rounded_rectangle(b, radius=(b[3] - b[1]) // 2, fill=rgba('#7d7d88'), outline=rgba('#55555e'), width=4 * SS)
        text(d, b, label, int((b[3] - b[1]) * 0.42), rgba('#f0f0f4'))

skins = {
    'classic': Classic, 'outline': Outline, 'neon': Neon, 'candy': Candy,
    'glass': Glass, 'metal': Metal, 'super': SuperColor,
}

if __name__ == '__main__':
    out = sys.argv[1]
    for key, cls in skins.items():
        cls(key).draw().save(f'{out}/gpOverlay-{key}.png')
        print('wrote', key)
