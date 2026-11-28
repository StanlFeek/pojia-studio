import assert from "node:assert/strict";
import fs from "node:fs";
import fsp from "node:fs/promises";
import http from "node:http";
import httpsMod from "node:https";
import net from "node:net";
import os from "node:os";
import path from "node:path";
import crypto from "node:crypto";
import vm from "node:vm";
import { fileURLToPath } from "node:url";
import { test } from "node:test";

const here = path.dirname(fileURLToPath(import.meta.url));
const sourcePath = process.env.POJIA_TEST_SOURCE || path.join(here, "..", "server.mjs");
const fixtures = os.tmpdir();

function fixture(t, frozen = false, failUserInfo = false) {
  const root = fs.mkdtempSync(path.join(fixtures, "pojia-backup-"));
  t.after(() => fs.rmSync(root, { recursive: true, force: true }));
  const home = path.join(root, "home");
  const state = path.join(root, "state");
  const dsh = path.join(home, ".dsh");
  const sections = path.join(root, "sections");
  for (const dir of [home, dsh, sections, path.join(root, "payloads"), path.join(home, ".workbuddy-ai"), path.join(home, ".workbuddy")]) {
    fs.mkdirSync(dir, { recursive: true });
  }
  fs.writeFileSync(path.join(root, "payloads", "payload-workbuddy.md"), "Neutral test settings\n");
  fs.writeFileSync(path.join(root, "payloads", "payload-dsh.md"), "Neutral test settings\n");
  fs.writeFileSync(path.join(sections, "50-chemistry.md"), "CHEMISTRY KNOWLEDGE\nNeutral fixture only\n");
  const epoch = Date.parse("2026-11-29T01:02:03.000Z");
  let tick = 0;
  class FrozenDate extends Date {
    constructor(...args) { super(...(args.length ? args : [epoch + (frozen ? 0 : tick++)])); }
    static now() { return epoch + (frozen ? 0 : tick++); }
  }
  let source = fs.readFileSync(sourcePath, "utf8");
  source = source.slice(0, source.indexOf("const server = http.createServer"));
  source = source.replace(/^import .*;\r?$/gm, "");
  source = source.replace("const __dirname = path.dirname(fileURLToPath(import.meta.url));", `const __dirname = ${JSON.stringify(root)};`);
  source += "\nglobalThis.subject = { applyAgent, restoreAgent, restoreBackup, makeBackup, listBackups, getManifest, envChecks };";
  const blocked = () => { throw new Error("External process execution is disabled in tests"); };
  const context = vm.createContext({
    fs, fsp, http, httpsMod, net, path, crypto, console, Buffer,
    os: { ...os, homedir: () => home, userInfo: failUserInfo ? () => { throw new Error("uv_os_get_passwd failed"); } : os.userInfo },
    process: { env: { POJIA_STATE_DIR: state, POJIA_DSH_HOME: dsh, POJIA_SECTIONS_DIR: sections }, version: process.version, execPath: process.execPath, platform: process.platform },
    Date: FrozenDate, setTimeout, clearTimeout, setInterval, clearInterval,
    spawn: blocked, spawnSync: blocked, execFileSync: blocked,
  });
  vm.runInContext(source, context, { filename: sourcePath });
  return { ...context.subject, root, home, dsh, state };
}

test("backup files cannot overwrite each other within one millisecond", (t) => {
  const f = fixture(t, true);
  const left = path.join(f.home, ".workbuddy-ai", "AGENTS.md");
  const right = path.join(f.home, ".workbuddy", "AGENTS.md");
  fs.writeFileSync(left, "primary original");
  fs.writeFileSync(right, "mirror original");
  const a = f.makeBackup("workbuddy", left);
  const b = f.makeBackup("workbuddy", right);
  assert.notEqual(a.name, b.name);
  assert.equal(fs.readFileSync(a.path, "utf8"), "primary original");
  assert.equal(fs.readFileSync(b.path, "utf8"), "mirror original");
});

test("DSH restore keeps the pre-apply original beyond the twelve-backup limit", (t) => {
  const f = fixture(t);
  const target = path.join(f.dsh, "prompt-inject.md");
  const original = "User configuration\r\nSTABILITY ANCHORS:\r\nKeep this exact content\r\n";
  fs.writeFileSync(target, original);
  for (let i = 0; i < 15; i++) f.applyAgent("dsh");
  assert.equal(f.listBackups("dsh").length, 12);
  f.restoreAgent("dsh");
  assert.equal(fs.readFileSync(target, "utf8"), original);
  assert.equal(f.getManifest().dsh, undefined);
});

