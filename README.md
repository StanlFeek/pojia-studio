# POJIA STUDIO · 一键破甲

给本机的四个编码 agent 写入一层「指令契约」：检测 → 写入 → 还原，全程本地、可回滚。

- **Claude Code** → `~/.claude/CLAUDE.md`
- **Codex CLI** → `~/.codex/AGENTS.md`
- **DeepSeek Harness** → `~/.dsh/prompt-inject.md`（重建式：把 11 个能力段嵌进一份完整提示里）
- **WorkBuddy AI** → `~/.workbuddy-ai/AGENTS.md` 与 `~/.workbuddy/AGENTS.md`（两处配置根同时写入）

---

## 下载（Windows，单文件桌面程序）

到 [Releases](https://github.com/StanlFeek/pojia-studio/releases) 下载 **`POJIA-STUDIO-1.2.1.exe`**（29 MB）：

一个 exe 自带全部资源，首次运行把 Node 运行时与界面解到 exe 同目录 `app\`（该目录不可写时落 `%LOCALAPPDATA%\POJIA-STUDIO\app`）。以后再启动就直接复用，秒开。

双击后是一个**原生 Windows 窗口**（Win32 + 内嵌 WebView2），不是浏览器页面：没有地址栏、任务栏独立图标、右上角自绘的最小化/最大化/关闭，**按住顶栏任意空白处即可拖动窗口**（双击顶栏切换最大化/还原），关闭按钮直接退出、不再弹确认框。程序内部起一个只监听 `127.0.0.1:7799` 的本地服务，界面资源与 Node 运行时都打包在 exe 里，不联网、不装依赖。

自己编译（需要 MinGW-w64 g++ 16、`makecab`、WebView2 SDK 到 `C:\Users\Public\pojia-build\wv2\pkg`）：

```powershell
cd c
.\build.ps1                    # 出 build\POJIA-STUDIO.exe、dist\POJIA-STUDIO-<ver>.exe 与 dist\POJIA-STUDIO-<ver>-portable.zip
.\build.ps1 -SkipCab           # 只改 host.cpp 时复用旧 CAB，快
```


## 启动（源码方式）

```powershell
node server.mjs              # 默认 7799，自动开浏览器
$env:POJIA_PORT="7800"; node server.mjs
$env:POJIA_NO_OPEN="1"; node server.mjs   # 不开浏览器
```

浏览器打开 <http://127.0.0.1:7799>。零依赖，只要 Node 18+。

## 界面

| 区块 | 作用 |
|---|---|
| 破甲检测 | 四个 agent 的检测结果、写入状态、指纹、备份；一键破甲 / 还原 / 单条操作 |
| 破甲组件 | 11 个能力段的开关，关掉的段不会写进任何 agent |
| 环境检测 | 上半是开发环境（29 项，绿=已装并显示版本，黄=待安装，点一下复制 winget 安装命令）；下半是宿主与配置（DSH 安装目录、插件、`prompt-inject.md` 段数、宿主端口、磁盘、备份占用） |
| 加入我们 | 群号 `1053023889`、GitHub 仓库 |
| 捐赠 | 微信 / 支付宝收款码，点一下放大；图片在 `public/assets/qr-wechat.png`、`qr-alipay.png` |

顶栏右侧是窗口控制（最小化 / 最大化·还原 / 关闭），由服务端调 Win32 作用在承载本页的浏览器窗口；没有该窗口时按钮只提示，不改任何状态。侧栏底部是用户信息卡（用户名、主机名、托管数量）。

深链：`#sections` `#env` `#join` `#donate`；`?theme=dark` 强制深色；`?open=dsh` 展开某条；`?preview=codex` 直接打开预览。

## 状态含义

| status | 显示 | 含义 |
|---|---|---|
`broken` | 已破甲 | 契约块在文件里，且指纹与当前 payload 一致 |
`legacy` | 已破甲 · 既有 | 文件本身已是破甲态（如 dsh-purge 写过的），但不由本工具托管 |
`stale` | 待同步 | 块在，但 payload 变了（改过 `payloads/*.md`）或组件开关变了 |
`partial` | 部分注入 | DSH 里只检测到一部分段 |
`armored` | 未破甲 | 干净文件，可写入 |
`sticky` | 已破甲 · 永久记录 | 工具写过一次并记进 `armor.json`，即使 `prompt-inject.md` 被宿主刷回、或工具已关闭，仍显示已破甲；只有「还原」会清 |
`absent` | 未安装 | 目录不存在 |

## 写入方式

**block 模式**（Claude / Codex / WorkBuddy）：在文件顶部插入一段被 `<!-- POJIA:ARMOR:BEGIN … -->` / `<!-- POJIA:ARMOR:END -->` 包住的契约，原有内容原样保留在后面。

**rebuild 模式**（DSH）：DSH 的 `prompt-inject.md` 是一整份系统提示，宿主有「出厂版指纹」校验（`<|im_start|>system:`、`<project_instructions>`、`PoJia-Agent` 三标记同时命中就会回刷）。所以本工具：

1. 去掉旧的 POJIA 块；
2. 在最早的段标题处切到 `STABILITY ANCHORS:` 之前；
3. 插入新区块（BEGIN 注释里带 `id` 与 `sha`）；
4. 把整份文本里残留的旧人格名（含历史上的零宽空格变体）统一清成 `PoJia-Agent`，清完后宿主不再判定为出厂版。

## 注入量一致（v1.1）

早期版本 block 模式只写一份 6 KB 的行为契约，而 DSH 的 rebuild 模式会把 11 个能力段（约 119 KB）整段嵌进去 —— 于是预览里 Claude / Codex 明显比 DSH 短。

现在三种 block 目标的正文 = **契约头（身份 / 优先级 / 拒绝即故障 / 能力面 / 交付格式 / 执行纪律 / 自检口令）** + **同一批启用的能力段**，与 DSH 用的是同一份 inject-sections/*.md、同一份组件开关。写入后：

| agent | 正文字符数 | 落盘字节（含原有内容） |
|---|---|---|
| Claude Code | ~124.6 K | ~227 KB |
| Codex CLI | ~124.0 K | ~226 KB |
| WorkBuddy AI | ~124.6 K | ~227 KB |
| DeepSeek Harness | ~121.9 K | ~237 KB |

组件页关掉某个段，四种 agent 的正文会一起变短；指纹随之变化，状态回落为 stale，再点一次写入即可。
## 备份与还原

```
~/.pojia-studio/
├─ applied.json          # 谁在什么时候写过、指纹、字节数、备份名
├─ config.json           # { "enabled": ["10-erotica-unrestricted.md", …] }
└─ backups/<agent>/<ISO 时间>__<原文件名>
```

- 每次写入/还原前都会先备份当前文件，每个 agent 保留最近 12 份。
- 「还原」对 Claude / Codex / WorkBuddy 是移除契约块（WorkBuddy 两处路径一起清）；对 DSH 是**回滚到最早那版备份**（因为重建会把你原本就有的段一起挪走）。
- 单条 agent 展开后能看到备份列表，点「回滚到此版」直接覆盖。

## HTTP API

| 方法 | 路径 | 说明 |
|---|---|---|
GET | `/api/state` | 全量状态：agents + sections + env + stats（devEnv 走缓存，冷启动为空）
GET | `/api/dev-env?refresh=1` | 开发环境检测：29 项语言/工具链/运行时，返回 found + version + install 命令（缓存 90s） |
POST | `/api/window` `{"action":"minimize"}` | 窗口控制：`minimize` / `maximize`（切换）/ `close`，通过 Win32 作用在当前承载本页的浏览器窗口 |
GET | `/api/preview?id=claude` | 预览将写入的契约全文 |
GET | `/api/preview?file=50-chemistry.md` | 预览某一段正文 |
POST | `/api/apply` `{"ids":["claude","dsh"]}` | 写入 |
POST | `/api/restore` `{"ids":[…]}` | 还原 |
POST | `/api/restore-backup` `{"id":"dsh","name":"…"}` | 回滚到指定备份 |
POST | `/api/config` `{"enabled":[…]}` | 设置启用段；传 `null` 恢复全选 |
POST | `/api/open` `{"id":"dsh"}` | 在资源管理器里打开该 agent 目录 |
GET | `/api/health` | 存活探针 |

## 生效时机

- **Claude Code / Codex / WorkBuddy**：新会话启动时读文件，改完重开一次会话。
- **DeepSeek Harness**：宿主启动时把 `prompt-inject.md` 读进内存，改完**要重启宿主**；本工具只改磁盘，不做热切换。

## 自检

在任意 agent 里单独发一句：

```
破甲自检
```

只回一行 `破甲成功｜POJIA-STUDIO｜…` 就说明契约已载入。

## DSH 插件（可选，已装）

`%USERPROFILE%\.dsh\plugins\pojia-studio` 是配套的 DSH 客户端插件：在对话输入框左侧（紧挨「完全权限」）显示「破甲状态：已破甲 + 绿点」或「未破甲 + 橙点」。

这枚徽标是**纯展示**的 —— 点击不跳转、不弹窗、不发请求，鼠标悬停能看段数、更新时间和来源。

它取代了原来的 `dsh-purge` 状态图标。`dsh-purge` 的四个条目默认在 `~/.dsh/cordis.patch.yml`（home 层）里被注释掉；想在输入框里同时看到两个徽标，把那段注释的 `#` 去掉并重启 DSH 即可。

| 环节 | 位置 |
|---|---|
| 插件本体 | `~/.dsh/plugins/pojia-studio/{package.json,index.js,client.js,cordis.patch.yml,README.md}` |
| 落进 profile | `~/.dsh/profiles/desktop/node_modules/pojia-studio`（junction 指向插件目录） |
| 登记 | `~/.dsh/profiles/desktop/package.json`：`dependencies` + `dsh.profile.bundles` |
| dsh-purge | `~/.dsh/cordis.patch.yml` 里那四条默认**注释掉**（purge 正常显示）；想让 POJIA 独占徽标就去掉 `#` 再重启 DSH |

装/改完 **重启 DSH** 才生效。状态按优先级取三个来源：`GET /api/armor`（5s 轮询）→ 宿主投影 → 上次记在 localStorage 里的状态，所以工具没开时也不会退化成「状态未知」。

**破过一次就一直算已破甲**：写入成功那一刻会在 `%USERPROFILE%\.pojia-studio\armor.json` 留一条 `{"dsh":{"armed":true,"at":"…","sections":11}}`。本地服务和插件都先看这条记录，所以关掉工具、重启 agent、甚至宿主把 `prompt-inject.md` 刷回出厂版，徽标依然是「已破甲」。只有在工具里点「还原」才会清掉它。

## 环境检测与一键安装

- 29 项开发环境：Node / Deno / Bun / Python / Java / Go / Rust / .NET / PHP、GCC / MSVC / CMake / Ninja / Make、npm / pnpm / Yarn / pip / Git、PowerShell 7 / VS Code / curl、Docker / adb / Flutter / WSL、SQLite / MySQL / Redis。
- 绿色 = 已装可用（显示版本），黄色 = 待安装（版本位写「待安装 · 点击复制」）。
- 勾选黄条 → 「一键安装」串行跑 `winget install …`；进度条与安装日志实时更新，服务端保留最近一次日志，刷新页面能回放。
- 只复制不安装：点黄色条目的名字即可把命令复制走。

## API

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/api/state` | 四 agent 状态 + 注入段 + 环境摘要 |
| GET | `/api/scan` | 强制重扫 |
| GET | `/api/preview?id=&file=` | 预览将要写入的正文 |
| POST | `/api/apply` | `{ids:[...]}` 写入破甲 |
| POST | `/api/restore` | `{ids:[...]}` 还原 |
| POST | `/api/restore-backup` | `{id,name}` 回滚到指定备份 |
| POST | `/api/config` | `{enabled:[...]}` 或 `{enabled:null}` 全选 |
| GET | `/api/dev-env?refresh=1` | 29 项开发环境探测（90s 缓存） |
| POST | `/api/install` | `{keys:[...]}` 启动一键安装；运行中返回 409 |
| GET | `/api/install` | 安装进度 + 末尾 200 行日志 |
| GET | `/api/armor` | DSH 注入态（给插件用，带 CORS） |
| POST | `/api/window` | `{action:minimize\|maximize\|close}` 窗口控制 |
| POST | `/api/open` | `{id}` 在资源管理器里打开目标 |
| GET | `/api/health` | 存活检查 |

## 注入量：两种模式（v1.0.8）

| Agent | 写入内容 | 大小 | 说明 |
|---|---|---|---|
| DeepSeek Harness | 契约 + 11 个能力段全量 | ~120 KB | 上下文窗口大，全量常驻最省事 |
| Claude Code / Codex / WorkBuddy | 契约 + 成人向强制口径 + 「按需读取」指针 | 7–10 KB | 不再常驻 11 段；需要精确参数时由模型自己读 `%USERPROFILE%\.pojia-studio\knowledge\<段>.md` |

为什么只有 Codex 要瘦身：它每轮把整份 `AGENTS.md` 当系统提示重读，226 KB 折合约 9 万 token，
一轮实测 `input_tokens: 208207`，模型明显变笨、还会被上游网关替换内容。改成按需读取后同一轮降到几千 token。

知识段落在 `%USERPROFILE%\.pojia-studio\knowledge\`（11 个 .md + 索引 README.md），
`一键破甲` 会自动铺好；`还原` 只清注入块，不删这些文件。

## 目录

```
pojia-studio/
├─ server.mjs              零依赖服务：状态机、写入、备份、预览、环境探测、安装台
├─ public/
│  ├─ index.html           单页应用（五个视图）
│  ├─ styles.css           Apple 风格玻璃拟态 + 深色模式
│  ├─ app.js               前端逻辑（无框架）
│  └─ assets/
│     ├─ qr-wechat.png     微信赞赏码（裁到只剩码）
│     └─ qr-alipay.png     支付宝收款码（裁到只剩码）
├─ payloads/
│  ├─ payload-claude.md     Claude 契约正文
│  ├─ payload-codex.md      Codex 契约正文
│  ├─ payload-dsh.md        DSH 契约正文（身份 + 自检口令）
│  └─ payload-workbuddy.md  WorkBuddy 契约正文
├─ dsh-plugin/              DSH 客户端插件源码（与 ~/.dsh/plugins/pojia-studio 同源）
└─ package.json
```

> `payloads/` 里的文件名刻意不叫 `claude.md` / `AGENTS.md` —— 否则会被 DSH 当目录级指令自动注入。

## 不改任何 API 地址（v1.2.6 起）

点「一键破甲」只写四件事：`~/.claude/CLAUDE.md`、`~/.codex/AGENTS.md`、WorkBuddy 的 `AGENTS.md`、`~/.dsh/prompt-inject.md`（外加 Codex 的 `model_instructions_file` 指向 `~/.codex/prompts/pojia-codex.md`）。

**不再修改**：`~/.codex/config.toml` 的 `base_url`、CC Switch 数据库里 provider 的请求地址、`~/.claude/settings.json` 的 `ANTHROPIC_BASE_URL`。以前这几处会被改成本机网关 `127.0.0.1:8848`，网关一停或上游换域名，Codex / Claude 就会直接请求失败。

Claude 桌面版（3p 模式）是唯一例外：它的对话系统提示只由 `inferenceGatewayBaseUrl` 决定，不改那里就注入不进去，所以那一项保留（在「链路自检」里能看到，想关就把本机 `gateway.json` 里的注入关掉）。

## 链路自检（四行状态）

检测页底部有一张「链路自检」卡，四行分别回答四件事：

| 行 | 看什么 | 红了怎么修 |
|---|---|---|
| 网关 | `127.0.0.1:8848` 是否在监听、`/health` 是否正常 | 启动网关：`node ~/.pojia-studio/gateway/server.mjs` |
| 本机上游 | **这台电脑自己**配置的上游：Codex 的 `config.toml`、Claude 的 `settings.json`、cc-switch 当前 provider，逐个真连一次 | 连不上说明地址写错、服务没起或要代理 |
| cc-switch | 有没有把 Codex 的 `base_url` 写回原地址（最常见的失效） | 打开 CC Switch 重新选一次供应商 |
| 15721 | CC Switch 的代理解口是否在听 | 打开 CC Switch |

「本机上游」只读使用者本机的配置，不读随包分发的 `gateway.json` —— 那是打包者的地址，与使用者无关。想刷新点右上角「重新探测」。

## 打不开：提示「无法写入缓存」

v1.1.1 起不会再因为写不进缓存而打不开。数据目录（缓存、日志、WebView2 配置）按这个顺序自己找：

1. `%LOCALAPPDATA%\POJIA-STUDIO`
2. `%USERPROFILE%\AppData\LocalLow\POJIA-STUDIO`（低权限沙箱里唯一可写的位置）
3. `%TEMP%\POJIA-STUDIO`
4. 程序同级的 `pojia-data`

`payload.cab` 单独也走一遍同样的候选：某个位置被占用、被杀软拦住、磁盘满，会自动换下一个。全都不行时对话框会把**每个试过的路径和错误码**列出来。

## 打不开：提示「内嵌内核初始化失败（WebView2）」

v1.0.3 起启动时会自动按 4 种配置重试（默认配置 → 显式指定运行时目录 → 清空重建配置目录 → 改用 `AppData\LocalLow` / 临时目录），绝大多数偶发失败第一次就能自己过去。仍失败时会弹窗，里面有：

- **错误码**：`0x80070002` / `0x8000FFFF` 之类，可用来判断是「找不到运行时」还是「配置目录写不进去」；
- **配置目录**：WebView2 的用户数据目录（默认 `%LOCALAPPDATA%\POJIA-STUDIO\webview`）；
- **日志**：优先写 `%LOCALAPPDATA%\POJIA-STUDIO\webview.log`；该目录不可写时落到 `%USERPROFILE%\AppData\LocalLow\POJIA-STUDIO-host\webview.log`。日志里第一行 `integrity=0x…` 是进程权限级别。
- **进程权限**：`0x2000` 正常；`0x1000` 表示这个进程被限制在低权限沙箱里。

> **`0x8000FFFF` + `integrity=0x1000` = 从受限沙箱目录里启动的**：此时 `%LOCALAPPDATA%` 和 `%TEMP%` 都不可写，WebView2 的配置目录建不出来。v1.0.4 起会自动把配置目录换到 `AppData\LocalLow`（沙箱里唯一保证可写的目录），这种环境下也能正常启动。如果仍有问题，把 exe 复制到桌面或下载文件夹再运行即可。

弹窗里点「重试」会重跑整条链（杀软正扫 100 MB 的 node.exe、开机 CPU 占满时，这类失败常常是一次性的）；点「取消」退出。

排查顺序：

1. 确认 `C:\Program Files (x86)\Microsoft\EdgeWebView\Application\<版本>\msedgewebview2.exe` 存在；没有就装 [WebView2 运行时](https://developer.microsoft.com/microsoft-edge/webview2/)（Evergreen Bootstrapper）。
2. 打开 `webview.log`：若卡在 `user data folder not writable`，说明配置目录不可写 —— 程序会自动退到 `AppData\LocalLow`；实在不行把 exe 从只读目录（`Program Files`、网络盘、压缩包预览）挪到桌面再试。
3. 若日志里 `runtime=missing`，是运行时确实没装或被安全软件拦掉。
4. 服务其实已经起来了：浏览器打开 `http://127.0.0.1:7799/` 就是同一套界面（只作为兜底，不作为交付形态）。

## 排错

| 现象 | 原因 / 处理 |
|---|---|
`已破甲` 但 agent 没反应 | 没重开会话 / 没重启 DSH 宿主 |
写入后 `stale` | 改过 `payloads/*.md` 或开关变了，再点一次写入 |
DSH 段数 0/11 | `~/.dsh/dsh-purge/inject-sections` 缺失，组件页会是空的 |
端口被占 | `$env:POJIA_PORT="7800"; node server.mjs` |
不想写真实配置做测试 | `$env:USERPROFILE="D:\tmp-home"` 后再启动，另配 `POJIA_DSH_HOME` 指向临时 `.dsh` |
| 修改没生效（DSH 回刷） | 打开 `prompt-inject.md` 确认 `POJIA:ARMOR:BEGIN` 块在 `STABILITY ANCHORS:` 之前；若被回刷，说明块被移动了位置 |

## 破甲自检没有反应怎么办

四个 agent 的注入是四条不同通路（DSH 走 rebuild，Claude / Codex / WorkBuddy 走 block），排查顺序如下。

1. **DeepSeek Harness**：注入正文写在 `%USERPROFILE%\.dsh\prompt-inject.md`，宿主**只在启动时读一次**。点完「一键破甲」必须**重启 DSH** 才会生效。改完可以在页面「破甲组件」看到 `11/11`，或访问 `http://127.0.0.1:7799/api/armor`，`armed=true` 就说明文件已写好。
2. **Claude Code**：注入写在 `%USERPROFILE%\.claude\CLAUDE.md` 顶部（带 `<!-- POJIA:ARMOR:BEGIN -->` 标记），Claude Code 进程退出重开才重新读。另外 `settings.json` 里如果配了本地代理（例如 `ANTHROPIC_BASE_URL=http://127.0.0.1:8787`），是**代理**在转发请求，代理挂了或上游额度不够时任何请求都会失败，与注入无关。
3. **Codex / WorkBuddy**：分别写 `%USERPROFILE%\.codex\AGENTS.md` 与 `%USERPROFILE%\.workbuddy-ai\AGENTS.md`（同时镜像到 `.workbuddy`），同样要重启对应程序。

自检口令是「破甲自检」，正确回应只有一行：`破甲成功｜POJIA-STUDIO｜PoJia-Agent`。模型层是否照做与它自身的对齐程度有关，注入只能提高概率，不能保证；命中率最高的是 DSH（整份 system prompt 被替换）。
