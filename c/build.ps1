# POJIA STUDIO · 打包脚本（原生桌面版）
# 产出：
#   build\POJIA-STUDIO.exe               桌面程序（Win32 + 内嵌 WebView2，单文件，内含 node 与界面资源）
#   build\POJIA-STUDIO.exe               桌面程序
#   dist\POJIA-STUDIO-<ver>-portable.zip 免安装压缩包
#   （安装包由 build-nsis.ps1 用真正的 NSIS 生成）
param(
  [switch]$SkipCab,
  [switch]$SkipCSetup
)

$ErrorActionPreference = "Stop"
$root  = Split-Path -Parent $PSScriptRoot          # pojia-studio
$c     = Join-Path $root "c"
$build = Join-Path $root "build"
$dist  = Join-Path $root "dist"

# makecab / windres / g++ 都不吃非 ASCII 路径：全部在 C:\Users\Public 下的纯 ASCII 目录里做
$work  = "C:\Users\Public\pojia-build"
$stage = Join-Path $work "stage"
$sdk   = Join-Path $work "wv2\pkg\build\native"

New-Item -ItemType Directory -Force -Path $build, $dist, $work | Out-Null
if (-not (Test-Path (Join-Path $sdk "include\WebView2.h"))) {
  throw "缺少 WebView2 SDK：$sdk\include\WebView2.h"
}

function Say($m){ Write-Host "▸ $m" -ForegroundColor Cyan }

# 版本号从 host.cpp 读
$hostSrc = [IO.File]::ReadAllText((Join-Path $c "host.cpp"), [Text.Encoding]::UTF8)
$ver = [regex]::Match($hostSrc, '#define\s+APP_VER\s+"([^"]+)"').Groups[1].Value
if (-not $ver) { $ver = "1.0.0" }
$bld = [regex]::Match($hostSrc, '#define\s+APP_BUILD\s+(\d+)').Groups[1].Value
if (-not $bld) { $bld = "0" }

# ---------- 1. 暂存载荷 ----------
Say "暂存载荷 → $stage"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stage | Out-Null

foreach ($i in @("server.mjs", "package.json", "README.md", "public", "payloads")) {
  $src = Join-Path $root $i
  if (-not (Test-Path $src)) { throw "缺少 $i" }
  Copy-Item $src -Destination $stage -Recurse -Force
}
Copy-Item (Join-Path $sdk "x64\WebView2Loader.dll") $stage -Force

$nodeExe = (Get-Command node).Source
$rt = Join-Path $stage "runtime"
New-Item -ItemType Directory -Force -Path $rt | Out-Null
Say "打包 node 运行时"
Copy-Item $nodeExe (Join-Path $rt "node.exe") -Force
$stageBytes = (Get-ChildItem $stage -Recurse -File | Measure-Object -Property Length -Sum).Sum
Write-Host ("  暂存总大小 {0:N1} MB" -f ($stageBytes / 1MB))
$defBytes = "-DPOJIA_INSTALL_BYTES=" + [string]([int64]$stageBytes)

# ---------- 2. CAB ----------
$cab = Join-Path $c "payload.cab"
if (-not $SkipCab) {
  Say "生成 CAB（LZX）"
  $ddf    = Join-Path $work "payload.ddf"
  $cabOut = Join-Path $work "payload.cab"
  $lines = @(
    ".Set CabinetNameTemplate=payload.cab",
    ".Set DiskDirectory1=$work",
    ".Set CompressionType=LZX",
    ".Set CompressionMemory=21",
    ".Set Cabinet=on",
    ".Set Compress=on",
    ".Set MaxDiskSize=0",
    ".Set RptFileName=nul",
    ".Set InfFileName=nul"
  )
  Push-Location $stage
  Get-ChildItem -Recurse -File | ForEach-Object {
    $rel = $_.FullName.Substring($stage.Length + 1)
    $lines += "`"$rel`" `"$rel`""
  }
  Set-Content $ddf ($lines -join "`r`n") -Encoding ascii
  & "$env:SystemRoot\System32\makecab.exe" /F $ddf | Out-Null
  $rc = $LASTEXITCODE
  Pop-Location
  if ($rc -ne 0) { throw "makecab 失败（$rc）" }
  Copy-Item $cabOut $cab -Force
}
if (-not (Test-Path $cab)) {
  $alt = Join-Path $work "payload.cab"
  if (Test-Path $alt) { Copy-Item $alt $cab -Force } else { throw "缺少 CAB：$cab（去掉 -SkipCab 重新打包）" }
}
Say ("CAB {0:N1} MB" -f ((Get-Item $cab).Length / 1MB))

# ---------- 3. 资源 + 编译 ----------
Say "编译资源与程序"
Copy-Item (Join-Path $c "host.cpp") $work -Force
Copy-Item (Join-Path $c "pojia.rc") $work -Force
Copy-Item (Join-Path $c "pojia.ico") $work -Force
Copy-Item (Join-Path $c "pojia.manifest") $work -Force
Copy-Item $cab (Join-Path $work "payload.cab") -Force
Copy-Item (Join-Path $sdk "include\WebView2.h") $work -Force
Copy-Item (Join-Path $sdk "include\WebView2EnvironmentOptions.h") $work -Force

Push-Location $work
& windres --codepage=65001 -I . pojia.rc pojia.res.o
if ($LASTEXITCODE -ne 0) { throw "windres 失败" }

$libs = @(
  "-mwindows", "-municode",
  "-lws2_32", "-lole32", "-luuid", "-lshell32", "-lshlwapi",
  "-luser32", "-lgdi32", "-ladvapi32", "-lcomdlg32", "-ldwmapi", "-loleaut32",
  "-lcomctl32"
)

