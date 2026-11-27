@echo off
chcp 65001 >nul
title POJIA STUDIO
cd /d "%~dp0"

where node >nul 2>nul
if errorlevel 1 (
  echo.
  echo   [x] 没找到 Node.js。装一个 Node 18 以上版本再来： https://nodejs.org
  echo.
  pause
  exit /b 1
)

echo.
echo   POJIA STUDIO · 一键破甲
echo   服务地址 http://127.0.0.1:7799  ^(浏览器会自动打开^)
echo   关掉这个窗口即停止服务。
echo.

node server.mjs
echo.
echo   服务已停止。
pause
