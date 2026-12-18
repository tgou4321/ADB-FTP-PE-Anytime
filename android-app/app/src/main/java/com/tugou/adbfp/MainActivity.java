package com.tugou.adbfp;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import rikka.shizuku.Shizuku;

/**
 * 本地无 root 守护 APP 主界面 by土狗。
 *
 * 自动流程：
 * Shizuku 服务连接（无线调试启动）-> 自动请求/检测授权 -> 授权后自动设置端口并启动守护。
 * 注意：Shizuku 不允许 APP 绕过授权弹窗，首次仍需用户点一次“允许”。
 */
public class MainActivity extends Activity {
    private static final int REQ_SHIZUKU = 1001;
    private static final int REQ_NOTIFICATION = 1002;

    private EditText portEdit;
    private TextView statusView;
    private TextView logView;
    private SharedPreferences prefs;

    private boolean permissionRequested = false;
    private boolean autoStarted = false;
    private boolean waitLogged = false;

    private final Shizuku.OnRequestPermissionResultListener permissionListener =
            new Shizuku.OnRequestPermissionResultListener() {
                @Override
                public void onRequestPermissionResult(int requestCode, int grantResult) {
                    if (requestCode != REQ_SHIZUKU) return;
                    runOnUiThread(() -> {
                        refreshStatus();
                        if (grantResult == PackageManager.PERMISSION_GRANTED) {
                            appendLog("Shizuku 授权成功，自动连接端口并启动守护");
                            autoStarted = false;
                            tryAutoFlow();
                        } else {
                            permissionRequested = true;
                            appendLog("Shizuku 授权被拒绝；可点手动授权按钮重试");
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
                        waitLogged = false;
                        appendLog("Shizuku 服务已连接（无线调试已就绪）");
                        refreshStatus();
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
                        waitLogged = false;
                        appendLog("Shizuku 服务已断开；等待重新启动无线调试，连接后会自动恢复");
                        refreshStatus();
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
            prefs.edit().putInt("port", port).apply();
        }
        buildUi(port);

        Shizuku.addRequestPermissionResultListener(permissionListener);
        Shizuku.addBinderReceivedListener(binderReceivedListener);
        Shizuku.addBinderDeadListener(binderDeadListener);

        if (Build.VERSION.SDK_INT >= 33
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIFICATION);
        }

        refreshStatus();
        tryAutoFlow();
    }

    @Override
    protected void onResume() {
        super.onResume();
        tryAutoFlow();
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        if (intent == null) return;
        if (intent.hasExtra("set_port")) {
            int p = intent.getIntExtra("set_port", 5555);
            if (portEdit != null) portEdit.setText(String.valueOf(p));
            prefs.edit().putInt("port", p).apply();
        }
        if (intent.getBooleanExtra("auto_start", false)) {
            permissionRequested = false;
            autoStarted = false;
            waitLogged = false;
            appendLog("收到自动启动请求");
            tryAutoFlow();
        }
    }

    private void buildUi(int port) {
        ScrollView scroll = new ScrollView(this);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        int pad = dp(16);
        root.setPadding(pad, pad, pad, pad);
        scroll.addView(root);

        TextView title = new TextView(this);
        title.setText("ADB-FTP PE Anytime by土狗");
        title.setTextSize(22f);
        title.setGravity(Gravity.CENTER_HORIZONTAL);
        root.addView(title);

        statusView = new TextView(this);
        statusView.setTextSize(15f);
        statusView.setPadding(0, dp(12), 0, dp(8));
        root.addView(statusView);

        TextView portLabel = new TextView(this);
        portLabel.setText("网络 ADB 端口（默认 5555）：");
        root.addView(portLabel);

        portEdit = new EditText(this);
        portEdit.setInputType(InputType.TYPE_CLASS_NUMBER);
        portEdit.setText(String.valueOf(port));
        root.addView(portEdit);

        root.addView(makeButton("保存端口", v -> savePort()));
        root.addView(makeButton("手动请求 Shizuku 授权", v -> requestShizuku()));
        root.addView(makeButton("立即执行一次（开 USB 调试 + 设置端口）", v -> {
            int p = savePort();
            if (p > 0) runOnce(p);
        }));
        root.addView(makeButton("启动后台守护", v -> {
            int p = savePort();
            if (p > 0) startGuard(p);
        }));
        root.addView(makeButton("停止后台守护", v -> stopGuard()));

        logView = new TextView(this);
        logView.setTextSize(13f);
        logView.setTextColor(Color.DKGRAY);
        logView.setPadding(0, dp(12), 0, 0);
        logView.setText("自动流程说明：\n"
                + "1. 启动 Shizuku（开始无线调试后，Shizuku 服务会自动连接）。\n"
                + "2. 首次连接会弹出 Shizuku 授权框，请点“允许”（建议勾选始终允许）。\n"
                + "3. 授权后无需手动点按钮：APP 自动设置端口并启动后台守护。\n"
                + "4. 重启或 Shizuku 重新连接后会自动恢复；Shizuku 本身被系统停掉时需重新开启无线调试。\n"
                + "说明：Shizuku 不允许 APP 自己给自己授权，首次那一下“允许”必须点。\n\n");
        root.addView(logView);

        setContentView(scroll);
    }

    private Button makeButton(String text, View.OnClickListener listener) {
        Button button = new Button(this);
        button.setText(text);
        button.setAllCaps(false);
        button.setOnClickListener(listener);
        return button;
    }

    private int savePort() {
        String raw = portEdit.getText() == null ? "" : portEdit.getText().toString().trim();
        int port;
        try {
            port = Integer.parseInt(raw);
        } catch (Exception e) {
            port = -1;
        }
        if (port < 1 || port > 65535) {
            Toast.makeText(this, "端口格式错误：必须是 1-65535 的数字", Toast.LENGTH_SHORT).show();
            appendLog("端口格式错误：" + raw);
            return -1;
        }
        getSharedPreferences("adbfp", MODE_PRIVATE).edit().putInt("port", port).apply();
        appendLog("端口已保存：" + port);
        return port;
    }

    /**
     * 只要 Shizuku 服务可用：已授权就自动执行并启动守护；未授权就自动弹出授权框。
     */
    private void tryAutoFlow() {
        if (!ShizukuRunner.isBinderAlive()) {
            if (!waitLogged) {
                waitLogged = true;
                appendLog("等待 Shizuku 服务连接；开始无线调试后会自动请求授权并启动守护");
            }
            refreshStatus();
            return;
        }
        waitLogged = false;
        if (ShizukuRunner.hasPermission()) {
            if (!autoStarted) {
                autoStarted = true;
                appendLog("已获得 Shizuku 授权，自动连接端口并启动守护");
                runOnceAndStart();
            } else {
                refreshStatus();
            }
        } else {
            refreshStatus();
            if (!permissionRequested) {
                permissionRequested = true;
                appendLog("正在弹出 Shizuku 授权框，请点“允许”（建议始终允许）");
                requestShizukuInternal();
            }
        }
    }

    private void requestShizuku() {
        if (!ShizukuRunner.isBinderAlive()) {
            appendLog("Shizuku 服务未连接：请先打开并启动 Shizuku");
            Toast.makeText(this, "请先启动 Shizuku", Toast.LENGTH_SHORT).show();
            refreshStatus();
            return;
        }
        if (ShizukuRunner.hasPermission()) {
            appendLog("已获得 Shizuku 授权，无需重复请求");
            autoStarted = false;
            tryAutoFlow();
            return;
        }
        permissionRequested = true;
        requestShizukuInternal();
    }

    private void requestShizukuInternal() {
        if (!ShizukuRunner.isBinderAlive() || ShizukuRunner.hasPermission()) return;
        try {
            Shizuku.requestPermission(REQ_SHIZUKU);
        } catch (Throwable t) {
            appendLog("请求授权失败：" + t.getMessage());
        }
    }

    private void runOnce(int port) {
        if (!ShizukuRunner.hasPermission()) {
            appendLog("尚未获得 Shizuku 授权，等待授权后自动执行");
            permissionRequested = false;
            tryAutoFlow();
            return;
        }
        appendLog("正在执行：开启 USB 调试并设置网络 ADB 端口 " + port);
        new Thread(() -> {
            ShizukuRunner.Result result = ShizukuRunner.applyPort(port);
            runOnUiThread(() -> {
                appendLog("执行结果：" + (result.ok() ? "完成" : "返回 " + result.exitCode));
                if (!result.output.isEmpty()) appendLog(result.output);
                refreshStatus();
            });
        }, "k70-once").start();
    }

    private void runOnceAndStart() {
        int p = savePort();
        if (p <= 0) {
            autoStarted = false;
            return;
        }
        runOnce(p);
        startGuard(p);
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
        appendLog("后台守护已启动（每 10 秒检查一次，Shizuku 重连时立即检查）");
        refreshStatus();
    }

    private void stopGuard() {
        Intent service = new Intent(this, GuardService.class);
        service.setAction(GuardService.ACTION_STOP);
        startService(service);
        prefs.edit().putBoolean("daemon_running", false).apply();
        autoStarted = true;
        appendLog("已发送停止守护指令");
        refreshStatus();
    }

    private void refreshStatus() {
        boolean alive = ShizukuRunner.isBinderAlive();
        boolean granted = ShizukuRunner.hasPermission();
        boolean running = prefs.getBoolean("daemon_running", false);
        String text = "Shizuku 服务：" + (alive ? "已连接" : "未连接")
                + "\nShizuku 授权：" + (granted ? "已授权" : "未授权")
                + "\n守护状态：" + (running ? "已启动" : "未启动")
                + "\n上次检测：" + prefs.getString("last_status", "暂无");
        if (statusView != null) statusView.setText(text);
    }

    private void appendLog(String line) {
        if (logView == null) return;
        logView.append(line + "\n");
    }

    private int dp(int value) {
        return (int) (value * getResources().getDisplayMetrics().density + 0.5f);
    }

    @Override
    protected void onDestroy() {
        Shizuku.removeRequestPermissionResultListener(permissionListener);
        Shizuku.removeBinderReceivedListener(binderReceivedListener);
        Shizuku.removeBinderDeadListener(binderDeadListener);
        super.onDestroy();
    }
}