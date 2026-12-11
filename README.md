# LyraDesk

Lyra 的桌面层，单独成项目。纯 C + Xlib，没有 GTK、没有 Qt、没有合成器：
每一个像素——壁纸、图标、字、圆角、dock 的放大——都由自己的 `fb.c` /
`font.c` / `icons.c` 画进一张 XImage，再 `XPutImage` 到根窗口。

![desktop](shots/desktop.png)

## 它是什么

| 部分 | 源码 | 做什么 |
|---|---|---|
| 窗口管理 | `wm/lyra-wm.c` | reparent 每个顶层窗口到 Lyra 画框，标题栏、关闭/最小化/最大化、拖动、打开动画 |
| dock | `wm/lyra-wm.c` | 底部居中，鼠标靠近时图标放大，点击启动程序，最小化的窗口从这里恢复 |
| 桌面 | `wm/desk.c` | 主目录、桌面、文件系统、光盘，加上 `~/Desktop` 里的东西；双击打开 |
| 小组件 | `wm/widgets.c` | 眼睛跟着指针转；可以拖、可以关；右键桌面打开小组件列表 |
| 启动器 | `src/appgrid.c` | 按 `A` 打开，扫描 `/usr/share/app/*.entry`，分页显示 |

它不渲染窗口内容，只画装饰和桌面；客户端仍然是普通 X 客户端。没有合成，
所以没有透明度、没有阴影、没有圆角窗口——画框是矩形的，标题栏是自绘的。

## 安装

### Debian / Ubuntu（APT）

```sh
echo "deb [trusted=yes] https://xiaowu152.github.io/lyradesk/ stable main" \
  | sudo tee /etc/apt/sources.list.d/lyradesk.list
sudo apt update
sudo apt install lyradesk
```

这是本项目自建的静态源，没有 Debian 归档密钥，所以用 `[trusted=yes]`。
也可以不添源，直接装下载下来的包：

```sh
sudo apt install ./lyradesk_0.1.1_amd64.deb
```

装完注销，在登录界面选 **LyraDesk**。它是 X11 窗口管理器，Wayland 会话用不了；
Ubuntu 默认的 Wayland 登录项不会出现它，选 Xorg 或 LyraDesk 即可。

### 从源码

```sh
make            # -> ./lyradesk
sudo make install   # -> /usr/bin/lyradesk（DESTDIR 可指定根）
```

依赖：`libX11`、`libXext`、`libm`，以及一个 C 编译器。没有别的。

### 打包

```sh
tools/build-deb.sh     # build/lyradesk_0.1.1_amd64.deb
tools/make-apt-repo.sh # docs/ 下的 APT 仓库（pool + dists/stable）
```

`debian/` 里有 control、changelog、copyright 和 X 会话文件；`[trusted=yes]`
的取舍写在 `tools/make-apt-repo.sh` 的注释里。

## 运行

LyraDesk 是窗口管理器，要独占一个 X 会话：

```sh
# 在本机的一个空闲显示上试
Xvfb :1 -screen 0 1024x768x24 &
DISPLAY=:1 ./lyradesk

# 或者用 Xephyr 开一个嵌套窗口
Xephyr :1 -screen 1024x768 &
DISPLAY=:1 ./lyradesk
```

它会接管根窗口：画壁纸、桌面图标和 dock，并把之后映射的窗口收进自己的画框。

## 键位

| 键 | 作用 |
|---|---|
| `A` | 启动器（没有窗口聚焦时） |
| `F2` | 打开终端（`/usr/bin/xterm`） |
| `F3` | 恢复上一个最小化的窗口 |
| `F5` | 开关 dock 动画 |
| `F1` | 退出会话 |
| `右键桌面` | 小组件列表（开关眼睛） |
| `拖动眼睛` | 移动小组件，位置写在 `/root/.config/lyra/widgets.conf` |

`F4` 是 Lyra 安装器的入口：只有 `/usr/bin/lyra-install` 和 `/media/boot/vmlinuz`
都在时才会打开；独立使用时不要按它。

## 可选集成

LyraDesk 不捆绑应用。下面这些路径存在时，对应功能才可用：

| 路径 | 功能 |
|---|---|
| `/usr/bin/lyra-fm <path>` | 双击桌面图标、双击文件夹 |
| `/usr/bin/xterm` | `F2` 终端 |
| `/usr/bin/lyra-store` | dock 第二个图标（组件目录） |
| `/usr/share/app/*.entry` | 启动器条目：第一行名字、第二行命令、`type=gui` |
| `/usr/bin/lyra-install` | `F4` 安装器（Lyra 专用） |

没有这些程序时，桌面、dock、窗口管理和小组件仍然完整工作——点图标不会有反应
而已。

## 配置

```
/root/.config/lyra/widgets.conf
eyes 1 804 534
```

一行一个小组件：`id 开关 x y`。删掉文件就回到默认位置。

## 源码结构

```
wm/lyra-wm.c     窗口管理、dock、标题栏、动画、事件循环
wm/desk.c        桌面图标
wm/widgets.c     小组件表、开关面板、眼睛、拖动
wm/wm.h          三者共享的画布、调色板、屏幕几何
src/fb.c         画布：矩形、圆角、渐变、圆、像素混合
src/font.c       4-bit 抗锯齿字形贴图（11/14/24/46px）
src/font_data.c  字库数据（tools/genfont.py 生成）
src/font_cjk.c   终端中文字库（GB2312 一级）
src/icons.c      矢量图标光栅化
src/icons_data.c 图标路径数据
src/appgrid.c    启动器布局与扫描
```

`font_data.c`、`font_cjk.c`、`icons_data.c` 是生成文件，生成脚本在 Lyra 仓库的
`tools/` 下；这里直接提交生成结果，保证 `make` 不需要 Python。

## 来源与许可

从 [Lyra](https://github.com/xiaowu152/lyra) 的 `wm/` 与 `src/` 拆出，两边同源。
MIT，见 `LICENSE`。

第三方只有系统库：libX11、libXext、libm（MIT / X11 与 LGPL）。字体和图标数据
是本项目自己生成的点阵，不包含第三方字体。
