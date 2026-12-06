# TiPE 原生候选窗集成

GTK/Qt 应用内候选窗与 Fcitx classicui 的 TiPE 候选使用项目中的同一个
`candidate_painter` / `client_side_candidate_adapter`。窗口位置仍交给各自的
原生前端；绘制、布局、选中高亮和鼠标候选区域来自同一个 frame。

## classicui（X11/XWayland、原生 Wayland popup）

`fcitx5-tipe-painter.patch` 基于 Fcitx 5.1.21，固定提交
`1319952f284eae17a36cba9e800843ca61a163c1`。仅当当前输入法唯一名为 `tipe`
时进入共享 painter。其他输入法继续使用上游主题与 Yoga 布局。

```sh
./integration/build-classicui-grid.sh
```

构建依赖与 Fcitx classicui 相同，另需支持 C++20 的编译器。脚本会初始化
固定版本的 Yoga 子模块，并输出 `libclassicui.so` 与 `libwaylandim.so` 路径。可用
`TIPE_FCITX_SOURCE_DIR`、`TIPE_FCITX_BUILD_DIR`、`TIPE_BUILD_JOBS`
设置独立源码目录、构建目录和并行度；脚本不会 reset 已有源码。

构建不会安装或重启输入法。已有用户目录安装流程可显式指定产物：

```sh
TIPE_CLASSICUI_SO=/实际构建目录/bin/libclassicui.so ./scripts/install-user.sh build
```

安装器会同时发现相邻的 `libwaylandim.so`，也可通过 `TIPE_WAYLANDIM_SO`
显式指定。两者都只安装到用户 addon 目录，纳入可恢复的安装清单。

`fcitx5-wayland-activation.patch` 修复原生 text-input-v3 的状态确认时序：
客户端可能等待 `done` 才继续发送用途与光标矩形，前端应在状态事务后立即
确认，同时保留当前 preedit，不能用空事务清掉正在输入的拼音。
每次激活都等待新的字段用途；未收到时临时使用原文输入并禁止学习，收到后
恢复该字段的正常能力。这样不会把上一个普通文本框的能力误用于密码框，
也不需要猜测应用名称、重放首个字符或启动第二个输入法连接。

core 继续用 `TIPE_CLASSIC_GRID=1` 发送展开模式的 Vertical layout hint。
绘制分支本身由当前输入法唯一名选择，不会让别的输入法变成 TiPE 样式。
XCB 沿用 Fcitx 检测到的显示器 DPI；Wayland 沿用原 popup 的 buffer scale。
TiPE 悬停高亮跟随主动移动的鼠标。原生 Wayland 使用相对移动事件，X11/XWayland
比较指针的根窗口坐标。候选窗跟随插入点移动时，静止的鼠标保留键盘高亮。
鼠标可点击当前单元格选词，也可用滚轮翻页。

XWayland 下通过 D-Bus 把拼音显示在文本框时，TiPE 首次弹出候选窗会等应用回传
插入点位置，最多等 60 毫秒。收到新位置即可显示，避免候选窗先出现在旧位置再跳动。

在 Niri 的独立 Chromium 窗口验证两条路径：

```sh
python3 scripts/check-native-popup-desktop.py --pointer-hover
```

不支持 EWMH popup 归属的 Xwayland 桥接下，TiPE 的 XIM 候选使用客户窗口内的
子窗口回退。收到原生 Wayland 输入上下文的焦点事件时，会立即隐藏该回退窗口；
这不依赖 X11 是否同时发出 FocusOut，避免 Wine 与原生应用之间切窗后留下旧候选。
组合仍由各自输入上下文持有。该路径不读取 niri 坐标，也不轮询窗口位置。

旧 `fcitx5-tipe-grid.patch` 是早期专用 Yoga 网格实现，仅保留作历史参考；
新构建脚本不再使用它，也不应与共享 painter 补丁叠加。

## GTK3 / GTK4

见 [GTK-PAINTER.zh-CN.md](GTK-PAINTER.zh-CN.md)。GTK 的共享 `inputwindow`
分支保留 application-owned popup 和 `ClientSideInputPanel` 协议，不使用
强制清除 capability 的方式切换绘制路径。

## 微信 Linux 客户端

在 Niri 上，微信 4.1.29 的 Wayland 客户端会自行绘制 Fcitx 候选窗，所以即使
`fcitx5-remote -n` 返回 `tipe`，候选窗也可能和 TiPE 的样式不同。安装 TiPE 的
classicui 后，可以让微信通过 XWayland 使用 TiPE 的候选窗。

从托盘彻底退出微信，再用以下命令启动并验证。

```sh
env GTK_IM_MODULE=xim QT_QPA_PLATFORM=xcb QT_IM_MODULE=fcitx /usr/bin/wechat
```

如需让应用菜单也使用这个设置，编辑 `~/.local/share/applications/wechat.desktop`。
如果该文件还不存在，先创建 `~/.local/share/applications` 并复制
`/usr/share/applications/wechat.desktop` 到该目录。把启动项的 `Exec=` 行改为
下面的内容，保留其他字段。

```ini
Exec=env GTK_IM_MODULE=xim QT_QPA_PLATFORM=xcb QT_IM_MODULE=fcitx /usr/bin/wechat %U
```

验证时，在微信搜索框输入 `wanqu`，候选窗应显示 TiPE 样式，选词后中文应进入搜索框。

## XIM 父窗口移动后的重绘

`fcitx5-xim-parent-damage.patch`接在共享绘制器补丁之后，由
`build-classicui-grid.sh`自动应用。缺少EWMH弹窗归属能力的Xwayland路径将候选
嵌入实际XIM客户窗口；跨输出移动时，该客户可能更换backing pixmap而不向子窗
发送Expose。补丁订阅父窗口结构通知，在ConfigureNotify后重绘可见候选，不轮询、
不猜compositor坐标、不改变组合状态。失败截图/drawable对照和三种混合缩放
证据位于`docs/evidence/2026-10-22/xim-mixed-scale-*`。
