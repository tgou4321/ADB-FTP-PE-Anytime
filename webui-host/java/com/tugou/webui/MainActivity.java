package com.tugou.webui;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.webkit.JavascriptInterface;
import android.webkit.WebChromeClient;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.ValueCallback;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;

/**
 * ADB-FTP WebUI 宿主 by土狗
 * 轻量 WebUI 宿主：扫描 /data/adb/modules 下带 webroot/index.html 的模块，
 * 用 WebView 显示模块页面，并提供 window.ksu.exec / window.ksu.toast 接口（root 执行）。
 * minSdk 21，兼容 Android 5.0+，专门照顾 Android 7.x 这类装不了新版 WebUI 宿主的旧设备。
 */
public class MainActivity extends Activity {
    private static final int BG = Color.parseColor("#0e1117");
    private static final int CARD = Color.parseColor("#161b24");
    private static final int LINE = Color.parseColor("#283142");
    private static final int TEXT = Color.parseColor("#eef2f8");
    private static final int MUTED = Color.parseColor("#8d99ae");

    private final Handler ui = new Handler(Looper.getMainLooper());
    private WebView webView;
    private ValueCallback<Uri[]> filePathCallback;
    private static final int REQ_FILE_CHOOSER = 1001;

    static class Result {
        int code;
        String out = "";
        String err = "";
    }

    static class ModuleItem {
        String name;
        String path;
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        Window w = getWindow();
        w.setStatusBarColor(BG);
        w.setNavigationBarColor(BG);
        showModuleList();
    }

