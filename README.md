# AstraShot

面向 Debian 13 KDE Plasma 与 Windows 11 x64 的 Qt 6 Widgets 截图与标注工具。提供独立入口和系统托盘。程序使用 C++26，工程的 C 语言标准设为 C23，无 Rust 或 WebView 依赖。

[下载最新安装包](https://github.com/zybin7890/AstraShot/releases/latest)

## Windows 11 x64 便携预览

完整解压后，双击 `AstraShot.exe`。拖入图片可直接标注。选好区域后按 Ctrl+T 贴图，F2 命名，回车确认或 Esc 取消。在主窗口按 Ctrl+1 开始截图。要在其他应用中使用快捷键，请在「偏好设置 → 全局快捷键」启用它。截图预设为 Ctrl+1，显示或隐藏本组贴图预设为 Ctrl+Shift+2。其余五个动作初始不绑定。启用的按键被其他程序占用时，退出占用程序即可。AstraShot 约每三秒自动重试，恢复后停止重试。点击主窗口底部的提示可重新设键。便携版默认关闭主窗口即退出，需要常驻时勾选「关闭主窗口后保留托盘」。

保留程序旁的空文件 `portable.flag`。配置、历史和导入的 PixPin 偏好存放在同目录的 `Data` 中。如需分享便携包，请使用原始 ZIP，避免带出截图历史。Windows 版支持无声录屏，需要可在 PATH 中找到的 FFmpeg。Windows 快捷键版的主包内附 Tesseract 和中英文语言包。翻译与公式识别组件单独下载，解压到与主包相同的上级目录，合并同名的 AstraShot 文件夹。下文的 KDE 全局快捷键、屏幕共享门户和声音来源功能适用于 Linux。

在选区或贴图上按 `Shift+C` 即可识别并复制文字，`E` 打开校对窗口，`Shift+F` 和 `Shift+E` 进入公式识别。安装翻译组件后，校对窗口可用 `Ctrl+Q` 翻译。若导入的 PixPin 配置为翻译指定了单个字母或数字，选区和贴图会使用该键直接识别并翻译。清空的翻译键不触发识别。

构建时使用 PowerShell 7、CMake、Ninja、WinLibs GCC 16、Qt 6.9.2 MinGW x64 和 7-Zip。将 `QT_ROOT` 指向包含 bin、lib、plugins 的 Qt 前缀目录。

```powershell
$env:Path = "$env:QT_ROOT\bin;$env:Path"
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$env:QT_ROOT" -DBUILD_TESTING=ON
cmake --build build-win
./packaging/windows.ps1 -Build build-win -Qt $env:QT_ROOT -Destination dist
```

## 二维码识别

框选后会在本机识别二维码。点选区旁的「识别二维码」查看结果，有多个码时用右上角的序号切换。内容可以选中、复制。网页链接只在点击「打开链接」时才交给浏览器。

- `Q` 切换本次选区的自动识别。在选区或贴图上按 `Shift+D` 可主动识别。贴图也能右键选择「识别二维码」。
- 识别支持常规、反色、旋转和透明背景的二维码。小图或画面模糊时尽量截取原图，保留四周空白和定位角。
- 识别使用本机静态链接的 [ZXing-C++ 3.2.2](https://github.com/zxing-cpp/zxing-cpp/releases/tag/v3.2.2)。首次从源代码构建时，CMake 下载并核对源码摘要。离线构建时可向 CMake 传入 `-DFETCHCONTENT_SOURCE_DIR_SHOT_ZXING=/绝对路径/zxing-cpp-3.2.2`。

## 在 KDE Plasma 安装

Debian 13 amd64 下载 DEB 后，在下载目录中运行 `sudo apt install ./astrashot_1.9.0_amd64.deb`。应用菜单中打开「AstraShot」。使用 Wayland 时，在系统对话框选择要共享的画面。录制前可以检查首帧和选区，结束共享时会释放画面。原始截图和短片均在本机处理。

## 从源码构建

下面的步骤构建并暂存程序。如果需要生成安装包，额外安装 `dpkg-dev desktop-file-utils`，从源码根目录运行 `bash packaging/debian.sh`。脚本将执行离屏测试并验证安装包。生成的 DEB 和 SHA-256 文件位于 `dist`。

```sh
sudo apt install build-essential cmake ninja-build qt6-base-dev pkg-config libgstreamer-plugins-base1.0-dev libpulse-dev
sudo apt install ffmpeg qt6-image-formats-plugins gstreamer1.0-plugins-base gstreamer1.0-pipewire
sudo apt install qt6-wayland xdg-desktop-portal xdg-desktop-portal-kde \
    tesseract-ocr tesseract-ocr-chi-sim tesseract-ocr-eng fonts-noto-cjk
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build --target AstraShot
DESTDIR="$PWD/stage" cmake --install build
```

在 Linux 上生成 `build/astrashot`。暂存目录包含 `usr/bin/astrashot`、应用菜单入口、图标与文档。直接安装到系统时由打包方处理权限。使用 GCC 14 或更新的可识别 C++26 草案选项的编译器以及 Qt 6.5+ Widgets、DBus、Concurrent。目标环境为 Qt 6.8。Windows 的 MinGW/Qt 构建生成 `AstraShot.exe`，可按上文生成便携 ZIP。GCC 16 配合旧版 Qt 时自动加载随附的数值头兼容处理。

## 日常使用

启动 `astrashot` 打开最近截图。主窗口可拖入本地图片。菜单提供截图、剪贴板贴图和长图入口。托盘可用时，单击开始截图，中键贴图，右键打开菜单。偏好设置可调整延时、取色放大镜、快速保存目录、贴图初始不透明度、识别语言、历史上限和托盘驻留。

| 入口 | 操作 |
| --- | --- |
| `astrashot --capture` | 截图，主窗口快捷键 Ctrl+1 |
| `astrashot --pin` | 把剪贴板中的图片或文字贴到桌面，主窗口快捷键 Ctrl+2 |
| `astrashot --record` | 打开短录屏，主窗口快捷键 Ctrl+G |
| `astrashot --stitch` | 拼接长图，主窗口快捷键 Ctrl+L |
| `astrashot --history` / `--settings` / `--tray` | 查看历史、打开偏好或启动到托盘 |
| `astrashot /path/to/image.png` | 打开并标注本地图片，主窗口也支持 Ctrl+O |

Linux 上已有实例时通过会话 D-Bus 转发命令。窗口内快捷键只在相应窗口获得焦点时生效。在「偏好设置 → 全局快捷键」点击「连接 KDE」，通过 [XDG GlobalShortcuts](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.GlobalShortcuts.html) 选择全局快捷键。建议使用 Ctrl+Alt+1 至 4，分别对应截图、贴图、长图和录屏面板。实际按键由系统确认，可从 KDE 的快捷键设置修改。需在应用运行时使用。想取消响应时点「断开连接」。

### 截图与标注

按 Ctrl+Tab 切换截图模式，Ctrl+Shift+Tab 反向切换。也可以点顶部的模式按钮。空格隐藏或显示工具栏。

| 模式 | 怎么选 |
| --- | --- |
| 矩形 | 单击预选边框或直接拖动。在标注栏点圆角按钮，拖动滑块或输入原图像素值。半径设为 0 可恢复直角。 |
| 自由 | 按住左键沿轮廓画一圈，松开闭合。 |
| 多边形 | 逐点单击，点回起点、双击或按 Enter 闭合。右键或退格删去最后一个点。 |
| 多区域 | 逐个点选或框选。按住 Alt 或点「减选」可挖空。Ctrl+Z 撤销，Ctrl+Y 重做，按 Enter 完成。 |

![选取两个区域，间隙会在 PNG 中透明](docs/regions.png)

多边形和多区域模式先按 Enter 完成选区，再按一次复制。选择托盘菜单中的「截图并复制」时，闭合即复制。用 PNG 保存透明边角和空隙。JPEG 中的透明部分会铺成白色。长截图和短录屏使用直角矩形选区。

![指定截图圆角半径](docs/corners.png)

完成一次复制、保存或贴图后，在下一次同尺寸的截图上按 R 复用选区，继续按 R 或 Shift+R 正反切换。程序只复用形状和坐标，画面像素来自当前截图。选区记录只保留在本次运行期间，受本地历史条数限制。清空或停用历史会同时清除选区记录。打开本地图片时不套用截图选区。

Wayland 使用 [XDG Screenshot Portal](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.Screenshot.html)，按桌面环境的提示授权后直接进入框选。若需先挑选窗口或屏幕，请在偏好设置中勾选“截图前显示系统的屏幕和窗口选择器”。两种模式均由系统决定是否允许截取。部分 KDE 版本会把自定义选项窗口一起截入全屏图，遇到这种情况请关闭此选项。X11 使用 QScreen 获取指针所在屏幕。多屏图像按比例放入单个编辑窗口，输出保留原始像素。Ctrl+A 可使用完整返回图像。

- 在截图上悬停，绿色边框预览可选范围，标签显示原图像素尺寸和层级。单击选取，双击复制。按住 Shift 临时跳过预选，直接拖动始终可以自由框选。右键取消选区后可重新选择。
- 多层边框重叠时，滚轮向上扩大到外层，向下缩小到内层。Tab 在外框优先和内层优先之间切换。Ctrl 加滚轮可随时缩放画布，选取后直接滚轮也能缩放。中键拖动画布，0 复位。
- 预选只分析已授权截图中的可见像素，适用于边界清晰的窗口、面板和按钮。分析在后台完成，期间可以直接拖动。边界太淡、遮挡、形状不规则或纹理密集时可能漏选或误选。程序不查询系统窗口和控件信息。
- 拖八个控制点微调，选取工具 V 可移动选区或标注。矩形选区用方向键移动 1 个原图像素。Shift 加方向键向内收对应边，Ctrl 加方向键向外扩。按住 Shift 可沿单轴平移或拖成正方形，Alt 拖动控制点可绕中心缩放。拖动控制点时按住空格可临时平移。空闲时按空格显隐工具栏，Esc 退出。
- 放大镜显示原图像素、坐标与 HEX 色值。C 复制颜色。Alt+C 复制原图坐标。按住 Shift 拖出正方形、圆或水平垂直线。
- Shift+1 切换矩形和椭圆，Shift+2 到 Shift+8 依次是直线、箭头、编号、画笔、荧光笔、马赛克、文字。Shift+0 开启聚光灯。工具下方可选颜色和粗细。V 选中标注后可修改颜色和粗细，按 Delete 删除。文字直接在图上输入，Enter 确认，Shift+Enter 换行，V 模式下双击文字可修改。Ctrl+Z 撤销，Ctrl+Y 重做。
- 双击选区、Enter 或 Ctrl+C 复制。Ctrl+S 保存 PNG 或 JPEG。Ctrl+Shift+S 快速保存 PNG。Ctrl+T 贴图。E 打开本地 OCR 校对窗口，L 开始长截图。

选中标注后可拖动控制点改变尺寸，用顶部手柄旋转。按住 Shift 以 15° 为单位旋转，按 Alt 加左右键每次旋转 1°。按 Ctrl+D 复制，方向键微移。文字支持字体、底色、描边、粗体、斜体和下划线。方括号键可微调线宽、字号和效果强度。

Shift+9 选择模糊，Shift+7 选择马赛克。需要彻底遮住文字时，可用不透明实心矩形，导出后再检查一遍。

### MP4、GIF 与 WebP 短录屏

从主窗口、系统托盘、应用菜单或截图选区的 G 键进入短录屏。点击「选择画面」后，Wayland 由 [XDG ScreenCast Portal](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.ScreenCast.html) 让本人选择一个屏幕或窗口。程序只将该次授权的连接和视频节点交给 GStreamer，不保存下次免确认的授权令牌。关闭共享、取消或拒绝授权后不会自动切换到其他桌面来源。X11 复用 Qt 原生 QScreen，选用鼠标所在的屏幕。

预览取第一帧作为静态底图。拖动框选录制区域，右键恢复全画面。从截图进入时，如果两次画面尺寸相同，录屏会沿用选区。确认范围、格式和倒计时后点击「开始录制」。较小的选区不会被放大。

- 每段录制默认无声。选 MP4 时可改成「系统声音」或「麦克风」，只录制所选的一路。系统声音来自默认输出的监听源，麦克风来自默认输入。请先在 Plasma 设置中确认设备。需要本机运行 PipeWire Pulse 或 PulseAudio。暂停、停止或取消时断开采音，恢复后重新连接。GIF 和 WebP 始终无声。
- MP4 使用 H.264。可选 5、16、20、24、30 或 60 fps，最长边可选 960、1280、1920 或 2560 像素。时长上限可选 1、3、5、15 或 30 分钟。默认 20 fps、1920 像素、1 分钟。奇数边会在右侧或底部补齐到偶数。帧率是编码目标，画面实际更新速度还取决于共享源、处理器和磁盘。编码积压较多时会尽早停止并提示。
- 循环 GIF 为 12 fps，动态 WebP 为 20 fps，最长边均为 960 像素，限时 1 分钟。
- 可立即开始或倒计时 1、2、3、5、10 秒。共享整个屏幕时，控制窗口也可能出现在视频内，可在倒计时期间最小化或移出选区。
- 在录屏窗口按空格暂停或继续。暂停时保持共享连接，暂停时长不计入成片。窗口内 Ctrl+Enter 或托盘「停止录制」可正常结束。Esc 或「取消」丢弃当前段，包括尚未另存的编码结果。
- 停止后点击「保存文件」，可以选择位置并打开文件。保存对话框取消或写入失败时仍能重新选择位置。编码期间使用临时目录，退出录屏窗口后清理。系统主动结束共享时，尽可能保留已经编码的片段。
- Debian 13 使用系统 GStreamer 的 app、video 库及 [PipeWire 插件](https://packages.debian.org/trixie/gstreamer1.0-pipewire)，通过独立 [FFmpeg 命令](https://packages.debian.org/trixie/ffmpeg)编码。音频通过 PulseAudio 接口采集。暂停后恢复时会重新查找原设备。设备不可用时可保留已录片段。Windows 便携预览通过 Qt 获取画面，仅支持无声录制。

### 贴图和文字识别

在标注界面按 Ctrl+T 贴出选区，新贴图会留在前面。直接按 F2 命名，回车保存，Esc 取消。清空名称再保存即可隐藏标题。

复制图片、图片文件、文字或颜色值后，在主窗口或分组管理中按 Ctrl+2 贴出。颜色支持 #RGB、#RRGGBB 和 rgb(10, 131, 120)。色卡上能直接复制十六进制或 RGB 值。

| 操作 | 用法 |
| --- | --- |
| 直接选字 | 按 I 启动本地识别，拖选后按 Ctrl+C。双击选一行，Ctrl+A 全选。再次按 I 退出。纯文字贴图自带选字功能 |
| 移动和缩放 | 拖动贴图，选字时按住 Alt 拖动。滚轮每格缩放 10 个百分点，按住 Alt 则为 1 个百分点。Ctrl 或 Shift 加滚轮调整不透明度。X11 上可用方向键微移 |
| 标注和命名 | Space 进入标注，E 打开文字识别窗口，F2 设置名称 |
| 多张贴图 | Tab 或 Shift+Tab 切换，V 单独显示或恢复。Ctrl+Shift+2 隐藏或显示本组。也可从托盘恢复 |
| 贴图分组 | 主窗口或托盘打开「贴图分组」，也可在贴图上按 G。勾选多张，选已有组或「新建分组并移入」，再点「移动所选」。切组后只显示该组，贴图边框使用分组颜色 |
| 锁定分组 | 「锁定本组」保护本组位置、缩放和关闭操作。解锁后保留原有的单张锁定状态。锁定的贴图不参与批量移动 |
| 聚焦缩略图 | R 切换缩略图，Shift 加双击以鼠标所在位置为中心。右键拖选重新框定区域，Shift 加左键拖动平移。滚轮缩放与原图分别记忆。复制图片、保存和标注仍使用完整图片 |
| 鼠标穿透 | 仅可从贴图右键菜单手动开启。绿色边框和独立控制窗提示当前状态。拖动控制窗标题栏可移动，滑块调整穿透期间的不透明度。点击「退出穿透」、关闭控制窗或最小化即可恢复。托盘和分组管理另有「退出全部穿透」 |
| 锁定和关闭 | L 锁定单张，T 切换置顶，0 恢复原大小。1 顺时针旋转，2 逆时针旋转。Esc 退出选字或关闭贴图。Alt+2 关闭本组未锁定贴图，Ctrl+3 从最近关闭的一张开始逐张恢复本组贴图 |

在 Wayland 上首次通过快捷方式贴图时，程序会先等窗口获得焦点再读取剪贴板。如果桌面系统未主动切换焦点，点击提示窗口即可。

切换、恢复与关闭快捷键需要贴图、分组管理或主窗口处于活动状态。分组和关闭记录只在进程内保留，退出后清空。各组共享最近 24 张和约 128 MiB 的图像预算，单张超限时仅保留最近一张。已启用的截图历史、自动保存仍按原设置工作。

切换分组、批量隐藏、锁定分组或关闭贴图时退出穿透。不会自动开启穿透，恢复贴图也不会沿用穿透。Wayland 上的穿透、置顶、移动、窗口焦点和位置由合成器决定，可能无法穿透或原位恢复。先在普通窗口上验证效果，再用于需要对照的应用。

在选区内按 E 进行文字识别。默认识别简体中文和英语。程序把图像交给本机的 Tesseract 进程，使用识别出的文字和坐标排列内容，无需联网。

- 点击「对照原图」打开可调整高度的预览。校对文字后，可复制选中段落或导出为 Word 文档（.docx）。
- 点击「对照原图」可以边看截图边校对。用滚轮在指针位置放大，按住左键拖动查看细节，双击放大或还原。上下区域的分隔条可以拖动。
- 切到「表格」后双击单元格即可编辑。可在当前行下方或当前列右侧插入空白行列。右键可以删除当前行或列。选中一块区域按 Ctrl+C 复制，点击「复制表格」复制整张表。
- 表格导出为 Excel 工作簿（.xlsx）。编号、日期和以等号开头的内容都以文本保存。文字和表格分别保留校对结果，切换视图不会把一边的修改覆盖到另一边。
- 建议只框选一张表，包含完整边线。没有边框时按多行共同的空白分列。倾斜、合并单元格、跨行内容和复杂版式需人工核对。表格最多 4096 行、128 列，总计 12 万个单元格。Word 导出保留段落和制表符，不复原原文档的页面样式。

### 把公式复制到笔记

下载[兼容的独立公式组件](https://github.com/zybin7890/AstraShot/releases/download/formula-1.8.1/astrashot-formula_1.8.1_amd64.deb)，执行 `sudo apt install ./astrashot-formula_1.8.1_amd64.deb`。安装后框选一行公式或带括号的独立矩阵，在选区或贴图按 Shift+E。也可在「文字识别」窗口点「公式」。识别时滚轮放大原图，拖动检查上下标。校对后选「源码」「行内」或「独立行」，按 Ctrl+Enter 复制 LaTeX。关闭窗口会取消识别。

模型只在识别时载入。小字号、相似字母、复杂排版及低对比度图像可能产生错误。未安装组件时仍可手动输入。模型来源、校验值与构建方式见 [公式组件](formula/README.md)。

### 翻译选中的文字

在文字识别窗口校对原文，选中一段或框选多个单元格，点「翻译」或按 Ctrl+Q。未选择时使用全部文字或表格。已安装的中英模型会自动选择初始方向，其他可用模型在右上角切换。修改原文后按 Ctrl+Enter 重新翻译。点击双箭头可用刚才的译文反向翻译。关闭翻译窗口后，校对内容保持不变。

此功能需另装 [translateLocally](https://github.com/XapaJIaMnu/translateLocally) 和相应的本地语言包。测试组合为 amd64 引擎 0.0.2（8e31cff）与 astrashot-lang-en-zh 2.0-1。将两份 DEB 放在同一目录，校验后执行以下命令。

~~~bash
sudo apt install ./translateLocally-v0.0.2+8e31cff-Ubuntu-20.04.x86-64.deb ./astrashot-lang-en-zh_2.0-1_all.deb
~~~

只有打开翻译窗口才会启动翻译引擎。程序通过标准输入传入文本，不把文字放进进程命令行或提交给在线服务。另行安装的引擎和 Mozilla 翻译模型沿用各自的许可。

### 长截图和历史

从截图选区按 L，或在主窗口按 Ctrl+L 打开长截图。截网页选「纵向」，截宽表格或时间线选「横向」。横向向右滚动，手动添加图片时应保持同高。

**滚动自动拼接**  选择「滚动自动拼接」，Wayland 下在系统弹窗中选取一个窗口或屏幕，X11 下使用鼠标所在的屏幕。程序复用短录屏的画面来源，门户支持时隐藏指针，避免长图重复出现鼠标。先在静态预览中拖动框选正文，也可输入原图像素坐标和大小。若从截图开始，来源尺寸相同时会预填原选区。点击「开始拼接」才会采集长图首屏。

- 默认自动最小化。首屏就绪后可向下或向右连续滚动，建议保留至少三分之一的重叠。移动时的目标采样间隔为 40 毫秒，静止时为 80 毫秒。仅在重叠区域能可靠对齐时拼接，暂停和结束时再核对最后一帧。选取单个应用窗口时也可取消最小化，在一旁查看末段预览。
- 重新打开最小化的窗口会暂停拼接。暂停保留共享连接，继续后仍以最后成功拼接的一屏为基准。点击「停止并预览」、托盘「停止自动拼接」或在暂停时导出，即结束共享。关闭长图窗口会断开共享并丢弃未保存内容。
- Windows 11 可勾选「鼠标在选区内时自动滚动」。将指针放在目标窗口的选区内，程序会根据已拼接的像素距离调整滚动步长。移出暂停，切换到其他前台窗口、无法匹配或画面不再前进时停止。仅适用于接受相应方向滚轮消息的应用。手动滚动始终可用。
- 匹配正文时保留首屏和末屏的固定边栏。重复帧和回滚不会重复拼接。遇到重复列表、动态内容、偏移或重叠不足时，先往回滚一些再停住。需要时可暂停、撤销，或切回手动模式。自动和手动模式分别保留各自的结果。
- 纵向选区至少 24 × 48 像素，横向至少 48 × 24 像素。沿滚动方向最多 32,000 像素，总计最多 9,000 万像素。自动模式保留最近最多 32 次撤销，按约 48 MiB 的历史帧预算动态减少，至少保留一次。要保留原始像素，请保存为 PNG。

**手动拼接**  点击「截下一屏」后窗口隐藏 3 秒。在原应用向下或向右滚动，保留部分上屏内容，Wayland 下再次授权相同来源。若前后整屏尺寸一致，新图自动沿用首屏选区。也可从文件按顺序添加纵向同宽或横向同高的图片。程序分析末段的重叠，预览接缝后可修改重叠像素或移除末段，再复制、保存或继续标注。

默认在 Qt AppLocalDataLocation 的 history 子目录保留最近 20 张已复制、保存或贴出的结果，格式为 PNG。可逐条移除或清空。上限设为零会停止新增，已有记录可单独清空。历史操作不会删除另存的图片。截图门户自行创建的文件由桌面环境管理。

## 从 PixPin 迁移偏好

在「偏好设置」点击「导入 PixPin」，选择本地 PixPinConfig.json 或已筛选的 AstraShot.pixpin.json。也可在启动前运行 `astrashot --import-pixpin /path/to/AstraShot.pixpin.json`。命令成功时退出码为 0，已运行的实例需重启才能重新读取命令行写入的设置。窗口内导入后，新开的编辑器会读取新值。

Linux 配置保存在 Qt AppConfigLocation 下的 AstraShot.pixpin.json。Windows 便携版将同名文件保存在程序旁的 `Data` 中。再次导入前自动备份旧文件，损坏或无可用字段的 JSON 不会覆盖现有配置。个人文件不随程序发布。读取时只提取允许的配置项，不执行脚本，不导入账号、密钥、系统启动项、历史图像或剪贴板数据。

- 迁移选框宽度、取色倍率、常用标注色、几何图形和笔画粗细、圆角、填充、文字字号与底色、马赛克强度、JPEG 质量、保存同时复制，以及可对应的托盘动作。折线宽度用于直线，马赛克笔宽用于单击打码，文字和编号按本程序的渲染方式排版。微软字体不可用时继续使用系统内的中文字体。
- 导入全选保存类型的自动保存配置后，截图操作会在图片目录的 AstraShot/AutoSave 下额外保留 PNG。开启清理时，采用 [PixPin 文档中的预设七天](https://pixpin.cn/docs/settings/save)，仅处理此专用目录内满足本程序命名规则的早期备份。归档不等同于历史，关闭历史不会停止自动保存。部分勾选的保存类型没有明确位值映射，暂不启用。
- 手动模式若开启长图回滚自动裁剪，只有整个返回视图与已拼接内容匹配时才裁短末段。已识别的翻译快捷键可直接使用，无法确认用途的编号只保留原值。导入配置不会更改系统的全局快捷键，请通过「全局快捷键」另行设置。第三方翻译服务、录屏配置和账号信息不会导入。

## 离线验收

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

测试需要 Qt Test 和 offscreen 平台插件。`snapping` 用例模拟悬停、切层、单击、拖动和缩放，校验原图坐标，并记录识别和鼠标重绘耗时。测试图由程序自行绘制，设置和历史均使用独立临时目录。测试不调用桌面截图，预览输出到构建目录的 previews。滚动拼接测试用独立绘制的完整页面逐像素校验接缝和保存结果，包含固定栏、慢滚、重复内容、回滚、错位和暂停恢复。安装 Tesseract 和中英文语言包可一并验证实际 OCR。安装 ffmpeg 和 ffprobe 后，测试使用自绘的活动画面检验暂停、继续、取消、倒计时、保存重试及音视频轨数量，生成 synthetic.mp4、synthetic.gif 和 synthetic.webp。离屏测试无法验证 KDE 授权弹窗、真实桌面、窗口管理器和托盘行为。

使用安装好两组离线模型和引擎的独立测试桌面时，可运行 `ASTRASHOT_TRANSLATION_TEST=1 ctest --test-dir build -R recognition --output-on-failure` 检查双向翻译、取消、复制和编辑。录音自动测试使用程序合成的信号，无需麦克风。

## 来源和许可

AstraShot 根据 [Snow Shot 的公开产品说明](https://github.com/mg-chao/snow-shot)、[PixPin 截图操作](https://pixpin.cn/docs/screenshot/basics)、[长截图](https://pixpin.cn/docs/screenshot/long-screenshot)、[快捷键](https://pixpin.cn/docs/settings/built-in-shortcuts)和[贴图操作](https://pixpin.cn/docs/pin/basics)独立实现。Snow Shot 官方仓库说明其应用基于 C++ / Qt 与 Rust，许可为 GPL-3.0-or-later，提供 Windows 与 macOS 版本。这里未引入 Snow Shot 源码、图形资源或 PixPin 专有资源，亦无上游官方关系。功能范围不含联网翻译、读取系统控件树或完整 PixPin 功能集。

自有代码使用同目录 LICENSE 中的 LicenseRef-MIT-NC-No-Rust 自定义许可，限制商业用途及未经许可的 Rust 重写。Qt 和 GStreamer 使用系统动态库，Tesseract 与 FFmpeg 作为外部命令调用。第三方组件和语言模型各自遵循其原有许可。
