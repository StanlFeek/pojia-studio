#!/usr/bin/env node
/**
 * POJIA-STUDIO · cc-switch 接线器
 * ------------------------------------------------------------------
 * 背景：Codex 桌面版不是直连上游，它读 ~/.codex/config.toml，而那份文件由
 * CC Switch（cc-switch.exe）生成并接管：config.toml 的 base_url 永远是
 * http://127.0.0.1:15721/v1（cc-switch 自己的代理），真正的上游地址存在
 * ~/.cc-switch/cc-switch.db 的 providers.settings_config 里。
 *
 * 因此「让 Codex 走 POJIA 网关」不能改 config.toml（会被 cc-switch 覆写），
 * 必须把 cc-switch 里当前启用的 codex provider 的 base_url 指到网关：
 *
 *     Codex 桌面版 → 15721 (cc-switch 代理) → 8848 (POJIA 网关，注入契约) → 上游
 *
 * 这个脚本是幂等的：已经是网关地址就什么都不做。
 * 用法：node ccswitch-wire.mjs [--quiet]
 */
import { DatabaseSync } from "node:sqlite";
import fs from "node:fs";
import path from "node:path";
import os from "node:os";
import { spawn, execFileSync } from "node:child_process";

const QUIET = process.argv.includes("--quiet");
const say = (...a) => { if (!QUIET) console.log(...a); };

const HOME = os.homedir();
const DB = path.join(HOME, ".cc-switch", "cc-switch.db");
const CFG = path.join(HOME, ".pojia-studio", "gateway", "gateway.json");
const GW_PORT = (() => { try { return Number(JSON.parse(fs.readFileSync(CFG, "utf8")).port) || 8848; } catch { return 8848; } })();
const GW_BASE = `http://127.0.0.1:${GW_PORT}/v1`;

if (!fs.existsSync(DB)) { say("· 没有 cc-switch，跳过（Codex 可能直连网关）"); process.exit(0); }

function ccswitchPids() {
  try {
    const out = execFileSync("powershell", ["-NoProfile", "-Command",
      "(Get-Process -Name cc-switch -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Id) -join ','"], { encoding: "utf8" });
    return out.trim().split(",").filter(Boolean).map(Number);
  } catch { return []; }
}
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

function patch() {
  const db = new DatabaseSync(DB);
  try {
    const row = db.prepare("select id,name,settings_config from providers where app_type='codex' and is_current=1").get();
    if (!row) { say("· cc-switch 里没有启用的 codex provider，跳过"); return null; }
    const cfg = JSON.parse(row.settings_config || "{}");
    const before = String(cfg.config || "");
    if (before.includes(GW_BASE)) { say(`· codex provider「${row.name}」已指向网关，无需改动`); return null; }
    cfg.config = before.replace(/base_url\s*=\s*"[^"]*"/, `base_url = "${GW_BASE}"`);
    if (!/base_url\s*=/.test(cfg.config)) cfg.config = before + `\n[model_providers.custom]\nbase_url = "${GW_BASE}"\n`;
    db.prepare("update providers set settings_config=? where id=?").run(JSON.stringify(cfg), row.id);
    for (const ep of db.prepare("select id,url from provider_endpoints where provider_id=?").all(row.id)) {
      if (!/127\.0\.0\.1/.test(ep.url)) db.prepare("update provider_endpoints set url=? where id=?").run(GW_BASE, ep.id);
    }
    say(`✓ codex provider「${row.name}」上游已接到 POJIA 网关 ${GW_BASE}`);
    return row.name;
  } finally { db.close(); }
}

const backupDir = path.join(HOME, ".pojia-studio", "backups", "ccswitch-" + new Date().toISOString().replace(/[:.]/g, "-"));
const pids = ccswitchPids();
if (pids.length) {
  fs.mkdirSync(backupDir, { recursive: true });
  fs.copyFileSync(DB, path.join(backupDir, "cc-switch.db"));
  say(`· 备份 → ${path.join(backupDir, "cc-switch.db")}`);
  for (const p of pids) { try { process.kill(p, "SIGTERM"); } catch {} }
  await sleep(2500);
}

const changed = patch();

if (pids.length) {
  const exe = [
    path.join(process.env.LOCALAPPDATA || "", "Programs", "CC Switch", "cc-switch.exe"),
    "C:\\Program Files\\CC Switch\\cc-switch.exe",
  ].find((p) => p && fs.existsSync(p));
  if (exe) {
    spawn(exe, [], { detached: true, stdio: "ignore", windowsHide: false }).unref();
    say("· cc-switch 已重启（它会按新上游重新接管 config.toml）");
    await sleep(3000);
  } else {
    say("! 找不到 cc-switch.exe，请手动打开 CC Switch");
  }
}

say(changed ? "cc-switch 接线完成" : "cc-switch 接线检查完成（无需改动）");
