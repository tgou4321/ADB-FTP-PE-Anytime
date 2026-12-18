package com.tugou.adbfp;

import android.Manifest;
import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.net.ConnectivityManager;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.Network;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Bundle;
import android.view.ViewGroup;
import android.webkit.JavascriptInterface;
import android.webkit.WebChromeClient;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Toast;

import org.json.JSONObject;

import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.NetworkInterface;
import java.util.Enumeration;

import rikka.shizuku.Shizuku;

/**
 * 无 root 守护 APP 主界面 by土狗（v2.1.0 前端版）。
 *
 * 界面使用内置轻量 HTML 前端（assets/index.html，纯本地、无外部依赖、兼容 Android 7.1 WebView），
 * 通过 JavascriptInterface 与 Shizuku 守护逻辑交互。
 */
public class MainActivity extends Activity {
    private static final int REQ_SHIZUKU = 1001;
    private static final int REQ_NOTIFICATION = 1002;
    private static final String APP_VERSION = "2.1.0";

    private WebView webView;
    private SharedPreferences prefs;

    private boolean permissionRequested = false;
    private boolean autoStarted = false;

    private final Shizuku.OnRequestPermissionResultListener permissionListener =
            new Shizuku.OnRequestPermissionResultListener() {
                @Override
                public void onRequestPermissionResult(int requestCode, int grantResult) {
                    if (requestCode != REQ_SHIZUKU) return;
                    runOnUiThread(() -> {
                        notifyJs();
                        if (grantResult == PackageManager.PERMISSION_GRANTED) {
                            toast("Shizuku 授权成功");
                            autoStarted = false;
                            tryAutoFlow();
                        } else {
                            permissionRequested = true;
                            toast("Shizuku 授权被拒绝，可点“请求授权”重试");
                        }
                    });
                }
            };

    private final Shizuku.OnBinderReceivedListener binderReceivedListener =
            new Shizuku.OnBinderReceivedListener() {
                @Override
                public void onBinderReceived() {
                    runOnUiThread(() -> {
                        permissionRequested = false;
                        autoStarted = false;
                        notifyJs();
                        tryAutoFlow();
                    });
                }
            };

    private final Shizuku.OnBinderDeadListener binderDeadListener =
            new Shizuku.OnBinderDeadListener() {
                @Override
                public void onBinderDead() {
                    runOnUiThread(() -> {
                        permissionRequested = false;
                        autoStarted = false;
                        notifyJs();
                    });
                }
            };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prefs = getSharedPreferences("adbfp", MODE_PRIVATE);
        int port = prefs.getInt("port", 5555);
        Intent intent = getIntent();
        if (intent != null && intent.hasExtra("set_port")) {
            port = intent.getIntExtra("set_port", port);
            if (port >= 1 && port <= 65535) {
                prefs.edit().putInt("port", port).apply();
            }
        }

        webView = new WebView(this);
        webView.setBackgroundColor(Color.parseColor("#0E1117"));
        webView.setLayoutParams(new ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        WebSettings settings = webView.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(false);
        settings.setAllowFileAccess(true);
        settings.setSupportZoom(false);
        settings.setBuiltInZoomControls(false);
        settings.setDisplayZoomControls(false);
        settings.setTextZoom(100);
        webView.setWebChromeClient(new WebChromeClient());
        webView.setWebViewClient(new WebViewClient());
        webView.addJavascriptInterface(new Bridge(), "ADBApp");
        setContentView(webView);
        webView.loadUrl("file:///android_asset/index.html");

        Shizuku.addRequestPermissionResultListener(permissionListener);
        Shizuku.addBinderReceivedListener(binderReceivedListener);
        Shizuku.addBinderDeadListener(binderDeadListener);

        if (Build.VERSION.SDK_INT >= 33
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIFICATION);
        }

