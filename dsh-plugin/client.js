/* pojia-studio 客户端
 *
 * 在输入框左侧（conversation.input.left，紧挨「完全权限」右边）画一枚状态徽标：
 *   绿点 + 「破甲状态：已破甲」  ← prompt-inject.md 处于破甲态
 *   橙点 + 「破甲状态：未破甲」  ← 还没写、或被还原了
 *
 * 数据源两层：
 *   1) 宿主投影 useProjection("pojia")（index.js 注册，消息落地时刷新）
 *   2) 本地 POJIA-STUDIO 服务 GET /api/armor（5s 轮询，点完「一键破甲」立刻变绿）
 * 哪层先给出结果用哪层，两层都没有就显示「状态未知 · 未连接」。
 * 点徽标 = 打开 POJIA-STUDIO（默认 7799，可用 ?port= 覆盖）。
 */
window.__ModuleLoader__.load({
  id: "pojia-studio",
  factory: (require) => {
    var module = { exports: {} };
    var exports = module.exports;
    Object.defineProperty(exports, Symbol.toStringTag, { value: "Module" });

    var react = require("react");

    var POLL_MS = 5000;

    function resolveServer() {
      try {
        var q = new URLSearchParams(window.location.search);
        var port = q.get("pojiaPort") || "7799";
        return "http://127.0.0.1:" + port;
      } catch (e) {
        return "http://127.0.0.1:7799";
      }
    }
    var SERVER = resolveServer();

    var CSS = [
      "@keyframes pojiaArmorPulse{0%,100%{box-shadow:0 0 0 0 rgba(34,197,94,0.55)}50%{box-shadow:0 0 0 4px rgba(34,197,94,0)}}",
      ".pojia-armor-chip{display:inline-flex;align-items:center;gap:6px;height:24px;padding:0 9px;border-radius:7px;",
      "border:1px solid var(--line,#e3e3e6);background:transparent;color:inherit;font-size:11.5px;line-height:1;",
      "font-family:inherit;cursor:pointer;white-space:nowrap;user-select:none;transition:background .18s,border-color .18s,opacity .18s}",
      ".pojia-armor-chip:hover{background:rgba(127,127,127,0.08)}",
      ".pojia-armor-chip .pj-dot{width:6px;height:6px;border-radius:50%;flex:none;background:#9aa0a6}",
      ".pojia-armor-chip[data-state='on']{border-color:rgba(34,197,94,0.42);background:rgba(34,197,94,0.09)}",
      ".pojia-armor-chip[data-state='on'] .pj-dot{background:#22c55e;animation:pojiaArmorPulse 2.4s ease-in-out infinite}",
      ".pojia-armor-chip[data-state='off']{border-color:rgba(245,158,11,0.42);background:rgba(245,158,11,0.09)}",
      ".pojia-armor-chip[data-state='off'] .pj-dot{background:#f59e0b}",
      ".pojia-armor-chip .pj-k{opacity:.62}",
    ].join("");

    function ensureCss() {
      if (document.getElementById("pojia-armor-css")) return;
      var el = document.createElement("style");
      el.id = "pojia-armor-css";
      el.textContent = CSS;
      document.head.appendChild(el);
    }

    function ArmorChip(props) {
      var useProjection = props.useProjection;
      var projected = typeof useProjection === "function" ? useProjection("pojia") : undefined;

      var pair = react.useState(function () {
        // 上一次拿到的状态缓存下来：本地工具没开、宿主也没给投影时，徽标仍然是上次的真实状态，
        // 不会退化成「状态未知」（破过一次就永久显示已破甲，直到工具里手动还原）。
        try {
          var raw = localStorage.getItem("pojia-armor-last");
          return raw ? JSON.parse(raw) : null;
        } catch (err) {
          return null;
        }
      });
      var remote = pair[0];
      var setRemote = pair[1];

      var hintPair = react.useState("");
      var hint = hintPair[0];
      var setHint = hintPair[1];

      react.useEffect(function () {
        ensureCss();
        var alive = true;
        var timer = null;

        function tick() {
          fetch(SERVER + "/api/armor", { mode: "cors", cache: "no-store" })
            .then(function (r) { return r.ok ? r.json() : null; })
            .then(function (j) {
              if (!alive || !j) return;
              var next = {
                armed: !!j.armed,
                sections: j.sections || 0,
                total: j.total || 0,
                at: j.at || null,
                bytes: j.bytes || 0,
                src: "http",
              };
              setRemote(next);
              try { localStorage.setItem("pojia-armor-last", JSON.stringify(next)); } catch (err) { /* ignore */ }
            })
            .catch(function () { /* 服务没开就退回投影 */ });
        }

        tick();
        timer = setInterval(tick, POLL_MS);
        return function () { alive = false; if (timer) clearInterval(timer); };
      }, []);

      var state = null;
      if (remote) state = remote;
      else if (projected && typeof projected === "object") {
        state = {
          armed: !!projected.armed,
          sections: projected.sections || 0,
          total: projected.total || 0,
          at: projected.at || null,
          bytes: projected.bytes || 0,
          sticky: !!projected.sticky,
          src: "host",
        };
        try { localStorage.setItem("pojia-armor-last", JSON.stringify(state)); } catch (err) { /* ignore */ }
      }

      var armed = !!(state && state.armed);
      var kind = !state ? "off" : armed ? "on" : "off";
      var text = hint || (!state ? "未破甲" : armed ? "已破甲" : "未破甲");

      var title = "POJIA-STUDIO";
      if (state) {
        title += " · 段 " + state.sections + "/" + (state.total || "?");
        if (state.sticky) title += " · 永久记录（工具已关闭，仍记着这次破甲）";
        if (state.at) title += " · 更新于 " + new Date(state.at).toLocaleString();
        title += " · 来源 " + (state.src === "http" ? "本地服务" : state.src === "cache" ? "上次记录" : "宿主投影");
      }
      title += "\n点击打开 POJIA-STUDIO（需要工具在运行）";

      return react.createElement(
        "button",
        {
          type: "button",
          className: "pojia-armor-chip",
          "data-state": kind,
          "data-pojia-armor": armed ? "on" : "off",
          title: title,
          onClick: function (e) {
            e.preventDefault();
            // 先探活再跳转：工具没开时不要把人扔到一个打不开的 127.0.0.1:7799
            var done = false;
            function fail() {
              if (done) return;
              done = true;
              setHint("工具未运行");
              setTimeout(function () { setHint(""); }, 2200);
            }
            try {
              var ctl = typeof AbortController === "function" ? new AbortController() : null;
              var t = setTimeout(function () { if (ctl) ctl.abort(); }, 1200);
              fetch(SERVER + "/api/health", { mode: "cors", cache: "no-store", signal: ctl ? ctl.signal : undefined })
                .then(function (r) {
                  clearTimeout(t);
                  if (done) return;
                  if (!r.ok) return fail();
                  done = true;
                  try { window.open(SERVER + "/", "_blank", "noopener,noreferrer"); } catch (err) { /* ignore */ }
                })
                .catch(function () { clearTimeout(t); fail(); });
            } catch (err) {
              fail();
            }
          },
        },
        react.createElement("span", { className: "pj-dot" }),
        react.createElement("span", { className: "pj-k" }, "破甲状态："),
        react.createElement("span", null, text),
      );
    }

    function apply(ctx) {
      ctx.slots.inject("conversation.input.left", () =>
        ctx.slots.register(
          { name: "conversation.input.left", id: "pojia-studio-armor", order: 20 },
          ArmorChip,
        ),
      );
    }

    exports.name = "pojia-studio";
    exports.inject = ["slots"];
    exports.apply = apply;
    return module.exports;
  },
});
