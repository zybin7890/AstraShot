# AstraShot

面向 Debian 13 KDE Plasma 与 Windows 11 x64 的 Qt 6 Widgets 截图与标注工具。提供独立入口和系统托盘。程序使用 C++26，工程的 C 语言标准设为 C23，无 Rust 或 WebView 依赖。

[下载 2.3.0 预览版](https://github.com/zybin7890/AstraShot/releases/tag/preview-2.3.0) · [稳定版](https://github.com/zybin7890/AstraShot/releases/latest)

2.3.0 统一了浅色和深色界面。主窗口直接显示常用快捷键，设置页可点击开关或文字切换选项。截图、贴图和录屏共用一套工具栏。识别到网页二维码后可直接点网址或「打开链接」，其他文本可一键复制。已有快捷键和本地设置继续生效。

## Windows 11 x64 便携预览

完整解压后双击 `AstraShot.exe`。拖入静态图直接标注，拖入动图直接播放。主窗口按 Ctrl+1 截图，框选后按 Ctrl+T 贴到桌面。F2 可为贴图命名。要在其他应用里使用快捷键，请在「偏好设置 → 全局快捷键」启用相应动作。这里可以单独设置 13 个动作的按键和托盘显示。留空就不注册。遇到冲突可更换按键，也可以退出占用程序，AstraShot 约每三秒重试一次。需要常驻时打开「静默驻留系统托盘」。

保留程序旁的 `portable.flag`。偏好、导入值和历史保存在同一目录下的 `Data`。分享时请使用原始压缩包，避免带出个人记录。录屏优先查找 `Tools/FFmpeg/ffmpeg.exe`，也可使用 PATH 中的 FFmpeg。回放依赖 Qt Multimedia 及配套插件。文字识别使用 Tesseract 和相应语言包，翻译与公式识别组件按需装入同名 `AstraShot` 目录。KDE 的快捷键和屏幕共享门户只适用于 Linux。

在选区或贴图上按 `Shift+C` 识别并复制文字，`Shift+E` 打开文档识别，`Shift+Q` 识别表格，`Shift+F` 识别公式。导入 PixPin 配置后，在贴图上按 `E` 切换文字选择模式。安装翻译组件后，校对窗口可用 `Ctrl+Q` 翻译。若导入的 PixPin 配置为翻译指定了单个字母或数字，选区和贴图会使用该键直接识别并翻译。清空的翻译键不触发识别。 导入的偏好要求确认复制贴图全文时，Shift+C 对选中文字仍直接复制，未选时先显示校对框。

构建时使用 PowerShell 7、CMake、Ninja、WinLibs GCC 16、Qt 6.9.2 MinGW x64（含 Qt Multimedia） 和 7-Zip。将 `QT_ROOT` 指向包含 bin、lib、plugins 的 Qt 前缀目录。

```powershell
$env:Path = "$env:QT_ROOT\bin;$env:Path"
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$env:QT_ROOT" -DBUILD_TESTING=ON
cmake --build build-win
./packaging/windows.ps1 -Build build-win -Qt $env:QT_ROOT -Destination dist
```

## 二维码识别

框选后会在本机识别二维码。点「查看二维码」可选择和复制内容，多个码可逐个查看。单个网页码也能从选区直接点「打开链接」。在结果窗口里单击网址、点「打开链接」或按回车，截图层会让开，由系统默认浏览器打开。打开失败会保留结果，方便重试或复制。仅识别出网址时不会自动跳转。

- `Q` 切换本次选区的自动识别。在选区或贴图上按 `Shift+D` 可主动识别。贴图也能右键选择「识别二维码」。
- 识别支持常规、反色、旋转和透明背景的二维码。小图或画面模糊时尽量截取原图，保留四周空白和定位角。
- 识别使用本机静态链接的 [ZXing-C++ 3.2.2](https://github.com/zxing-cpp/zxing-cpp/releases/tag/v3.2.2)。首次从源代码构建时，CMake 下载并核对源码摘要。离线构建时可向 CMake 传入 `-DFETCHCONTENT_SOURCE_DIR_SHOT_ZXING=/绝对路径/zxing-cpp-3.2.2`。

## 在 KDE Plasma 安装

Debian 13 amd64 下载 DEB 后，在下载目录中运行 `sudo apt install ./astrashot_2.3.0_amd64.deb`。应用菜单中打开「AstraShot」。Wayland 下截图与连续采集分开授权，请在系统对话框选择对应屏幕或窗口。原始截图和短片均在本机处理。

## 从源码构建

下面的步骤构建并暂存程序。如果需要生成安装包，额外安装 `dpkg-dev desktop-file-utils`，从源码根目录运行 `bash packaging/debian.sh`。脚本将执行离屏测试并验证安装包。生成的 DEB 和 SHA-256 文件位于 `dist`。

```sh
sudo apt install build-essential cmake ninja-build qt6-base-dev qt6-multimedia-dev qt6-svg-dev pkg-config libgstreamer-plugins-base1.0-dev libpulse-dev libwayland-dev
sudo apt install ffmpeg qt6-image-formats-plugins gstreamer1.0-plugins-base gstreamer1.0-pipewire
sudo apt install qt6-wayland xdg-desktop-portal xdg-desktop-portal-kde \
    tesseract-ocr tesseract-ocr-chi-sim tesseract-ocr-eng fonts-noto-cjk
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build --target AstraShot
DESTDIR="$PWD/stage" cmake --install build
```

在 Linux 上生成 `build/astrashot`。暂存目录包含 `usr/bin/astrashot`、应用菜单入口、图标与文档。直接安装到系统时由打包方处理权限。使用 GCC 14 或更新的可识别 C++26 草案选项的编译器以及 Qt 6.5+ 的 Widgets、DBus、Concurrent、PrintSupport、Multimedia 和 Svg 模块。目标环境为 Qt 6.8。Windows 的 MinGW/Qt 构建生成 `AstraShot.exe`，可按上文生成便携 ZIP。GCC 16 配合旧版 Qt 时自动加载随附的数值头兼容处理。

## 日常使用

直接运行 `astrashot` 时，默认驻留在托盘。没有系统托盘或已关闭驻留时，启动会打开设置。使用 `astrashot --history` 查看最近截图。主窗口可拖入本地图片。菜单提供截图、剪贴板贴图和长图入口。托盘可用时，单击按偏好进入截图或设置，中键贴图，右键打开菜单。偏好设置可调整延时、取色放大镜、快速保存目录、贴图初始不透明度、识别语言、历史上限和托盘驻留。

| 入口 | 操作 |
| --- | --- |
| `astrashot --capture` | 截图，主窗口快捷键 Ctrl+1 |
| `astrashot --pin` | 把剪贴板中的图片或文字贴到桌面，主窗口默认 Ctrl+2，导入空绑定后用按钮 |
| `astrashot --record` | 截图框选后开始录制，主窗口快捷键 Ctrl+G |
| `astrashot --stitch` | 截图框选后滚动拼接，主窗口快捷键 Ctrl+L |
| `astrashot --history` / `--settings` / `--tray` | 查看历史、打开偏好或启动到托盘 |
| `astrashot /path/to/image.png` | 打开并标注本地图片，主窗口也支持 Ctrl+O |

Linux 上已有实例时通过会话 D-Bus 转发命令。窗口内快捷键只在相应窗口获得焦点时生效。在「偏好设置 → 全局快捷键」点击「连接 KDE」，通过 [XDG GlobalShortcuts](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.GlobalShortcuts.html) 选择全局快捷键。建议使用 Ctrl+Alt+1 至 4，分别对应截图、剪贴板贴图、长截图和录屏。连接后，设置页显示 KDE 确认的实际按键，未分配的动作会单独标明。可从 KDE 的快捷键设置修改。需在应用运行时使用。想取消响应时点「断开连接」。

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
- Windows 会结合窗口、控件和可访问性接口识别指针下方的区域。浏览器提供节点时，优先选择实际可操作的链接、按钮或图片，并保留可向外切换的容器。识别只用角色和屏幕边界等信息，不需要开启远程调试。网页未公开控件、画布自绘或节点信息过期时，仍可按可见边界选取或手动框选。
- 拖八个控制点微调，选取工具 V 可移动选区或标注。矩形选区用方向键移动 1 个原图像素。Shift 加方向键向内收对应边，Ctrl 加方向键向外扩。按住 Shift 可沿单轴平移或拖成正方形，Alt 拖动控制点可绕中心缩放。拖动控制点时按住空格可临时平移。空闲时按空格显隐工具栏，Esc 退出。
- 放大镜显示原图像素、坐标与 HEX 色值。C 复制颜色。Alt+C 复制原图坐标。按住 Shift 拖出正方形、圆或水平垂直线。
- Shift+1 切换矩形和椭圆，Shift+2 到 Shift+8 依次是折线、箭头、编号、画笔、荧光笔、马赛克、文字。折线逐点添加，双击或回车完成，直接拖动可画直线。Shift+0 开启聚光灯。工具下方可选颜色和粗细。V 选中标注后可修改颜色和粗细，按 Delete 删除。文字直接在图上输入，Enter 确认，Shift+Enter 换行，V 模式下双击文字可修改。Ctrl+Z 撤销，Ctrl+Y 重做。
- 双击选区、Enter 或 Ctrl+C 复制。Ctrl+S 另存，Ctrl+Shift+S 快速保存。可在「图片保存」中设置文件名、同名文件策略和格式。只有找到合适的编码器时才显示 AVIF。Ctrl+T 贴图，E 校对文字，L 长截图，Alt+D 加入拼图。
- 在选区或静态贴图中按 `Shift+[` 启动自动马赛克。点击目标增减遮挡，拖动边缘调整大小，按住 Ctrl 拖动可补画。偏好设置与打码工具共用自动预选、同步相同内容两个开关。
- 按 Enter 应用，Esc 取消。识别完成后也可以按 `Shift+7` 继续手动画马赛克，或直接按其他标注快捷键。撤销上一笔时会保留之前的自动遮挡。保存或分享前请检查有无遗漏。
- Shift+B 消除背景，Shift+- 加水印，Shift+= 加放大镜。按住 F5 刷新截图，松开后保留选区和标注。反引号显示或隐藏捕获时的光标。逗号和句点可翻阅截图记录。

选中标注后可拖动控制点改变尺寸，用顶部手柄旋转。按住 Shift 以 15° 为单位旋转，按 Alt 加左右键每次旋转 1°。按 Ctrl+D 复制，方向键微移。文字支持字体、底色、描边、粗体、斜体和下划线。方括号键可微调线宽、字号和效果强度。

Shift+9 启用橡皮擦，点击或拖动可擦除碰到的整条标注。右键退出，Ctrl+Z 撤销一次擦除。Shift+7 选择马赛克，模糊可从工具栏选择。需要彻底遮住文字时，可用不透明实心矩形，导出后再检查一遍。

### 短录屏与回放

从主窗口、托盘或应用菜单选择录屏，先在截图上框选，松手即录。在普通截图里也可按 G，已有选区就直接用该区域。录制时可暂停和继续。录屏默认无声，需要声音时在采集期间启用系统声或麦克风，开启前的声音无法补录。Windows 使用 WASAPI，Linux 使用 PipeWire Pulse 或 PulseAudio。

Wayland 由 [XDG ScreenCast Portal](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.ScreenCast.html) 提示选择屏幕或窗口。若共享画面尺寸与截图不符，需要重新校准区域。X11 使用 Qt 原生 QScreen。

- 在录屏窗口按空格暂停或继续。暂停时保持共享连接，暂停时长不计入成片。窗口内 Ctrl+Enter 或托盘「停止录制」可正常结束。Esc 或「取消」丢弃当前段，包括尚未另存的编码结果。
- 停止后在回放窗口选择导出格式、帧率和分辨率。可保留原始尺寸或限制长边。提高导出帧率会重复已有帧，动图不保留声音。可从托盘的「打开本地录屏」继续处理已有文件。
- Debian 13 使用系统 GStreamer 的 app、video 库及 [PipeWire 插件](https://packages.debian.org/trixie/gstreamer1.0-pipewire)，通过独立 [FFmpeg 命令](https://packages.debian.org/trixie/ffmpeg)编码。音频通过 PulseAudio 接口采集。暂停后恢复时会重新查找原设备。设备不可用时可保留已录片段。
- 回放可以预览并导出 MP4、GIF、APNG 和动态 WebP。回放的静音、增益和手动按键字幕不会改动系统音量，也不会记录全局键盘输入。

### 贴图和文字识别

在标注界面按 Ctrl+T 贴出选区，新贴图会留在前面。直接按 F2 命名，回车保存，Esc 取消。清空名称再保存即可隐藏标题。

复制图片、文字、颜色值或文件后，在主窗口点「剪贴板贴图」。单个图片文件按图像处理，多个文件或目录以清单显示。文件贴图引用原文件，删除或移动原件后可能无法打开。颜色支持 #RGB、#RRGGBB 和 rgb(10, 131, 120)。

| 操作 | 用法 |
| --- | --- |
| 直接选字 | 按 I 启动本地识别，拖选后按 Ctrl+C。双击选一行，Ctrl+A 全选。再次按 I 退出。导入对应的 PixPin 文本设置后也可用 E。纯文字贴图自带选字功能 |
| 移动和缩放 | 拖动图片，选字时可按 Alt 拖动。滚轮每格缩放 10 个百分点，Alt 精调 1 个百分点，Ctrl 调整不透明度。使用导入的操作习惯时，中键在鼠标位置还原，再点恢复先前缩放 |
| 标注和命名 | 静态贴图按空格进入标注，再按空格或 Enter 应用。H 临时隐藏标注，复制、保存仍保留打码。Y 切换阴影，F2 命名 |
| 多张贴图 | Ctrl 点选多张，Shift+A 全选可见项。Tab 切换，B 隐藏所选，V 隐藏其他或恢复。托盘也可切换显示状态 |
| 贴图分组 | 在贴图上按 G 把选中项移入新分组。主窗口或托盘的分组管理器可移入已有组。切换后短暂显示组名 |
| 锁定分组 | 「锁定本组」保护本组位置、缩放和关闭操作。解锁后保留原有的单张锁定状态。锁定的贴图不参与批量移动 |
| 聚焦缩略图 | 静态图按 R 切换，Shift 双击以鼠标位置为中心。右键拖选缩略区域。Shift 加滚轮上下查看，Shift 加左键拖动平移。复制、保存和标注仍使用完整图片 |
| 鼠标穿透 | 可从贴图右键菜单开启，也可在 Windows 中设置全局快捷键。绿色边框和独立控制窗提示当前状态。拖动控制窗标题栏可移动，滑块调整穿透期间的不透明度。点击「退出穿透」、关闭控制窗或最小化即可恢复。托盘和分组管理另有「退出全部穿透」 |
| 锁定和关闭 | L 锁定单张，T 切换置顶，Esc 退出选字或关闭。关闭本组全部时默认询问，确认后包含锁定项。Ctrl+D 或 Shift+Esc 销毁后无法恢复 |
| 动态贴图 | 拖入 GIF、APNG 或动态 WebP，空格暂停或播放。左右键逐帧，上下键在 0.1 到 8 倍之间调速，R 恢复原速。Ctrl+C 同时提供动图文件和当前帧，接收程序决定采用哪一种 |
| 实时窗口贴图 | Windows 上框选目标区域后按 Alt+W，只同步选区与中心所在窗口重合的部分。最小化时暂停，还原后继续。1、2 旋转，3、4 翻转，0 还原。P 固定为图片。未固定就关闭或切组后无法恢复。受保护画面和部分硬件加速内容可能无法获取 |

在「偏好设置 → 贴图记录」中，可选「新建窗口贴图时隐藏原窗口」。该选项默认关闭。开启后，程序取得第一帧再尝试把可移动的普通窗口临时移到显示区域外。右键「恢复源窗口」可提前恢复并继续同步。关闭、按 P 固定或正常退出时也会恢复，手动挪过的窗口保留新位置。全屏、最大化、系统窗口等保持原位。

在 Wayland 上首次通过快捷方式贴图时，程序会先等窗口获得焦点再读取剪贴板。如果桌面系统未主动切换焦点，点击提示窗口即可。

在「偏好设置 → 贴图记录」可控制本机保存、启动恢复和每组关闭记录条数。默认仅在已导入偏好且截图历史启用时保留退出记录。每组默认保留 24 条，导入偏好后为 100 条，关闭记录共享约 128 MiB 的内存预算。Windows 便携版在正常退出时写入 `Data/AstraShot/Pins.cbor`，文件上限 256 MiB。静态标注按最终图像保存，重新打开后不能拆回底图。截图历史和自动保存分别管理。

切换分组、批量隐藏、锁定分组或关闭贴图时退出穿透。不会自动开启穿透，恢复贴图也不会沿用穿透。Wayland 上的穿透、置顶、移动、窗口焦点和位置由合成器决定，可能无法穿透或原位恢复。先在普通窗口上验证效果，再用于需要对照的应用。

在选区内按 E 进行文字识别。默认识别简体中文和英语。程序把图像交给本机的 Tesseract 进程，使用识别出的文字和坐标排列内容，无需联网。

- 点击「对照原图」打开可调整高度的预览。校对文字后，可复制选中段落或导出为 Word 文档（.docx）。
- 点击「对照原图」可以边看截图边校对。用滚轮在指针位置放大，按住左键拖动查看细节，双击放大或还原。上下区域的分隔条可以拖动。
- 切到「表格」后双击单元格即可编辑。可在当前行下方或当前列右侧插入空白行列。右键可以删除当前行或列。选中一块区域按 Ctrl+C 复制，点击「复制表格」复制整张表。
- 表格导出为 Excel 工作簿（.xlsx）。编号、日期和以等号开头的内容都以文本保存。文字和表格分别保留校对结果，切换视图不会把一边的修改覆盖到另一边。
- 建议只框选一张表，包含完整边线。没有边框时按多行共同的空白分列。倾斜、合并单元格、跨行内容和复杂版式需人工核对。表格最多 4096 行、128 列，总计 12 万个单元格。Word 导出保留段落和制表符，不复原原文档的页面样式。

### 把公式复制到笔记

下载[兼容的独立公式组件](https://github.com/zybin7890/AstraShot/releases/download/formula-1.8.1/astrashot-formula_1.8.1_amd64.deb)，执行 `sudo apt install ./astrashot-formula_1.8.1_amd64.deb`。安装后框选一行公式或带括号的独立矩阵，在选区或贴图按 Shift+F。也可在「文字识别」窗口点「公式」。识别时滚轮放大原图，拖动检查上下标。校对后选「源码」「行内」或「独立行」，按 Ctrl+Enter 复制 LaTeX。关闭窗口会取消识别。

模型只在识别时载入。小字号、相似字母、复杂排版及低对比度图像可能产生错误。未安装组件时仍可手动输入。模型来源、校验值与构建方式见 [公式组件](formula/README.md)。

### 翻译选中的文字

在文字识别窗口校对原文，选中一段或框选多个单元格，点「翻译」或按 Ctrl+Q。未选择时使用全部文字或表格。已安装的中英模型会自动选择初始方向，其他可用模型在右上角切换。修改原文后按 Ctrl+Enter 重新翻译。点击双箭头可用刚才的译文反向翻译。关闭翻译窗口后，校对内容保持不变。

此功能需另装 [translateLocally](https://github.com/XapaJIaMnu/translateLocally) 和相应的本地语言包。测试组合为 amd64 引擎 0.0.2（8e31cff）与 astrashot-lang-en-zh 2.0-1。将两份 DEB 放在同一目录，校验后执行以下命令。

~~~bash
sudo apt install ./translateLocally-v0.0.2+8e31cff-Ubuntu-20.04.x86-64.deb ./astrashot-lang-en-zh_2.0-1_all.deb
~~~

只有打开翻译窗口才会启动翻译引擎。程序通过标准输入传入文本，不把文字放进进程命令行或提交给在线服务。另行安装的引擎和 Mozilla 翻译模型沿用各自的许可。

### 长截图和历史

从托盘进入长截图或在主窗口按 Ctrl+L，先在截图上框选正文。在普通截图里也可按 L 复用选区。截图中的首屏会作为拼接起点，开始滚动后继续接上后面的内容。工具条显示实时尺寸，可暂停、继续和完成。需要处理已有图片时，请用「从图片拼接」。

**滚动自动拼接**  Wayland 需在系统弹窗选择相同来源。如果连续采集画面尺寸发生变化，请在预览里重新确认范围。截网页选「纵向」，截宽表格或时间线选「横向」。横向向右滚动，手动添加的图片应保持同高。

- 默认自动最小化。首屏就绪后可向下或向右连续滚动，建议保留至少三分之一的重叠。移动时的目标采样间隔为 40 毫秒，静止时为 80 毫秒。仅在重叠区域能可靠对齐时拼接，暂停和结束时再核对最后一帧。选取单个应用窗口时也可取消最小化，在一旁查看末段预览。
- 重新打开最小化的窗口会暂停拼接。暂停保留共享连接，继续后仍以最后成功拼接的一屏为基准。点击「停止并预览」、托盘「停止自动拼接」或在暂停时导出，即结束共享。关闭长图窗口会断开共享并丢弃未保存内容。
- Windows 11 可勾选「鼠标在选区内时自动滚动」。将指针放在目标窗口的选区内，程序会根据已拼接的像素距离调整滚动步长。移出暂停，切换到其他前台窗口、无法匹配或画面不再前进时停止。仅适用于接受相应方向滚轮消息的应用。手动滚动始终可用。
- 匹配正文时保留首屏和末屏的固定边栏。重复帧和回滚不会重复拼接。遇到重复列表、动态内容、偏移或重叠不足时，先往回滚一些再停住。需要时可暂停、撤销，或切回手动模式。自动和手动模式分别保留各自的结果。 长截图窗口内按 A 进入自动拼接，J、K 分别剪去当前视口之前或之后的内容，L 重新开始时可取消，E 进入编辑。
- 纵向选区至少 24 × 48 像素，横向至少 48 × 24 像素。沿滚动方向最多 32,000 像素，总计最多 9,000 万像素。自动模式保留最近最多 32 次撤销，按约 48 MiB 的历史帧预算动态减少，至少保留一次。要保留原始像素，请保存为 PNG。

**手动拼接**  点击「截下一屏」后窗口隐藏 3 秒。在原应用向下或向右滚动，保留部分上屏内容，Wayland 下再次授权相同来源。若前后整屏尺寸一致，新图自动沿用首屏选区。也可从文件按顺序添加纵向同宽或横向同高的图片。程序分析末段的重叠，预览接缝后可修改重叠像素或移除末段，再复制、保存或继续标注。

默认在 Qt AppLocalDataLocation 的 history 子目录保留最近 20 张已复制、保存或贴出的结果，格式为 PNG。可逐条移除或清空。上限设为零会停止新增，已有记录可单独清空。历史操作不会删除另存的图片。截图门户自行创建的文件由桌面环境管理。

## 从 PixPin 迁移偏好

在「偏好设置」点击「导入 PixPin」，选择本地 PixPinConfig.json 或已筛选的 AstraShot.pixpin.json。也可在启动前运行 `astrashot --import-pixpin /path/to/AstraShot.pixpin.json`。命令成功时退出码为 0，已运行的实例需重启才能重新读取命令行写入的设置。窗口内导入后，新开的编辑器会读取新值。

Linux 配置保存在 Qt AppConfigLocation 下的 AstraShot.pixpin.json。Windows 便携版将同名文件保存在程序旁的 `Data` 中。再次导入前自动备份旧文件，损坏或无可用字段的 JSON 不会覆盖现有配置。个人文件不随程序发布。读取时只提取允许的配置项，不执行脚本，不导入账号、密钥、系统启动项、历史图像或剪贴板数据。

- 迁移选框宽度、取色倍率、常用标注色、几何图形和笔画粗细、圆角、填充、文字字号与底色、马赛克强度、JPEG 质量、保存同时复制，以及可对应的托盘动作。折线和直线共用线宽，马赛克笔宽用于单击打码，文字和编号按本程序的渲染方式排版。微软字体不可用时继续使用系统内的中文字体。
- 导入全选保存类型的自动保存配置后，截图操作会在图片目录的 AstraShot/AutoSave（便携版为 Data/AstraShot/AutoSave） 下额外保留 PNG。开启清理时，采用 [PixPin 文档中的预设七天](https://pixpin.cn/docs/settings/save)，仅处理此专用目录内满足本程序命名规则的早期备份。归档不等同于历史，关闭历史不会停止自动保存。部分勾选的保存类型没有明确位值映射，暂不启用。
- 手动模式若开启长图回滚自动裁剪，只有整个返回视图与已拼接内容匹配时才裁短末段。已识别的翻译快捷键可直接使用，无法确认用途的编号只保留原值。导入配置不会更改系统的全局快捷键，请通过「全局快捷键」另行设置。可迁移截图模式、录制帧率、工具栏和回放设置。第三方翻译服务、脚本和账号信息不导入。

## 离线验收

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

测试需要 Qt Test 和 offscreen 平台插件。`snapping` 用例模拟悬停、切层、单击、拖动和缩放，校验原图坐标，并记录识别和鼠标重绘耗时。测试图由程序自行绘制，设置和历史均使用独立临时目录。测试不调用桌面截图，预览输出到构建目录的 previews。滚动拼接测试用独立绘制的完整页面逐像素校验接缝和保存结果，包含固定栏、慢滚、重复内容、回滚、错位和暂停恢复。安装 Tesseract 和中英文语言包可一并验证实际 OCR。安装 ffmpeg 和 ffprobe 后，测试使用自绘的活动画面检验暂停、继续、取消、倒计时、保存重试及音视频轨数量，生成 synthetic.mp4、synthetic.gif 和 synthetic.webp。离屏测试无法验证 KDE 授权弹窗、真实桌面、窗口管理器和托盘行为。

使用安装好两组离线模型和引擎的独立测试桌面时，可运行 `ASTRASHOT_TRANSLATION_TEST=1 ctest --test-dir build -R recognition --output-on-failure` 检查双向翻译、取消、复制和编辑。录音自动测试使用程序合成的信号，无需麦克风。

## 来源和许可

AstraShot 根据 [Snow Shot 的公开产品说明](https://github.com/mg-chao/snow-shot)、[PixPin 截图操作](https://pixpin.cn/docs/screenshot/basics)、[长截图](https://pixpin.cn/docs/screenshot/long-screenshot)、[快捷键](https://pixpin.cn/docs/settings/built-in-shortcuts)和[贴图操作](https://pixpin.cn/docs/pin/basics)独立实现。Snow Shot 官方仓库说明其应用基于 C++ / Qt 与 Rust，许可为 GPL-3.0-or-later，提供 Windows 与 macOS 版本。这里未引入 Snow Shot 源码、图形资源或 PixPin 专有资源，亦无上游官方关系。功能范围不含联网翻译或完整 PixPin 功能集。

自有部分适用[自定义许可](LICENSE)，以 **AGPL-3.0-or-later** 为基础。**禁止商用，禁止用 Rust 改写或移植全部或部分内容。** 分发修改版须保留相同条款，分发二进制须按许可提供对应源码。通过网络提供修改版时，须向远程用户提供免费的对应源码下载。

Claude 相关限制参照 [MITNC-1.0 第 2 节](https://github.com/the-shop/mitnc/blob/main/versions/MITNC-1.0/LICENSE#L23-L79)。Anthropic、其关联方及为其利益运行的 Claude 等系统不获授权。独立用户在遵守其余条款、用途与 Anthropic 无关时可自选工具。Anthropic 不因此获得留存、训练或评测权。

Qt 和 GStreamer 使用系统动态库，Tesseract 与 FFmpeg 作为外部命令调用。第三方语言模型保留原许可。第三方内容沿用各自许可。此前版本已经授予的权利不变。