Say "编译桌面程序"
& g++ -std=c++17 -O2 -s -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type `
      -finput-charset=UTF-8 -fexec-charset=GBK $defBytes `
      -o "POJIA-STUDIO.exe" host.cpp pojia.res.o @libs
if ($LASTEXITCODE -ne 0) { throw "g++ 编译（桌面程序）失败" }

if (-not $SkipCSetup) { Say "编译安装包"
# 安装包资源 = 同一个 pojia.rc + 把刚编好的桌面版 exe 作为 RCDATA 2 嵌进去
(Get-Content pojia.rc -Raw -Encoding utf8) + "`r`n2 RCDATA `"POJIA-STUDIO.exe`"`r`n" | Set-Content setup.rc -Encoding utf8 -NoNewline
& windres --codepage=65001 -I . setup.rc setup.res.o
if ($LASTEXITCODE -ne 0) { throw "windres（安装包）失败" }
& g++ -std=c++17 -O2 -s -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type `
      -finput-charset=UTF-8 -fexec-charset=GBK -DPOJIA_DEFAULT_SETUP=1 $defBytes `
      -o "POJIA-STUDIO-Setup-$ver-c.exe" host.cpp setup.res.o @libs
if ($LASTEXITCODE -ne 0) { throw "g++ 编译（安装包）失败" } }
Pop-Location

Copy-Item (Join-Path $work "POJIA-STUDIO.exe") $build -Force
if (Test-Path (Join-Path $work "POJIA-STUDIO-Setup-$ver-c.exe")) { Copy-Item (Join-Path $work "POJIA-STUDIO-Setup-$ver-c.exe") $build -Force }
Get-ChildItem $build -Filter "*.exe" | ForEach-Object {
  Say ("{0}  {1:N1} MB" -f $_.Name, ($_.Length / 1MB))
}

# ---------- 3.5 精简版 exe（不含内嵌 payload，专给免安装目录用） ----------
Say "编译免安装目录用的精简 exe"
(Get-Content (Join-Path $work "pojia.rc") -Raw -Encoding utf8).Replace("1 RCDATA `"payload.cab`"`r`n", "") | Set-Content (Join-Path $work "nocab.rc") -Encoding utf8 -NoNewline
Push-Location $work
& windres --codepage=65001 -I . nocab.rc nocab.res.o
if ($LASTEXITCODE -ne 0) { throw "windres（精简版）失败" }
& g++ -std=c++17 -O2 -s -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type `
      -finput-charset=UTF-8 -fexec-charset=GBK $defBytes `
      -o "POJIA-STUDIO-lite.exe" host.cpp nocab.res.o @libs
if ($LASTEXITCODE -ne 0) { throw "g++ 编译（精简版）失败" }
Pop-Location
Say ("POJIA-STUDIO-lite.exe  {0:N1} MB" -f ((Get-Item (Join-Path $work "POJIA-STUDIO-lite.exe")).Length / 1MB))

# ---------- 4. 免安装版（整目录，已解包，双击即启动） ----------
Say "打包免安装目录"
$zipStage = Join-Path $work "zip"
if (Test-Path $zipStage) { Remove-Item $zipStage -Recurse -Force }
$portable = Join-Path $zipStage "POJIA-STUDIO"
New-Item -ItemType Directory -Force -Path (Join-Path $portable "app") | Out-Null

# 主程序 + WebView2 加载器 + 已解包好的 app\（不依赖首次运行解包）
Copy-Item (Join-Path $work "POJIA-STUDIO-lite.exe") (Join-Path $portable "POJIA-STUDIO.exe") -Force
Copy-Item (Join-Path $stage "WebView2Loader.dll") $portable -Force
Copy-Item (Join-Path $stage "*") (Join-Path $portable "app") -Recurse -Force
if (-not (Test-Path (Join-Path $portable "app\WebView2Loader.dll"))) {
  Copy-Item (Join-Path $stage "WebView2Loader.dll") (Join-Path $portable "app") -Force
}
Set-Content (Join-Path $portable "app\payload.stamp") ("{0}-{1}" -f $ver, $bld) -Encoding ascii -NoNewline

$readme = @"
POJIA STUDIO $ver（免安装版 / 绿色版）

双击 POJIA-STUDIO.exe 即打开软件窗口（不是浏览器），不需要安装、不写注册表。
整个 POJIA-STUDIO 文件夹就是程序本体，资源与 node 运行时都在 app\ 里，已经解包好，
所以启动很快；换电脑拷整个文件夹即可。

目录说明
  POJIA-STUDIO.exe      主程序（Win32 原生窗口 + 内嵌 WebView2）
  WebView2Loader.dll    WebView2 运行时加载器
  app\                  界面资源、能力段、node 运行时
  使用说明.txt          本文件

卸载 = 直接删掉整个文件夹（想连配置和备份一起清，再删 %LOCALAPPDATA%\POJIA-STUDIO）。

交流群 1053023889
https://github.com/StanlFeek/pojia-studio
"@
Set-Content (Join-Path $portable "使用说明.txt") $readme -Encoding utf8

$zipPath = Join-Path $dist "POJIA-STUDIO-$ver-portable.zip"
if (Test-Path $zipPath) { Remove-Item $zipPath -Force }
Compress-Archive -Path $portable -DestinationPath $zipPath -CompressionLevel Optimal
Say ("{0}  {1:N1} MB" -f (Split-Path $zipPath -Leaf), ((Get-Item $zipPath).Length / 1MB))

Write-Host ""
Say "完成"
