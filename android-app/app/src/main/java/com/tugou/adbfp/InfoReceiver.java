package com.tugou.adbfp;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;

/**
 * 接收电脑端推送的连接信息（电脑 IP / FTP 端口 / 用户名 / 密码 / 更新时间）。
 * 由电脑端 adb shell am broadcast -n com.tugou.adbfp/.InfoReceiver 触发，
 * 数据只写入本应用私有 SharedPreferences，不会在手机存储留下明文密码。
 */
public class InfoReceiver extends BroadcastReceiver {
    public static final String ACTION = "com.tugou.adbfp.action.PC_INFO";

    @Override
    public void onReceive(Context context, Intent intent) {
        if (context == null || intent == null) return;
        if (!ACTION.equals(intent.getAction())) return;
        try {
            SharedPreferences.Editor ed = context
                    .getSharedPreferences("adbfp", Context.MODE_PRIVATE)
                    .edit();
            boolean changed = false;
            String v;
            v = intent.getStringExtra("PC_IP");
            if (v != null) { ed.putString("pc_ip", v); changed = true; }
            v = intent.getStringExtra("FTP_PORT");
            if (v != null) { ed.putString("ftp_port", v); changed = true; }
            v = intent.getStringExtra("FTP_USER");
            if (v != null) { ed.putString("ftp_user", v); changed = true; }
            v = intent.getStringExtra("FTP_PASSWORD");
            if (v != null) { ed.putString("ftp_pass", v); changed = true; }
            v = intent.getStringExtra("UPDATED");
            if (v != null) { ed.putString("pc_updated", v); changed = true; }
            if (changed) ed.apply();
        } catch (Throwable ignored) {
        }
    }
}