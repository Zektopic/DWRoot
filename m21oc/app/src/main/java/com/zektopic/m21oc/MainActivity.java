package com.zektopic.m21oc;

import android.app.Activity;
import android.graphics.Typeface;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * M21 OC — simple performance/thermal-control trigger for the Samsung SM-M215F
 * (Exynos 9611, Android 11, kernel 4.14.113).
 *
 * Root comes from DirtyClone (uid 0 in u:r:shell:s0, SELinux Enforcing).
 * Framework power/thermal/doze controls work through binder. CPU governor and
 * Mali GPU max-lock sysfs writes need DWRoot DirtyFrag + KernelSU active on
 * the same boot (whose dfroot module redirects SELinux permission hooks);
 * otherwise SELinux denies them with Permission denied. MIF max is controlled
 * through the writable Exynos debug_scaling_devfreq_max request because the
 * generic devfreq max_freq file is read-only on this kernel.
 */
public class MainActivity extends Activity implements DirtyCloneRoot.Reporter {

    private final Handler mMain = new Handler(Looper.getMainLooper());
    private final ExecutorService mExec = Executors.newSingleThreadExecutor();
    private TextView mLog;
    private ScrollView mScroll;
    private Button mBtnCpu;
    private Button mBtnPerf;
    private Button mBtnRestore;
    private Button mBtnStatus;
    private volatile boolean mBusy;

    private static final String SCRIPT_CPU_MAX =
            "echo '--- framework: keep CPU awake for BOINC/CPU loads ---'; " +
            "cmd power set-fixed-performance-mode-enabled true; echo fixed_perf_rc=$?; " +
            "dumpsys deviceidle disable 2>&1 | head -2; " +
            "settings put global low_power 0; echo low_power_rc=$?; " +
            "echo '--- CPU: performance governor + stock max scaling_max_freq ---'; " +
            "for c in /sys/devices/system/cpu/cpu[0-7]; do " +
            "  hwmax=$(cat $c/cpufreq/cpuinfo_max_freq 2>/dev/null); " +
            "  echo performance > $c/cpufreq/scaling_governor 2>&1; grc=$?; " +
            "  if [ -n \"$hwmax\" ]; then echo $hwmax > $c/cpufreq/scaling_max_freq 2>&1; mrc=$?; else mrc=skip; fi; " +
            "  echo \"$c gov_rc=$grc max_rc=$mrc hwmax=$hwmax max=$(cat $c/cpufreq/scaling_max_freq 2>&1)\"; " +
            "done; " +
            "echo '--- done ---'";

    private static final String SCRIPT_COMPLETE =
            "echo '--- framework: fixed performance + thermal override ---'; " +
            "cmd power set-fixed-performance-mode-enabled true; echo fixed_perf_rc=$?; " +
            "cmd thermalservice override-status 0; echo thermal_override_rc=$?; " +
            "dumpsys deviceidle disable 2>&1 | head -2; " +
            "settings put global low_power 0; echo low_power_rc=$?; " +
            "echo '--- CPU: performance + stock max scaling_max_freq (needs DF+KernelSU boot) ---'; " +
            "for c in /sys/devices/system/cpu/cpu[0-7]; do " +
            "  hwmax=$(cat $c/cpufreq/cpuinfo_max_freq 2>/dev/null); " +
            "  echo performance > $c/cpufreq/scaling_governor 2>&1; grc=$?; " +
            "  if [ -n \"$hwmax\" ]; then echo $hwmax > $c/cpufreq/scaling_max_freq 2>&1; mrc=$?; else mrc=skip; fi; " +
            "  echo \"$c gov_rc=$grc max_rc=$mrc hwmax=$hwmax max=$(cat $c/cpufreq/scaling_max_freq 2>&1)\"; " +
            "done; " +
            "echo '--- GPU: lock max to stock 1053000 kHz ---'; " +
            "echo 1053000 > /sys/devices/platform/11500000.mali/dvfs_max_lock 2>&1; echo gpu_max_lock_rc=$?; " +
            "echo '--- MIF devfreq max 2093000 (Exynos debug PM-QoS request) ---'; " +
            "MIF=/sys/class/devfreq/17000010.devfreq_mif; " +
            "if [ -w $MIF/exynos_data/debug_scaling_devfreq_max ]; then " +
            "  echo 2093000 > $MIF/exynos_data/debug_scaling_devfreq_max 2>&1; echo mif_max_rc=$?; " +
            "else echo 2093000 > $MIF/max_freq 2>&1; echo mif_max_rc=$?; fi; " +
            "echo '--- done ---'";

