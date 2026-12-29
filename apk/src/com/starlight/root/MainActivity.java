package com.starlight.root;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.Outline;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewOutlineProvider;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.ScrollView;
import android.widget.Toast;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Starlight Root 版主页：液态玻璃弹窗卡片。
 * 卡片/玻璃按钮实现照抄玉惠玉玻璃 Root 版主页（GradientDrawable 渐变+描边），
 * 只改文案和状态逻辑。面板是原生进程（Surface 直接画），这里只负责启动/停止。
 * 主页打开即后台预检 su + 部署就位（不出面板），点启动立马拉起；
 * 状态每秒轮询同步，面板内退出后主页自动变未启动。
 * 首次启动在 KernelSU 里给本 App 授权 root 即可，不需要悬浮窗/无障碍权限。
 */
public class MainActivity extends Activity {
    private TextView status;
    private TextView detail;
    // 代次计数：启动/停止的结果不被轮询线程覆盖回「未启动」
    private final AtomicInteger gen = new AtomicInteger(0);
    private final Handler handler = new Handler(Looper.getMainLooper());
    private volatile boolean polling;
    private volatile boolean pollBusy;
    private volatile boolean actionBusy;

    private int dp(float v) {
        return Math.round(TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics()));
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        hideSystemBars();
        getWindow().setBackgroundDrawableResource(android.R.color.black);

        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(Color.parseColor("#060607"));

        ImageView bg = new ImageView(this);
        bg.setImageResource(R.drawable.bg_starry);
        bg.setScaleType(ImageView.ScaleType.CENTER_CROP);
        root.addView(bg, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setGravity(Gravity.CENTER_HORIZONTAL);
        card.setPadding(dp(26), dp(28), dp(26), dp(24));
        GradientDrawable cardBg = new GradientDrawable(
                GradientDrawable.Orientation.TL_BR,
                new int[]{Color.argb(150, 42, 44, 58), Color.argb(120, 18, 19, 28)});
        cardBg.setCornerRadius(dp(32));
        cardBg.setStroke(Math.max(1, dp(1)), Color.argb(90, 255, 255, 255));
        card.setBackground(cardBg);

        ImageView avatar = new ImageView(this);
        avatar.setImageResource(R.mipmap.ic_launcher);
        avatar.setScaleType(ImageView.ScaleType.FIT_CENTER);
        avatar.setClipToOutline(true);
        avatar.setOutlineProvider(new ViewOutlineProvider() {
            @Override public void getOutline(View view, Outline outline) {
                outline.setRoundRect(0, 0, view.getWidth(), view.getHeight(), dp(24));
            }
        });
        LinearLayout.LayoutParams avLp = new LinearLayout.LayoutParams(dp(92), dp(92));
        avLp.bottomMargin = dp(14);
        card.addView(avatar, avLp);

        TextView title = new TextView(this);
        title.setText("Starlight");
        title.setTextColor(Color.parseColor("#FFF6E8"));
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 30);
        title.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        title.setGravity(Gravity.CENTER);
        title.setLetterSpacing(0.08f);
        card.addView(title);

        TextView sub = new TextView(this);
        sub.setText("液态玻璃悬浮窗 · Root 版");
        sub.setTextColor(Color.parseColor("#B9B3CC"));
        sub.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        sub.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        sub.setGravity(Gravity.CENTER);
        sub.setPadding(0, dp(6), 0, dp(18));
        card.addView(sub);

        TextView notice = new TextView(this);
        notice.setText("打开本页自动预检 root 并部署就位，点「启动」立即出面板。\n音量键显隐面板；陀螺仪与录制开关在面板内；面板右上角退出。\n录制视频保存在 Download 文件夹。");
        notice.setTextColor(Color.parseColor("#E8E2F2"));
        notice.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        notice.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        notice.setLineSpacing(dp(4), 1f);
        notice.setGravity(Gravity.CENTER);
        notice.setPadding(0, 0, 0, dp(18));
        card.addView(notice);

        status = new TextView(this);
        status.setText("正在检测 root 并部署…");
        status.setTextColor(Color.parseColor("#9A93B4"));
        status.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        status.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        status.setGravity(Gravity.CENTER);
        status.setPadding(0, 0, 0, dp(6));
        card.addView(status);

