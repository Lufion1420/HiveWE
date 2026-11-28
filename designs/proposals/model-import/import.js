/* Import-to-map markup, on top of common.js (copy of the approved model-browser helpers).
   File names and sizes are the real ones of Storm_VFX\fire\FI105_Fireball (18 textures, all plain file names, read only).
   Clash, missing, game-file and bad-path rows are mock states. */
const MODEL = 'Fire_FI105_Fireball.mdx';
const SRC_DIR = 'C:\\Users\\...\\Storm_VFX\\fire\\FI105_Fireball';
const TEX = ['9kkjeff1_fire00_00_1', '9kkjeff1_fire00_00_2', '9kkjeff1_fire00_01_1', 'fire01_1', '9kkjeff1_fire02_1', 'part14_1', '9kkjeff1_part00_1',
  '9kkjeff1_part00_2', '9kkjeff1_fire11_1', 'fire03_1', 'ring17_1', 'glowStand_1', 'glowStand_2', 'glowStand_3', 'glowDeathUnder_1', 'glowDeathUnder_2',
  'glowDeath_1', 'glowDeath_2'].map(n => `FI105_${n}.blp`);

const radio = (label, on, c = '') => `<div class="radio ${on ? 'on' : ''} ${c}"><i></i>${label}</div>`;
const sicon = (n) => ic('state-' + n, 'xs');
const line = (kind, html) => `<div class="line">${sicon(kind)}<div>${html}</div></div>`;
const edit = (text, c = '', style = '', tail = '') => `<div class="edit ${c}" style="${style}"><span class="elide">${text}</span>${tail ? `<span class="tail">${tail}</span>` : ''}</div>`;
const gbox = (title, body, style = '') => `<div class="gbox" style="${style}"><span class="gt">${title}</span>${body}</div>`;
const fr = (label, body) => `<div class="fr"><label>${label}</label>${body}</div>`;

/* ---- toolbar with the new action (direction A) and the existing view bar ---- */
function importToolbar(o = {}) {
  const d = o.off ? 'disabled' : '';
  return `<div class="toolbar">${tb('open', 'Open')}${tb('model-editor', 'Model Browser', 'checked')}${tsep}${tb('view-wireframe', '', d)}${tb('frame-model', '', d)}${tsep}
    ${tb('description', 'Edit MDL', d)}${tb('save', 'Save to MDX', d)}${o.b ? tb('import-objects', 'Import to Map', o.checked ? 'checked' : d) : tb('import-objects', 'Import to Map...', (o.importOff ? 'disabled' : d) + (o.hover ? ' checked' : ''))}${tsep}
    ${o.noSeq ? "" : `<div class="tlabel">Sequence</div>${combo(o.off ? "" : "Stand", 160, d)}`}</div>`;
}
const viewBar = () => `<div class="viewbar"><span class="muted">View</span><div class="row" style="gap:2px">${['Game', 'Front', 'Side', 'Top'].map((n, i) => `<div class="tbtn ${i ? '' : 'checked'}">${n}</div>`).join('')}</div>
  <div class="vsep"></div>${check('Grid', true)}${check('Arrow', true)}${check('Figure', true)}<div class="grow"></div>${combo('<span class="row" style="gap:6px"><span class="swatch"></span>Grey-green</span>', 118)}</div>`;

/* ---- the file table (QTreeWidget) ---- */
/* row: [path, source, state, icon, action] */
function files(rows, o = {}) {
  const act = o.action;
  const w = { src: o.srcW || 100, st: o.stW || 128, act: 98 };
  const cell = (v, width, c = '') => `<div class="td ${width ? '' : 'flex'} ${c}" style="${width ? `width:${width}px` : ''}">${v}</div>`;
  const head = `<div class="hdr">${cell('Path in map', 0)}${cell('Source', w.src)}${cell('State', w.st)}${act ? cell('Action', w.act) : ''}</div>`;
  const body = rows.map((r, i) => `<div class="tr ${i % 2 ? 'alt' : ''} ${i === o.sel ? 'sel' : ''}">${cell(r[0], 0)}${cell(r[1], w.src, 'muted')}
    ${cell(`<span class="st">${r[3] ? sicon(r[3]) : ''}${r[2]}</span>`, w.st)}${act ? cell(r[4] ? combo(r[4], 0, '').replace('flex:1 1 0', 'width:88px') : '', w.act) : ''}</div>`).join('');
  const bar = o.scroll ? `<div class="vscroll" style="top:23px"><i style="top:2px;height:${o.scroll}%"></i></div>` : '';
  return `<div class="view files ${act ? 'tall' : ''} ${o.h ? '' : 'grow'}" style="${o.h ? `height:${o.h}px;` : ''}${o.scroll ? 'padding-right:12px' : ''}">${head}${body}${bar}</div>`;
}
const NEWROWS = [[`war3mapImported\\${MODEL}`, 'Model', 'Will copy'], ...TEX.map(t => [t, 'Model folder', 'Will copy'])];

