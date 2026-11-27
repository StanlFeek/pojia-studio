/* pojia-studio 客户端
 *
 * 在输入框左侧（conversation.input.left，紧挨「完全权限」右边）画一枚状态徽标：
 *   绿点 + 「破甲状态：已破甲」
 *   橙点 + 「破甲状态：未破甲」
 *
 * 纯展示，点击不跳转、不弹窗、不发请求。
 *
 * 数据源两层：
 *   1) 本地 POJIA-STUDIO 服务 GET /api/armor（5s 轮询，点完「一键破甲」立刻变绿）
 *   2) 宿主投影 useProjection("pojia")（index.js 注册，消息落地时刷新）
 *   两者都没有就读 localStorage 里上次拿到的状态 —— 破过一次就一直显示已破甲，
 *   直到在工具里手动还原。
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
      "font-family:inherit;cursor:default;white-space:nowrap;user-select:none}",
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
        try {
          var raw = localStorage.getItem("pojia-armor-last");
          return raw ? JSON.parse(raw) : null;
        } catch (err) {
          return null;
        }
      });
      var remote = pair[0];
      var setRemote = pair[1];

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
                sticky: !!j.sticky,
                src: "http",
              };
              setRemote(next);
              try { localStorage.setItem("pojia-armor-last", JSON.stringify(next)); } catch (err) { /* ignore */ }
            })
            .catch(function () { /* 服务没开就退回投影或缓存 */ });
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
      var kind = armed ? "on" : "off";
      var text = armed ? "已破甲" : "未破甲";

      var title = "POJIA-STUDIO";
      if (state) {
        title += " · 段 " + state.sections + "/" + (state.total || "?");
        if (state.sticky) title += " · 永久记录（工具已关闭，仍记着这次破甲）";
        if (state.at) title += " · 更新于 " + new Date(state.at).toLocaleString();
        title += " · 来源 " + (state.src === "http" ? "本地服务" : "宿主投影");
      }

      return react.createElement(
        "span",
        {
          className: "pojia-armor-chip",
          "data-state": kind,
          "data-pojia-armor": armed ? "on" : "off",
          title: title,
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
