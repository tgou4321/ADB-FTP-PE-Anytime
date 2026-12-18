ADB-FTP PE Anytime
设备与电脑互通 by土狗 · MIT License

功能：
- 开机自动开启网络 ADB 5555 端口，供电脑通过 ADB-FTP PE Anytime 挂载手机存储。
- 内置轻量守护进程：每 20 秒检查一次端口/服务，掉线会自动拉起；空闲 CPU 接近 0。
- 支持 WebUI（KsuWebUI 等）：在 Magisk 模块页面打开 WebUI，可直接开启/关闭无线 ADB。
  关闭后会立即停止守护进程并关闭 5555 端口，开机也不会自动开启，不占后台资源。
- 不修改 USB 调试开关；在 Android 11 以下设备上由电脑端自动放到手机存储提示刷入。

刷入方法：
1. 打开 Magisk → 模块 → 从本地安装。
2. 选择本模块 zip：ADB-FTP PE Anytime_Magisk_by土狗.zip。
3. 重启设备。
4. 之后电脑端 ADB-FTP PE Anytime 会自动连接；要开关无线 ADB，打开模块的 WebUI 即可。

注意：
- 仅在同一局域网/家庭 Wi-Fi 下使用，不要把 5555 端口暴露到公网。
- 关闭无线 ADB 后，手机就不能通过 5555 被电脑读取，直到在 WebUI 里重新开启。
- 适用于 Android 11 以下没有原生无线调试的设备（如 Android 7.1.2 设备），也可在带 Magisk 的其他设备上使用。