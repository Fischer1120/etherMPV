## etherMPV 0.2.0 · Windows x64

本次发布对应 [#5](https://github.com/Fischer1120/etherMPV/issues/5) 的播放体验反馈，仅提供 Windows x64 安装版和便携版。

## 下载与安装

Windows 11 x64 用户任选一种即可。

- **安装版**　运行 `etherMPV-Windows-x64-Setup.exe`，安装到当前用户目录并注册浏览器唤起协议。
- **便携版**　完整解压 `etherMPV-Windows-x64-Portable.zip`，双击 `etherMPV.exe`。请保留同目录下的 DLL、插件和着色器。

Windows 程序未经代码签名。建议在 PowerShell 中用 `Get-FileHash .\文件名 -Algorithm SHA256` 核对 `SHA256SUMS.txt`。

## 相比 0.1.0 的变化

- 从最近记录打开本地视频，会按集数顺序列出同目录视频，并恢复上次的字幕选择和本地 XML 弹幕。网络记录单独显示。
- 字幕和音轨可以分别展开。底部控制栏为字幕留出空间，可直接选择、加载或隐藏字幕。
- 大型弹幕文件改在后台解析，减少导入时的卡顿。可以独立调节滚动速度、按条数和时间间隔合并重复弹幕，或导入导出屏蔽关键词。
- 倍速可在 0.25–4.00 倍之间以 0.01 为步长调整。进度条新增弹幕密度波形、毫秒时间和画面预览。直播或无法定位的视频不提供缩略图。
- 点击右上角的键盘图标可新增、修改和删除快捷键。按键冲突时会提示已绑定的操作。
- 按 F3 查看信号、GPU 渲染耗时、帧率、音画同步和负载。未启用或无法读取的指标显示短横线。

## 使用提示

安装版和便携版会沿用同一 Windows 用户已有的会话和播放设置。使用共用电脑时，请在“账号管理”中退出登录。

按 D 切换弹幕，按 F2 进入画质面板。可选清晰度取决于站点和账号权限。当前输出为 8 位 SDR，支持 HDR 到 SDR 的色调映射。

## 源码与许可

播放器源码见下方的 Source code。Windows 捆绑依赖的源码见全部 `etherMPV-Windows-x64-Sources-*.zip`，每份均可独立解压。运行播放器无需下载这些源码包。`DEPENDENCIES.json` 列出 DLL 与源码包的对应关系，程序目录中的 `third_party`、`LICENSE`、`QR.txt`、`KikoPlay.txt` 和 `shaders/NOTICE` 提供许可和来源信息。
