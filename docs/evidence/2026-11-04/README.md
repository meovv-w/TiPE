# Zen GTK3 候选窗修复

2026-11-04，实际 Zen 可输入中文但候选不是 TiPE 样式。运行中 Zen 映射系统
`/usr/lib64/gtk-3.0/3.0.0/immodules/im-fcitx5.so`；用户目录只安装了 GTK4。
隔离 Zen 使用同一系统 GTK3 模块时，11 项输入检查通过，TiPE 黑色候选截图检查失败。

补建 GTK3 模块并安装用户级缓存；安装器设置 GTK_IM_MODULE_FILE，保留系统
IBus 条目。安装后隔离 Zen 映射用户模块，13 项方向键及候选截图检查通过；
1×/2×、短词/长句、键盘/鼠标 8 项检查通过。测试使用独立 niri、D-Bus、
临时浏览器 profile 和本地输入页面，不触碰日常标签页或学习数据。
安装回归 13 项和绘制/布局/适配器 3 项通过；GTK 构建 smoke 1 项通过。

本机 Zen 启动器和默认浏览器 desktop 入口已接入 tipe-run，原文件备份在
`~/.local/state/tipe/zen-launcher/`。当前旧 Zen 进程未关闭：完全退出重开后
才会加载新模块；仅新开窗口或标签页可能复用旧进程。现有 Fcitx 未重启。