        detail = new TextView(this);
        detail.setText("");
        detail.setTextColor(Color.parseColor("#9A93B4"));
        detail.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        detail.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        detail.setGravity(Gravity.START);
        detail.setTextIsSelectable(true);
        detail.setPadding(0, 0, 0, dp(14));
        card.addView(detail);

        card.addView(makeButton("启动 Starlight", true, new View.OnClickListener() {
            @Override public void onClick(View v) { startFloat(); }
        }));
        View spacer = new View(this);
        spacer.setLayoutParams(new LinearLayout.LayoutParams(1, dp(10)));
        card.addView(spacer);
        card.addView(makeButton("停止", false, new View.OnClickListener() {
            @Override public void onClick(View v) { closeFloat(); }
        }));

        TextView hint = new TextView(this);
        hint.setText("首次启动请在 KernelSU 里允许本 App 的 root 授权。\n不需要悬浮窗和无障碍权限。");
        hint.setTextColor(Color.parseColor("#7E7799"));
        hint.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        hint.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        hint.setGravity(Gravity.CENTER);
        hint.setPadding(0, dp(16), 0, 0);
        card.addView(hint);

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.addView(card, new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT,
                ScrollView.LayoutParams.WRAP_CONTENT));
        FrameLayout.LayoutParams cardLp = new FrameLayout.LayoutParams(
                Math.min(dp(380), getResources().getDisplayMetrics().widthPixels - dp(32)),
                FrameLayout.LayoutParams.MATCH_PARENT);
        cardLp.gravity = Gravity.CENTER;
        cardLp.topMargin = dp(16);
        cardLp.bottomMargin = dp(16);
        root.addView(scroll, cardLp);
        setContentView(root);

        prewarm();
    }

    // 原版玻璃按钮（玉惠玉玻璃 Root 版 makeButton 照抄，只换文案）
    private View makeButton(String text, boolean primary, View.OnClickListener click) {
        TextView b = new TextView(this);
        b.setText(text);
        b.setGravity(Gravity.CENTER);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        b.setTypeface(Typeface.DEFAULT_BOLD);
        b.setTextColor(primary ? Color.parseColor("#1A1408") : Color.parseColor("#F2ECFF"));
        b.setPadding(dp(16), dp(13), dp(16), dp(13));
        GradientDrawable bg = new GradientDrawable(
                GradientDrawable.Orientation.LEFT_RIGHT,
                primary
                        ? new int[]{Color.parseColor("#F3D29B"), Color.parseColor("#D9A85C")}
                        : new int[]{Color.argb(70, 255, 255, 255), Color.argb(40, 255, 255, 255)});
        bg.setCornerRadius(dp(16));
        if (!primary) bg.setStroke(Math.max(1, dp(1)), Color.argb(70, 255, 255, 255));
        b.setBackground(bg);
        b.setOnClickListener(click);
        b.setLayoutParams(new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        return b;
    }

    /** 主页打开即后台预检 su + 释放 ELF + 部署就位，不自动出面板。 */
    private void prewarm() {
        new Thread(new Runnable() {
            @Override public void run() {
                Bin.prewarmDeploy(MainActivity.this);
                runOnUiThread(new Runnable() {
                    @Override public void run() {
                        if (actionBusy) return;
                        if (!Bin.deployReady) {
                            status.setText("未就绪（看下面详情）");
                            detail.setText(Bin.prewarmReport);
                        } else if (Bin.cachedPid() > 0) {
                            status.setText("运行中 pid=" + Bin.cachedPid()
                                    + " · 音量键显隐，面板右上角退出");
                            detail.setText(Bin.prewarmReport);
                        } else {
                            status.setText("未启动 · 已部署就位，点启动立即拉起");
                            detail.setText(Bin.prewarmReport);
                        }
                    }
                });
            }
        }).start();
    }

    /** 状态每秒轮询：面板内退出/被杀后主页自动同步为未启动。 */
    private final Runnable pollTick = new Runnable() {
        @Override public void run() {
            if (!polling) return;
            pollOnce();
            handler.postDelayed(this, 1000);
        }
    };

    private void pollOnce() {
        if (pollBusy || actionBusy || !Bin.prewarmDone) return;
        pollBusy = true;
        final int myGen = gen.get();
        new Thread(new Runnable() {
            @Override public void run() {
                final String su = Bin.checkRoot();
                final String info = su != null ? Bin.info() : "";
                final int pid = Bin.parseDaemonPid(info);
                runOnUiThread(new Runnable() {
                    @Override public void run() {
                        pollBusy = false;
                        if (myGen != gen.get() || actionBusy) return;
                        if (su == null) {
                            status.setText("未拿到 root 授权");
                            detail.setText(Bin.lastError
                                    + "\n请在 KernelSU 里允许 Starlight 的 root 授权。");
                        } else if (pid > 0) {
                            status.setText("运行中 pid=" + pid
                                    + " · 音量键显隐，面板右上角退出");
                        } else if (Bin.deployReady) {
                            status.setText("未启动 · 已部署就位，点启动立即拉起");
                        } else {
                            status.setText("未启动 · 未部署就位，点启动将先部署");
                        }
                    }
                });
            }
        }).start();
    }

    @Override
    protected void onResume() {
        super.onResume();
        polling = true;
        handler.removeCallbacks(pollTick);
        handler.post(pollTick);
    }

    @Override
    protected void onPause() {
        polling = false;
        handler.removeCallbacks(pollTick);
        super.onPause();
    }

    private void startFloat() {
        if (actionBusy) return;
        actionBusy = true;
        final int myGen = gen.incrementAndGet();
        status.setText("正在启动…");
        new Thread(new Runnable() {
            @Override public void run() {
                final boolean ok = Bin.start(MainActivity.this);
                final String report = Bin.lastReport;
                runOnUiThread(new Runnable() {
                    @Override public void run() {
                        actionBusy = false;
                        if (myGen != gen.get()) return;
                        Toast.makeText(MainActivity.this,
                                ok ? "Starlight 已启动" : "启动失败，看下面每一步结果",
                                Toast.LENGTH_SHORT).show();
                        status.setText(ok
                                ? "运行中 pid=" + Bin.cachedPid()
                                        + " · 音量键显隐，面板右上角退出"
                                : "启动失败（看下面详情）");
                        detail.setText(report);
                    }
                });
            }
        }).start();
    }

    private void closeFloat() {
        if (actionBusy) return;
        actionBusy = true;
        gen.incrementAndGet();
        status.setText("正在停止…");
        new Thread(new Runnable() {
            @Override public void run() {
                Bin.killOld();
                try { Thread.sleep(80); } catch (InterruptedException ignored) {}
                final boolean running = Bin.isRunning();
                final String info = Bin.info();
                final int pid = Bin.parseDaemonPid(info);
                runOnUiThread(new Runnable() {
                    @Override public void run() {
                        actionBusy = false;
                        Toast.makeText(MainActivity.this,
                                running ? "停止失败" : "Starlight 已停止",
                                Toast.LENGTH_SHORT).show();
                        status.setText(pid > 0
                                ? "运行中 pid=" + pid + " · 音量键显隐，面板右上角退出"
                                : "未启动 · 已部署就位，点启动立即拉起");
                        if (running) detail.setText(info.trim());
                    }
                });
            }
        }).start();
    }

    private void hideSystemBars() {
        try {
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.R) {
                android.view.WindowInsetsController ctrl = getWindow().getInsetsController();
                if (ctrl != null) {
                    ctrl.hide(android.view.WindowInsets.Type.statusBars()
                            | android.view.WindowInsets.Type.navigationBars());
                    ctrl.setSystemBarsBehavior(
                            android.view.WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                }
            } else {
                getWindow().getDecorView().setSystemUiVisibility(
                        android.view.View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                                | android.view.View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                                | android.view.View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                                | android.view.View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                                | android.view.View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                                | android.view.View.SYSTEM_UI_FLAG_FULLSCREEN);
            }
        } catch (Throwable ignored) {}
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemBars();
    }
}
