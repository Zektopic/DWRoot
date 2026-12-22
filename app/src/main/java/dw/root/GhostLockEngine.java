package dw.root;

import android.content.Context;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * GhostLock (CVE-2026-43499) front-end.
 *
 * GhostLock needs exact-kernel offsets. DWRoot bundles prebuilt LSPrivilege
 * profiles (PRIV1 .bin, one per exact uname -r) under assets/glprofiles and
 * runs the LSPrivilege native engine (libglengine.so) when the device release
 * matches one of them.
 */
final class GhostLockEngine {

    private GhostLockEngine() {}

    static int run(Context ctx, IReporter reporter, String suManagerPackage) throws Exception {
        String release = ExploitRunner.kernelRelease();
        String profile = ExploitRunner.ghostLockProfileFor(ctx, release);
        if (profile == null) {
            reporter.report("GhostLock: no bundled exact-kernel profile for " + release + "\n");
            return 2;
        }
        File bin = new File(ctx.getApplicationInfo().nativeLibraryDir, "libglengine.so");
        if (!bin.exists()) { reporter.report("libglengine.so missing\n"); return 2; }

        File work = ctx.getFilesDir();
        File profilesDir = new File(work, "glprofiles");
        profilesDir.mkdirs();
        File profileFile = new File(profilesDir, profile);
        try (InputStream in = ctx.getAssets().open("glprofiles/" + profile);
             FileOutputStream out = new FileOutputStream(profileFile)) {
            byte[] buf = new byte[16384];
            for (int n; (n = in.read(buf)) > 0; ) out.write(buf, 0, n);
        }
        reporter.report("GhostLock: using profile " + profile + "\n");

        String ksud = ExploitRunner.stageRootManagerBinary(ctx, suManagerPackage);
        File dataDir = work.getParentFile();
        if (dataDir != null) {
            try {
                ExploitRunner.copy(new File(ctx.getApplicationInfo().nativeLibraryDir, "libbootstrap.so"),
                        new File(dataDir, "bootstrap"));
            } catch (Exception ignored) {}
            ExploitRunner.writeRootConfig(ctx, suManagerPackage, false, false);
        }

        Map<String, String> env = new HashMap<>();
        env.put("LSPRIVILEGE_HOME", work.getAbsolutePath());
        env.put("TMPDIR", work.getAbsolutePath());
        env.put("HOME", work.getAbsolutePath());
        env.put("LSPRIVILEGE_KSU_LOG", new File(work, "ksu.log").getAbsolutePath());
        if (ksud != null) env.put("LSPRIVILEGE_KSUD", ksud);

        List<String> cmd = new ArrayList<>();
        cmd.add(bin.getAbsolutePath());
        cmd.add("--load-prebuilt-profile");
        cmd.add(profileFile.getAbsolutePath());
        return ExploitRunner.runProcess(cmd, reporter, env);
    }
}