    private static final String SCRIPT_RESTORE =
            "echo '--- restore framework defaults ---'; " +
            "cmd power set-fixed-performance-mode-enabled false; echo fixed_perf_rc=$?; " +
            "cmd thermalservice reset; echo thermal_reset_rc=$?; " +
            "dumpsys deviceidle enable 2>&1 | head -2; " +
            "echo '--- CPU governors -> schedutil ---'; " +
            "for c in /sys/devices/system/cpu/cpu[0-7]; do " +
            "  echo schedutil > $c/cpufreq/scaling_governor 2>&1; echo \"$c gov_rc=$?\"; done; " +
            "echo '--- GPU: clear max lock ---'; " +
            "echo 0 > /sys/devices/platform/11500000.mali/dvfs_max_lock 2>&1; echo gpu_unlock_rc=$?; " +
            "echo '--- done ---'";

    private static final String SCRIPT_STATUS =
            "echo '--- CPU ---'; " +
            "for c in /sys/devices/system/cpu/cpu[0-7]; do " +
            "  echo \"$(basename $c) gov=$(cat $c/cpufreq/scaling_governor 2>&1) cur=$(cat $c/cpufreq/scaling_cur_freq 2>&1) max=$(cat $c/cpufreq/scaling_max_freq 2>&1) hwmax=$(cat $c/cpufreq/cpuinfo_max_freq 2>&1)\"; done; " +
            "echo '--- GPU (Mali) ---'; " +
            "echo \"table: $(cat /sys/devices/platform/11500000.mali/dvfs_table 2>&1)\"; " +
            "echo \"max_lock: $(cat /sys/devices/platform/11500000.mali/dvfs_max_lock 2>&1)\"; " +
            "echo \"max_lock_status: $(cat /sys/devices/platform/11500000.mali/dvfs_max_lock_status 2>&1)\"; " +
            "echo \"governor: $(cat /sys/devices/platform/11500000.mali/dvfs_governor 2>&1 | tr '\\n' ' ')\"; " +
            "echo \"clock: $(cat /sys/devices/platform/11500000.mali/clock 2>&1)\"; " +
            "echo '--- MIF devfreq ---'; " +
            "echo \"gov=$(cat /sys/class/devfreq/17000010.devfreq_mif/governor 2>&1) cur=$(cat /sys/class/devfreq/17000010.devfreq_mif/cur_freq 2>&1) max=$(cat /sys/class/devfreq/17000010.devfreq_mif/max_freq 2>&1) min=$(cat /sys/class/devfreq/17000010.devfreq_mif/min_freq 2>&1)\"; " +
            "echo \"mif_debug_max=$(cat /sys/class/devfreq/17000010.devfreq_mif/exynos_data/debug_scaling_devfreq_max 2>&1) mif_scaling_min=$(cat /sys/class/devfreq/17000010.devfreq_mif/scaling_devfreq_min 2>&1) avail=$(cat /sys/class/devfreq/17000010.devfreq_mif/available_frequencies 2>&1)\"; " +
            "echo '--- Thermal cooling (vendor) ---'; " +
            "for d in /sys/class/thermal/cooling_device*; do " +
            "  echo \"$(basename $d) $(cat $d/type 2>&1) state=$(cat $d/cur_state 2>&1)/$(cat $d/max_state 2>&1)\"; done; " +
            "echo '--- Thermal / idle ---'; " +
            "dumpsys thermalservice 2>&1 | grep -E 'IsStatusOverride|Thermal Status|mValue=' | head -8; " +
            "echo \"deviceidle_enabled=$(dumpsys deviceidle enabled 2>&1 | tr '\\n' ' ')\"; " +
            "echo \"low_power=$(settings get global low_power 2>&1)\"; " +
            "echo '--- done ---'";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(16), dp(12), dp(16), dp(12));

        TextView title = new TextView(this);
        title.setText("M21 OC  —  SM-M215F (Exynos 9611)");
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 18);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        root.addView(title);

        TextView warn = new TextView(this);
        warn.setText("Stock-max clocks only (no voltage/above-factory OC). Requires DirtyClone root; " +
                "root and all tweaks reset on reboot. CPU/GPU sysfs writes need DWRoot DirtyFrag + KernelSU loaded on this boot; " +
                "without it SELinux Enforcing logs Permission denied. ThermalService override affects Android thermal status only — " +
                "the Exynos thermal driver still throttles at its limits, so use cooling under sustained load.");
        warn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        warn.setPadding(0, dp(6), 0, dp(8));
        root.addView(warn);

        mBtnCpu = makeButton("CPU Max OC", v -> runAction("cpumax"));
        root.addView(mBtnCpu);
        mBtnPerf = makeButton("Complete GPU+CPU", v -> runAction("complete"));
        root.addView(mBtnPerf);
        mBtnRestore = makeButton("Restore Defaults", v -> runAction("restore"));
        root.addView(mBtnRestore);
        mBtnStatus = makeButton("Show Status", v -> runAction("status"));
        root.addView(mBtnStatus);

        mScroll = new ScrollView(this);
        LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f);
        mScroll.setLayoutParams(slp);
        mLog = new TextView(this);
        mLog.setTypeface(Typeface.MONOSPACE);
        mLog.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        mLog.setTextIsSelectable(true);
        mLog.setGravity(Gravity.START);
        mScroll.addView(mLog);
        root.addView(mScroll);

        setContentView(root);

        runAction("status");
    }

    private Button makeButton(String text, View.OnClickListener l) {
        Button b = new Button(this);
        b.setText(text);
        b.setOnClickListener(l);
        return b;
    }

    private int dp(int v) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    private void setBusy(boolean busy) {
        mBusy = busy;
        mBtnCpu.setEnabled(!busy);
        mBtnPerf.setEnabled(!busy);
        mBtnRestore.setEnabled(!busy);
        mBtnStatus.setEnabled(!busy);
    }

    private void runAction(String action) {
        if (mBusy) return;
        setBusy(true);
        mLog.setText("");
        mExec.execute(() -> {
            try {
                String label = "cpumax".equals(action) ? "CPU MAX OC"
                        : "complete".equals(action) ? "COMPLETE GPU+CPU"
                        : action.toUpperCase();
                report("=== " + label + " ===");
                if (!DirtyCloneRoot.ensureRoot(getApplicationContext(), this)) {
                    report("Root not available.");
                    return;
                }
                String script = "cpumax".equals(action) ? SCRIPT_CPU_MAX
                        : "complete".equals(action) ? SCRIPT_COMPLETE
                        : "restore".equals(action) ? SCRIPT_RESTORE : SCRIPT_STATUS;
                int rc = DirtyCloneRoot.rootCommand(getApplicationContext(), script, this);
                report("exit rc=" + rc);
            } catch (Throwable t) {
                report("error: " + t);
            } finally {
                mMain.post(() -> setBusy(false));
            }
        });
    }

    @Override
    public void report(String line) {
        mMain.post(() -> {
            mLog.append(line + "\n");
            mScroll.post(() -> mScroll.fullScroll(View.FOCUS_DOWN));
        });
    }
}
