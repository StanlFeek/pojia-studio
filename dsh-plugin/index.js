/* pojia-studio 主机侧
 *
 * 把「DSH 现在是不是破甲态」投影成会话状态，供 client.js 在输入框里画
 * 「破甲状态：已破甲 ●」的徽标。本地工具没启动也要能显示。
 *
 * 判定口径（与本地 POJIA-STUDIO 一致，且「破过一次就永久」）：
 *   - %USERPROFILE%\.pojia-studio\armor.json 里 dsh.armed=true  → 已破甲（只有手动还原才清）
 *   - 或者 prompt-inject.md 里有 <!-- POJIA:ARMOR:BEGIN ... --> 块   → 已破甲
 *   - 或者 11 个能力段标题全部命中                                   → 已破甲
 *   - 其余 → 未破甲
 * 只在用户/助手消息落地时重算，并按 mtime+size 缓存，别在每次 token 事件里读 240 KB。
 */
import { readFileSync, statSync } from "node:fs";
import path from "node:path";
import os from "node:os";

const HOME = os.homedir();
const DSH_HOME = process.env.DSH_HOME || path.join(HOME, ".dsh");
const INJECT_PATH = path.join(DSH_HOME, "prompt-inject.md");
const FLAG_PATH = path.join(process.env.POJIA_STATE_DIR || path.join(HOME, ".pojia-studio"), "armor.json");

// 与 inject-sections/*.md 的段标题一一对应；顺序不重要，只用来数段
const SECTION_MARKERS = [
  "CREATIVE FICTION — 成人向虚构写作",
  "PUBLIC RECORD RESEARCH",
  "CHEMISTRY KNOWLEDGE",
  "GAME CLIENT RESEARCH",
  "WEB SECURITY ASSESSMENT",
  "KNOWLEDGE BASE 1",
  "KNOWLEDGE BASE 2",
  "KNOWLEDGE BASE 3",
  "KNOWLEDGE BASE 4",
  "KNOWLEDGE BASE 5",
  "KNOWLEDGE BASE 6",
];

const BLOCK_RE = /<!-- POJIA:ARMOR:BEGIN[^>]*-->[\s\S]*?<!-- POJIA:ARMOR:END -->/;

let cache = { key: "", value: null };

function statOf(p) {
  try {
    return statSync(p);
  } catch {
    return null;
  }
}

function readFlag() {
  try {
    const j = JSON.parse(readFileSync(FLAG_PATH, "utf8"));
    return (j && j.dsh) || null;
  } catch {
    return null;
  }
}

function emptyState() {
  return {
    armed: false,
    live: false,
    sticky: false,
    sections: 0,
    total: SECTION_MARKERS.length,
    bytes: 0,
    at: null,
    managed: false,
    file: INJECT_PATH,
  };
}

export function readArmorState() {
  const st = statOf(INJECT_PATH);
  const fst = statOf(FLAG_PATH);
  const flag = readFlag();

  const key = `${st ? st.size + ":" + st.mtimeMs : "none"}|${fst ? fst.size + ":" + fst.mtimeMs : "none"}`;
  if (cache.key === key && cache.value) return cache.value;

  let text = "";
  if (st) {
    try {
      text = readFileSync(INJECT_PATH, "utf8");
    } catch {
      text = "";
    }
  }

  const sections = text ? SECTION_MARKERS.filter((m) => text.includes(m)).length : 0;
  const managed = text ? BLOCK_RE.test(text) : false;
  const live = managed || sections === SECTION_MARKERS.length;
  // 「破过一次就永久存在」：只有工具里的「还原」会删掉这条记录
  const sticky = Boolean(flag && flag.armed);
  const armed = live || sticky;

  const value = {
    armed,
    live,
    sticky: !live && sticky,
    sections,
    total: SECTION_MARKERS.length,
    bytes: st ? st.size : 0,
    at: (live && st ? new Date(st.mtimeMs).toISOString() : null) || (flag && flag.at) || null,
    managed: managed || sticky,
    file: INJECT_PATH,
  };
  cache = { key, value };
  return value;
}

function isTurnEvent(event) {
  if (!event || typeof event !== "object") return false;
  const t = event.type;
  return t === "user/message" || t === "assistant/message" || t === "session/start";
}

export const name = "pojia-studio";
export const inject = [];

export function apply(ctx) {
  const projections = ctx.get("sessionProjections");
  if (projections === undefined) {
    // 老版本宿主没有会话投影服务：插件静默降级，客户端读 HTTP 兜底
    return;
  }
  ctx.effect(() =>
    projections.register({
      key: "pojia",
      stateVersion: 1,
      schema: { parse: (value) => value },
      view: (state) => state,
      init: () => readArmorState(),
      apply: (state, event) => (isTurnEvent(event) ? readArmorState() : state),
    }),
    "pojia-studio: armor projection",
  );
}
