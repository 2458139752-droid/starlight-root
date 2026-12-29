package com.starlight.root;

import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.AssetFileDescriptor;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.concurrent.TimeUnit;

/** Starlight 原生面板的释放与执行。
 *
 * 启动流程照抄玉惠玉玻璃 Root 版（dev.yuhuiyu.glassroot.Bin），只改名适配：
 * 1) ELF 字节经 su 的 stdin 直接写入 /data/local/tmp（KernelSU 挂载命名空间
 *    下 root 可能看不到 App 私有目录，不用 cp）。
 * 2) 主页打开即后台预检 su + 释放 ELF + 部署就位（含 --selftest 自检），
 *    但不自动出面板；点「启动」只剩拉起进程一步。
 * 3) 快速路（同版本已部署）：一次 su 直接拉起 + 轮询出帧/进程存活；
 *    慢速路（首次/升级/文件丢了）：完整部署+自检，成功后记版本标记。
 * 4) 自检失败自动试 linker64 直接加载，结果整段回主页显示。
 *
 * 约定：包内 assets/starlight（arm64 ELF）→ /data/local/tmp/starlight_bin，
 * 进程 comm 即 starlight_bin（13 字符，未超 15 字符截断），
 * pidof/扫 /proc comm 都按 starlight_bin 匹配。
 */
final class Bin {
    static final String ASSET = "starlight";
    static final String COMM = "starlight_bin";
    static final String DEST = "/data/local/tmp/starlight_bin";
    static final String LOG = "/data/local/tmp/starlight.log";
    static final String STATUS = "/data/local/tmp/starlight.status";
    static final String VER = "/data/local/tmp/starlight.ver";

    private static final String[] SU_CANDIDATES = {
            "su",
            "/data/adb/ksu/bin/su",
            "/system/bin/su",
            "/system/xbin/su",
            "/data/adb/ap/bin/su",
            "/sbin/su",
            "/su/bin/su",
            "/data/adb/magisk/su",
    };

    private static String suPath;
    private static SharedPreferences prefs;
    // 常驻缓存：主页每秒轮询同步，点启动时已在跑则零 su 直接返回；
    // 面板内退出后轮询把缓存清掉，主页自动变未启动。
    private static volatile boolean daemonReady;
    private static volatile int daemonPidCached;
    // 主页预热结果：部署就位后点启动只剩拉起进程一步。
    static volatile boolean prewarmDone;
    static volatile boolean deployReady;
    static volatile String prewarmReport = "";
    private static final Object START_LOCK = new Object();
    static String lastError = "";
    static String lastReport = "";

    /** su 路径/已部署版本持久化，冷开 App 不再逐个试 su。 */
    static void init(Context c) {
        if (prefs == null) {
            prefs = c.getApplicationContext()
                    .getSharedPreferences("bin", Context.MODE_PRIVATE);
            if (suPath == null) suPath = prefs.getString("su_path", null);
        }
    }

    private static void savePref(String k, String v) {
        if (prefs != null) prefs.edit().putString(k, v).apply();
    }

    /** 当前包内原生二进制标识：versionCode:字节数，变了才重新部署。 */
    private static String deployKey(Context c) {
        long size = -1;
        try {
            AssetFileDescriptor afd = c.getAssets().openFd(ASSET);
            size = afd.getLength();
            afd.close();
        } catch (Exception ignored) {}
        int vc = 0;
        try {
            vc = c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionCode;
        } catch (Exception ignored) {}
        return vc + ":" + size;
    }

    private Bin() {}

    static final class Result {
        final int code;
        final String out;
        final String err;
        Result(int code, String out, String err) {
            this.code = code; this.out = out; this.err = err;
        }
        boolean ok() { return code == 0; }
        String detail() {
            String s = (err != null && !err.trim().isEmpty()) ? err.trim()
                    : (out == null ? "" : out.trim());
            if (s.length() > 300) s = s.substring(0, 300);
            return "退出码 " + code + (s.isEmpty() ? "" : "：" + s);
        }
        String all() {
            StringBuilder sb = new StringBuilder();
            if (out != null && !out.trim().isEmpty()) sb.append(out.trim());
            if (err != null && !err.trim().isEmpty()) {
                if (sb.length() > 0) sb.append('\n');
                sb.append("[stderr] ").append(err.trim());
            }
            return sb.toString();
        }
    }

