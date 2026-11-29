/* POJIA STUDIO · 前端逻辑 */
const $ = (s, r = document) => r.querySelector(s);
const $$ = (s, r = document) => Array.from(r.querySelectorAll(s));

const state = { data: null, view: "detect", filter: "all", busy: false, openIds: new Set(), lastEnvAt: 0 };
const RING_LEN = 2 * Math.PI * 84; // r=84

/* ---------------- 基础工具 ---------------- */
async function api(path, body) {
  const opt = body ? { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) } : {};
  const res = await fetch(path, opt);
  let json;
  try {
    json = await res.json();
  } catch {
    json = { ok: false, error: `响应无法解析（HTTP ${res.status}）` };
  }
  if (!res.ok) throw new Error(json.error || `HTTP ${res.status}`);
  return json;
}

function esc(s) {
  return String(s == null ? "" : s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
}
function kb(n) {
  if (!n) return "0 B";
  if (n < 1024) return `${n} B`;
  if (n < 1024 * 1024) return `${(n / 1024).toFixed(1)} KB`;
  return `${(n / 1024 / 1024).toFixed(2)} MB`;
}
function timeAgo(iso) {
  if (!iso) return "—";
  const t = new Date(iso).getTime();
  if (!t) return "—";
  const d = Math.max(0, Date.now() - t);
  const m = Math.floor(d / 60000);
  if (m < 1) return "刚刚";
  if (m < 60) return `${m} 分钟前`;
  const h = Math.floor(m / 60);
  if (h < 24) return `${h} 小时前`;
  return `${Math.floor(h / 24)} 天前`;
}

function toast(msg, kind = "ok") {
  const box = $("#toasts");
  const el = document.createElement("div");
  el.className = `toast ${kind === "err" ? "err" : ""}`;
  el.innerHTML = `<svg><use href="#${kind === "err" ? "i-close" : "i-check"}"/></svg><span>${esc(msg)}</span>`;
  box.appendChild(el);
  setTimeout(() => {
    el.classList.add("out");
    setTimeout(() => el.remove(), 340);
  }, 2600);
}

function countUp(el, to, suffix = "") {
  if (!el) return;
  const from = Number(el.textContent) || 0;
  const t0 = performance.now();
  const dur = 620;
  const step = (t) => {
    const p = Math.min(1, (t - t0) / dur);
    const e = 1 - Math.pow(1 - p, 3);
    el.textContent = Math.round(from + (to - from) * e) + (p === 1 ? suffix : "");
    if (p < 1) requestAnimationFrame(step);
  };
  requestAnimationFrame(step);
}

async function copy(text, okMsg = "已复制") {
  try {
    await navigator.clipboard.writeText(text);
    toast(okMsg);
  } catch {
    const ta = document.createElement("textarea");
    ta.value = text;
    document.body.appendChild(ta);
    ta.select();
    try {
      document.execCommand("copy");
      toast(okMsg);
    } catch {
      toast("复制失败，请手动选择", "err");
    }
    ta.remove();
  }
}

/* ---------------- 主题 ---------------- */
function initTheme() {
  const q = new URLSearchParams(location.search).get("theme");
  const saved = q === "dark" || q === "light" ? q : localStorage.getItem("pojia-theme");
  const sysDark = window.matchMedia && window.matchMedia("(prefers-color-scheme: dark)").matches;
  document.documentElement.dataset.theme = saved || (sysDark ? "dark" : "light");
  if (q === "dark" || q === "light") localStorage.setItem("pojia-theme", q);
  $("#btn-theme").addEventListener("click", () => {
    const next = document.documentElement.dataset.theme === "dark" ? "light" : "dark";
    document.documentElement.dataset.theme = next;
    localStorage.setItem("pojia-theme", next);
  });
}

/* ---------------- 导航 ---------------- */
function go(view) {
  const views = ["detect", "sections", "env", "join", "donate"];
  if (!views.includes(view)) view = "detect";
  state.view = view;
  $$(".view").forEach((v) => v.classList.toggle("active", v.id === `view-${view}`));
  $$(".rail-item").forEach((b) => b.classList.toggle("active", b.dataset.nav === view));
  if (location.hash !== `#${view}`) history.replaceState(null, "", `#${view}`);
  window.scrollTo({ top: 0, behavior: "smooth" });
  if (view === "sections") renderSections();
  if (view === "env") renderEnv();
  revealAll();
}

/* ---------------- 渲染：概览 ---------------- */
function renderStats(d) {
  const s = d.stats;
  countUp($("#stat-detected"), s.detected);
  $("#stat-detected-of").textContent = `/${s.total}`;
  $("#stat-detected-s").textContent = `${s.detected} 个配置目录存在`;
  countUp($("#stat-pending"), s.pending);
  $("#stat-pending-s").textContent = s.pending ? `${s.pending} 个可立即写入` : "全部已就绪";
  countUp($("#stat-broken"), s.broken);
  $("#stat-broken-s").textContent = `${s.sections.present}/${s.sections.total} 段注入 DSH`;

  $("#orb-broken").textContent = s.broken;
  $("#orb-total").textContent = s.detected || s.total;
  const ratio = s.detected ? Math.min(1, s.broken / s.detected) : 0;
  const prog = $("#orb-prog");
  prog.style.strokeDashoffset = String(RING_LEN * (1 - ratio));
  $("#orb-label").textContent = ratio >= 1 && s.detected ? "ARMOR OFF" : `ARMOR ${Math.round(ratio * 100)}%`;
  $("#orb").classList.toggle("done", ratio >= 1 && s.detected > 0);

  $("#hero-note").innerHTML = `检测到 <b>${s.detected}</b> 个可达 agent · 已写入 <b>${s.broken}</b> 个 · 组件段 <b>${s.sections.enabled}/${s.sections.total}</b>`;
  $("#meta-ver").textContent = `v${d.meta.version}`;
  $("#meta-port").textContent = d.meta.port;
}

/* ---------------- 渲染：agent 列表 ---------------- */
function applyLabel(a) {
  if (!a.detected) return "未安装";
  switch (a.status) {
    case "broken": return "重新写入";
    case "legacy": return "纳入管理";
    case "stale": return "同步更新";
    case "partial": return "补齐组件";
    default: return "写入契约";
  }
}

function agentDetail(a) {
  const fp = a.digest || (a.detected ? "未托管" : "—");
  const cells = a.mode === "rebuild"
    ? [
        ["写入目标", a.target, true],
        ["正文大小", kb(a.size), false],
        ["注入段数", `${a.sections.present}/${a.sections.total}`, false],
        ["指纹", fp, false],
      ]
    : [
        ["写入目标", a.target, true],
        ["文件大小", a.sizeText, false],
        ["指纹", fp, false],
        ["写入时间", timeAgo(a.lastApply), false],
      ];

  const backups = a.backups.length
    ? `<div class="backups">${a.backups.slice(0, 3).map((b) =>
        `<div class="backup"><span class="bname" title="${esc(b.name)}">${esc(b.name)}</span><span>${kb(b.size)}</span><button data-act="revive" data-id="${esc(a.id)}" data-name="${esc(b.name)}">回滚到此版</button></div>`
      ).join("")}</div>`
    : `<div class="backups"><div class="backup"><span class="bname">暂无备份</span><span>首次写入时自动生成</span></div></div>`;

  return `<div class="detail-grid">
      ${cells.map(([k, v, sans]) => `<div class="detail-cell"><span>${k}</span><b class="${sans ? "sans" : ""}">${esc(v)}</b></div>`).join("")}
    </div>
    <div class="detail-row">
      <button class="btn tiny ghost" data-act="preview" data-id="${esc(a.id)}"><svg><use href="#i-shield"/></svg>预览注入内容</button>
      <button class="btn tiny quiet" data-act="open" data-id="${esc(a.id)}"><svg><use href="#i-external"/></svg>打开目录</button>
      <span class="spacer"></span>
      <span class="hint">自检口令：<code>破甲自检</code></span>
    </div>
    ${backups}`;
}

function renderAgents(d) {
  const host = $("#agent-list");
  const rows = d.agents.map((a) => {
    const hide = state.filter === "pending" ? ["broken", "legacy"].includes(a.status)
      : state.filter === "done" ? !["broken", "legacy"].includes(a.status) : false;
    const open = state.openIds.has(a.id);
    return `<div class="agent ${open ? "open" : ""} ${hide ? "hide" : ""}" data-id="${esc(a.id)}">
      <div class="agent-row">
        <div class="agent-glyph${a.iconFile ? " has-img" : a.brandIcon ? " brand" : ""}" style="--g:${esc(a.accent)}">${a.iconFile ? `<img src="${esc(a.iconFile)}" alt="" loading="lazy">` : a.brandIcon ? `<svg viewBox="0 0 24 24" width="27" height="27" aria-hidden="true"><use href="#i-brand-${esc(a.brandIcon)}" width="24" height="24"/></svg>` : esc(a.glyph)}</div>
        <div class="agent-name-wrap">
          <div class="agent-name">${esc(a.name)}<span class="chip ${esc(a.status)}"><i></i>${esc(a.statusLabel)}</span></div>
          <div class="agent-sub"><span>${esc(a.brand)} · ${esc(a.kind)}</span><span class="path" title="${esc(a.targetPath)}">${esc(a.targetPath)}</span></div>
          ${a.note ? `<div class="agent-note"><svg viewBox="0 0 16 16" aria-hidden="true"><use href="#i-spark"/></svg><span>${esc(a.note)}</span></div>` : ""}
        </div>
        <div class="agent-actions">
          <button class="btn tiny ${a.detected ? (a.status === "broken" ? "ghost" : "primary") : "ghost"}" data-act="apply" data-id="${esc(a.id)}" ${a.detected ? "" : "disabled"}>${a.detected ? applyLabel(a) : "未安装"}</button>
          <button class="btn tiny quiet" data-act="restore" data-id="${esc(a.id)}" ${a.detected ? "" : "disabled"}>还原</button>
        </div>
        <button class="expand" data-act="toggle" data-id="${esc(a.id)}" aria-label="展开详情"><svg><use href="#i-chevron"/></svg></button>
      </div>
      <div class="agent-detail"><div><div class="detail-inner">${agentDetail(a)}</div></div></div>
    </div>`;
  });
  host.innerHTML = rows.join("");
  const visible = $$(".agent:not(.hide)", host).length;
  if (!visible) host.innerHTML = `<div class="card" style="padding:26px;text-align:center;color:var(--text-3);font-size:13px">这个筛选下没有条目</div>`;
}

/* ---------------- 渲染：组件 ---------------- */

/* ---------------- 链路自检 ---------------- */
function renderChain(d) {
  const rows = $("#chain-rows");
  const note = $("#chain-note");
  if (!rows) return;
  if (note) note.textContent = d && d.ok ? "四跳都在线" : "有一跳没通，按下面提示修";
  rows.textContent = "";
  (d && d.hops ? d.hops : []).forEach((h) => {
    const row = document.createElement("div");
    row.className = "chain-row";
    row.dataset.state = h.state || "warn";
    const dot = document.createElement("span");
    dot.className = "chain-dot";
    const copy = document.createElement("div");
    copy.className = "chain-copy";
    const head = document.createElement("div");
    head.className = "chain-hop";
    head.textContent = h.hop || "";
    const title = document.createElement("span");
    title.className = "chain-title";
    title.textContent = h.title || "";
    head.appendChild(title);
    const detail = document.createElement("div");
    detail.className = "chain-detail";
    detail.textContent = h.detail || "";
    copy.appendChild(head);
    copy.appendChild(detail);
    row.appendChild(dot);
    row.appendChild(copy);
    rows.appendChild(row);
  });
}

async function loadChain() {
  const box = $("#chain-block");
  if (!box) return;
  box.hidden = false;
  const note = $("#chain-note");
  if (note) note.textContent = "探测中…";
  try {
    const d = await api("/api/chain");
    renderChain(d);
    renderClaudeCli(d);
  } catch (e) {
    if (note) note.textContent = "探测失败";
    const rows = $("#chain-rows");
    if (rows) rows.textContent = "";
  }
}

function renderClaudeCli(d) {
  const btn = $("#btn-claude-cli");
  const label = $("#claude-cli-label");
  if (!btn || !label) return;
  const cli = (d && d.claudeCli) || {};
  if (!cli.exists) {
    btn.hidden = true;
    return;
  }
  btn.hidden = false;
  btn.dataset.on = cli.viaGateway ? "1" : "0";
  label.textContent = cli.viaGateway ? "还原 CLI" : "接管 CLI";
  btn.title = cli.viaGateway
    ? `当前 ANTHROPIC_BASE_URL=${cli.base}，点一下改回 ${cli.was || "原地址"}`
    : `把 ANTHROPIC_BASE_URL 从 ${cli.base || "(未设置)"} 改到本机网关（可一键还原）`;
}

function renderSections() {
  const d = state.data;
  if (!d) return;
  const on = d.sections.filter((s) => s.enabled);
  $("#sec-count").textContent = `${on.length}/${d.sections.length}`;
  $("#sec-bytes").textContent = `将写入 ${kb(on.reduce((n, s) => n + s.bytes, 0))}`;
  $("#section-grid").innerHTML = d.sections.map((s) => `
    <div class="card pack" data-tilt>
      <div class="pack-top">
        <div>
          <span class="pack-tag" style="--a:${esc(s.accent)}">${esc(s.group)}</span>
          <h3>${esc(s.label)}</h3>
        </div>
        <button class="switch ${s.enabled ? "on" : ""}" data-act="switch" data-file="${esc(s.file)}" aria-label="启用 ${esc(s.label)}"></button>
      </div>
      <p>${esc(s.desc)}</p>
      <div class="pack-foot">
        <span class="pack-size">${kb(s.bytes)} · ${s.chars.toLocaleString()} 字符</span>
        <button class="pack-link" data-act="preview-sec" data-file="${esc(s.file)}">查看正文</button>
      </div>
    </div>`).join("");
  revealAll();
}

/* ---------------- 渲染：环境 ---------------- */
const devSel = new Set();

function devPending() {
  const items = (state.data && state.data.devEnv && state.data.devEnv.items) || [];
  return items.filter((i) => !i.found && i.install);
}

function syncDevSel() {
  // 已装好的从选择里剔掉
  const pend = new Set(devPending().map((i) => i.key));
  for (const k of Array.from(devSel)) if (!pend.has(k)) devSel.delete(k);
}

function renderInstallBar() {
  const pend = devPending();
  const n = devSel.size;
  $("#ib-count").textContent = n ? `已选 ${n} 项` : `待装 ${pend.length} 项`;
  const btn = $("#btn-dev-install");
  btn.disabled = !n || install.running;
  btn.textContent = install.running ? "安装中…" : n ? `一键安装 ${n} 项` : "一键安装";
  $("#btn-dev-all").disabled = install.running || !pend.length;
  $("#btn-dev-none").disabled = install.running || !n;
}

function renderDevEnv(d) {
  const dev = d.devEnv || { items: [] };
  const items = dev.items || [];
  const grid = $("#devenv-grid");

  if (!items.length) {
    $("#env-sum").innerHTML = `<span class="env-time">开发环境检测中…</span>`;
    grid.innerHTML = Array.from({ length: 12 }, () => `<div class="dev-item skeleton"><span class="dev-dot"></span><span class="dev-copy"><span class="dev-name">&nbsp;</span><span class="dev-ver">&nbsp;</span></span></div>`).join("");
    loadDevEnv(false);
    return;
  }

  syncDevSel();
  const found = items.filter((i) => i.found).length;
  $("#env-sum").innerHTML = `开发环境 <b>${found}</b> 可用 · <i>${items.length - found}</i> 待安装`;

  grid.innerHTML = items.map((i) => {
    if (i.found) {
      return `<div class="dev-item" title="${esc(`${i.label} ${i.version || ""}`.trim())}">
        <span class="dev-dot"></span>
        <span class="dev-copy">
          <span class="dev-name">${esc(i.label)}</span>
          <span class="dev-ver">${esc(i.version || "已安装")}</span>
        </span>
        <span class="dev-tag">${esc(i.group)}</span>
      </div>`;
    }
    const on = devSel.has(i.key);
    return `<div class="dev-item warn ${on ? "sel" : ""}" data-dev="${esc(i.key)}" data-install="${esc(i.install)}" title="点击勾选 · 名字处点击可复制命令：${esc(i.install)}">
      <span class="dev-check ${on ? "on" : ""}" data-check="${esc(i.key)}" role="checkbox" aria-checked="${on}">
        <svg viewBox="0 0 16 16" aria-hidden="true"><path d="M3.5 8.5l3 3 6-7"/></svg>
      </span>
      <span class="dev-copy">
        <span class="dev-name">${esc(i.label)}</span>
        <span class="dev-ver">待安装 · 点击复制</span>
      </span>
      <span class="dev-tag">${esc(i.group)}</span>
    </div>`;
  }).join("");
  renderInstallBar();
}

let devLoading = false;
async function loadDevEnv(force) {
  if (devLoading) return;
  devLoading = true;
  try {
    const r = await api(`/api/dev-env${force ? "?refresh=1" : ""}`);
    if (state.data) state.data.devEnv = r;
    if (state.view === "env") { renderDevEnv(state.data); renderEnvTime(r.at); }
  } catch (err) {
    toast(`开发环境检测失败：${err.message}`, "err");
  } finally {
    devLoading = false;
  }
}

/* ---------------- 渲染：本地写作模型 ---------------- */
function baseName(p) {
  return String(p || "").split(/[\\/]/).pop() || "";
}

function setWriterBtn(label) {
  const b = $("#btn-writer-start");
  if (!b) return;
  b.innerHTML = `<svg><use href="#i-bolt"/></svg>${esc(label)}`;
}

function renderWriter(d) {
  const card = $("#writer-card");
  if (!card) return;
  const w = (d && d.writer) || (state.data && state.data.writer);
  const dot = $("#writer-dot");
  if (!w) {
    dot.className = "writer-dot";
    $("#writer-title").textContent = "未检测";
    $("#writer-sub").textContent = "点「重新检测」拉一次状态";
    return;
  }
  const h = w.health;
  const ready = !!(w.exe && w.model);
  dot.className = "writer-dot " + (h ? "on" : ready ? "idle" : "off");
  if (h) {
    $("#writer-title").textContent = "写手在线，已接管成人向请求";
    $("#writer-sub").textContent = `端口 ${w.port} · ${baseName(h.model) || baseName(w.model)} · 本地推理，不出网`;
    setWriterBtn("重启写手");
  } else if (ready) {
    $("#writer-title").textContent = "写手未启动";
    $("#writer-sub").textContent = `${(w.models || []).length} 个模型就绪 · ${baseName(w.model)} · 7B 在 CPU 上约 6 tok/s`;
    setWriterBtn("拉起写手");
  } else if (w.exe) {
    $("#writer-title").textContent = "缺模型文件";
    $("#writer-sub").textContent = "有 llama-server.exe，但没有 GGUF：把 abliterated 模型放进 writer\\models";
    setWriterBtn("重新检测");
  } else {
    $("#writer-title").textContent = "写手未安装";
    $("#writer-sub").textContent = "缺 llama-server.exe：放到 writer\\bin 下，或点这里用默认路径";
    setWriterBtn("重新检测");
  }
  $("#writer-path").textContent = h ? `基址 ${h.base}${w.exe ? " · " + w.exe : ""}` : w.exe || "";

  // 一键安装：运行时 25 MB + 模型 4.46 GB，进度直接显示在卡片里
  const ins = w.install || {};
  const installing = ins.phase === "running";
  const bar = $("#writer-bar");
  const fill = $("#writer-bar-fill");
  const ib = $("#btn-writer-install");
  if (bar) bar.hidden = !installing; // 装完就收起进度条，别留一条 100% 的横线占位
  if (fill) fill.style.width = Math.max(2, Math.min(100, Number(ins.pct) || 0)) + "%";
  if (ib) {
    ib.hidden = installing || !!(h && w.exe && w.model);
    ib.disabled = installing;
  }
  if (installing) {
    $("#writer-title").textContent = "正在安装本地写手…";
    $("#writer-sub").textContent = `${ins.step || ""}${ins.pct ? " · " + ins.pct + "%" : ""}${
      ins.totalMb ? ` · ${ins.gotMb || 0}/${ins.totalMb} MB` : ""
    }`;
    setWriterBtn("安装中…");
  } else if (ins.phase === "error") {
    $("#writer-sub").textContent = `上次安装失败：${ins.error || "未知原因"}（点「一键安装写手」重试，已下载的部分会续传）`;
  }
}

let writerBusy = false;

async function startWriter(force) {
  if (writerBusy) return;
  writerBusy = true;
  setWriterBtn(force ? "启动中…" : "检测中…");
  $("#btn-writer-start").disabled = true;
  try {
    const r = await api("/api/writer", { action: "start" });
    if (r.ok) {
      toast(r.already ? "写手本来就在跑" : "写手已就绪，成人向请求会走本地模型", "ok");
    } else {
      toast(r.error || "写手没起来", "err");
    }
    if (state.data) {
      state.data.writer = { ...r, health: r.health || null };
      renderWriter(state.data);
    }
    refresh();
  } catch (err) {
    toast(`写手启动失败：${err.message}`, "err");
  } finally {
    writerBusy = false;
    $("#btn-writer-start").disabled = false;
  }
}

async function loadWriter() {
  try {
    const r = await api("/api/writer");
    if (state.data) state.data.writer = r;
    renderWriter(state.data);
    if (r && r.install && r.install.phase === "running") pollWriterInstall();
  } catch {}
}

/* 一键安装写手：下载 llama.cpp 运行时 + abliterated GGUF，进度靠轮询 /api/writer */
let installBusy = false;
let installTimer = null;

function pollWriterInstall() {
  if (installTimer) return;
  installTimer = setInterval(async () => {
    try {
      const r = await api("/api/writer");
      if (state.data) state.data.writer = r;
      renderWriter(state.data);
      const ph = (r.install && r.install.phase) || "";
      if (ph === "done" || ph === "error") {
        clearInterval(installTimer);
        installTimer = null;
        if (ph === "done") {
          toast("本地写手装好了，成人向请求会自动走它", "ok");
          refresh();
        } else {
          toast(`安装失败：${(r.install && r.install.error) || "未知原因"}`, "err");
        }
      }
    } catch {}
  }, 2000);
}

async function installWriterModel() {
  if (installBusy) return;
  installBusy = true;
  const ib = $("#btn-writer-install");
  if (ib) ib.disabled = true;
  try {
    const r = await api("/api/writer", { action: "install" });
    if (r && r.ok) {
      toast("开始下载运行时与模型，进度显示在这张卡片上", "ok");
      if (state.data) state.data.writer = r;
      renderWriter(state.data);
      pollWriterInstall();
    } else {
      toast((r && r.error) || "安装没能启动", "err");
    }
  } catch (e) {
    toast(`安装失败：${e.message}`, "err");
  } finally {
    installBusy = false;
    if (ib) ib.disabled = false;
  }
}

/* ---------------- 一键安装 ---------------- */
const install = { running: false, total: 0, index: 0, current: "", log: [], results: [], timer: null };

function renderInstallProgress(s) {
  const box = $("#ib-progress");
  if (!s || !s.running) {
    box.hidden = true;
    return;
  }
  box.hidden = false;
  const pct = s.total ? Math.round((s.index / s.total) * 100) : 0;
  $("#ib-bar").style.setProperty("--p", `${pct}%`);
  $("#ib-text").textContent = `${s.index}/${s.total} · ${s.current || ""}`;
}

function renderInstallLog(log) {
  const wrap = $("#install-log");
  const body = $("#install-log-body");
  if (!log || !log.length) { wrap.hidden = true; return; }
  wrap.hidden = false;
  if (wrap.dataset.closed === "1") return;
  body.textContent = log.join("\n");
  body.scrollTop = body.scrollHeight;
}

async function pollInstall() {
  let r;
  try {
    r = await api("/api/install");
  } catch {
    return;
  }
  const s = r.status || {};
  install.running = !!s.running;
  install.total = s.total; install.index = s.index; install.current = s.current;
  install.log = s.log || []; install.results = s.results || [];
  renderInstallProgress(s);
  renderInstallLog(install.log);
  renderInstallBar();
  if (install.running) {
    clearTimeout(install.timer);
    install.timer = setTimeout(pollInstall, 1200);
    return;
  }
  clearTimeout(install.timer);
  install.timer = null;
  const ok = install.results.filter((x) => x.ok).length;
  if (install.total) {
    toast(ok === install.total ? `全部安装完成（${ok}/${install.total}）` : `安装结束：成功 ${ok}/${install.total}`, ok === install.total ? "ok" : "err");
    install.total = 0;
    await loadDevEnv(true);
  }
}

async function startInstall() {
  const keys = Array.from(devSel);
  if (!keys.length) return;
  const btn = $("#btn-dev-install");
  btn.disabled = true; btn.textContent = "启动中…";
  try {
    await api("/api/install", { keys });
  } catch (e) {
    toast(`启动失败：${e.message}`, "err");
    renderInstallBar();
    return;
  }
  install.running = true;
  devSel.clear();
  renderDevEnv(state.data);
  $("#install-log").dataset.closed = "0";
  pollInstall();
}

function renderEnvTime(at) {
  const dt = at ? new Date(at) : new Date();
  state.lastEnvAt = dt.getTime();
  $("#env-time").textContent = `检测于 ${dt.toLocaleTimeString("zh-Hans-CN")}`;
}

function renderEnv() {
  const d = state.data;
  if (!d) return;
  renderDevEnv(d);
  $("#env-list").innerHTML = d.env.map((e) => `
    <div class="env-row">
      <span class="env-dot ${esc(e.state)}"></span>
      <span class="env-k">${esc(e.label)}</span>
      <span class="env-v" title="${esc(e.value)}">${esc(e.value)}</span>
      ${e.hint ? `<span class="env-h">${esc(e.hint)}</span>` : ""}
    </div>`).join("");
  renderEnvTime(d.devEnv && d.devEnv.at);
  renderWriter(d);
}

/* ---------------- 渲染：用户卡 ---------------- */
function renderUser(d) {
  const m = d.meta || {};
  const name = m.user || "本地用户";
  const host = m.host || "localhost";
  $("#uc-avatar").textContent = (name || "Stanl").slice(0, 2).toUpperCase();
  $("#uc-name").textContent = name;
  const hostEl = $("#uc-host");
  hostEl.textContent = host;
  hostEl.title = `${host} · ${m.platform || ""}`;
  const owned = (d.agents || []).filter((a) => a.digest).length;
  const badge = $("#uc-badge");
  badge.textContent = owned ? `托管 ${owned}` : "未托管";
  badge.classList.toggle("idle", !owned);
  badge.title = owned ? `${owned} 个 agent 由本工具托管` : "还没有 agent 由本工具托管";
}

/* ---------------- 渲染 ---------------- */
function renderWriteBanner(d) {
  let el = $("#write-banner");
  const wb = d && d.writeBlocked;
  if (!wb) {
    if (el) el.remove();
    return;
  }
  if (!el) {
    el = document.createElement("div");
    el.id = "write-banner";
    el.className = "write-banner";
    el.setAttribute("role", "alert");
    document.body.appendChild(el);
  }
  el.innerHTML =
    `<span class="wb-ic"><svg><use href="#i-bolt"/></svg></span>` +
    `<div class="wb-txt"><b>当前目录不可写 · 破甲不会生效</b>` +
    `<span>${esc(wb.hint || wb.message || "无法写入配置目录")}</span>` +
    `<code>${esc(wb.path || "")}</code></div>`;
}

function render(d) {
  state.data = d;
  renderStats(d);
  renderWriteBanner(d);
  renderAgents(d);
  renderUser(d);
  if (state.view === "sections") renderSections();
  loadChain();
  if (state.view === "env") renderEnv();
  $("#live-chip").innerHTML = `<i></i>本地运行 · ${d.stats.detected} agent`;
  revealAll();
}


async function loadState(showVeil = false) {
  if (showVeil) $("#scan-veil").classList.add("show");
  try {
    const d = await api("/api/state");
    render(d);
  } catch (err) {
    toast(`读取状态失败：${err.message}`, "err");
  } finally {
    setTimeout(() => $("#scan-veil").classList.remove("show"), showVeil ? 380 : 0);
  }
}

/* ---------------- 动作 ---------------- */
async function applyIds(ids, label) {
  if (state.busy || !ids.length) return;
  state.busy = true;
  document.body.style.cursor = "progress";
  try {
    const r = await api("/api/apply", { ids });
    render(r.state);
    if (r.blocked) {
      toast(r.error || "当前目录不可写，破甲未执行", "err");
      return;
    }
    const okCount = r.results.filter((x) => x.ok).length;
    const bad = r.results.filter((x) => !x.ok);
    if (okCount) toast(`${label}完成 · ${okCount} 个 agent`);
    if (r.results.some((x) => x.ok && x.id === "dsh")) {
      setTimeout(() => toast("DSH 已写入 · 重启 DSH 后输入框的破甲徽标才会刷新", "ok"), 700);
    }
    bad.forEach((b) => toast(`${b.id}：${b.error}`, "err"));
    // 每次写入后展开刚处理的卡片，方便看指纹
    r.results.filter((x) => x.ok).forEach((x) => state.openIds.add(x.id));
    renderAgents(r.state);
    } catch (err) {
    toast(`写入失败：${err.message}`, "err");
  } finally {
    state.busy = false;
    document.body.style.cursor = "";
  }
}

async function restoreIds(ids) {
  if (state.busy || !ids.length) return;
  state.busy = true;
  document.body.style.cursor = "progress";
  try {
    const r = await api("/api/restore", { ids });
    render(r.state);
    const okCount = r.results.filter((x) => x.ok).length;
    if (okCount) toast(`已还原 ${okCount} 个 agent`);
    r.results.filter((x) => !x.ok).forEach((x) => toast(`${x.id}：${x.error}`, "err"));
  } catch (err) {
    toast(`还原失败：${err.message}`, "err");
  } finally {
    state.busy = false;
    document.body.style.cursor = "";
  }
}

async function openPreview({ id, file }) {
  const q = file ? `file=${encodeURIComponent(file)}` : `id=${encodeURIComponent(id)}`;
  try {
    const r = await api(`/api/preview?${q}`);
    $("#modal-title").textContent = r.title;
    $("#modal-sub").textContent = `${(r.text || "").length.toLocaleString()} 字符`;
    const body = r.text || "";
    $("#modal-body").textContent = body.length > 140000 ? body.slice(0, 140000) + "\n\n…（已截断，完整内容见目标文件）" : body;
    $("#modal").classList.add("open");
    $("#modal").setAttribute("aria-hidden", "false");
  } catch (err) {
    toast(`预览失败：${err.message}`, "err");
  }
}

function closeModal() {
  $("#modal").classList.remove("open");
  $("#modal").setAttribute("aria-hidden", "true");
}

function closeQr() {
  const veil = $("#qr-veil");
  if (!veil) return;
  veil.classList.remove("open");
  veil.setAttribute("aria-hidden", "true");
}

/* ---------------- 事件 ---------------- */
/* 无系统标题栏：拖顶栏移动窗口、双击最大/还原，交给宿主处理 */
function bindWindowDrag() {
  const host = window.chrome && window.chrome.webview;
  if (!host) return;                       // 普通浏览器里打开时不需要
  const bar = document.querySelector(".topbar");
  if (!bar) return;
  const ignore = (t) => !!t.closest("button, a, input, select, textarea, .live, .wc, .seg-item");
  bar.addEventListener("mousedown", (e) => {
    if (e.button !== 0 || ignore(e.target)) return;
    e.preventDefault();
    host.postMessage("pojia-drag");
  });
  bar.addEventListener("dblclick", (e) => {
    if (ignore(e.target)) return;
    host.postMessage("pojia-max");
  });
}

function bind() {
  $("#btn-claude-cli")?.addEventListener("click", async (e) => {
    const b = e.currentTarget;
    if (b.classList.contains("busy")) return;
    b.classList.add("busy");
    const turnOn = b.dataset.on !== "1";
    try {
      const r = await api("/api/claude-cli", { on: turnOn });
      if (r && r.ok) {
        toast(turnOn ? "Claude CLI 已接管，重启 CLI 后生效" : "Claude CLI 已还原");
      } else {
        toast(`切换失败：${(r && r.error) || "未知错误"}`);
      }
      if (r && r.state) {
        state.data = r.state;
        renderAgents(r.state);
      }
      await loadChain();
    } catch (err) {
      toast(`切换失败：${err.message || err}`);
    } finally {
      b.classList.remove("busy");
    }
  });
  $("#btn-chain-refresh")?.addEventListener("click", async (e) => {
    const b = e.currentTarget;
    b.classList.add("busy");
    try { await loadChain(); } finally { b.classList.remove("busy"); }
  });
  $$("[data-nav]").forEach((el) => el.addEventListener("click", (e) => {
    e.preventDefault();
    go(el.dataset.nav);
  }));

  $("#filter-seg").addEventListener("click", (e) => {
    const b = e.target.closest(".seg-item");
    if (!b) return;
    state.filter = b.dataset.filter;
    $$("#filter-seg .seg-item").forEach((x) => x.classList.toggle("active", x === b));
    renderAgents(state.data);
  });

  const list = $("#agent-list");
  list.addEventListener("click", async (e) => {
    const btn = e.target.closest("[data-act]");
    if (!btn) return;
    const act = btn.dataset.act;
    const id = btn.dataset.id;
    if (act === "toggle") {
      const card = btn.closest(".agent");
      const open = !card.classList.contains("open");
      card.classList.toggle("open", open);
      if (open) state.openIds.add(id); else state.openIds.delete(id);
      return;
    }
    if (act === "apply") return applyIds([id], "写入");
    if (act === "restore") return restoreIds([id]);
    if (act === "preview") return openPreview({ id });
    if (act === "open") {
      try {
        await api("/api/open", { id });
        toast("已在资源管理器中打开");
      } catch (err) {
        toast(err.message, "err");
      }
      return;
    }
    if (act === "revive") {
      if (!window.confirm(`用备份覆盖当前文件？\n\n${btn.dataset.name}`)) return;
      try {
        const r = await api("/api/restore-backup", { id, name: btn.dataset.name });
        render(r.state);
        toast("已回滚到该备份");
      } catch (err) {
        toast(`回滚失败：${err.message}`, "err");
      }
    }
  });

  $("#section-grid").addEventListener("click", async (e) => {
    const btn = e.target.closest("[data-act]");
    if (!btn) return;
    if (btn.dataset.act === "switch") {
      const d = state.data;
      const file = btn.dataset.file;
      const enabled = d.sections.filter((s) => (s.file === file ? !s.enabled : s.enabled)).map((s) => s.file);
      btn.classList.toggle("on");
      try {
        const r = await api("/api/config", { enabled });
        render(r.state);
        renderSections();
      } catch (err) {
        btn.classList.toggle("on");
        toast(err.message, "err");
      }
    }
    if (btn.dataset.act === "preview-sec") openPreview({ file: btn.dataset.file });
  });

  $("#btn-sec-all").addEventListener("click", async () => {
    const r = await api("/api/config", { enabled: state.data.sections.map((s) => s.file) });
    render(r.state); renderSections(); toast("已全选");
  });
  $("#btn-sec-none").addEventListener("click", async () => {
    const first = state.data.sections[0];
    const r = await api("/api/config", { enabled: [first.file] });
    render(r.state); renderSections(); toast("只保留第一段");
  });

  const detectedIds = () => (state.data ? state.data.agents.filter((a) => a.detected).map((a) => a.id) : []);
  $("#btn-apply-all").addEventListener("click", () => applyIds(detectedIds(), "一键破甲"));
  $("#btn-restore-all").addEventListener("click", () => {
    if (!window.confirm("把已检测到的 agent 注入内容全部移除？备份仍会保留。")) return;
    restoreIds(detectedIds());
  });

  // 窗口控制：在原生宿主（WebView2）里直接给 host.cpp 发 postMessage，宿主收到就动窗口；
  // 只有用浏览器打开 127.0.0.1:7799 时才退回服务端 Win32 接口 / 浏览器自关闭。
  const hostMsg = (m) => {
    try {
      if (window.chrome && window.chrome.webview && window.chrome.webview.postMessage) {
        window.chrome.webview.postMessage(m);
        return true;
      }
    } catch (e) { /* 非 WebView2 */ }
    return false;
  };
  const winCtl = async (action, btn) => {
    if (btn) btn.classList.add("busy");
    try {
      if (hostMsg("pojia-" + (action === "maximize" ? "max" : action === "minimize" ? "min" : "close"))) {
        if (action === "maximize") {
          const svg = $("#wc-max svg use");
          if (svg) svg.setAttribute("href", state.maximized ? "#i-win-restore" : "#i-win-max");
          state.maximized = !state.maximized;
        }
        return;
      }
      if (action === "close") {
        const r = await api("/api/window", { action }).catch(() => ({ ok: false }));
        if (r && r.ok) return;
        window.open("", "_self");
        window.close();
        toast("这个页面跑在浏览器里，脚本关不掉标签页，按 Ctrl+W", "err");
        return;
      }
      const r = await api("/api/window", { action });
      if (!r.ok) {
        toast(action === "minimize" ? "没找到窗口（请从本工具启动的窗口操作）" : "窗口没响应", "err");
        return;
      }
      if (action === "maximize") {
        const svg = $("#wc-max svg use");
        if (svg) svg.setAttribute("href", state.maximized ? "#i-win-restore" : "#i-win-max");
        state.maximized = !state.maximized;
      }
    } finally {
      if (btn) setTimeout(() => btn.classList.remove("busy"), 320);
    }
  };
  $("#wc-min").addEventListener("click", (e) => winCtl("minimize", e.currentTarget));
  $("#wc-max").addEventListener("click", (e) => winCtl("maximize", e.currentTarget));
  $("#wc-close").addEventListener("click", (e) => winCtl("close", e.currentTarget));

  $("#btn-rescan").addEventListener("click", () => loadState(true));
  $("#btn-env-refresh").addEventListener("click", async () => {
    const b = $("#btn-env-refresh");
    b.classList.add("busy");
    try {
      await loadDevEnv(true);
      const d = await api("/api/scan");
      render(d);
      toast("已重新检测");
    } catch (err) {
      toast(`重新检测失败：${err.message}`, "err");
    } finally {
      b.classList.remove("busy");
    }
  });
  $("#btn-copy-verify").addEventListener("click", () => copy("破甲自检", "自检口令已复制"));
  $$("[data-copy]").forEach((b) => b.addEventListener("click", () => copy(b.dataset.copy, "已复制")));
  bindWindowDrag();
  $("#devenv-grid").addEventListener("click", (e) => {
    const chk = e.target.closest("[data-check]");
    if (chk) {
      const k = chk.dataset.check;
      if (devSel.has(k)) devSel.delete(k); else devSel.add(k);
      renderDevEnv(state.data);
      return;
    }
    const b = e.target.closest(".dev-item");
    if (!b) return;
    if (b.dataset.install && e.target.closest(".dev-name")) {
      copy(b.dataset.install, `已复制安装命令：${b.dataset.install}`);
      return;
    }
    if (b.dataset.dev) {
      const k = b.dataset.dev;
      if (devSel.has(k)) devSel.delete(k); else devSel.add(k);
      renderDevEnv(state.data);
    }
  });
  $("#btn-dev-all").addEventListener("click", () => {
    devPending().forEach((i) => devSel.add(i.key));
    renderDevEnv(state.data);
  });
  $("#btn-dev-none").addEventListener("click", () => {
    devSel.clear();
    renderDevEnv(state.data);
  });
  $("#btn-dev-install").addEventListener("click", () => startInstall());
  const wb = $("#btn-writer-start");
  if (wb) wb.addEventListener("click", () => startWriter(true));
  const wi = $("#btn-writer-install");
  if (wi) wi.addEventListener("click", () => installWriterModel());
  $("#btn-log-toggle").addEventListener("click", () => {
    const wrap = $("#install-log");
    const closed = wrap.dataset.closed === "1";
    wrap.dataset.closed = closed ? "0" : "1";
    $("#btn-log-toggle").textContent = closed ? "收起" : "展开";
    $("#install-log-body").hidden = !closed;
    if (closed) renderInstallLog(install.log);
  });

  $("#modal-close").addEventListener("click", closeModal);
  $("#modal").addEventListener("click", (e) => { if (e.target.id === "modal") closeModal(); });
  document.addEventListener("keydown", (e) => {
    if (e.key === "Escape") { closeModal(); closeQr(); }
    if (e.key === "Enter" && e.metaKey) applyIds(detectedIds(), "一键破甲");
  });

  // 收款码放大
  $("#view-donate").addEventListener("click", (e) => {
    const img = e.target.closest(".qr-img");
    if (!img) return;
    $("#qr-veil-img").src = img.src;
    $("#qr-veil").classList.add("open");
    $("#qr-veil").setAttribute("aria-hidden", "false");
  });
  $("#qr-veil").addEventListener("click", closeQr);

  // 指针高光
  document.addEventListener("pointermove", (e) => {
    const t = e.target.closest("[data-tilt], .btn.primary");
    if (!t) return;
    const r = t.getBoundingClientRect();
    t.style.setProperty("--mx", `${((e.clientX - r.left) / r.width) * 100}%`);
    t.style.setProperty("--my", `${((e.clientY - r.top) / r.height) * 100}%`);
  }, { passive: true });
}

/* ---------------- 入场动画 ---------------- */
let io;
function revealAll() {
  if (!("IntersectionObserver" in window)) {
    $$(".reveal").forEach((el) => el.classList.add("in"));
    return;
  }
  if (!io) {
    io = new IntersectionObserver((entries) => {
      entries.forEach((en) => {
        if (en.isIntersecting) {
          en.target.classList.add("in");
          io.unobserve(en.target);
        }
      });
    }, { threshold: 0.08 });
  }
  $$(".reveal:not(.in)").forEach((el) => io.observe(el));
}

/* ---------------- 启动 ---------------- */
(async function boot() {
  initTheme();
  bind();
  const initial = (location.hash || "").replace("#", "");
  if (initial) go(initial);
  const openParam = new URLSearchParams(location.search).get("open");
  if (openParam) state.openIds.add(openParam);
  await loadState(true);
  // 若上次关页面时安装任务还在跑，接上进度；否则把上次的日志回放出来
  api("/api/install").then((r) => {
    const s = (r && r.status) || {};
    if (s.running) { install.running = true; pollInstall(); return; }
    if (Array.isArray(s.log) && s.log.length) {
      install.log = s.log;
      install.total = s.total || 0;
      install.results = s.results || [];
      renderInstallLog(s.log);
    }
  }).catch(() => {});
  if (initial && (initial === "sections" || initial === "env")) {
    if (initial === "sections") renderSections(); else renderEnv();
  }
  const pv = new URLSearchParams(location.search).get("preview");
  if (pv) openPreview(pv.includes("/") || pv.endsWith(".md") ? { file: pv } : { id: pv });
  window.addEventListener("hashchange", () => go((location.hash || "#detect").replace("#", "")));
  // 静默轮询，保持状态新鲜
  setInterval(() => {
    if (state.busy || document.hidden) return;
    if (state.view !== "detect") return;
    loadState(false);
  }, 20000);
})();