        tryAutoFlow();
    }

    @Override
    protected void onResume() {
        super.onResume();
        tryAutoFlow();
        notifyJs();
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        if (intent == null) return;
        if (intent.hasExtra("set_port")) {
            int p = intent.getIntExtra("set_port", 5555);
            if (p >= 1 && p <= 65535) {
                prefs.edit().putInt("port", p).apply();
            }
        }
        if (intent.getBooleanExtra("auto_start", false)) {
            permissionRequested = false;
            autoStarted = false;
            prefs.edit().putBoolean("auto_start", true).apply();
            tryAutoFlow();
        }
        notifyJs();
    }

    private int dpToPx(int value) {
        return (int) (value * getResources().getDisplayMetrics().density + 0.5f);
    }

    private void toast(final String msg) {
        runOnUiThread(() -> {
            try {
                Toast.makeText(MainActivity.this, msg, Toast.LENGTH_SHORT).show();
            } catch (Throwable ignored) {
            }
        });
    }

    private void notifyJs() {
        runOnUiThread(() -> {
            if (webView == null) return;
            try {
                webView.evaluateJavascript(
                        "if(window.__nativeEvent){window.__nativeEvent();}", null);
            } catch (Throwable ignored) {
            }
        });
    }

    private int parsePort(String raw) {
        try {
            int p = Integer.parseInt(String.valueOf(raw).trim());
            return (p >= 1 && p <= 65535) ? p : -1;
        } catch (Throwable t) {
            return -1;
        }
    }

    private String phoneIp() {
        String fallback = "";
        // 1) 当前活动网络（Wi-Fi / 热点）的链路地址，最可靠
        try {
            ConnectivityManager cm = (ConnectivityManager) getSystemService(Context.CONNECTIVITY_SERVICE);
            Network net = cm == null ? null : cm.getActiveNetwork();
            LinkProperties lp = net == null ? null : cm.getLinkProperties(net);
            if (lp != null) {
                String ifn = lp.getInterfaceName() == null ? "" : lp.getInterfaceName();
                boolean wifiLike = ifn.startsWith("wlan") || ifn.startsWith("swlan") || ifn.startsWith("ap");
                if (!ifn.startsWith("rmnet") && !ifn.startsWith("ccmni") && !ifn.startsWith("pdp")
                        && !ifn.startsWith("tun") && !ifn.startsWith("lo")) {
                    for (LinkAddress la : lp.getLinkAddresses()) {
                        InetAddress a = la.getAddress();
                        if (a instanceof Inet4Address && a.isSiteLocalAddress() && !a.isLoopbackAddress()) {
                            String host = a.getHostAddress();
                            if (wifiLike) return host;
                            if (fallback.isEmpty()) fallback = host;
                        }
                    }
                }
            }
        } catch (Throwable ignored) {
        }
        // 2) WifiManager 读取（需要 ACCESS_WIFI_STATE）
        try {
            WifiManager wm = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
            if (wm != null) {
                int ip = wm.getConnectionInfo() == null ? 0 : wm.getConnectionInfo().getIpAddress();
                if (ip != 0) {
                    String host = (ip & 0xff) + "." + ((ip >> 8) & 0xff) + "."
                            + ((ip >> 16) & 0xff) + "." + ((ip >> 24) & 0xff);
                    if (!host.startsWith("127.")) return host;
                }
            }
        } catch (Throwable ignored) {
        }
        // 3) 枚举网卡兜底
        try {
            Enumeration<NetworkInterface> nis = NetworkInterface.getNetworkInterfaces();
            while (nis != null && nis.hasMoreElements()) {
                NetworkInterface ni = nis.nextElement();
                if (ni == null || !ni.isUp() || ni.isLoopback()) continue;
                String name = ni.getName() == null ? "" : ni.getName();
                if (name.startsWith("rmnet") || name.startsWith("ccmni")
                        || name.startsWith("pdp") || name.startsWith("tun")) {
                    continue;
                }
                Enumeration<InetAddress> addrs = ni.getInetAddresses();
                while (addrs != null && addrs.hasMoreElements()) {
                    InetAddress a = addrs.nextElement();
                    if (a instanceof Inet4Address && a.isSiteLocalAddress()
                            && !a.isLoopbackAddress()) {
                        String host = a.getHostAddress();
                        if (name.startsWith("wlan") || name.startsWith("swlan")
                                || name.startsWith("ap")) {
                            return host;
                        }
                        if (fallback.isEmpty()) fallback = host;
                    }
                }
            }
        } catch (Throwable ignored) {
        }
        return fallback;
    }

    private static String valueOf(String output, String key) {
        if (output == null) return "";
        String prefix = key + "=";
        String[] lines = output.split("\\r?\\n");
        for (String line : lines) {
            if (line.startsWith(prefix)) {
                return line.substring(prefix.length()).trim();
            }
        }
        return "";
    }

    private void saveApplyResult(ShizukuRunner.Result result, int port) {
        String output = result.output;
        boolean portOpen = "1".equals(valueOf(output, "PORT_OPEN"));
        String status = portOpen
                ? ("端口 " + port + " 已监听")
                : ("端口 " + port + " 未监听"
                + (result.ok() ? "（稍后重试）" : "（返回 " + result.exitCode + "）"));
        prefs.edit()
                .putString("last_output", output)
                .putString("last_status", status)
                .putString("last_adb_enabled", valueOf(output, "ADB_ENABLED"))
                .putBoolean("last_port_open", portOpen)
                .putLong("last_time", System.currentTimeMillis())
                .apply();
    }

    private void runOnce(int port) {
        if (!ShizukuRunner.hasPermission()) {
            notifyJs();
            return;
        }
        new Thread(() -> {
            ShizukuRunner.Result result = ShizukuRunner.applyPort(port);
            saveApplyResult(result, port);
            notifyJs();
        }, "adbfp-once").start();
    }

    private void refreshNow() {
        final int p = prefs.getInt("port", 5555);
        new Thread(() -> {
            if (!ShizukuRunner.hasPermission()) {
                notifyJs();
                return;
            }
            ShizukuRunner.Result result = ShizukuRunner.applyPort(p);
            saveApplyResult(result, p);
            notifyJs();
        }, "adbfp-refresh").start();
    }

    private void startGuard(int port) {
        prefs.edit()
                .putInt("port", port)
                .putBoolean("auto_start", true)
                .putBoolean("daemon_running", true)
                .apply();
        Intent service = new Intent(this, GuardService.class);
        service.setAction(GuardService.ACTION_START);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            startForegroundService(service);
        } else {
            startService(service);
        }
        toast("后台守护已启动");
        notifyJs();
    }

    private void stopGuardAndPort() {
        final int port = prefs.getInt("port", 5555);
        prefs.edit()
                .putBoolean("auto_start", false)
                .putBoolean("daemon_running", false)
                .putBoolean("last_port_open", false)
                .apply();
        autoStarted = true;
        Intent service = new Intent(this, GuardService.class);
        service.setAction(GuardService.ACTION_STOP);
        try {
            startService(service);
        } catch (Throwable ignored) {
        }
        new Thread(() -> {
            if (ShizukuRunner.hasPermission()) {
                ShizukuRunner.Result result = ShizukuRunner.disablePort(port);
                boolean stillOpen = "1".equals(valueOf(result.output, "PORT_OPEN"));
                prefs.edit()
                        .putString("last_output", result.output)
                        .putString("last_status", stillOpen ? "端口仍在监听（部分设备限制）" : "无线 ADB 已关闭")
                        .putBoolean("last_port_open", stillOpen)
                        .putLong("last_time", System.currentTimeMillis())
                        .apply();
            }
            notifyJs();
        }, "adbfp-disable").start();
        notifyJs();
    }

    /**
     * 只要 Shizuku 服务可用：已授权就自动执行并启动守护；未授权就自动弹出授权框。
     * 如果用户手动关闭过无线 ADB（auto_start=false），打开应用不会擅自重新开启。
     */
    private void tryAutoFlow() {
        if (!ShizukuRunner.isBinderAlive()) {
            notifyJs();
            return;
        }
        if (ShizukuRunner.hasPermission()) {
            if (!autoStarted && prefs.getBoolean("auto_start", true)) {
                autoStarted = true;
                startGuard(prefs.getInt("port", 5555));
            } else {
                notifyJs();
            }
        } else {
            notifyJs();
            if (!permissionRequested) {
                permissionRequested = true;
                requestShizukuInternal();
            }
        }
    }

    private void requestShizukuInternal() {
        if (!ShizukuRunner.isBinderAlive() || ShizukuRunner.hasPermission()) return;
        try {
            Shizuku.requestPermission(REQ_SHIZUKU);
        } catch (Throwable t) {
            toast("请求授权失败：" + t.getMessage());
        }
    }

    private final class Bridge {
        @JavascriptInterface
        public String getState() {
            try {
                JSONObject j = new JSONObject();
                boolean alive = ShizukuRunner.isBinderAlive();
                boolean granted = ShizukuRunner.hasPermission();
                int port = prefs.getInt("port", 5555);
                String ip = phoneIp();
                j.put("shizukuAlive", alive);
                j.put("granted", granted);
                j.put("daemonRunning", prefs.getBoolean("daemon_running", false));
                j.put("autoStart", prefs.getBoolean("auto_start", true));
                j.put("port", port);
                j.put("portOpen", prefs.getBoolean("last_port_open", false));
                j.put("lastStatus", prefs.getString("last_status", ""));
                j.put("lastOutput", prefs.getString("last_output", ""));
                j.put("lastTime", prefs.getLong("last_time", 0L));
                j.put("phoneIp", ip);
                j.put("adbEnabled", prefs.getString("last_adb_enabled", ""));
                j.put("pcIp", prefs.getString("pc_ip", ""));
                j.put("ftpPort", prefs.getString("ftp_port", ""));
                j.put("ftpUser", prefs.getString("ftp_user", ""));
                j.put("ftpPass", prefs.getString("ftp_pass", ""));
                j.put("pcUpdated", prefs.getString("pc_updated", ""));
                j.put("sdk", Build.VERSION.SDK_INT);
                j.put("android", Build.VERSION.RELEASE == null ? "" : Build.VERSION.RELEASE);
                j.put("appVersion", APP_VERSION);
                return j.toString();
            } catch (Throwable t) {
                return "{}";
            }
        }

        @JavascriptInterface
        public void requestShizuku() {
            runOnUiThread(() -> {
                if (!ShizukuRunner.isBinderAlive()) {
                    toast("请先启动 Shizuku");
                    return;
                }
                if (ShizukuRunner.hasPermission()) {
                    autoStarted = false;
                    tryAutoFlow();
                    return;
                }
                permissionRequested = true;
                requestShizukuInternal();
            });
        }

        @JavascriptInterface
        public String savePort(String portText) {
            int p = parsePort(portText);
            if (p < 0) return "端口格式错误：必须是 1-65535 的数字";
            prefs.edit().putInt("port", p).apply();
            if (prefs.getBoolean("daemon_running", false)) {
                refreshNow();
            }
            notifyJs();
            return "端口已保存：" + p;
        }

        @JavascriptInterface
        public String startGuard(String portText) {
            int p = parsePort(portText);
            if (p < 0) return "端口格式错误：必须是 1-65535 的数字";
            runOnUiThread(() -> {
                if (!ShizukuRunner.isBinderAlive()) {
                    toast("请先启动 Shizuku");
                    return;
                }
                if (!ShizukuRunner.hasPermission()) {
                    toast("请先授予 Shizuku 权限");
                    permissionRequested = true;
                    requestShizukuInternal();
                    return;
                }
                MainActivity.this.startGuard(p);
            });
            return "正在启动无线 ADB…";
        }

        @JavascriptInterface
        public void stopGuard() {
            runOnUiThread(MainActivity.this::stopGuardAndPort);
        }

        @JavascriptInterface
        public void refreshNow() {
            MainActivity.this.refreshNow();
        }

        @JavascriptInterface
        public void openShizuku() {
            runOnUiThread(() -> {
                try {
                    Intent i = getPackageManager()
                            .getLaunchIntentForPackage("moe.shizuku.privileged.api");
                    if (i != null) {
                        i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                        startActivity(i);
                    } else {
                        toast("未检测到 Shizuku，请先安装并启动 Shizuku");
                    }
                } catch (Throwable t) {
                    toast("无法打开 Shizuku：" + t.getMessage());
                }
            });
        }

        @JavascriptInterface
        public void copyText(String text) {
            if (text == null) return;
            runOnUiThread(() -> {
                try {
                    ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                    if (cm != null) {
                        cm.setPrimaryClip(ClipData.newPlainText("ADB-FTP PE Anytime", text));
                    }
                } catch (Throwable ignored) {
                }
            });
        }

        @JavascriptInterface
        public void toast(final String msg) {
            MainActivity.this.toast(msg == null ? "" : msg);
        }
    }

    @Override
    protected void onDestroy() {
        try {
            Shizuku.removeRequestPermissionResultListener(permissionListener);
            Shizuku.removeBinderReceivedListener(binderReceivedListener);
            Shizuku.removeBinderDeadListener(binderDeadListener);
        } catch (Throwable ignored) {
        }
        if (webView != null) {
            try {
                webView.removeJavascriptInterface("ADBApp");
                webView.destroy();
            } catch (Throwable ignored) {
            }
        }
        super.onDestroy();
    }
}