    private static Thread drain(final InputStream in, final ByteArrayOutputStream buf) {
        Thread t = new Thread(new Runnable() {
            @Override public void run() {
                try {
                    byte[] b = new byte[4096];
                    int n;
                    while ((n = in.read(b)) > 0) buf.write(b, 0, n);
                } catch (Exception ignored) {}
            }
        });
        t.setDaemon(true);
        t.start();
        return t;
    }

    private static Result execSu(String su, String cmd, long timeoutSec) {
        return execSuStdin(su, cmd, null, timeoutSec);
    }

    /** 用指定 su 执行命令，可选把文件字节喂给 stdin（写 ELF 用），带超时。 */
    private static Result execSuStdin(String su, String cmd, final File stdinFile,
                                      long timeoutSec) {
        try {
            final Process p = Runtime.getRuntime().exec(new String[]{su, "-c", cmd});
            ByteArrayOutputStream outBuf = new ByteArrayOutputStream();
            ByteArrayOutputStream errBuf = new ByteArrayOutputStream();
            Thread t1 = drain(p.getInputStream(), outBuf);
            Thread t2 = drain(p.getErrorStream(), errBuf);
            Thread tw = null;
            if (stdinFile != null) {
                tw = new Thread(new Runnable() {
                    @Override public void run() {
                        try {
                            FileInputStream in = new FileInputStream(stdinFile);
                            OutputStream os = p.getOutputStream();
                            byte[] b = new byte[65536];
                            int n;
                            while ((n = in.read(b)) > 0) os.write(b, 0, n);
                            os.flush();
                            os.close();
                            in.close();
                        } catch (Exception ignored) {}
                    }
                });
                tw.setDaemon(true);
                tw.start();
            } else {
                try { p.getOutputStream().close(); } catch (Exception ignored) {}
            }
            boolean done = p.waitFor(timeoutSec, TimeUnit.SECONDS);
            if (!done) {
                p.destroyForcibly();
                return new Result(-2, outBuf.toString("UTF-8"),
                        "执行超时（" + timeoutSec + " 秒），su=" + su);
            }
            t1.join(500);
            t2.join(500);
            if (tw != null) tw.join(500);
            return new Result(p.exitValue(),
                    outBuf.toString("UTF-8"), errBuf.toString("UTF-8"));
        } catch (Exception e) {
            return new Result(-1, "", su + " 启动失败：" + e.getMessage());
        }
    }

    /**
     * 检测 root：逐个候选 su 执行 id，必须 uid=0。
     * 已验证过的 su 直接复用，不再每次重复执行。命令真失败时清缓存。
     */
    private static boolean suVerified;

    static synchronized String checkRoot() {
        if (suPath != null && suVerified) return suPath;
        StringBuilder sb = new StringBuilder();
        // 缓存的 su 排第一，命中就不用逐个试（预热线程里验，点击时零等待）
        java.util.List<String> order = new java.util.ArrayList<String>();
        if (suPath != null) order.add(suPath);
        for (String su : SU_CANDIDATES) if (!order.contains(su)) order.add(su);
        for (String su : order) {
            Result r = execSu(su, "id", 15);
            String out = r.out == null ? "" : r.out.trim();
            if (r.ok() && out.contains("uid=0")) {
                suPath = su;
                suVerified = true;
                savePref("su_path", su);
                lastError = "";
                return su;
            }
            if (sb.length() > 0) sb.append("；");
            sb.append(su).append("→").append(r.detail());
        }
        lastError = sb.toString();
        return null;
    }

    static Result su(String cmd) {
        String su = checkRoot();
        if (su == null) return new Result(-3, "", "未拿到 root：" + lastError);
        Result r = execSu(su, cmd, 25);
        if (!r.ok()) lastError = r.detail();
        return r;
    }

