package dw.root;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.graphics.drawable.Drawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.LayoutInflater;
import android.view.Menu;
import android.view.MenuItem;
import android.view.View;
import android.view.ViewGroup;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public class MainActivity extends Activity implements IReporter {

    private static final String TAG = "dwroot";

    private TextView textDevice;
    private ScrollView outputScroll;
    private TextView outputView;
    private Spinner spinnerExploit;
    private Spinner spinnerSuManager;
    private Button btnRun;
    private Button btnSend;
    private EditText editCommand;
    private CheckBox checkPermissive;
    private CheckBox checkSkipKsu;

    private Context mDeCtx;
    private final Handler mMain = new Handler(Looper.getMainLooper());
    private final ExecutorService mExec = Executors.newSingleThreadExecutor();
    private int mValidSuManagerPos = 0;
    private volatile ExploitRunner.Preflight mPreflight;
    private ExploitRunner.Exploit mLastResolved;
    private boolean mBusy;

    @Override
    public void report(String msg) {
        Log.i(TAG, msg.trim());
        mMain.post(() -> {
            outputView.append(msg);
            outputScroll.post(() -> outputScroll.fullScroll(View.FOCUS_DOWN));
        });
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        mDeCtx = createDeviceProtectedStorageContext();
        setContentView(R.layout.activity_main);
        getActionBar().setSubtitle("Zektopic DWRoot");

        textDevice = findViewById(R.id.textDevice);
        outputScroll = findViewById(R.id.outputScroll);
        outputView = findViewById(R.id.outputView);
        spinnerExploit = findViewById(R.id.spinnerExploit);
        spinnerSuManager = findViewById(R.id.spinnerSuManager);
        btnRun = findViewById(R.id.btnRun);
        btnSend = findViewById(R.id.btnSend);
        editCommand = findViewById(R.id.editCommand);
        checkPermissive = findViewById(R.id.checkPermissive);
        checkSkipKsu = findViewById(R.id.checkSkipKsu);
        SharedPreferences prefs = mDeCtx.getSharedPreferences(ExploitRunner.PREFS_NAME, Context.MODE_PRIVATE);
        checkSkipKsu.setChecked(prefs.getBoolean("skip_ksu", false));
        checkSkipKsu.setOnCheckedChangeListener((btn, checked) ->
                prefs.edit().putBoolean("skip_ksu", checked).apply());

        editCommand.setText("id; getenforce; uname -r");

        ArrayAdapter<ExploitRunner.Exploit> expAdapter =
                new ArrayAdapter<>(this, android.R.layout.simple_spinner_item, ExploitRunner.Exploit.values());
        expAdapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        spinnerExploit.setAdapter(expAdapter);

        setupSuManagerSpinner();
        spinnerExploit.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            @Override public void onItemSelected(AdapterView<?> parent, View view, int pos, long id) { updateRunButton(); }
            @Override public void onNothingSelected(AdapterView<?> parent) {}
        });

        btnRun.setOnClickListener(v -> {
            if (mBusy) return;
            mBusy = true;
            btnRun.setEnabled(false);
            outputView.setText("");
            mExec.execute(this::runSelected);
        });

        btnSend.setOnClickListener(v -> {
            String cmd = editCommand.getText().toString().trim();
            if (cmd.isEmpty()) return;
            mExec.execute(() -> sendCommand(cmd));
        });

        refreshPreflight();
    }

    private void setupSuManagerSpinner() {
        PackageManager pm = getPackageManager();
        List<SuManagerEntry> entries = new ArrayList<>();
        for (ApplicationInfo ai : pm.getInstalledApplications(0)) {
            if ((ai.flags & ApplicationInfo.FLAG_SYSTEM) != 0) continue;
            File nld = new File(ai.nativeLibraryDir == null ? "" : ai.nativeLibraryDir);
            if (!new File(nld, "libksud.so").exists() && !new File(nld, "libapd.so").exists()) continue;
            entries.add(new SuManagerEntry(ai.packageName, pm.getApplicationLabel(ai), pm.getApplicationIcon(ai)));
        }
        entries.sort((a, b) -> a.label.toString().compareToIgnoreCase(b.label.toString()));
        entries.add(0, new SuManagerEntry(null, "Select a SU Manager", null));

        final SuManagerAdapter adapter = new SuManagerAdapter(this, entries);
        spinnerSuManager.setAdapter(adapter);

        SharedPreferences prefs = mDeCtx.getSharedPreferences(ExploitRunner.PREFS_NAME, Context.MODE_PRIVATE);
        String saved = prefs.getString(ExploitRunner.PREF_SU_MANAGER, null);
        boolean savedFound = false;
        for (int i = 1; i < entries.size(); i++) {
            if (entries.get(i).packageName.equals(saved)) {
                spinnerSuManager.setSelection(i);
                mValidSuManagerPos = i;
                savedFound = true;
                break;
            }
        }
        if (!savedFound && saved != null) prefs.edit().remove(ExploitRunner.PREF_SU_MANAGER).apply();

        spinnerSuManager.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            @Override
            public void onItemSelected(AdapterView<?> parent, View view, int pos, long id) {
                SuManagerEntry e = entries.get(pos);
                if (e.packageName == null) return;
                mValidSuManagerPos = pos;
                prefs.edit().putString(ExploitRunner.PREF_SU_MANAGER, e.packageName).apply();
                refreshPreflight();
            }
            @Override public void onNothingSelected(AdapterView<?> parent) {}
        });
    }

    private String selectedSuPackage() {
        Object item = spinnerSuManager.getSelectedItem();
        if (item instanceof SuManagerEntry) return ((SuManagerEntry) item).packageName;
        return null;
    }

    private void refreshPreflight() {
        final String su = selectedSuPackage();
        mExec.execute(() -> {
            ExploitRunner.Preflight p = ExploitRunner.preflight(mDeCtx, su);
            mPreflight = p;
            mMain.post(() -> {
                textDevice.setText(p.summary());
                updateRunButton();
            });
        });
    }

    private void updateRunButton() {
        ExploitRunner.Preflight p = mPreflight;
        if (p == null) { btnRun.setEnabled(false); return; }
        ExploitRunner.Exploit e = (ExploitRunner.Exploit) spinnerExploit.getSelectedItem();
        boolean ok;
        if (e == ExploitRunner.Exploit.AUTO) ok = p.autoPick() != null;
        else ok = p.of(e) != null && p.of(e).ok;
        btnRun.setEnabled(ok);
    }

    private void runSelected() {
        ExploitRunner.Preflight p = ExploitRunner.preflight(mDeCtx, selectedSuPackage());
        mPreflight = p;
        ExploitRunner.Exploit sel = (ExploitRunner.Exploit) spinnerExploit.getSelectedItem();
        mMain.post(() -> textDevice.setText(p.summary()));
        try {
            ExploitRunner.Exploit resolved = sel;
            if (sel == ExploitRunner.Exploit.AUTO) {
                resolved = p.autoPick();
                if (resolved == null) {
                    report("No exploit is applicable to this device.\n" + p.summary());
                    return;
                }
                report("Auto selected: " + resolved.label + "\n\n");
            } else {
                ExploitRunner.Status st = p.of(sel);
                if (st != null && !st.ok) {
                    report(sel.label + " is not applicable: " + st.reason + "\n");
                    return;
                }
                report(sel.label + "\n\n");
            }
            mLastResolved = resolved;
            String cmd = editCommand.getText().toString().trim();
            int rc = ExploitRunner.run(mDeCtx, resolved, this, selectedSuPackage(), cmd,
                    checkPermissive.isChecked());
            if (resolved != ExploitRunner.Exploit.DIRTYWRAP) {
                report("\n" + resolved.label + " finished rc=" + rc + "\n");
            }
        } catch (Throwable t) {
            Log.e(TAG, "exploit failed", t);
            report("\nexception: " + t + "\n");
        } finally {
            mMain.post(() -> {
                mBusy = false;
                updateRunButton();
            });
        }
    }

    private void sendCommand(String cmd) {
        if (mLastResolved == ExploitRunner.Exploit.DIRTYWRAP && ExploitRunner.isDirtyWrapRunning()) {
            if (ExploitRunner.sendDirtyWrapCommand(cmd)) report("> " + cmd + "\n");
            else report("DirtyWrap engine stdin is closed\n");
            return;
        }
        if (mLastResolved == ExploitRunner.Exploit.DIRTYCLONE) {
            try {
                int rc = ExploitRunner.runDirtyClone(mDeCtx, this, cmd, checkPermissive.isChecked(), true);
                report("\ncommand exit rc=" + rc + "\n");
            } catch (Throwable t) {
                report("command exception: " + t + "\n");
            }
            return;
        }
        if (mLastResolved == ExploitRunner.Exploit.DIRTYFRAG && ExploitRunner.isNokia194(ExploitRunner.kernelRelease())) {
            mExec.execute(() -> {
                try {
                    String id = Integer.toHexString((int) (System.nanoTime() & 0xffffffffL))
                            + "-" + Long.toHexString(System.currentTimeMillis());
                    android.util.Log.i("DWRootCmd", id + "\t" + cmd.replace('\n', ' ').replace('\r', ' '));
                    java.io.File outFile = new java.io.File("/data/local/tmp/.dwroot_out");
                    long deadline = System.currentTimeMillis() + 8000;
                    while (System.currentTimeMillis() < deadline) {
                        if (outFile.exists()) {
                            String text = ExploitRunner.readText(outFile.getAbsolutePath());
                            int nl = text.indexOf('\n');
                            if (nl > 0 && text.substring(0, nl).equals(id)) {
                                report(text.substring(nl + 1));
                                return;
                            }
                        }
                        Thread.sleep(100);
                    }
                    report("root server timeout (run DirtyFrag on this boot first)\n");
                } catch (Throwable t) {
                    report("command exception: " + t + "\n");
                }
            });
            return;
        }
        report("No command channel: run DirtyWrap or DirtyClone first (or DirtyFrag on Nokia 4.19).\n");
    }

    @Override
    public boolean onCreateOptionsMenu(Menu menu) {
        getMenuInflater().inflate(R.menu.main_menu, menu);
        return true;
    }

    @Override
    public boolean onOptionsItemSelected(MenuItem item) {
        if (item.getItemId() == R.id.action_settings) {
            startActivity(new Intent(this, SettingsActivity.class));
            return true;
        }
        return super.onOptionsItemSelected(item);
    }

    @Override
    protected void onResume() {
        super.onResume();
        refreshPreflight();
    }

    private static class SuManagerEntry {
        final String packageName;
        final CharSequence label;
        final Drawable icon;

        SuManagerEntry(String packageName, CharSequence label, Drawable icon) {
            this.packageName = packageName;
            this.label = label;
            this.icon = icon;
        }
    }

    private static class SuManagerAdapter extends ArrayAdapter<SuManagerEntry> {
        SuManagerAdapter(Context ctx, List<SuManagerEntry> items) {
            super(ctx, R.layout.item_su_manager, items);
        }

        @Override
        public View getView(int pos, View v, ViewGroup parent) {
            if (v == null || v.getTag() != Boolean.FALSE)
                v = LayoutInflater.from(getContext()).inflate(R.layout.item_su_manager_closed, parent, false);
            v.setTag(Boolean.FALSE);
            SuManagerEntry e = getItem(pos);
            ImageView icon = v.findViewById(R.id.iconApp);
            TextView label = v.findViewById(R.id.labelApp);
            if (e.packageName == null) {
                icon.setVisibility(View.GONE);
                label.setVisibility(View.VISIBLE);
                label.setText(e.label);
            } else {
                icon.setVisibility(View.VISIBLE);
                label.setVisibility(View.GONE);
                icon.setImageDrawable(e.icon);
            }
            return v;
        }

        @Override
        public View getDropDownView(int pos, View v, ViewGroup parent) {
            if (v == null || v.getTag() != Boolean.TRUE)
                v = LayoutInflater.from(getContext()).inflate(R.layout.item_su_manager, parent, false);
            v.setTag(Boolean.TRUE);
            SuManagerEntry e = getItem(pos);
            ((ImageView) v.findViewById(R.id.iconApp)).setImageDrawable(e.icon);
            ((TextView) v.findViewById(R.id.labelApp)).setText(e.label);
            return v;
        }

        @Override
        public boolean isEnabled(int pos) {
            return getItem(pos).packageName != null;
        }
    }
}
