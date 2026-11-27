# pojia-studio（DSH 插件）

POJIA-STUDIO 的 DSH 客户端半边：在输入框左侧（`conversation.input.left`，紧挨「完全权限」）显示一枚状态徽标。

- 绿点 · **破甲状态：已破甲** —— `~/.dsh/prompt-inject.md` 里有 POJIA 块，或 11 个能力段齐全
- 橙点 · **破甲状态：未破甲** —— 没写过、或被还原了
- 灰点 · **状态未知** —— 本地服务没开、宿主投影也没数据

点徽标直接打开本地 POJIA-STUDIO（默认 `http://127.0.0.1:7799`，可用 `?pojiaPort=端口` 覆盖）。

## 数据源（两层，谁先有结果用谁）

1. 宿主投影 `useProjection("pojia")` —— 由 `index.js` 注册，每次 `user/message`、`assistant/message`、`session/start` 重读注入文件；
2. 本地服务 `GET /api/armor` —— 5s 轮询，点完「一键破甲」立刻变绿，不用等下一轮对话。

两层都不通就显示「状态未知」并提示服务未连接。

## 宿主侧

`index.js` 只做一件事：注册 `pojia` session projection。

```js
projections.register({
  key: "pojia",
  stateVersion: 1,
  schema: { parse },
  view: (s) => s,
  init: readArmorState,                                   // 读 prompt-inject.md
  apply: (state, event) => isTurnEvent(event) ? readArmorState() : state,
});
```

`readArmorState()` 按 `size:mtime` 缓存，返回：

```json
{ "armed": true, "sections": 11, "total": 11, "bytes": 243115,
  "at": "2026-11-27T13:13:13.398Z", "managed": false,
  "file": "C:\\Users\\惠普\\.dsh\\prompt-inject.md" }
```

`armed = managed || sections === total`；`managed` 表示文件里存在 `<!-- POJIA:ARMOR:BEGIN … -->` 块（即由 POJIA-STUDIO 写入过）。

## 安装方式（本机已装好）

```text
插件目录   %USERPROFILE%\.dsh\plugins\pojia-studio
软链接     %USERPROFILE%\.dsh\profiles\desktop\node_modules\pojia-studio  →  上面目录（junction）
profile    profiles\desktop\package.json  dependencies + dsh.profile.bundles 各加一条
```

`dsh-purge` 及其三个子条目由 `%USERPROFILE%\.dsh\cordis.patch.yml`（home 层，最高优先级）禁用，改为由本插件接管输入框左侧位置。

改完插件或 patch 都需要**重启 DSH** 才生效（宿主在启动时加载 bundle 与 patch）。