    static File extract(Context c) {
        init(c);
        File f = new File(c.getFilesDir(), COMM);
        // 同版本已释放过就不重写（预热时做，点击启动不付这笔）
        String key = deployKey(c);
        if (f.isFile() && f.length() > 0 && prefs != null
                && key.equals(prefs.getString("extracted_key", ""))
                && key.endsWith(":" + f.length())) {
            return f;
        }
        try {
            InputStream in = c.getAssets().open(ASSET);
            FileOutputStream out = new FileOutputStream(f);
            byte[] buf = new byte[65536];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            out.close();
            in.close();
            savePref("extracted_key", deployKey(c));
            return f;
        } catch (Exception e) {
            lastError = "释放原生二进制失败（assets/" + ASSET + "）：" + e.getMessage();
            return null;
        }
    }

    // pidof 先行（快），拿不到再扫 /proc comm 兜底；comm=starlight_bin
    private static final String PID_SCRIPT =
            "p=$(pidof " + COMM + " 2>/dev/null); "
            + "if [ -n \"$p\" ]; then echo $p; else "
            + "for d in /proc/[0-9]*; do c=$(cat $d/comm 2>/dev/null); "
            + "if [ \"$c\" = " + COMM + " ]; then echo ${d#/proc/}; fi; done; fi";

    private static final String KILL_SCRIPT =
            "p=$(pidof " + COMM + " 2>/dev/null); "
            + "if [ -n \"$p\" ]; then kill -9 $p 2>/dev/null; echo killed_old=$p; else "
            + "for d in /proc/[0-9]*; do cc=$(cat $d/comm 2>/dev/null); "
            + "if [ \"$cc\" = " + COMM + " ]; then kill -9 ${d#/proc/}; "
            + "echo killed_old=${d#/proc/}; fi; done; fi; ";

    /** 主页轮询一次 su 拿齐 pid+状态+日志，并同步常驻缓存（死了就清缓存）。 */
    static String info() {
        Result r = su("echo daemon_pid=$( " + PID_SCRIPT + " ); "
                + "echo ==status==; cat " + STATUS + " 2>/dev/null; "
                + "echo ==log==; tail -n 6 " + LOG + " 2>/dev/null");
        String out = (r.out == null) ? "" : r.out;
        int pid = parseDaemonPid(out);
        daemonReady = pid > 0;
        daemonPidCached = pid > 0 ? pid : 0;
        return out;
    }

    static int parseDaemonPid(String text) {
        return parseIntAfter(text, "daemon_pid=");
    }

    static int cachedPid() { return daemonPidCached; }

    /**
     * 主页打开就后台预检 su + 释放 ELF + 部署就位（在后台线程调用）。
     * 不自动出面板：部署/自检全在这时付完，点「启动」只剩拉起进程一步。
     * su 失败记进 prewarmReport，主页明确提示。
     */
    static void prewarmDeploy(Context c) {
        synchronized (START_LOCK) {
            init(c);
            String su = checkRoot();
            if (su == null) {
                deployReady = false;
                prewarmReport = "✗ 未拿到 root 授权\n" + lastError
                        + "\n请在 KernelSU 里允许 Starlight 的 root 授权后重开本页。";
                prewarmDone = true;
                return;
            }
            StringBuilder rep = new StringBuilder();
            boolean ok = deployLocked(c, su, rep);
            deployReady = ok;
            prewarmReport = rep.toString().trim();
            prewarmDone = true;
        }
    }

    static int pid() {
        Result r = su(PID_SCRIPT);
        if (!r.ok() || r.out == null) return -1;
        for (String tok : r.out.trim().split("\\s+")) {
            try {
                int v = Integer.parseInt(tok);
                if (v > 0) return v;
            } catch (Exception ignored) {}
        }
        return -1;
    }

    static boolean isRunning() { return pid() > 0; }

    /** 停止按钮：杀面板进程并清缓存；已部署文件保留，下次启动仍走快速路。 */
    static boolean killOld() {
      synchronized (START_LOCK) {
        daemonReady = false;
        daemonPidCached = 0;
        Result r = su("for d in /proc/[0-9]*; do c=$(cat $d/comm 2>/dev/null); "
                + "if [ \"$c\" = " + COMM + " ]; then kill -9 ${d#/proc/}; "
                + "echo killed ${d#/proc/}; fi; done; exit 0");
        return r.ok();
      }
    }

