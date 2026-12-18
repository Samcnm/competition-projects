@echo off
echo ===== 启动智能书桌后端 =====
start "Backend" cmd /k "cd /d %~dp0backend && node index.js"
echo 后端已启动: http://localhost:3000
echo.
echo 关闭此窗口即可停止所有服务
pause
