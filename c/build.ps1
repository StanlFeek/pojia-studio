# POJIA STUDIO · 打包脚本（原生桌面版）
# 产出：
#   build\POJIA-STUDIO.exe               桌面程序（Win32 + 内嵌 WebView2，单文件，内含 node 与界面资源）
#   build\POJIA-STUDIO.exe               桌面程序
#   dist\POJIA-STUDIO-<ver>-portable.zip 免安装压缩包
#   （安装包由 build-nsis.ps1 用真正的 NSIS 生成）
param(
  [switch]$SkipCab,
  [switch]$WithSetup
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

foreach ($i in @("server.mjs", "ccswitch-wire.mjs", "package.json", "README.md", "public", "payloads", "gateway")) {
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

# ---------- 1.5 托盘常驻程序 ----------
# 打进 CAB：解包后位于 app 目录根部，开机自启改成只起它，由它按需拉起网关/面板/cc-switch
Say "编译托盘程序"
& g++ -std=c++17 -O2 -s -static -static-libgcc -static-libstdc++ -municode -mwindows -finput-charset=UTF-8 `
      -o (Join-Path $stage "tray.exe") (Join-Path $c "tray.cpp") `
      -lws2_32 -lshell32 -luser32 -lgdi32 -lole32 -liphlpapi
if ($LASTEXITCODE -ne 0) { throw "g++ 编译（托盘）失败" }
Write-Host ("  tray.exe {0:N0} B" -f (Get-Item (Join-Path $stage "tray.exe")).Length)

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
& g++ -std=c++17 -O2 -s -static -static-libgcc -static-libstdc++ -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type `
      -finput-charset=UTF-8 -fexec-charset=GBK $defBytes `
      -o "POJIA-STUDIO.exe" host.cpp pojia.res.o @libs
if ($LASTEXITCODE -ne 0) { throw "g++ 编译（桌面程序）失败" }

if ($WithSetup) { Say "编译安装包"
# 安装包资源 = 同一个 pojia.rc + 把刚编好的桌面版 exe 作为 RCDATA 2 嵌进去
(Get-Content pojia.rc -Raw -Encoding utf8) + "`r`n2 RCDATA `"POJIA-STUDIO.exe`"`r`n" | Set-Content setup.rc -Encoding utf8 -NoNewline
& windres --codepage=65001 -I . setup.rc setup.res.o
if ($LASTEXITCODE -ne 0) { throw "windres（安装包）失败" }
& g++ -std=c++17 -O2 -s -static -static-libgcc -static-libstdc++ -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type `
      -finput-charset=UTF-8 -fexec-charset=GBK -DPOJIA_DEFAULT_SETUP=1 $defBytes `
      -o "POJIA-STUDIO-Setup-$ver-c.exe" host.cpp setup.res.o @libs
if ($LASTEXITCODE -ne 0) { throw "g++ 编译（安装包）失败" } }
Pop-Location

Copy-Item (Join-Path $work "POJIA-STUDIO.exe") $build -Force
if (Test-Path (Join-Path $work "POJIA-STUDIO-Setup-$ver-c.exe")) { Copy-Item (Join-Path $work "POJIA-STUDIO-Setup-$ver-c.exe") $build -Force }
Get-ChildItem $build -Filter "*.exe" | ForEach-Object {
  Say ("{0}  {1:N1} MB" -f $_.Name, ($_.Length / 1MB))
}

# ---------- 4. 免安装 zip（单文件） ----------
Say "打包免安装 zip"
$zipStage = Join-Path $work "zip"
if (Test-Path $zipStage) { Remove-Item $zipStage -Recurse -Force }
$portable = Join-Path $zipStage "POJIA-STUDIO"
New-Item -ItemType Directory -Force -Path $portable | Out-Null
Copy-Item (Join-Path $build "POJIA-STUDIO.exe") $portable -Force

$readme = @"
POJIA STUDIO $ver（免安装）

双击 POJIA-STUDIO.exe 即打开软件窗口（不是浏览器页面）。
首次启动会把界面资源、node 运行时与内嵌组件解到 exe 同级的 app\ 目录（约 30 MB 解成 96 MB），
之后每次启动都很快。换电脑直接用整个文件夹；卸载 = 删掉 app\ 与 %LOCALAPPDATA%\POJIA-STUDIO 即可。

交流群 1053023889
https://github.com/StanlFeek/pojia-studio
"@
Set-Content (Join-Path $portable "使用说明.txt") $readme -Encoding utf8

Copy-Item (Join-Path $build "POJIA-STUDIO.exe") (Join-Path $dist "POJIA-STUDIO-$ver.exe") -Force
$zipPath = Join-Path $dist "POJIA-STUDIO-$ver-portable.zip"
if (Test-Path $zipPath) { Remove-Item $zipPath -Force }
Compress-Archive -Path $portable -DestinationPath $zipPath -CompressionLevel Optimal
Say ("{0}  {1:N1} MB" -f (Split-Path $zipPath -Leaf), ((Get-Item $zipPath).Length / 1MB))

Write-Host ""
Say "完成"



