package com.tugou.adbfp;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.os.Build;
import android.os.IBinder;

import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;

import rikka.shizuku.Shizuku;

/**
 * 前台守护服务：等待 Shizuku 服务连接；连接后自动同步 USB 调试与网络 ADB 端口。
 * Shizuku 重连（例如无线调试重新开启）时会立刻触发一次检测，不用等 10 秒周期。
 */
public class GuardService extends Service {
    public static final String CHANNEL_ID = "adbfp_guard";
    public static final int NOTIFICATION_ID = 1001;
    public static final String ACTION_START = "com.tugou.adbfp.action.START";
    public static final String ACTION_STOP = "com.tugou.adbfp.action.STOP";

    private ScheduledExecutorService scheduler;
    private volatile boolean running = false;
    private volatile String lastStatus = "";
    private SharedPreferences prefs;

    private final Shizuku.OnBinderReceivedListener binderReceivedListener =
            new Shizuku.OnBinderReceivedListener() {
                @Override
                public void onBinderReceived() {
                    ScheduledExecutorService s = scheduler;
                    if (running && s != null) {
                        try {
                            s.execute(GuardService.this::tick);
                        } catch (Throwable ignored) {
                        }
                    }
                }
            };

    private final Shizuku.OnBinderDeadListener binderDeadListener =
            new Shizuku.OnBinderDeadListener() {
                @Override
                public void onBinderDead() {
                    if (prefs != null) {
                        prefs.edit().putBoolean("last_port_open", false).apply();
                    }
                    updateStatus("Shizuku 已断开：等待重新启动无线调试后自动恢复");
                }
            };

    @Override
    public void onCreate() {
        super.onCreate();
        prefs = getSharedPreferences("adbfp", MODE_PRIVATE);
        createChannel();
        try {
            Shizuku.addBinderReceivedListener(binderReceivedListener);
            Shizuku.addBinderDeadListener(binderDeadListener);
        } catch (Throwable ignored) {
        }
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && ACTION_STOP.equals(intent.getAction())) {
            stopGuard();
            stopSelf();
            return START_NOT_STICKY;
        }

        prefs.edit().putBoolean("daemon_running", true).apply();
        startForeground(NOTIFICATION_ID, buildNotification("等待 Shizuku 连接或授权…"));

        if (!running) {
            running = true;
            scheduler = Executors.newSingleThreadScheduledExecutor(r -> {
                Thread t = new Thread(r, "adbfp-guard");
                t.setDaemon(true);
                return t;
            });
            scheduler.scheduleWithFixedDelay(this::tick, 0, 10, TimeUnit.SECONDS);
        } else {
            try {
                scheduler.execute(this::tick);
            } catch (Throwable ignored) {
            }
        }
        return START_STICKY;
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

    private void tick() {
        try {
            int port = prefs.getInt("port", 5555);
            if (!ShizukuRunner.isBinderAlive()) {
                prefs.edit().putBoolean("last_port_open", false).apply();
                updateStatus("等待 Shizuku 连接：启动无线调试后自动恢复");
                return;
            }
            if (!ShizukuRunner.hasPermission()) {
                prefs.edit().putBoolean("last_port_open", false).apply();
                updateStatus("等待 Shizuku 授权：请打开 APP 允许一次（建议始终允许）");
                return;
            }
            ShizukuRunner.Result result = ShizukuRunner.applyPort(port);
            String output = result.output;
            String openText = valueOf(output, "PORT_OPEN");
            boolean portOpen = "1".equals(openText);
            String adbEnabled = valueOf(output, "ADB_ENABLED");
            String status = portOpen
                    ? ("端口 " + port + " 已监听")
                    : ("端口 " + port + " 未监听"
                    + (result.ok() ? "（稍后重试）" : "（返回 " + result.exitCode + "）"));
            prefs.edit()
                    .putString("last_output", output)
                    .putString("last_status", status)
                    .putString("last_adb_enabled", adbEnabled)
                    .putBoolean("last_port_open", portOpen)
                    .putLong("last_time", System.currentTimeMillis())
                    .apply();
            updateStatus(status);
        } catch (Throwable t) {
            updateStatus("守护异常：" + t.getMessage());
        }
    }

    private synchronized void updateStatus(String status) {
        if (status.equals(lastStatus)) return;
        lastStatus = status;
        if (prefs != null) {
            prefs.edit()
                    .putString("last_status", status)
                    .putLong("last_time", System.currentTimeMillis())
                    .apply();
        }
        NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
        if (nm != null) {
            nm.notify(NOTIFICATION_ID, buildNotification(status));
        }
    }

    private Notification buildNotification(String text) {
        Intent open = new Intent(this, MainActivity.class);
        open.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        PendingIntent pi = PendingIntent.getActivity(
                this, 0, open,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        Notification.Builder builder;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            builder = new Notification.Builder(this, CHANNEL_ID);
        } else {
            builder = new Notification.Builder(this);
        }
        return builder
                .setContentTitle("ADB-FTP PE Anytime")
                .setContentText(text)
                .setSmallIcon(android.R.drawable.ic_menu_manage)
                .setContentIntent(pi)
                .setOngoing(true)
                .build();
    }

    private void createChannel() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return;
        NotificationChannel channel = new NotificationChannel(
                CHANNEL_ID, "ADB-FTP PE Anytime 守护服务", NotificationManager.IMPORTANCE_LOW);
        channel.setDescription("保持 USB 调试和网络 ADB 端口");
        channel.setShowBadge(false);
        NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
        if (nm != null) {
            nm.createNotificationChannel(channel);
        }
    }

    private void stopGuard() {
        running = false;
        if (scheduler != null) {
            scheduler.shutdownNow();
            scheduler = null;
        }
        if (prefs != null) {
            prefs.edit()
                    .putBoolean("daemon_running", false)
                    .putBoolean("last_port_open", false)
                    .apply();
        }
        stopForeground(STOP_FOREGROUND_REMOVE);
    }

    @Override
    public void onDestroy() {
        try {
            Shizuku.removeBinderReceivedListener(binderReceivedListener);
            Shizuku.removeBinderDeadListener(binderDeadListener);
        } catch (Throwable ignored) {
        }
        stopGuard();
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}