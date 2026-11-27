# POJIA STUDIO · NSIS 安装包构建
#   1) 编出桌面版 exe（build.ps1）
#   2) 把 app\ 资源铺到 ASCII 暂存目录
#   3) makensis 打真正的 NSIS 安装包（MUI2 向导）
param(
  [switch]$SkipBuild,
  [string]$NsisDir = "C:\Users\Public\nsis-dl\ext"
)

$ErrorActionPreference = "Stop"
$root  = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root "build"
$dist  = Join-Path $root "dist"
$work  = "C:\Users\Public\pojia-nsis"
$app   = Join-Path $work "app"
$sdk   = "C:\Users\Public\pojia-build\wv2\pkg\build\native"

$ver = (Select-String -Path (Join-Path $PSScriptRoot "host.cpp") -Pattern '#define APP_VER\s+"([0-9.]+)"').Matches[0].Groups[1].Value
$bld = (Select-String -Path (Join-Path $PSScriptRoot "host.cpp") -Pattern '#define APP_BUILD\s+(\d+)').Matches[0].Groups[1].Value
Write-Host "▸ 版本 $ver build $bld" -ForegroundColor Cyan

if (-not $SkipBuild) {
  Write-Host "▸ 编译桌面版" -ForegroundColor Cyan
  & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "build.ps1") -SkipCab -SkipCSetup | Select-Object -Last 6
}

$hostExe = Join-Path $build "POJIA-STUDIO.exe"
if (-not (Test-Path $hostExe)) { throw "缺少 $hostExe" }

Write-Host "▸ 暂存 app → $app" -ForegroundColor Cyan
if (Test-Path $work) { Remove-Item $work -Recurse -Force }
New-Item -ItemType Directory -Force -Path $app | Out-Null

foreach ($i in @("server.mjs", "package.json", "public", "payloads")) {
  Copy-Item (Join-Path $root $i) -Destination $app -Recurse -Force
}
Copy-Item (Join-Path $root "启动.cmd") (Join-Path $app "start.cmd") -Force
Copy-Item (Join-Path $sdk "x64\WebView2Loader.dll") $app -Force
New-Item -ItemType Directory -Force -Path (Join-Path $app "runtime") | Out-Null
Copy-Item (Get-Command node).Source (Join-Path $app "runtime\node.exe") -Force
Set-Content -Path (Join-Path $app "payload.stamp") -Value "$ver-$bld" -NoNewline -Encoding ascii

Copy-Item $hostExe (Join-Path $work "POJIA-STUDIO.exe") -Force
Copy-Item (Join-Path $PSScriptRoot "pojia.ico") (Join-Path $work "pojia.ico") -Force
Copy-Item (Join-Path $root "README.md") (Join-Path $work "使用说明.txt") -Force

$bytes = (Get-ChildItem $app -Recurse -File | Measure-Object -Property Length -Sum).Sum
Write-Host ("  载荷 {0:N1} MB" -f ($bytes / 1MB))

$makensis = Join-Path $NsisDir "Bin\makensis.exe"
if (-not (Test-Path $makensis)) { throw "找不到 makensis：$makensis" }

Write-Host "▸ makensis" -ForegroundColor Cyan
Copy-Item (Join-Path $PSScriptRoot "welcome.bmp") (Join-Path $work "welcome.bmp") -Force
& $makensis /V2 "/DAPP_VER=$ver" "/DAPP_BUILD=$bld" "/DSTAGE=$app" "/DOUTDIR=$work" "/DWELCOMEBMP=$work\welcome.bmp" "/DICONFILE=$work\pojia.ico" (Join-Path $PSScriptRoot "installer.nsi")
if ($LASTEXITCODE -ne 0) { throw "makensis 失败，退出码 $LASTEXITCODE" }

$out = Join-Path $work "POJIA-STUDIO-Setup-$ver-x64.exe"
if (-not (Test-Path $out)) { throw "没有产物 $out" }
New-Item -ItemType Directory -Force -Path $dist | Out-Null
Copy-Item $out (Join-Path $dist "POJIA-STUDIO-Setup-$ver-x64.exe") -Force

$f = Get-Item (Join-Path $dist "POJIA-STUDIO-Setup-$ver-x64.exe")
Write-Host ("▸ 完成 {0}  {1:N1} MB" -f $f.Name, ($f.Length / 1MB)) -ForegroundColor Green
