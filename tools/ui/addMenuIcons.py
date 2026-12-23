#!/usr/bin/env python3
# Draws Lucide (ISC license, see EmuFramework/res/ui/LICENSE-lucide.txt) line
# icons into free cells of the game menu's atlas, EmuFramework/res/ui/gameMenu.png:
# 128px cells, the 24 unit icon at 112px centered, 2 unit round strokes, white.
# Usage: addMenuIcons.py gameMenu.png
import math, re, sys
from PIL import Image, ImageDraw

CELL, SS = 128, 8
SCALE, OFF = 112 / 24, 8

# cell index -> svg elements ('path', d) / ('circle', cx, cy, r)
ICONS = {
	48: [ # users: 「联机对战」
		('path', 'M16 21v-2a4 4 0 0 0-4-4H6a4 4 0 0 0-4 4v2'),
		('circle', 9, 7, 4),
		('path', 'M22 21v-2a4 4 0 0 0-3-3.87'),
		('path', 'M16 3.13a4 4 0 0 1 0 7.75'),
	],
	49: [ # mic
		('path', 'M12 19v3'),
		('path', 'M19 10v2a7 7 0 0 1-14 0v-2'),
		('path', 'M12 2a3 3 0 0 1 3 3v7a3 3 0 0 1-6 0V5a3 3 0 0 1 3-3z'),
	],
	50: [ # message-circle
		('path', 'M7.9 20A9 9 0 1 0 4 16.1L2 22Z'),
	],
}

def arc_points(x1, y1, rx, ry, phi, fa, fs, x2, y2):
	# SVG endpoint to center parametrization (phi = 0 only, all Lucide arcs used here)
	if rx == 0 or ry == 0:
		return [(x2, y2)]
	dx, dy = (x1 - x2) / 2, (y1 - y2) / 2
	lam = dx * dx / (rx * rx) + dy * dy / (ry * ry)
	if lam > 1:
		rx *= math.sqrt(lam); ry *= math.sqrt(lam)
	num = rx*rx*ry*ry - rx*rx*dy*dy - ry*ry*dx*dx
	den = rx*rx*dy*dy + ry*ry*dx*dx
	co = math.sqrt(max(0, num / den)) if den else 0
	if fa == fs:
		co = -co
	cxp, cyp = co * rx * dy / ry, -co * ry * dx / rx
	cx, cy = cxp + (x1 + x2) / 2, cyp + (y1 + y2) / 2
	def ang(ux, uy, vx, vy):
		a = math.atan2(ux * vy - uy * vx, ux * vx + uy * vy)
		return a
	t1 = ang(1, 0, (dx - cxp) / rx, (dy - cyp) / ry)
	dt = ang((dx - cxp) / rx, (dy - cyp) / ry, (-dx - cxp) / rx, (-dy - cyp) / ry)
	if not fs and dt > 0: dt -= 2 * math.pi
	if fs and dt < 0: dt += 2 * math.pi
	n = max(8, int(abs(dt) * 24))
	return [(cx + rx * math.cos(t1 + dt * i / n), cy + ry * math.sin(t1 + dt * i / n)) for i in range(1, n + 1)]

def path_polylines(d):
	toks = re.findall(r'[A-Za-z]|-?(?:\d+\.?\d*|\.\d+)(?:e-?\d+)?', d)
	i, cmd = 0, None
	x = y = sx = sy = 0.0
	lines, cur = [], []
	def num():
		nonlocal i
		v = float(toks[i]); i += 1
		return v
	def flag():
		nonlocal i
		t = toks[i]
		# flags can be packed: "0 0 0-1.2" is fine, "01" isn't used here
		i += 1
		return int(float(t))
	while i < len(toks):
		if re.match(r'[A-Za-z]', toks[i]):
			cmd = toks[i]; i += 1
		rel = cmd.islower()
		c = cmd.upper()
		if c == 'M':
			nx, ny = num(), num()
			if rel: nx += x; ny += y
			if cur: lines.append(cur)
			x, y, sx, sy = nx, ny, nx, ny
			cur = [(x, y)]
			cmd = 'l' if rel else 'L'
		elif c == 'L':
			nx, ny = num(), num()
			if rel: nx += x; ny += y
			x, y = nx, ny; cur.append((x, y))
		elif c == 'H':
			nx = num(); x = nx + x if rel else nx; cur.append((x, y))
		elif c == 'V':
			ny = num(); y = ny + y if rel else ny; cur.append((x, y))
		elif c == 'A':
			rx, ry, phi = num(), num(), num()
			fa, fs = flag(), flag()
			nx, ny = num(), num()
			if rel: nx += x; ny += y
			cur += arc_points(x, y, rx, ry, phi, fa, fs, nx, ny)
			x, y = nx, ny
		elif c == 'Z':
			cur.append((sx, sy)); x, y = sx, sy
			lines.append(cur); cur = [(x, y)]
		else:
			raise ValueError('unsupported path command ' + cmd)
	if len(cur) > 1: lines.append(cur)
	return lines

def draw_icon(elems):
	size = CELL * SS
	im = Image.new('L', (size, size), 0)
	dr = ImageDraw.Draw(im)
	w = 2 * SCALE * SS
	def P(px, py): return (OFF * SS + px * SCALE * SS, OFF * SS + py * SCALE * SS)
	polys = []
	for e in elems:
		if e[0] == 'path':
			polys += path_polylines(e[1])
		else:
			_, cx, cy, r = e
			polys.append([(cx + r * math.cos(t * 2 * math.pi / 96), cy + r * math.sin(t * 2 * math.pi / 96)) for t in range(97)])
	for pl in polys:
		pts = [P(*p) for p in pl]
		for a, b in zip(pts, pts[1:]):
			dr.line([a, b], fill=255, width=int(w))
		for p in pts:
			dr.ellipse([p[0] - w / 2, p[1] - w / 2, p[0] + w / 2, p[1] + w / 2], fill=255)
	alpha = im.resize((CELL, CELL), Image.LANCZOS)
	icon = Image.new('RGBA', (CELL, CELL), (255, 255, 255, 0))
	icon.putalpha(alpha)
	return icon

def main():
	path = sys.argv[1]
	atlas = Image.open(path).convert('RGBA')
	cols = atlas.size[0] // CELL
	for idx, elems in ICONS.items():
		x, y = (idx % cols) * CELL, (idx // cols) * CELL
		atlas.paste(Image.new('RGBA', (CELL, CELL), (0, 0, 0, 0)), (x, y))
		atlas.paste(draw_icon(elems), (x, y))
	atlas.save(path, optimize=True)

main()