/* ---- the dialog (direction A) ---- */
function dialog(o) {
  const w = o.w || 640;
  return `<div class="dlg" style="width:${w}px;${o.h ? `height:${o.h}px` : ''}"><div class="titlebar"><div class="grow elide">Import to Map</div><div class="wb">&#10005;</div></div>
  <div class="dbox">${o.body}<div class="footer"><span class="grow elide ${o.footClass || 'muted'}">${o.footer || ''}</span>${btn('Import', o.importOff ? 'disabled' : 'default')}${btn('Cancel')}</div></div></div>`;
}
const head = (name = MODEL, from = SRC_DIR) => `<div class="col" style="gap:3px;flex:none"><div class="heading elide">${name}</div><div class="muted elide">From ${from}</div></div>`;
const destination = (on, o = {}) => gbox('Import as', `<div class="row" style="gap:22px">${radio('Files only', on === 0, o.filesOff ? 'disabled' : '')}${radio('New doodad', on === 1, o.objOff ? 'disabled' : '')}${radio('New destructible', on === 2, o.objOff ? 'disabled' : '')}</div>
  ${o.hint ? `<div class="note">${o.hint}</div>` : ''}`);
/* object form: o = {kind, name, base, category, id, idBad} */
function objectForm(o) {
  const idField = edit(o.id, 'id' + (o.idBad ? ' bad focus' : ''), '', o.idBad ? ic('state-error', 'xs') : '');
  return gbox(`New ${o.kind}`, `${fr('Name', edit(o.name, '', 'flex:1 1 0'))}${fr('Based on', combo(o.base, 0))}
    ${fr('Category', combo(o.category, 0) + '<span>ID</span>' + idField)}
    ${o.note === false ? '' : '<div class="note">Pathing, size and other settings are copied from the base object. 1 variation, shown for every tileset.</div>'}`);
}
const folderLine = (folder = 'war3mapImported', map = 'Map folder: D:\\Maps\\NCOW.w3x') => `<div class="row" style="gap:8px;flex:none"><span class="nw">Model folder</span>${combo(folder, 190)}<span class="grow elide muted" style="text-align:right">${map}</span></div>`;
const texNote = '<div class="note">Textures go to the exact path the model names. These 18 are plain file names, so they go to the top of the map folder.</div>';

/* ---- result strip ---- */
const importBar = (text, buttons) => `<div class="importbar">${sicon('ok')}<div class="txt"><div>${text}</div><div class="btnrow">${buttons.map(b => btn(b)).join('')}</div></div><span class="x">&#10005;</span></div>`;

/* ---- QMessageBox ---- */
const msgbox = (title, icon, text, info, buttons, w = 440) => `<div class="dlg msg" style="width:${w}px"><div class="titlebar"><div class="grow elide">${title}</div><div class="wb">&#10005;</div></div>
  <div class="body">${ic('state-' + icon)}<div class="txt"><div>${text}</div><div class="muted">${info}</div></div></div><div class="btns">${buttons.map((b, i) => btn(b, i ? '' : 'default')).join('')}</div></div>`;

/* ---- the Model Editor behind direction A and B ---- */
function browserDock(o = {}) {
  const rows = FIRE.slice(11, 18).map((m, k) => thumbRow(m, k + 11, m.file === MODEL ? 'sel' : '')).join('');
  return browser({ tree: folderTree('fire', 250), list: listView(rows, 24, 16), footer: o.footer || '16 of 47 in fire. Up/Down: browse, Enter: keep tab' });
}
const tabs = (extra = keepTab) => modelTabs([{ name: 'Pein_vfx_B_explosion_v2.mdx' }, { name: MODEL, on: 1, preview: 1 }], extra);
const SB = ['Fire_FI105_Fireball', 'Vertices 13,332', 'Triangles 10,672', 'Bones 72', 'Camera: orbit'];
