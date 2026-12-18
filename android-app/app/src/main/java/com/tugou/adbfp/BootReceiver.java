package com.tugou.adbfp;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.os.Build;

/**
 * 开机后如果之前开启过守护，则尝试拉起前台服务；
 * 服务会等待 Shizuku 服务连接（无线调试启动）后自动恢复端口守护。
 */
public class BootReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context context, Intent intent) {
        if (intent == null || !Intent.ACTION_BOOT_COMPLETED.equals(intent.getAction())) return;
        boolean autoStart = context.getSharedPreferences("adbfp", Context.MODE_PRIVATE)
                .getBoolean("auto_start", true);
        if (!autoStart) return;
        try {
            Intent service = new Intent(context, GuardService.class);
            service.setAction(GuardService.ACTION_START);
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                context.startForegroundService(service);
            } else {
                context.startService(service);
            }
        } catch (Throwable ignored) {
        }
    }
}