    private int dp(int v) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    private static void copyStream(InputStream in, ByteArrayOutputStream out) {
        try {
            byte[] buf = new byte[4096];
            int n;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
            }
        } catch (Exception ignored) {
        }
    }

    /** 通过 Magisk / KernelSU 的 su 执行命令，返回退出码与输出 */
    static Result runSu(String cmd) {
        Result r = new Result();
        Process p = null;
        try {
            p = new ProcessBuilder("su", "-c", cmd).start();
            final InputStream in = p.getInputStream();
            final InputStream er = p.getErrorStream();
            final ByteArrayOutputStream bo = new ByteArrayOutputStream();
            final ByteArrayOutputStream be = new ByteArrayOutputStream();
            Thread t1 = new Thread(new Runnable() {
                public void run() {
                    copyStream(in, bo);
                }
            });
            Thread t2 = new Thread(new Runnable() {
                public void run() {
                    copyStream(er, be);
                }
            });
            t1.start();
            t2.start();
            t1.join();
            t2.join();
            r.code = p.waitFor();
            r.out = new String(bo.toByteArray(), "UTF-8");
            r.err = new String(be.toByteArray(), "UTF-8");
        } catch (Exception e) {
            r.code = 1;
            r.err = String.valueOf(e);
        }
        return r;
    }

    private LinearLayout newRoot() {
        LinearLayout ll = new LinearLayout(this);
        ll.setOrientation(LinearLayout.VERTICAL);
        ll.setBackgroundColor(BG);
        ll.setLayoutParams(new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        return ll;
    }

    private TextView newText(String text, int sizeSp, int color) {
        TextView tv = new TextView(this);
        tv.setText(text);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, sizeSp);
        tv.setTextColor(color);
        return tv;
    }

    private Button newBtn(String text, int bg, int fg) {
        Button b = new Button(this);
        b.setText(text);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        b.setTextColor(fg);
        b.setBackgroundColor(bg);
        b.setAllCaps(false);
        return b;
    }

    private void showModuleList() {
        webView = null;
        final LinearLayout page = newRoot();

        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.VERTICAL);
        header.setPadding(dp(20), dp(22), dp(20), dp(10));
        TextView title = newText("WebUI 宿主", 22, TEXT);
        title.setTypeface(null, Typeface.BOLD);
        header.addView(title);
        TextView sub = newText("ADB-FTP PE Anytime · by土狗 · 模块页面启动器", 12, MUTED);
        sub.setPadding(0, dp(4), 0, 0);
        header.addView(sub);
        page.addView(header);

        final ScrollView sv = new ScrollView(this);
        final LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        list.setPadding(dp(16), dp(6), dp(16), dp(20));
        sv.addView(list);
        page.addView(sv, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));
        setContentView(page);

        list.addView(newText("正在查找带 WebUI 的模块...", 13, MUTED));

        new Thread(new Runnable() {
            public void run() {
                final Result r = runSu("for d in /data/adb/modules/*; do if [ -f \"$d/webroot/index.html\" ] && [ ! -f \"$d/disable\" ]; then n=$(grep -m1 '^name=' \"$d/module.prop\" 2>/dev/null | cut -d= -f2-); [ -z \"$n\" ] && n=$(basename \"$d\"); echo \"$n|$d\"; fi; done");
                final List<ModuleItem> items = new ArrayList<ModuleItem>();
                if (r.code == 0) {
                    String[] lines = r.out.split("\\r?\\n");
                    for (String ln : lines) {
                        int p = ln.indexOf('|');
                        if (p > 0) {
                            ModuleItem it = new ModuleItem();
                            it.name = ln.substring(0, p).trim();
                            it.path = ln.substring(p + 1).trim();
                            if (it.path.length() > 0) {
                                items.add(it);
                            }
                        }
                    }
                }
                ui.post(new Runnable() {
                    public void run() {
                        if (webView != null) {
                            return; // 已经进入 WebView 页面
                        }
                        list.removeAllViews();
                        if (items.isEmpty()) {
                            TextView tip = newText(r.code != 0
                                    ? ("无法获取 Root 权限，请先在 Magisk 里允许本应用使用 root。\n\n" + r.err).trim()
                                    : "没有找到带 WebUI 的已安装模块。\n请先刷入 ADB-FTP PE Anytime Magisk 模块并重启，再重新打开本应用。", 14, MUTED);
                            tip.setLineSpacing(0, 1.4f);
                            tip.setPadding(dp(4), dp(8), dp(4), dp(14));
                            list.addView(tip);
                            Button retry = newBtn("重新检测", CARD, TEXT);
                            retry.setOnClickListener(new View.OnClickListener() {
                                public void onClick(View v) {
                                    showModuleList();
                                }
                            });
                            list.addView(retry, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(48)));
                            return;
                        }
                        if (items.size() == 1) {
                            openModule(items.get(0));
                            return;
                        }
                        list.addView(newText("选择要打开的模块 WebUI：", 13, MUTED));
                        for (int i = 0; i < items.size(); i++) {
                            final ModuleItem it = items.get(i);
                            Button b = newBtn(it.name, CARD, TEXT);
                            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(52));
                            lp.topMargin = dp(10);
                            b.setOnClickListener(new View.OnClickListener() {
                                public void onClick(View v) {
                                    openModule(it);
                                }
                            });
                            list.addView(b, lp);
                        }
                    }
                });
            }
        }).start();
    }

    private void openModule(final ModuleItem item) {
        final LinearLayout page = newRoot();

        LinearLayout bar = new LinearLayout(this);
        bar.setOrientation(LinearLayout.HORIZONTAL);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setBackgroundColor(CARD);
        bar.setPadding(dp(10), dp(6), dp(10), dp(6));
        Button back = newBtn("← 模块列表", LINE, TEXT);
        back.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        back.setPadding(dp(10), 0, dp(10), 0);
        back.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) {
                showModuleList();
            }
        });
        bar.addView(back, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, dp(36)));
        TextView t = newText(item.name, 14, TEXT);
        t.setPadding(dp(10), 0, 0, 0);
        t.setSingleLine(true);
        t.setEllipsize(TextUtils.TruncateAt.END);
        bar.addView(t, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        page.addView(bar, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        final WebView wv = new WebView(this);
        wv.setBackgroundColor(BG);
        WebSettings s = wv.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setAllowFileAccess(true);
        s.setAllowContentAccess(true);
        // 允许 file:// 页面加载同目录的 js / css / 图片，支持多文件 webroot 的模块
        s.setAllowFileAccessFromFileURLs(true);
        s.setAllowUniversalAccessFromFileURLs(true);
        s.setBuiltInZoomControls(false);
        s.setDisplayZoomControls(false);
        s.setTextZoom(100);
        final Bridge bridge = new Bridge();
        wv.addJavascriptInterface(bridge, "ksu");
        wv.addJavascriptInterface(bridge, "KernelSU");
        wv.setWebChromeClient(new WebChromeClient() {
            @Override
            public boolean onShowFileChooser(WebView view, ValueCallback<Uri[]> callback, WebChromeClient.FileChooserParams params) {
                if (filePathCallback != null) {
                    filePathCallback.onReceiveValue(null);
                    filePathCallback = null;
                }
                filePathCallback = callback;
                Intent intent = new Intent(Intent.ACTION_GET_CONTENT);
                intent.addCategory(Intent.CATEGORY_OPENABLE);
                intent.setType("image/*");
                try {
                    startActivityForResult(Intent.createChooser(intent, "选择壁纸"), REQ_FILE_CHOOSER);
                    return true;
                } catch (ActivityNotFoundException e) {
                    filePathCallback = null;
                    return false;
                }
            }
        });
        wv.setWebViewClient(new WebViewClient());
        webView = wv;
        page.addView(wv, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));
        setContentView(page);

        final String dstDir = getFilesDir().getAbsolutePath() + "/webroot";
        new Thread(new Runnable() {
            public void run() {
                // 首选：把整个 webroot 目录复制到应用私有目录后按 file:// 加载，支持 index.html + 独立 js/css/图片
                String srcDir = item.path + "/webroot";
                String copyCmd = "rm -rf '" + shq(dstDir) + "' && mkdir -p '" + shq(dstDir) + "' && cp -r '" + shq(srcDir) + "/.' '" + shq(dstDir) + "/' && chmod -R 755 '" + shq(dstDir) + "' && test -f '" + shq(dstDir) + "/index.html' && echo OK";
                final Result r = runSu(copyCmd);
                final boolean copied = r.code == 0 && r.out.contains("OK");
                Result fallback = null;
                if (!copied) {
                    // 兜底：直接读单文件 index.html 内联加载
                    fallback = runSu("cat '" + shq(srcDir) + "/index.html'");
                }
                final Result fr = fallback;
                ui.post(new Runnable() {
                    public void run() {
                        if (webView != wv) {
                            return;
                        }
                        if (copied) {
                            wv.loadUrl("file://" + dstDir + "/index.html");
                            return;
                        }
                        if (fr == null || fr.code != 0 || fr.out.length() == 0) {
                            Toast.makeText(MainActivity.this, "读取模块页面失败：" + (fr != null && fr.err.trim().length() > 0 ? fr.err.trim() : "空文件"), Toast.LENGTH_LONG).show();
                            return;
                        }
                        wv.loadDataWithBaseURL("https://webui.local/", fr.out, "text/html", "utf-8", null);
                    }
                });
            }
        }).start();
    }

    /** 单引号转义，拼进 su -c 的 sh 命令里安全使用 */
    static String shq(String s) {
        return s == null ? "" : s.replace("'", "'\\''");
    }

    private void evalJs(final String js) {
        ui.post(new Runnable() {
            public void run() {
                WebView wv = webView;
                if (wv != null) {
                    try {
                        wv.evaluateJavascript(js, null);
                    } catch (Exception ignored) {
                    }
                }
            }
        });
    }

    /** 注入给页面的 window.ksu（兼容 KernelSU WebUI 的 exec / toast 接口） */
    private class Bridge {
        @JavascriptInterface
        public void exec(final String cmd, final String cbName) {
            if (cmd == null || cbName == null) {
                return;
            }
            new Thread(new Runnable() {
                public void run() {
                    Result r = runSu(cmd);
                    String quotedCb = JSONObject.quote(cbName);
                    String js = "window[" + quotedCb + "] && window[" + quotedCb + "]("
                            + r.code + "," + JSONObject.quote(r.out) + "," + JSONObject.quote(r.err) + ");";
                    evalJs(js);
                }
            }).start();
        }

        @JavascriptInterface
        public void toast(final String msg) {
            ui.post(new Runnable() {
                public void run() {
                    Toast.makeText(MainActivity.this, String.valueOf(msg), Toast.LENGTH_SHORT).show();
                }
            });
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode == REQ_FILE_CHOOSER) {
            Uri[] results = WebChromeClient.FileChooserParams.parseResult(resultCode, data);
            if (filePathCallback != null) {
                filePathCallback.onReceiveValue(results);
                filePathCallback = null;
            }
            return;
        }
        super.onActivityResult(requestCode, resultCode, data);
    }

    @Override
    public void onBackPressed() {
        if (webView != null) {
            showModuleList();
            return;
        }
        super.onBackPressed();
    }
}