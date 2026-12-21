适用于 Windows 11 x64。窗口和进程名称为 etherMPV 和 etherMPV.exe。

- **安装版**　运行 `etherMPV-Windows-x64-Setup.exe`。安装到当前用户目录，并注册浏览器唤起协议。
- **便携版**　完整解压 `etherMPV-Windows-x64-Portable.zip`，在解压目录中双击 `etherMPV.exe`。请保留同目录下的 DLL、插件和着色器。
- **文件校验**　用 PowerShell 的 `Get-FileHash` 计算下载文件的 SHA-256，与 `SHA256SUMS.txt` 核对。

播放视频后按 **F2** 打开专业渲染面板，按 **D** 切换弹幕。建议先用均衡档测试本地播放，再试高画质档和网页链接。若发生卡顿，请记录片源分辨率、帧率、画质档位和渲染统计。

此测试版未经代码签名。当前输出为 8 位 SDR，支持 HDR 片源映射到 SDR。原生 HDR 和 RTX Video HDR 尚不可用，RTX 超分辨率效果待实机验证。
