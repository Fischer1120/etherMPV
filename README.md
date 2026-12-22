<p align="center"><img src="src/icons/mark.svg" width="96" height="96" alt="etherMPV"></p>
<h1 align="center">etherMPV</h1>

etherMPV 是一款基于 libmpv、Qt Quick 和 C++20 的桌面播放器，支持本地视频、在线直播、弹幕和自定义画质档位。

![etherMPV 首页](docs/home.png)

**etherMPV 0.1.0** 面向 Windows x64、macOS 和 Linux。请在[发布页](https://github.com/Fischer1120/etherMPV/releases)查看当前可用的下载文件。其他平台可参阅[构建说明](#从源码构建)和[播放测试结果](docs/playback.md)。

## Windows x64 安装

运行 `etherMPV-Windows-x64-Setup.exe` 安装，或完整解压 `etherMPV-Windows-x64-Portable.zip` 后双击 `etherMPV.exe`。安装版会注册浏览器唤起协议。Windows 程序未经代码签名，请核对发布页的 `SHA256SUMS.txt`。

播放视频后按 F2，点“…”进入“渲染统计”，可查看渲染器、硬件解码和掉帧。首次测试建议先用均衡档。

Windows 版在播放时持续请求保持亮屏，暂停后停止请求。收到屏幕关闭或系统挂起通知时，播放器会按正常退出流程记录本地视频进度并停止播放。亮度降低不会触发退出。性能测试仅统计系统确认亮屏的连续区间。

## 开始播放

在 macOS 上，打开本地打包生成的 `out/etherMPV.dmg`，把播放器拖入“应用程序”，启动一次。这个构建只做了本地签名，尚未通过 Apple 公证。

把视频拖进窗口即可播放。一次拖入多段视频可以组成播放列表。播放时还可以拖入 ASS、SSA、SRT、VTT 字幕或哔哩哔哩 XML 弹幕文件。要给本地视频配上在线弹幕，打开“弹幕设置”，点“关联视频”，粘贴对应的视频链接。

播放中，鼠标静止 3 秒后会隐藏顶部工具栏和底部播放控件，移动鼠标即可恢复。暂停、拖动滑块或展开倍速菜单时控件保持可见。再次点击倍速按钮或按 Esc 可以收起菜单，当前倍速不变。

| 操作 | 快捷键 |
| --- | --- |
| 打开媒体 | ⌘O，Windows 和 Linux 用 Ctrl+O |
| 粘贴播放链接 | ⌘V，Windows 和 Linux 用 Ctrl+V |
| 暂停或继续 | 空格 |
| 后退或前进 5 秒 | ← 或 → |
| 全屏 | F |
| 显示或隐藏弹幕 | D |
| 打开专业渲染面板 | F2 |
| 收起侧栏或退出小窗、全屏 | Esc |

## 网页与直播

可以直接粘贴哔哩哔哩视频、分 P、番剧、直播或斗鱼直播链接。可用清晰度取决于站点返回结果和账号权限。哔哩哔哩直播按间隔读取最近弹幕，消息密集时可能漏掉部分内容。斗鱼使用 WebSocket。

### 哔哩哔哩

点击首页的“哔哩哔哩”，或播放时右上角的小电视图标，即可进入。按 Esc 返回播放器。

- **推荐视频**可以直接浏览，点“换一批”刷新。登录后会使用当前账号获取推荐。点击视频卡片即可加入播放列表并开始解析。
- **稍后再看**可以从顶部标签或账号管理页进入。登录后，点推荐卡片右下角的“稍后再看”，即可将视频加入当前哔哩哔哩账号的列表，成功后按钮显示“已添加”。列表支持刷新、翻页和点击播放。播放器不会自动移除看过的视频。旧会话如提示缺少添加权限，请退出账号后重新扫码。
- **账号管理**中点“生成二维码”，用哔哩哔哩 App 扫码并在手机上确认。登录后可查看头像、昵称和 UID，刷新资料或退出登录。离开扫码页会取消尚未完成的登录。
- **我的收藏**展示当前账号创建的收藏夹，支持切换收藏夹和翻页。这里仅浏览可播放的视频，不会更改站内收藏。

扫码确认后，账号管理页显示“下次打开将自动登录”。重启播放器即可使用当前账号打开视频链接，不需要先进入账号页。Windows 安装版与便携版在同一系统用户下共享登录，复制便携目录不会带走登录信息。升级前只在内存中保留登录的版本需要再扫码一次。

Windows 使用当前用户的 DPAPI 加密，macOS 使用系统钥匙串，Linux 需要可用的 Secret Service 密钥环。系统无法安全保存时，页面会提示“仅在本次运行中有效”。有效期以哔哩哔哩返回的时间为准，未指定期限时最多保留 30 天。网络暂时不可用时可稍后重试。会话到期、站点撤销登录或手动退出后需要重新扫码。

共用电脑请在“账号管理”中点“退出登录”。这会清除本机播放器保存的会话及当前窗口内的账号、稍后再看和收藏数据，不影响站内列表及浏览器或手机上的登录。

Chrome 或 Edge 用户可在扩展管理页打开开发者模式，选择“加载已解压的扩展程序”，指定 `browser/chromium`。Firefox 用户可在 `about:debugging#/runtime/this-firefox` 临时加载 `browser/firefox/manifest.json`，重启后需要重新加载。使用压缩包时先解压。然后在支持的页面点击扩展按钮，或右键点击链接，选择“用 etherMPV 打开链接”。

浏览器通过 `mpvdesktop://` 唤起播放器。Windows 安装版会注册协议，便携版需要自行注册。Linux 可在固定 AppImage 存放位置后执行 `packaging/linux/register.sh /完整路径/播放器.AppImage`。

## 调整画质

建议先用“均衡”。按 F2 可切换至“真人影视高画质”“动画高画质”或“节能”。右上角箭头可将面板移到独立窗口。调整后可按住“对比”查看差异，点“保存”写入当前档位，或点“另存为”建立自己的档位。“…”菜单提供档位导入导出、渲染统计和 `mpv.conf` 编辑。

未改动的“均衡”档在高帧率播放时会检查渲染丢帧。连续两个采样区间有渲染丢帧、解码正常时，先把去色带从两次减为一次，若仍持续丢帧再临时关闭去色带。按 F2 可查看当前处理链。切换片源、调整倍速或明显缩小窗口后会重新尝试完整画质。此调整不会写入档位，也不会改变视频清晰度、帧率或弹幕密度。

面板可调整亮度与色度缩放、缩小算法、抗振铃、去色带、抖动、色彩、HDR 色调映射、ICC 和插帧。着色器可以排序、停用或移除。“已挂载”表示已配置，实际执行取决于缩放方向、着色器条件与设备能力。高分辨率视频缩小播放时若持续掉帧，先关闭 SSimDownscaler 或切回“均衡”。

播放器优先使用 `gpu-next`，初始化失败时尝试 `gpu`。macOS 和 Linux 采用 OpenGL，Windows 采用 D3D11。Windows 使用 Microsoft WARP 软件设备时，视频走 `sw` 软件渲染，GPU 着色器和高级色调映射不可用。Intel UHD 播放 4K60 HEVC 建议使用节能档。

当前窗口为 8 位 SDR，硬件渲染路径支持 HDR 片源映射到 SDR。原生 HDR、macOS EDR 和 RTX Video HDR 尚不可用。Windows 版保留 NVIDIA 超分辨率请求，效果需在对应显卡和驱动上验证。

macOS 配置目录为 `~/Library/Preferences/MpvDesktop/MpvDesktop/`。其中的 `mpv.conf` 在重启后读取，画质档位会覆盖同名渲染选项。可在 `scripts/` 放入受信任的 mpv 脚本，脚本语言支持取决于 libmpv 构建。遇到启动异常时，可在终端执行以下命令跳过自定义配置、脚本和着色器。

```sh
"/Applications/etherMPV.app/Contents/MacOS/etherMPV" --safe
```

## 从源码构建

使用 Qt 6.8 或更高版本，安装 Qt Quick、Quick Controls、SVG、WebSockets、OpenGL 和 Test。准备 CMake 3.24 以上版本、Ninja、Meson、Git、pkg-config、Python 3、FFmpeg 6.1 以上版本、libplacebo 7.387.0 以上版本、libass 和 LuaJIT。macOS 需安装 Xcode 命令行工具。项目使用 [固定版本的 mpv](https://github.com/mpv-player/mpv/tree/55de5f1627c4a1b308fb08d420a34d09798a34ec) 提供的渲染器选择接口。

在 macOS 上把 `CMAKE_PREFIX_PATH` 指向 Qt 的 macOS 安装目录，确保 `pkg-config` 能找到依赖，然后在项目根目录执行以下命令。

```sh
export PATH="$CMAKE_PREFIX_PATH/bin:$PATH"
export PKG_CONFIG_PATH="$PWD/.work/core/lib/pkgconfig:$(brew --prefix luajit)/lib/pkgconfig:$(brew --prefix ffmpeg)/lib/pkgconfig:${PKG_CONFIG_PATH:-}"
./scripts/build-core.sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
./scripts/package-mac.sh
```

Windows x64 和 Ubuntu 24.04 可在自己的仓库中手动运行 [Desktop packages](.github/workflows/desktop.yml)。默认构建 Windows，勾选附加平台可同时构建 Linux AppImage 并测试 macOS。Windows 工作流自动准备 UCRT64 工具链，使用 PowerShell 调用 Inno Setup 和执行软件渲染测试。Linux 使用 X11 和 OpenGL，构建时自动检测 Wayland 依赖。要测试安装版和便携版，在同一分支、同一提交下手动运行 [Windows package test](.github/workflows/windows-test.yml)，填入成功构建的运行编号，保留空白的发布标签。

Linux 构建时安装 `libsecret-1-dev` 以启用登录保存。运行时需有提供 Secret Service 的服务，例如已解锁的 GNOME Keyring。

CTest 默认用模拟响应测试扫码、账号、推荐、稍后再看和收藏流程，无需登录。Windows 会在临时目录中测试 DPAPI 跨进程恢复。macOS 和 Linux 的跨进程测试使用 CI 的独立钥匙串或密钥环。设置环境变量 `ETHERMPV_TEST_BILIBILI=1` 后再运行 `ctest --test-dir build -R desktop --output-on-failure`，可额外检查真实二维码生成和轮询、公开推荐、封面加载及视频解析。联网测试不读取本机保存的哔哩哔哩会话，也不会向真实账号添加视频。

## 许可与来源

项目采用 [GPLv3](LICENSE)。弹幕布局、去重和 XML 读取改编自 [KikoPlay](https://github.com/KikoPlayProject/KikoPlay)，具体改动见 [弹幕代码说明](src/danmaku/NOTICE)。渲染面板参考 [Tigerest-Theater](https://github.com/Tigerest/Tigerest-Theater)，内置着色器来源及许可见 [着色器说明](shaders/NOTICE)。二维码使用 [Nayuki 的 QR Code generator](src/account/qrcodegen.hpp)。交互与网页播放参考 [IINA](https://github.com/iina/iina) 和 [IINA+](https://github.com/xjbeta/iina-plus)。

本版使用 igv 的 LGPLv3+ 版 SSimDownscaler。Windows 包内的 `third_party/DEPENDENCIES.json` 列出 DLL、版本和对应源码包，随包提供依赖许可材料。公开分发二进制包时请同时提供所捆绑依赖的对应源码和许可材料。

### 准备 Windows 发布草稿

1. 在目标分支运行 Desktop packages，勾选 Linux 和 macOS 测试。打包时根据实际部署的 DLL 查找许可。对于未随系统包安装的许可文本，构建脚本会下载并验证对应 MSYS2 源码包，再从中读取。
2. 在同一分支和提交运行 Windows package test，填写上一步的运行编号。留空发布标签只测试安装和播放。填写与项目版本对应的正式标签（如 `v0.1.0`）还会核对依赖清单、验证源码包签名、打包源码并生成 SHA-256 清单。
3. 在功能分支上运行只验证打包流程。在 `main` 上指定标签会创建未公开的 GitHub Release 草稿。发布前请核对附件、版本及发布说明。测试版标签（如 `v0.1.0-windows.1`）只生成测试包草稿。
