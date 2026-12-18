package com.tugou.adbfp;

import android.content.pm.PackageManager;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.lang.reflect.Method;
import java.util.concurrent.TimeUnit;

import rikka.shizuku.Shizuku;

/**
 * 通过 Shizuku（shell UID）执行守护命令的封装，by土狗。
 */
public final class ShizukuRunner {
    private ShizukuRunner() {}

    public static boolean isBinderAlive() {
        try {
            return Shizuku.pingBinder();
        } catch (Throwable t) {
            return false;
        }
    }

    public static boolean hasPermission() {
        if (!isBinderAlive()) return false;
        try {
            return Shizuku.checkSelfPermission() == PackageManager.PERMISSION_GRANTED;
        } catch (Throwable t) {
            return false;
        }
    }

    public static final class Result {
        public final int exitCode;
        public final String output;

        public Result(int exitCode, String output) {
            this.exitCode = exitCode;
            this.output = output == null ? "" : output;
        }

        public boolean ok() {
            return exitCode == 0;
        }
    }

    public static Result run(String... command) {
        Process process = null;
        try {
            if (!isBinderAlive()) return new Result(-1, "Shizuku 服务未连接");
            if (!hasPermission()) return new Result(-1, "Shizuku 未授权");
            // Shizuku 13.1.5 将 newProcess 设为私有；反射调用其自带的远程进程实现。
            Method newProcess = Shizuku.class.getDeclaredMethod(
                    "newProcess", String[].class, String[].class, String.class);
            newProcess.setAccessible(true);
            process = (Process) newProcess.invoke(null, command, null, null);
            if (process == null) return new Result(-1, "Shizuku 创建进程失败");
            boolean finished = process.waitFor(8, TimeUnit.SECONDS);
            if (!finished) {
                process.destroy();
                return new Result(-1, "执行超时");
            }
            String out = readAll(process.getInputStream());
            String err = readAll(process.getErrorStream());
            int code = process.exitValue();
            String text = out;
            if (!err.isEmpty()) {
                text = text.isEmpty() ? err : (text + "\n" + err);
            }
            return new Result(code, text);
        } catch (Throwable t) {
            return new Result(-1, "Shizuku 执行失败: " + t.getMessage());
        } finally {
            if (process != null) {
                try {
                    process.destroy();
                } catch (Throwable ignored) {
                }
            }
        }
    }

    private static String readAll(InputStream in) throws IOException {
        StringBuilder sb = new StringBuilder();
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(in))) {
            String line;
            while ((line = reader.readLine()) != null) {
                if (sb.length() > 0) sb.append('\n');
                sb.append(line);
            }
        }
        return sb.toString();
    }

    private static String portOpenFunc(int port) {
        return "port_open(){ if command -v ss >/dev/null 2>&1; then ss -ltn 2>/dev/null | grep -q ':" + port + " '; else netstat -ltn 2>/dev/null | grep -q ':" + port + " '; fi; }; ";
    }

    /**
     * 开启 USB 调试，并尝试让 adbd 在指定端口提供网络 ADB。
     * 无 root 环境下部分设备不允许 shell 直接重启 adbd，此时电脑端可先执行
     * 「adb tcpip 端口」切换；本方法仍会持续把 adb_enabled 保持为 1。
     */
    public static Result applyPort(int port) {
        String p = String.valueOf(port);
        String script =
                "settings put global adb_enabled 1 >/dev/null 2>&1; " +
                "setprop service.adb.tcp.port " + p + " 2>/dev/null; " +
                portOpenFunc(port) +
                "if ! port_open; then " +
                "  (setprop ctl.stop adbd; sleep 1; setprop ctl.start adbd) >/dev/null 2>&1; " +
                "  sleep 1; " +
                "fi; " +
                "echo ADB_ENABLED=$(settings get global adb_enabled 2>/dev/null); " +
                "echo SERVICE_PORT=$(getprop service.adb.tcp.port 2>/dev/null); " +
                "if port_open; then echo PORT_OPEN=1; else echo PORT_OPEN=0; fi";
        return run("sh", "-c", script);
    }

    /**
     * 关闭网络 ADB 监听：清空 service.adb.tcp.port 并在端口仍监听时重启 adbd。
     */
    public static Result disablePort(int port) {
        String script =
                "setprop service.adb.tcp.port \"\" 2>/dev/null; " +
                portOpenFunc(port) +
                "if port_open; then " +
                "  (setprop ctl.stop adbd; sleep 1; setprop ctl.start adbd) >/dev/null 2>&1; " +
                "  sleep 1; " +
                "fi; " +
                "echo SERVICE_PORT=$(getprop service.adb.tcp.port 2>/dev/null); " +
                "if port_open; then echo PORT_OPEN=1; else echo PORT_OPEN=0; fi";
        return run("sh", "-c", script);
    }
}