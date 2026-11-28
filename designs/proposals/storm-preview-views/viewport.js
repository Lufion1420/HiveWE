/* Stand-in for the OpenGL viewport. Orthographic camera and figure geometry are those of the Storm VFX preview tool
   (vfx_mdx.camera, vfx_preview.character), so the pictures line up with the GIF panels.
   MDX space: Z up, model faces +X. yaw 0 = camera on +X (front), yaw 90 = camera on the model's right (-Y). pitch = degrees down. */
const VIEWS = { game: { yaw: 0, pitch: 56 }, front: { yaw: 0, pitch: 0 }, side: { yaw: 90, pitch: 0 }, top: { yaw: 0, pitch: 90 },
  orbit: { yaw: 38, pitch: 30 } };
const CHAR_H = 184;
const css = n => `var(--vp-${n})`;

function camera(yaw, pitch) {
  const y = yaw * Math.PI / 180, p = pitch * Math.PI / 180;
  const flat = [Math.cos(y), -Math.sin(y), 0];
  const right = [Math.sin(y), Math.cos(y), 0];
  const up = [-flat[0] * Math.sin(p), -flat[1] * Math.sin(p), Math.cos(p)];
  return { right, up };
}
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];

function hull(pts) {
  pts = pts.slice().sort((a, b) => a[0] - b[0] || a[1] - b[1]);
  const cross = (o, a, b) => (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
  const out = [];
  for (const seq of [pts, pts.slice().reverse()]) {
    const half = [];
    for (const q of seq) {
      while (half.length > 1 && cross(half[half.length - 2], half[half.length - 1], q) <= 0) half.pop();
      half.push(q);
    }
    out.push(...half.slice(0, -1));
  }
  return out;
}

/* parts of the 184 unit figure, standing at `base`, turned to face the camera (right = screen-right axis) */
function figureParts(base, right) {
  const fwd = [-right[1], right[0], 0];
  const ring = (x, z, r, depth) => Array.from({ length: 20 }, (_, i) => {
    const w = i / 19 * 2 * Math.PI, d = (depth || r) * Math.sin(w), a = x + r * Math.cos(w);
    return [base[0] + right[0] * a + fwd[0] * d, base[1] + right[1] * a + fwd[1] * d, z];
  });
  const parts = [];
  for (const s of [-1, 1]) {
    parts.push([...ring(11 * s, 0, 8), ...ring(11 * s, 82, 10)]);
    parts.push([...ring(26 * s, 142, 7), ...ring(44 * s, 84, 5)]);
  }
  parts.push([...ring(0, 80, 19, 12), ...ring(0, 145, 28, 15), ...ring(0, 152, 12, 10)]);
  let head = [];
  for (let i = 0; i < 9; i++) { const z = -1 + i / 4; head = head.concat(ring(0, CHAR_H - 17 + 17 * z, 17 * Math.sqrt(Math.max(1 - z * z, 0.01)))); }
  parts.push(head);
  return parts;
}

/* o: w, h, view, grid, arrow, figure, bg ('greygreen'|'darkgrey'|'grey'), model ('effect'|'ghoul'|'none'), k (px per unit),
      ox, oy (screen position of the model origin), side (figure offset along screen-right, negative = left) */
function viewport(o) {
  const v = VIEWS[o.view || 'game'], cam = camera(v.yaw, v.pitch);
  const { w, h } = o, k = o.k || 1;
  const ox = o.ox ?? w * 0.60, oy = o.oy ?? h * 0.66;
  /* the preset views are orthographic; 'orbit' keeps today's perspective camera */
  const yaw = v.yaw * Math.PI / 180, pit = v.pitch * Math.PI / 180;
  const toCam = [Math.cos(yaw) * Math.cos(pit), -Math.sin(yaw) * Math.cos(pit), Math.sin(pit)];
  const persp = p => o.view === 'orbit' ? 800 / Math.max(800 - dot(p, toCam), 80) : 1;
  const P = p => { const m = k * persp(p); return [ox + dot(p, cam.right) * m, oy - dot(p, cam.up) * m]; };
  const f = n => n.toFixed(1);
  const line = (a, b, color, width) => { const s = P(a), e = P(b);
    return `<line x1="${f(s[0])}" y1="${f(s[1])}" x2="${f(e[0])}" y2="${f(e[1])}" style="stroke:${color};stroke-width:${width}"/>`; };
  const poly = (pts, color, extra = '') => `<polygon points="${pts.map(p => { const s = P(p); return f(s[0]) + ',' + f(s[1]); }).join(' ')}" style="fill:${color};${extra}"/>`;
  let s = `<rect width="${w}" height="${h}" style="fill:${css(o.bg || 'greygreen')}"/>`;

  if (o.grid) {
    const E = 512, flatX = o.view === 'front', flatY = o.view === 'side';
    for (let c = -E; c <= E; c += 64) {
      if (c === 0) continue;
      const col = c % 128 === 0 ? css('grid-major') : css('grid-minor');
      /* in Front and Side the lines seen end-on are points and the others fall on the ground line: draw none of them */
      if (!flatX && !flatY) { s += line([c, -E, 0], [c, E, 0], col, 1); s += line([-E, c, 0], [E, c, 0], col, 1); }
    }
    s += line([-E, 0, 0], [E, 0, 0], css('axis'), flatY ? 1.5 : 1);
    s += line([0, -E, 0], [0, E, 0], css('axis'), flatX ? 1.5 : 1);
  }

  if (o.arrow) {
    const L = o.arrowLength || 160;
    s += line([0, 0, 0], [L - 24, 0, 0], css('arrow'), 2.5);
    s += poly([[L, 0, 0], [L - 32, 14, 0], [L - 32, -14, 0]], css('arrow'));   /* crossed head: visible from above and from the side */
    s += poly([[L, 0, 0], [L - 32, 0, 14], [L - 32, 0, -14]], css('arrow'));
    if (o.view === 'front') { const c = P([0, 0, 0]); s += `<circle cx="${f(c[0])}" cy="${f(c[1])}" r="4" style="fill:${css('arrow')}"/>`; }
  }

  if (o.figure) {
    const dist = o.side ?? -210;
    const base = [cam.right[0] * dist, cam.right[1] * dist, 0];
    for (const part of figureParts(base, cam.right)) {
      const q = hull(part.map(P));
      s += `<polygon points="${q.map(p => f(p[0]) + ',' + f(p[1])).join(' ')}" style="fill:${css('figure')}"/>`;
    }
  }

  if (o.model === 'effect') {
    /* placeholder effect: swirl rings and a core. Not a real model. */
    const ring = (r, z, tilt, color, width, alpha, from = 0, to = 2 * Math.PI) => {
      const pts = [];
      for (let i = 0; i <= 64; i++) { const a = from + (to - from) * i / 64; pts.push(P([r * Math.cos(a), r * Math.sin(a), z + tilt * Math.sin(a + 0.6)])); }
      return `<polyline points="${pts.map(p => f(p[0]) + ',' + f(p[1])).join(' ')}" style="fill:none;stroke:${color};stroke-width:${f(width * k)};stroke-opacity:${alpha};stroke-linecap:round"/>`;
    };
    s += ring(125, 14, 4, '#9fd4ff', 18, 0.45);
    s += ring(100, 48, 22, '#d8f0ff', 11, 0.75, 0.3, 5.4);
    s += ring(72, 88, -26, '#7fc4ff', 14, 0.6, 2.0, 7.4);
    s += ring(44, 126, 16, '#e8f8ff', 8, 0.8, 4.0, 8.6);
    const c = P([0, 0, 70]);
    s += `<circle cx="${f(c[0])}" cy="${f(c[1])}" r="${f(34 * k)}" style="fill:#bfe4ff;fill-opacity:0.35"/><circle cx="${f(c[0])}" cy="${f(c[1])}" r="${f(17 * k)}" style="fill:#ffffff;fill-opacity:0.8"/>`;
  }

  if (o.model === 'ghoul') {
    /* cut from the real screenshot (746 x 506 px); only matches the Game view */
    const gw = o.ghoulWidth || 240, gh = gw * 506 / 746;
    s += `<image href="img/ghoul-cutout.png" x="${f(ox - gw * 0.50)}" y="${f(oy - gh * 0.80)}" width="${gw}" height="${f(gh)}"/>`;
  }

  return `<div class="vp" style="width:${w}px;height:${h}px"><svg width="${w}" height="${h}" viewBox="0 0 ${w} ${h}">${s}</svg>${o.message ? `<div class="vpmsg">${o.message}</div>` : ''}</div>`;
}
