/* Mockup helper, not app code. Every state is the same dialog with different values. #light in the address picks the light theme. */
if (location.hash === "#light") document.documentElement.dataset.theme = "light";

const MAPDIR = "D:\\Maps\\NCOW-Arena\\NCOW_Spell_Dev.w3x";
const PACKER = "D:\\Games\\WarMash\\wmprotect\\build\\jpackage\\wmprotect\\wmprotect.exe";
const PROJ = MAPDIR + ".wmproject.json";
const KEY = "C:\\Users\\Lufion\\Documents\\WarMash Keys\\Lufion.wmdevkey";
const OUT = "D:\\Maps\\NCOW-Arena\\NCOW_Spell_Dev.wmmap";
const BAK = "D:\\Maps\\NCOW-Arena\\NCOW_Spell_Dev.wmbak";
const FP = "ABCD-EFGH-IJKL-MNOP-QRST-UVWX-YZ23-4567";
const PW = "\u25CF".repeat(12);

const ico = k => `<img src="icons/${k}.svg" alt="">`;
const state = (kind, text, cls = "indent") => `<div class="${cls} state">${kind ? ico(kind) : ""}<span class="wrap">${text || "&nbsp;"}</span></div>`;
const btn = (t, c = "") => `<div class="btn ${c}">${t}</div>`;
const edit = (v, c = "") => `<div class="edit grow ${c}">${v}</div>`;
const row = (label, inner) => `<div class="row"><div class="lbl">${label}</div>${inner}</div>`;
const win = (cls, title, body) => `<div class="win ${cls}"><div class="wtitle"><span class="appicon"></span><span>${title}</span><span class="close">&#215;</span></div>${body}</div>`;
const frame = (cap, content, note) => `<div class="frame"><div class="cap">${cap}</div>${content}${note ? `<div class="capnote">${note}</div>` : ""}</div>`;
const put = (id, html) => document.getElementById(id).insertAdjacentHTML("beforeend", html);

function build(o = {}) {
	const d = o.disabled ? "disabled" : "";           // every input disabled (running or refused)
	const inv = k => (o.invalid || []).includes(k) ? "invalid" : "";
	const val = (k, v, ph) => {
		const x = k in o ? o[k] : v;
		return edit(x || ph || "", `${x ? "" : "ph"} ${inv(k)} ${d} ${o.focus === k ? "focus" : ""}`);
	};
	const pw = (k, filled) => edit(filled ? PW : "", `dots ${inv(k)} ${d} ${o.focus === k ? "focus" : ""}`);
	const filled = o.pwEmpty ? false : true;
	const st = (k, kind, text) => { const s = k in o ? o[k] : [kind, text]; return state(s[0], s[1]); };
	const top = `<div><span class="strong">${o.mapName || "NCOW_Spell_Dev.w3x"}</span> &nbsp;<span class="muted">${o.mapPath || MAPDIR}</span></div>
<div class="muted">Builds what is open now, including unsaved changes. Your map folder is not changed.<br>Hidden items (names starting with a dot) and HiveWE temporary files are left out.</div>
${o.refusal ? state("error", o.refusal, "") : ""}<div class="hline"></div>`;
	if (o.topOnly) return win("build", "Build Protected WarMash Map", `<div class="client">${top}<div class="muted">(fields below as in the frame above, all disabled)</div><div class="dlgbtns">${btn("Build", "disabled")}${btn("Close")}</div></div>`);
	const test = o.engine !== "release";
	const backup = o.backup !== false;
	const body = `<div class="client">${top}
<div class="${o.disabled ? "off" : ""}" style="display:flex;flex-direction:column;gap:6px">
${row("wmprotect", val("packer", PACKER, "Path to wmprotect.exe") + btn("Browse...", d))}
${st("packerState", "ok", "wmprotect 0.0.0, interface 1")}
${row("Project id", val("proj", PROJ) + (o.createId ? btn("Create Project Id", d) : ""))}
${st("projState", "ok", "Project id 3f2a9c1e5b7d4a0f8e6c2b1a9d7f5e3c")}
${row("Developer key", val("key", KEY, "No developer key chosen") + btn("Browse...", d) + btn("New Key...", o.newKeyDefault ? "default" : d))}
${st("keyState", "ok", "Fingerprint " + FP)}
${row("Key password", pw("keyPw", filled && !o.keyPwEmpty))}
${o.keyPwState ? state("error", o.keyPwState) : ""}
${row("Engine key", `<div class="radios"><div class="radio ${test ? "" : "on"}"><span class="dot"></span>Release (official WarMash builds)</div><div class="radio ${test ? "on" : ""}"><span class="dot"></span>Test (WarMash development builds only)</div></div>`)}
<div class="indent muted">${test ? "A file built with the test key opens only in WarMash development builds." : "For official WarMash builds."}</div>
${row("Output file", val("out", OUT) + btn("Browse...", d))}
${st("outState", "", "")}
<div class="hline"></div>
<div class="chk ${backup ? "on" : ""}"><span class="box"></span>Also write a password-protected source backup</div>
${row("Backup file", val("bak", BAK) + btn("Browse...", d))}
${row("Backup password", pw("bakPw", filled))}
${row("Repeat password", pw("bakPw2", filled))}
${o.bakState ? state("error", o.bakState) : ""}
<div class="indent muted">Without the backup and its password, the protected file cannot be turned back into a map.</div>
</div>
<div class="hline"></div>
<div class="status">${o.status || `<div class="muted">Ready to build.</div>`}</div>
<div class="dlgbtns">${o.buttons || btn("Build", "default") + btn("Close")}</div></div>`;
	return win("build", "Build Protected WarMash Map", body);
}

const bar = (pct, text) => `<div class="progress"><i style="width:${pct}%"></i><span>${text || ""}</span></div>`;
const busy = left => `<div class="progress"><i style="left:${left}%;width:22%"></i><span></span></div>`;
const line = (kind, text) => state(kind, text, "");

function msg(title, icon, text, buttons, details) {
	return win("msg", title, `<div class="body">${ico(icon)}<div class="text">${text}</div></div><div class="dlgbtns">${buttons}</div>${details ? `<div class="details">${details}</div>` : ""}`);
}

/* Check run: sizes of every window and any text wider than its widget, readable with --dump-dom */
window.addEventListener("load", () => document.fonts.ready.then(() => {
	const clipped = [...document.querySelectorAll(".edit,.btn,.lbl,.radios,.chk,.client,.msg .text,.plain,.tabbar")]
		.filter(e => e.scrollWidth > e.clientWidth + 1).map(e => e.className + ":" + e.textContent.trim().slice(0, 40));
	const sizes = [...document.querySelectorAll(".win")].map(w => w.offsetWidth + "x" + w.offsetHeight);
	const over = [...document.querySelectorAll(".pane,.client")].filter(e => e.scrollHeight > e.clientHeight + 1).length;
	const r = document.querySelector(".sheet").getBoundingClientRect();
	const pre = document.createElement("script");
	pre.type = "text/plain"; pre.id = "check";
	pre.textContent = `CHECK page=${Math.ceil(r.right + 16)}x${Math.ceil(r.bottom + 16)} windows=${sizes.join(",")} overflowY=${over} clipped=${JSON.stringify(clipped)}`;
	document.body.appendChild(pre);
}));