    static String logTail() {
        Result r = su("tail -n 10 " + LOG + " 2>/dev/null");
        String s = r.out == null ? "" : r.out.trim();
        if (s.length() > 600) s = s.substring(s.length() - 600);
        return s;
    }

    private static int parseIntAfter(String text, String key) {
        if (text == null) return -999;
        int i = text.indexOf(key);
        if (i < 0) return -999;
        i += key.length();
        int j = i;
        if (j < text.length() && text.charAt(j) == '-') j++;
        while (j < text.length() && Character.isDigit(text.charAt(j))) j++;
        try { return Integer.parseInt(text.substring(i, j)); }
        catch (Exception e) { return -999; }
    }

    // 出帧轮询：20ms 查一次状态文件，出帧立刻返回；原生若不写 frames，
    // 0.5 秒后进程还在也算拉起成功（不固定干等）。
    private static final String POLL_FRAMES =
            "i=0; while [ $i -lt 100 ]; do "
            + "if grep -q '^frames=[1-9]' " + STATUS + " 2>/dev/null; then break; fi; "
            + "if [ $i -ge 25 ]; then p=$(pidof " + COMM + " 2>/dev/null); "
            + "if [ -n \"$p\" ]; then break; fi; fi; "
            + "sleep 0.02; i=$((i+1)); done; ";

    private static String launchScript(String exe) {
        return "rm -f " + STATUS + "; "
                + "setsid " + exe + " >>" + LOG + " 2>&1 </dev/null & "
                + "dp=$!; echo -1000 > /proc/$dp/oom_score_adj 2>/dev/null; "
                + "echo launch_shell_pid=$dp; " + POLL_FRAMES
                + "echo daemon_pid=$( " + PID_SCRIPT + " ); "
                + "echo ==status==; cat " + STATUS + " 2>&1; "
                + "echo ==log==; tail -n 15 " + LOG + " 2>&1";
    }

    private static String exePath() {
        boolean linker = prefs != null && prefs.getBoolean("use_linker", false);
        return linker ? "/system/bin/linker64 " + DEST : DEST;
    }

    /**
     * 部署就位（调用方持 START_LOCK）：已在跑不打扰；同版本已部署只校验；
     * 否则完整部署（ELF 经 su stdin 写入 + chmod/chcon + 版本标记 + 自检，
     * 自检失败试 linker64）。结果追加进 rep。
     */
    private static boolean deployLocked(Context c, String su, StringBuilder rep) {
        String key = deployKey(c);
        boolean deployed = prefs != null
                && key.equals(prefs.getString("deployed_key", ""));
        if (deployed) {
            // 一次 su：已在跑直接就位 / 文件还在且版本对也算就位
            String check =
                    "p=$(pidof " + COMM + " 2>/dev/null); "
                    + "if [ -n \"$p\" ]; then echo already_running=1; "
                    + "echo daemon_pid=$p; exit 0; fi; "
                    + "ver=$(cat " + VER + " 2>/dev/null); "
                    + "if [ ! -x " + DEST + " ] || [ \"$ver\" != \"" + key + "\" ]; then "
                    + "echo need_deploy=1; exit 0; fi; echo deploy_ok=1";
            Result r = execSu(su, check, 15);
            String out = r.out == null ? "" : r.out;
            if (out.contains("already_running=1")) {
                int dpid = parseIntAfter(out, "daemon_pid=");
                if (dpid > 0) { daemonReady = true; daemonPidCached = dpid; }
                rep.append("✓ 面板已在运行 pid=").append(dpid).append('\n');
                return true;
            }
            if (out.contains("deploy_ok=1")) {
                rep.append("✓ 已部署就位（").append(DEST).append("），点启动立即拉起\n");
                return true;
            }
            rep.append("原生二进制不在/版本对不上，重新部署\n");
        }

        // ---- 慢速路：完整部署（首次/升级） ----
        File f = extract(c);
        if (f == null) {
            rep.append("✗ ").append(lastError).append('\n');
            return false;
        }
        rep.append("✓ 释放原生二进制 ").append(f.length()).append(" 字节\n");

        String prep = KILL_SCRIPT
                + "cat > " + DEST + ".tmp && mv " + DEST + ".tmp " + DEST
                + " && chmod 755 " + DEST
                + " && (chcon u:object_r:shell_data_file:s0 " + DEST + " 2>/dev/null; true)"
                + " && echo \"" + key + "\" > " + VER
                + " && rm -f " + STATUS + " " + LOG
                + " && echo ==selftest== && " + DEST + " --selftest; echo selftest_exit=$?";
        Result r1 = execSuStdin(su, prep, f, 30);
        rep.append(r1.all()).append('\n');
        int selftest = parseIntAfter(r1.out, "selftest_exit=");
        if (selftest != 0) {
            Result r2 = execSu(su, "echo ==linker64-selftest==; "
                    + "/system/bin/linker64 " + DEST + " --selftest; "
                    + "echo linker_selftest_exit=$?", 20);
            rep.append(r2.all()).append('\n');
            if (parseIntAfter(r2.out, "linker_selftest_exit=") == 0) {
                if (prefs != null) prefs.edit().putBoolean("use_linker", true).apply();
                rep.append("→ 直接执行被拦，改用 linker64 加载\n");
            } else {
                rep.append("✗ 原生二进制无法执行（自检两条路都失败，看上面退出码/stderr）\n");
                lastError = "原生二进制无法执行";
                return false;
            }
        } else {
            if (prefs != null) prefs.edit().putBoolean("use_linker", false).apply();
            rep.append("✓ 自检通过\n");
        }
        savePref("deployed_key", key);
        daemonReady = false;
        daemonPidCached = 0;
        rep.append("✓ 已部署就位（").append(DEST).append("），点启动立即拉起\n");
        return true;
    }