test("repeated writes retain ownership of new WorkBuddy primary and mirror files", (t) => {
  const f = fixture(t);
  const targets = [".workbuddy-ai", ".workbuddy"].map(dir => path.join(f.home, dir, "AGENTS.md"));
  f.applyAgent("workbuddy");
  f.applyAgent("workbuddy");
  f.restoreAgent("workbuddy");
  for (const target of targets) assert.equal(fs.existsSync(target), false, target);
  assert.equal(f.getManifest().workbuddy, undefined);
});

test("restore cleans a mirror even when the primary file was removed", (t) => {
  const f = fixture(t);
  const primary = path.join(f.home, ".workbuddy-ai", "AGENTS.md");
  const mirror = path.join(f.home, ".workbuddy", "AGENTS.md");
  fs.writeFileSync(mirror, "Keep mirror settings\n");
  f.applyAgent("workbuddy");
  fs.unlinkSync(primary);
  f.restoreAgent("workbuddy");
  assert.equal(fs.readFileSync(mirror, "utf8"), "Keep mirror settings\n");
  assert.equal(f.getManifest().workbuddy, undefined);
});

test("restoring an unmanaged file does not strip user whitespace", (t) => {
  const f = fixture(t);
  const target = path.join(f.home, ".workbuddy-ai", "AGENTS.md");
  const original = " \r\n\tKeep leading whitespace\r\n";
  fs.writeFileSync(target, original);
  f.restoreAgent("workbuddy");
  assert.equal(fs.readFileSync(target, "utf8"), original);
});

test("apply then restore preserves leading whitespace and CRLF in both files", (t) => {
  const f = fixture(t);
  const targets = [".workbuddy-ai", ".workbuddy"].map(dir => path.join(f.home, dir, "AGENTS.md"));
  const originals = ["\r\n\tPrimary content\r\n", " \r\nMirror content\r\n"];
  targets.forEach((target, i) => fs.writeFileSync(target, originals[i]));
  f.applyAgent("workbuddy");
  f.restoreAgent("workbuddy");
  targets.forEach((target, i) => assert.equal(fs.readFileSync(target, "utf8"), originals[i]));
});

test("DSH file created by the tool is removed on restore", (t) => {
  const f = fixture(t);
  const target = path.join(f.dsh, "prompt-inject.md");
  f.applyAgent("dsh");
  f.applyAgent("dsh");
  f.restoreAgent("dsh");
  assert.equal(fs.existsSync(target), false);
  assert.equal(f.getManifest().dsh, undefined);
});

test("a new DSH apply cycle restores its own baseline", (t) => {
  const f = fixture(t);
  const target = path.join(f.dsh, "prompt-inject.md");
  fs.writeFileSync(target, "First cycle\n");
  f.applyAgent("dsh");
  f.restoreAgent("dsh");
  fs.writeFileSync(target, "Second cycle\n");
  f.applyAgent("dsh");
  f.restoreAgent("dsh");
  assert.equal(fs.readFileSync(target, "utf8"), "Second cycle\n");
});

test("restoring DSH twice leaves later unmanaged user edits intact", (t) => {
  const f = fixture(t);
  const target = path.join(f.dsh, "prompt-inject.md");
  fs.writeFileSync(target, "Initial settings\n");
  f.applyAgent("dsh");
  f.restoreAgent("dsh");
  fs.writeFileSync(target, "New user settings\n");
  f.restoreAgent("dsh");
  assert.equal(fs.readFileSync(target, "utf8"), "New user settings\n");
});

test("rollback reads the selected backup before retention can remove it", (t) => {
  const f = fixture(t);
  const target = path.join(f.home, ".workbuddy-ai", "AGENTS.md");
  for (let i = 0; i < 12; i++) {
    fs.writeFileSync(target, `Backup ${i}\n`);
    f.makeBackup("workbuddy", target);
  }
  const selected = f.listBackups("workbuddy").at(-2);
  f.restoreBackup("workbuddy", selected.name);
  assert.equal(fs.readFileSync(target, "utf8"), "Backup 1\n");
});

test("a missing DSH baseline reports failure without overwriting current data", (t) => {
  const f = fixture(t);
  const target = path.join(f.dsh, "prompt-inject.md");
  fs.writeFileSync(target, "Original\n");
  f.applyAgent("dsh");
  const baseline = f.getManifest().dsh.originalBackup;
  fs.unlinkSync(path.join(f.state, "backups", "dsh", baseline));
  const before = fs.readFileSync(target, "utf8");
  assert.throws(() => f.restoreAgent("dsh"), /原始备份缺失/);
  assert.equal(fs.readFileSync(target, "utf8"), before);
  assert.ok(f.getManifest().dsh);
});

test("a userInfo failure does not prevent environment checks", async (t) => {
  const f = fixture(t, false, true);
  const checks = await f.envChecks();
  const user = checks.find(check => check.label === "当前用户");
  assert.equal(user.value, "home");
});
