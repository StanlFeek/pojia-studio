import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { fileURLToPath } from "node:url";
import { test } from "node:test";

test("restore reports failures instead of showing an empty success message", async () => {
  const here = path.dirname(fileURLToPath(import.meta.url));
  const source = fs.readFileSync(path.join(here, "..", "public", "app.js"), "utf8");
  const start = source.indexOf("async function restoreIds(");
  const end = source.indexOf("\nasync function openPreview", start);
  assert.ok(start >= 0 && end > start);
  const messages = [];
  const context = vm.createContext({
    state: { busy: false }, document: { body: { style: {} } },
    api: async () => ({ state: {}, results: [{ id: "workbuddy", ok: false, error: "Fixture restore error" }] }),
    render: () => {}, toast: (message, kind) => messages.push({ message, kind }),
  });
  vm.runInContext(source.slice(start, end), context);
  await context.restoreIds(["workbuddy"]);
  assert.ok(messages.some(item => item.kind === "err" && item.message.includes("Fixture restore error")));
  assert.ok(messages.every(item => !item.message.includes("已还原 0")));
  assert.equal(context.state.busy, false);
  assert.equal(context.document.body.style.cursor, "");
});
