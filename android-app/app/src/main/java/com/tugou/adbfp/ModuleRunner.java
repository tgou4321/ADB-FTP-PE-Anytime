package com.tugou.adbfp;

import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;

/**
 * 通过 Magisk / KernelSU 的 su 执行命令的轻量封装（双模式 APK 的“模块模式”用）。
 * 带超时控制，避免 root 授权弹窗没人点的时候把检测线程永远卡住。
 */
final class ModuleRunner {
    private ModuleRunner() {}

    static final class Result {
        final int code;
        final String out;
        final String err;

        Result(int code, String out, String err) {
            this.code = code;
            this.out = out == null ? "" : out;
            this.err = err == null ? "" : err;
        }
    }

    /** 通过 su -c 执行命令，最多等待 timeoutMs 毫秒。 */
    static Result runSu(String cmd, long timeoutMs) {
        Process p = null;
        try {
            p = new ProcessBuilder("su", "-c", cmd).start();
            final InputStream in = p.getInputStream();
            final InputStream er = p.getErrorStream();
            final ByteArrayOutputStream bo = new ByteArrayOutputStream();
            final ByteArrayOutputStream be = new ByteArrayOutputStream();
            Thread t1 = new Thread(() -> copy(in, bo), "adbfp-su-out");
            Thread t2 = new Thread(() -> copy(er, be), "adbfp-su-err");
            t1.setDaemon(true);
            t2.setDaemon(true);
            t1.start();
            t2.start();

            long deadline = System.currentTimeMillis() + Math.max(1000L, timeoutMs);
            boolean done = false;
            while (System.currentTimeMillis() < deadline) {
                try {
                    p.exitValue();
                    done = true;
                    break;
                } catch (IllegalThreadStateException e) {
                    try {
                        Thread.sleep(15);
                    } catch (InterruptedException ie) {
                        Thread.currentThread().interrupt();
                        break;
                    }
                }
            }
            if (!done) {
                try { p.destroy(); } catch (Throwable ignored) {}
                return new Result(-2, "", "执行超时");
            }
            try { t1.join(500); } catch (InterruptedException ignored) {}
            try { t2.join(500); } catch (InterruptedException ignored) {}
            int code = p.exitValue();
            String out;
            String err;
            try {
                out = bo.toString("UTF-8");
                err = be.toString("UTF-8");
            } catch (Throwable t) {
                out = bo.toString();
                err = be.toString();
            }
            return new Result(code, out, err);
        } catch (Throwable t) {
            return new Result(-1, "", String.valueOf(t));
        } finally {
            if (p != null) {
                try { p.destroy(); } catch (Throwable ignored) {}
            }
        }
    }

    private static void copy(InputStream in, ByteArrayOutputStream out) {
        try {
            byte[] buf = new byte[4096];
            int n;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
            }
        } catch (Throwable ignored) {
        } finally {
            try { in.close(); } catch (Throwable ignored) {}
        }
    }

    /** 生成可以安全拼进 evaluateJavascript 的字符串字面量。 */
    static String jsString(String s) {
        String q;
        try {
            q = JSONObject.quote(s == null ? "" : s);
        } catch (Throwable t) {
            q = "\"\"";
        }
        return q.replace("\u2028", "\\u2028").replace("\u2029", "\\u2029");
    }
}