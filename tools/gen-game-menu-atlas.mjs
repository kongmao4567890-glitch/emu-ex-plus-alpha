// Builds EmuFramework/res/ui/gameMenu.png, the texture atlas of the in-game
// menu: shape masks for rounded panels/buttons/circles plus line icons.
//
// The icons come from Lucide (https://lucide.dev, ISC license, see
// EmuFramework/res/ui/LICENSE-lucide.txt). Everything is drawn white on
// transparent so the menu can tint it to any color.
//
// Usage:
//   npm install @resvg/resvg-js@2.6.2 lucide-static@0.460.0
//   node tools/gen-game-menu-atlas.mjs <lucide-static/icons dir> [out.png]
//
// The cell order must match the GameMenuIcon / shape indices in
// EmuFramework/src/gui/GameMenuUI.hh.

import fs from 'node:fs';
import path from 'node:path';
import {Resvg} from '@resvg/resvg-js';

const iconDir = process.argv[2];
const outPath = process.argv[3] ?? 'EmuFramework/res/ui/gameMenu.png';
const cell = 128, cols = 8, rows = 8;
const size = cell * cols;

// row 0: shapes, fill to the cell edges so they can be 9-sliced
const r = 32, sw = 8;
const shapes = [
	// roundFill
	`<rect x="0" y="0" width="128" height="128" rx="${r}" fill="#fff"/>`,
	// roundStroke
	`<rect x="${sw / 2}" y="${sw / 2}" width="${128 - sw}" height="${128 - sw}" rx="${r - sw / 2}" fill="none" stroke="#fff" stroke-width="${sw}"/>`,
	// topRoundFill
	`<path d="M0 128V${r}A${r} ${r} 0 0 1 ${r} 0H${128 - r}A${r} ${r} 0 0 1 128 ${r}V128Z" fill="#fff"/>`,
	// topRoundStroke (no bottom edge: a tab sits on the panel)
	`<path d="M${sw / 2} 128V${r}A${r - sw / 2} ${r - sw / 2} 0 0 1 ${r} ${sw / 2}H${128 - r}A${r - sw / 2} ${r - sw / 2} 0 0 1 ${128 - sw / 2} ${r}V128" fill="none" stroke="#fff" stroke-width="${sw}"/>`,
	// circleFill
	`<circle cx="64" cy="64" r="63" fill="#fff"/>`,
	// circleStroke
	`<circle cx="64" cy="64" r="61.5" fill="none" stroke="#fff" stroke-width="3"/>`,
	// cornerMask: everything outside a quarter circle, used to round picture corners
	`<path d="M0 0H128A128 128 0 0 0 0 128Z" fill="#fff"/>`,
	// solid
	`<rect x="0" y="0" width="128" height="128" fill="#fff"/>`,
];

const custom = {
	'x-info-box': `<rect x="1.5" y="6" width="21" height="12" rx="2"/><path d="M4.75 9v6"/><path d="M7.25 15V9l3.25 6V9"/><path d="M13 15V9h3"/><path d="M13 12h2.5"/><ellipse cx="19.25" cy="12" rx="1.6" ry="3"/>`,
	'x-archive-down': `<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M3 9h18"/><path d="M12 11.5v6"/><path d="m9.25 14.75 2.75 2.75 2.75-2.75"/>`,
};

// Must match enum class GameMenuIcon
export const icons = [
	'settings', 'crop', 'zap', 'navigation', 'pointer', 'gamepad-2', 'refresh-cw', 'power',
	'circle-chevron-right', 'x-info-box', 'x-archive-down', 'chevron-first', 'languages', 'chevron-left', 'chevron-right', 'square-pen',
	'x', 'grip-vertical', 'check', 'trash-2', 'plus', 'minus', 'save', 'history',
	'play', 'layout-grid', 'volume-2', 'inbox', 'monitor', 'clock', 'image', 'keyboard',
	'pencil', 'chevron-down', 'chevron-up', 'wand-sparkles', 'list-checks', 'arrow-left-right', 'move', 'pause',
];

function iconBody(name)
{
	if(custom[name])
		return custom[name];
	const svg = fs.readFileSync(path.join(iconDir, `${name}.svg`), 'utf8');
	return svg.replace(/^[\s\S]*?<svg[^>]*>/, '').replace(/<\/svg>\s*$/, '');
}

let body = '';
shapes.forEach((s, i) =>
{
	body += `<g transform="translate(${i * cell} 0)">${s}</g>`;
});
const pad = 8, scale = (cell - pad * 2) / 24;
icons.forEach((name, i) =>
{
	const idx = cols + i;
	const x = (idx % cols) * cell + pad, y = Math.floor(idx / cols) * cell + pad;
	body += `<g transform="translate(${x} ${y}) scale(${scale})" fill="none" stroke="#fff" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round">${iconBody(name)}</g>`;
});
if(cols + icons.length > cols * rows)
	throw new Error('atlas full');

const svg = `<svg xmlns="http://www.w3.org/2000/svg" width="${size}" height="${size}" viewBox="0 0 ${size} ${size}">${body}</svg>`;
const png = new Resvg(svg, {background: 'rgba(0,0,0,0)'}).render().asPng();
fs.writeFileSync(outPath, png);
console.log(`wrote ${outPath} (${icons.length} icons)`);
