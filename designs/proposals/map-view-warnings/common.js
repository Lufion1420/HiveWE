if (location.hash === "#light") document.documentElement.dataset.theme = "light";
const TAIL = " has broken bone or skin data. It is still drawn, but may look wrong.";
const line = (path, cls = "") => `<div class="line ${cls}"><img src="icons/warning.svg"><span>${path}${TAIL}</span></div>`;
const more = text => `<div class="line more">${text}</div>`;
const block = (lines, extra = "", hover = "") => `<div class="warnings" style="${extra}"><div class="lines">${lines.join("")}</div><div class="close ${hover}"><img src="icons/close.svg"></div></div>`;
