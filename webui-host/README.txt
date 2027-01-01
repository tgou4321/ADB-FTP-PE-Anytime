ADB-FTP WebUI 宿主 by土狗 v1.2（Android 5.0+ / minSdk 21）
==================================================
用途：给没有新版 WebUI 宿主（KsuWebUI / MMRL 要求 Android 8.0+）的旧设备用，
例如小米平板 Android 7.1.2；也可以在任意带 Magisk / KernelSU 的 Android 5.0+ 设备上当通用 WebUI 宿主。

v1.2 更新：
- 实现 WebChromeClient.onShowFileChooser，模块页面的 <input type="file"> 可以正常打开系统图片选择器。
- 选择结果通过 onActivityResult 回传给 WebView；不申请存储权限，走系统 SAF。

工作方式：
- 打开后扫描 /data/adb/modules/*/webroot/index.html（跳过带 disable 标记的模块），列出来给你点开；
  只有一个模块时直接打开。
- 把整个 webroot 目录复制到应用私有目录后按 file:// 加载，支持单文件页面和带独立 js / css / 图片的多文件页面；
  复制失败时退回到直接读取 index.html 内联加载。
- 注入 window.ksu（同时提供 KernelSU 别名）：
  - exec(cmd, cbName)：通过 su 执行命令，完成后回调 window[cbName](code, stdout, stderr)
  - toast(msg)：弹出 Toast

通用性说明：
- 适用于使用 ksu.exec / ksu.toast 的简单模块 WebUI（包括本项目的 ADB-FTP PE Anytime 模块）。
- 不实现 KernelSU 的全部扩展 JS API（如 moduleInfo、fullScreen、edgeToEdge、getPackagesInfo 等）。
- 首次使用需要在 Magisk / KernelSU 里允许本应用使用 root。

文件：
- ADB-FTP WebUI_by土狗_v1.2.apk  编译好的修复版 APK（约 25 KB）
- ADB-FTP WebUI_by土狗.apk  旧版 v1.1 备份（约 21 KB）
- src/  应用源码（无第三方依赖，纯 Android SDK）
  - AndroidManifest.xml    包名 com.tugou.webui，minSdk 21，targetSdk 25，versionCode 2 / 1.1
  - res/                   应用名与图标
  - java/com/tugou/webui/MainActivity.java

编译方式：aapt2 compile/link + javac(Java 8) + d8 + zipalign + apksigner
（build-tools 33.0.3，platform android-8.0.0 的 android.jar；签名密钥不随仓库提供，请自行生成）。