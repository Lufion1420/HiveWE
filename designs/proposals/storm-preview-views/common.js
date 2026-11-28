/* Shared markup. Open any page with #light for the Flat Light theme. */
const LIGHT = location.hash.includes('light');
if (LIGHT) document.documentElement.dataset.theme = 'light';

const BACKGROUNDS = { greygreen: 'Grey-green', darkgrey: 'Dark grey', grey: 'Grey' };
const btn = (text, o = {}) => `<div class="tbtn${o.checked ? ' checked' : ''}${o.disabled ? ' disabled' : ''}${o.hover ? ' hover' : ''}">${text}</div>`;
const check = (text, on, disabled) => `<div class="check${on ? ' on' : ''}${disabled ? ' disabled' : ''}"><i></i>${text}</div>`;
const swatch = id => `<span class="sw" style="background:var(--vp-${id})"></span>`;
const viewButtons = (view, disabled) => `<div class="views">${['Game', 'Front', 'Side', 'Top'].map(n => btn(n, { checked: view === n, disabled })).join('')}</div>`;
const combo = (bg, disabled) => `<div class="combo${disabled ? ' disabled' : ''}"><span>${swatch(bg)}${BACKGROUNDS[bg]}</span><div class="dd"><div class="arrow"></div></div></div>`;

/* #modelViewBar (layout A) */
function viewBar(o = {}) {
  const { view = 'Game', grid = true, arrow = true, figure = true, bg = 'greygreen', disabled = false } = o;
  return `<div class="viewbar"><span class="label">View</span>${viewButtons(view, disabled)}<div class="tsep"></div>
    ${check('Grid', grid, disabled)}${check('Arrow', arrow, disabled)}${check('Figure', figure, disabled)}<div class="grow"></div>${combo(bg, disabled)}</div>`;
}

const bgMenu = sel => `<div class="menu" style="width:124px">${Object.entries(BACKGROUNDS).map(([id, n]) =>
  `<div class="mi${id === sel ? ' sel' : ''}">${swatch(id)}${n}</div>`).join('')}</div>`;

const statusItems = camera => `<div class="status">${['Ghoul', 'Vertices 1,318', 'Triangles 1,035', 'Bones 70', 'Camera: ' + camera].map(t =>
  `<div class="sg">${t}</div>`).join('')}</div>`;

/* The real window (designs/current, 125 % scale) in logical px. Viewport of the screenshot: x 332.8 .. 961.6, y 96 .. 771.2. */
const SHOT = () => `../../current/model-editor-flat-${LIGHT ? 'light' : 'dark'}.png`;
const at = (x, y, w, h, html, extra = '') => `<div class="abs" style="left:${x}px;top:${y}px;width:${w}px;height:${h}px;${extra}">${html}</div>`;
