import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import os from "node:os";
import http from "node:http";
import net from "node:net";
import { once } from "node:events";
import { spawn } from "node:child_process";
import { fileURLToPath } from "node:url";
import { test } from "node:test";

const here = path.dirname(fileURLToPath(import.meta.url));
const source = process.env.POJIA_TEST_SOURCE || path.join(here, "..", "server.mjs");

async function start(t) {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), "pojia-http-"));
  const probe = net.createServer();
  probe.listen(0, "127.0.0.1");
  await once(probe, "listening");
  const port = probe.address().port;
  await new Promise(resolve => probe.close(resolve));
  const home = path.join(root, "home");
  fs.mkdirSync(home, { recursive: true });
  const child = spawn(process.execPath, [source], {
    cwd: path.dirname(source), windowsHide: true,
    env: {
      ...process.env, USERPROFILE: home, HOME: home,
      APPDATA: path.join(root, "roaming"), LOCALAPPDATA: path.join(root, "local"),
      POJIA_STATE_DIR: path.join(root, "state"), POJIA_DSH_HOME: path.join(home, ".dsh"),
      POJIA_SECTIONS_DIR: path.join(root, "sections"), POJIA_PORT: String(port), POJIA_NO_OPEN: "1",
    },
    stdio: ["ignore", "pipe", "pipe"],
  });
  let log = "";
  let spawnError;
  child.stdout.on("data", chunk => { log += chunk; });
  child.stderr.on("data", chunk => { log += chunk; });
  child.on("error", error => { spawnError = error; });
  t.after(async () => {
    if (child.exitCode === null && child.signalCode === null && !spawnError) {
      const exited = once(child, "exit");
      child.kill();
      await exited;
    }
    fs.rmSync(root, { recursive: true, force: true });
  });
  const base = `http://127.0.0.1:${port}`;
  for (let i = 0; i < 100; i++) {
    if (spawnError) throw spawnError;
    if (child.exitCode !== null) throw new Error(log);
    try {
      const health = await fetch(`${base}/api/health`, { signal: AbortSignal.timeout(200) });
      if (health.ok) return { base, port, home, log: () => log };
    } catch {}
    await new Promise(resolve => setTimeout(resolve, 50));
  }
  throw new Error(`Server did not start: ${log}`);
}

test("isolated server serves the UI and reports only fixture agent paths", async (t) => {
  const f = await start(t);
  const page = await fetch(f.base);
  assert.equal(page.status, 200);
  assert.match(page.headers.get("content-type"), /text\/html/);
  assert.match(await page.text(), /POJIA/);
  const response = await fetch(`${f.base}/api/state`);
  assert.equal(response.status, 200, await response.clone().text());
  const state = await response.json();
  assert.equal(state.agents.length, 4);
  for (const agent of state.agents) assert.ok(agent.targetPath.startsWith(f.home), agent.targetPath);
  for (const asset of ["/app.js", "/styles.css", "/assets/icon-codex.png"]) {
    assert.equal((await fetch(f.base + asset)).status, 200, asset);
  }
});

test("malformed request URLs return 400 and leave the server alive", async (t) => {
  const f = await start(t);
  const result = await new Promise(resolve => {
    const request = http.request({ hostname: "127.0.0.1", port: f.port, path: "http://[", method: "GET" }, response => {
      response.resume();
      response.on("end", () => resolve({ status: response.statusCode }));
    });
    request.on("error", error => resolve({ error: error.message }));
    request.setTimeout(3000, () => request.destroy(new Error("Request timed out")));
    request.end();
  });
  assert.equal(result.status, 400, JSON.stringify(result));
  assert.equal((await fetch(`${f.base}/api/health`)).status, 200);
});

test("invalid JSON returns a client error and leaves the server alive", async (t) => {
  const f = await start(t);
  const response = await fetch(`${f.base}/api/config`, {
    method: "POST", headers: { "Content-Type": "application/json" }, body: "{broken",
  });
  assert.equal(response.status, 400);
  assert.equal((await fetch(`${f.base}/api/health`)).status, 200);
});