    /**
     * 启动面板，返回 true=进程已拉起（出帧或存活）。
     * 预热部署就位时只剩一次 su 拉起进程；预热没做完/失败则先补部署。
     */
    static boolean start(Context c) {
        synchronized (START_LOCK) { return startLocked(c); }
    }

    private static boolean startLocked(Context c) {
        long t0 = System.currentTimeMillis();
        init(c);
        if (daemonReady && daemonPidCached > 0) {
            long ms = System.currentTimeMillis() - t0;
            lastReport = "✓ 面板已在运行 pid=" + daemonPidCached
                    + "，音量键显隐，面板右上角退出\n启动耗时 " + ms
                    + "ms（常驻缓存，零 su、零初始化）";
            lastError = "";
            return true;
        }
        StringBuilder rep = new StringBuilder();
        String su = checkRoot();
        if (su == null) {
            lastReport = "✗ root 检测失败\n" + lastError
                    + "\n请在 KernelSU 里允许 Starlight 的 root 授权。";
            return false;
        }
        if (!deployReady) {
            // 预热没就位（su 刚授权/部署失败重试）：先补部署再拉起
            if (!deployLocked(c, su, rep)) {
                lastReport = rep.toString().trim();
                return false;
            }
            deployReady = true;
            prewarmDone = true;
            if (daemonReady && daemonPidCached > 0) {
                lastReport = rep + "✓ 面板已在运行 pid=" + daemonPidCached;
                lastError = "";
                return true;
            }
        }

        // 快速路：一次 su 拉起 + 轮询，不传 ELF、不自检、不固定等待
        Result r = execSu(su, launchScript(exePath()), 15);
        String out = r.out == null ? "" : r.out;
        int dpid = parseIntAfter(out, "daemon_pid=");
        long frames = parseIntAfter(out, "frames=");
        long ms = System.currentTimeMillis() - t0;
        if (dpid > 0) {
            daemonReady = true; daemonPidCached = dpid;
            rep.append(r.all()).append('\n');
            rep.append("✓ 已启动 pid=").append(dpid);
            if (frames > 0) rep.append(" frames=").append(frames);
            rep.append("，音量键显隐，陀螺仪开关在面板内，面板右上角退出\n启动耗时 ")
               .append(ms).append("ms");
            lastReport = rep.toString();
            lastError = "";
            return true;
        }
        // 拉起失败：文件可能被清，标记未部署，下次点启动走完整部署
        deployReady = false;
        rep.append(r.all()).append('\n');
        lastReport = rep + "✗ 面板启动后退出，看上面 log 最后几行（"
                + LOG + "）";
        lastError = "面板启动后退出";
        return false;
    }
}
