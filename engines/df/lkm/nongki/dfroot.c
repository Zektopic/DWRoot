// SPDX-License-Identifier: GPL-2.0
/*
 * DFRoot LKM for non-GKI vendor kernels (developed against Samsung 4.14.113,
 * Exynos 9611 / Galaxy M21 SM-M215F, Android 11).
 *
 * Differences from the GKI module (dfroot.c):
 *  - CONFIG_KPROBES is disabled on this kernel, so symbols are resolved with
 *    kallsyms_lookup_name(), which Samsung exports (EXPORT_SYMBOL_GPL).
 *  - Pre-4.17 SELinux has no selinux_state struct; permissive mode is the
 *    plain int selinux_enforcing.
 *  - Android 11 keeps crash_dump64 in /system/bin instead of the Runtime APEX.
 *  - DEFEX/RKP/KDP are not enabled in this kernel config; the hooks below are
 *    still applied when the symbols exist so the module also works on vendor
 *    kernels that do enable them.
 */
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/kmod.h>
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/dcache.h>
#include <linux/path.h>
#include <linux/namei.h>
#include <linux/umh.h>
#include <linux/version.h>

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("DFRoot LKM (non-GKI, DWRoot)");

#ifndef __nocfi
#define __nocfi
#endif

/* EXPORT_SYMBOL_GPL(kallsyms_lookup_name) in Samsung's vendor kernel. */
extern unsigned long kallsyms_lookup_name(const char *name);

typedef void *(*umh_setup_t)(const char *path, char **argv, char **envp, gfp_t gfp,
                             void *init, void *cleanup, void *data);
typedef int (*umh_exec_t)(void *info, int wait);
typedef int (*kern_path_t)(const char *, unsigned int, struct path *);
typedef int (*invalidate_t)(struct address_space *);
typedef void (*path_put_t)(const struct path *);
typedef int (*insn_patch_t)(void *addrs[], u32 insns[], int cnt);

static int __nocfi patch_fn_ret_zero(void *fn)
{
    insn_patch_t insn_patch_text;
    void *addrs[3];
    u32 insns[3];

    insn_patch_text = (insn_patch_t) kallsyms_lookup_name("aarch64_insn_patch_text");
    if (!insn_patch_text) {
        pr_warn("dfroot: aarch64_insn_patch_text not found\n");
        return -ENOENT;
    }

    addrs[0] = fn;
    addrs[1] = (u8 *) fn + 4;
    addrs[2] = (u8 *) fn + 8;

    insns[0] = 0xD503245F;  // BTI C hint (NOP on pre-BTI cores)
    insns[1] = 0xD2800000;  // MOV x0, #0
    insns[2] = 0xD65F03C0;  // RET

    if (insn_patch_text(addrs, insns, 3)) {
        pr_warn("dfroot: patch failed at %px\n", fn);
        return -EIO;
    }
    return 0;
}

static int __nocfi patch_fn_insns(void *fn, const u32 *insns, int cnt)
{
    insn_patch_t insn_patch_text;
    void *addrs[12];
    u32 copy[12];
    int i;

    if (cnt > 12)
        return -EINVAL;
    insn_patch_text = (insn_patch_t) kallsyms_lookup_name("aarch64_insn_patch_text");
    if (!insn_patch_text) {
        pr_warn("dfroot: aarch64_insn_patch_text not found\n");
        return -ENOENT;
    }
    for (i = 0; i < cnt; i++) {
        addrs[i] = (u8 *) fn + i * 4;
        copy[i] = insns[i];
    }
    if (insn_patch_text(addrs, copy, cnt)) {
        pr_warn("dfroot: patch failed at %px\n", fn);
        return -EIO;
    }
    return 0;
}

/* Replacement body for avc_has_perm_noaudit(). On entry x5 = struct av_decision
 * (returned in x0). Grants every permission and fills the decision with
 * all-allowed so callers that audit/check avd->allowed agree. This lives in
 * kernel text (not module memory) because the module unloads afterwards.
 * (The vendor binary has no avc_denied symbol in kallsyms, and several hooks
 * such as inode permission checks call avc_has_perm_noaudit directly.) */
static const u32 avc_allow_all_insns[] = {
    0xD503201F,  // nop
    0x529FFFE6,  // movz w6, #0xffff
    0x72BFFFE6,  // movk w6, #0xffff, lsl #16   -> w6 = 0xffffffff
    0xB90000A6,  // str  w6, [x5]               -> avd->allowed = ~0
    0xB90004BF,  // str  wzr, [x5, #4]          -> auditallow = 0
    0xB90008BF,  // str  wzr, [x5, #8]          -> auditdeny = 0
    0x52800000,  // mov  w0, #0
    0xD65F03C0,  // ret
};

static void drop_page_cache(const char *path, kern_path_t kern_path_fn,
                            invalidate_t invalidate_fn, path_put_t path_put_fn)
{
    struct path p;

    if (!kern_path_fn || !invalidate_fn || !path_put_fn)
        return;
    if (kern_path_fn(path, LOOKUP_FOLLOW, &p)) {
        pr_info("dfroot: kern_path failed for %s\n", path);
        return;
    }
    invalidate_fn(p.dentry->d_inode->i_mapping);
    path_put_fn(&p);
    pr_info("dfroot: cleared page cache for %s\n", path);
}

static int __nocfi __init dfroot_init(void)
{
    umh_setup_t umh_setup;
    umh_exec_t umh_exec;
    kern_path_t kern_path_fn;
    invalidate_t invalidate_fn;
    path_put_t path_put_fn;
    void *fn;
    void *info;
    int ret;

    // UMH command to run
    static const char sh[] = "/system/bin/sh";
    static char cmd[512];
    static char *envp[] = { "PATH=/system/bin", NULL };
    static char *argv[] = { (char *) sh, "-c", cmd, NULL };
    /* DWRoot stages bootstrap/ksud/kernelsu.ko in /data/user_de/0/dw.root;
     * keep probing the older DFRoot/dirtywrap locations for compatibility. */
    snprintf(cmd, sizeof(cmd),
             "touch /dev/dfm0; echo -n 'u:r:init:s0' > /proc/self/attr/exec; "
             "for d in /data/user_de/0/dw.root /data/user_de/0/df.root /data/local/tmp/dwroot; do "
             "  if [ -x $d/bootstrap ]; then exec $d/bootstrap; fi; "
             "done");

    /* Drop our splice-patched copy of crash_dump64 out of the page cache so
     * the next exec maps the genuine binary again. */
    kern_path_fn  = (kern_path_t) kallsyms_lookup_name("kern_path");
    invalidate_fn = (invalidate_t) kallsyms_lookup_name("invalidate_inode_pages2");
    path_put_fn   = (path_put_t) kallsyms_lookup_name("path_put");
    drop_page_cache("/apex/com.android.runtime/bin/crash_dump64",
                    kern_path_fn, invalidate_fn, path_put_fn);
    drop_page_cache("/system/bin/crash_dump64",
                    kern_path_fn, invalidate_fn, path_put_fn);

    /* Force SELinux permissive. */
#if LINUX_VERSION_CODE < KERNEL_VERSION(4, 17, 0)
    {
        int *selinux_enforcing = (int *) kallsyms_lookup_name("selinux_enforcing");
        if (selinux_enforcing) {
            WRITE_ONCE(*selinux_enforcing, 0);
            pr_info("dfroot: selinux_enforcing = 0\n");
        } else {
            pr_err("dfroot: selinux_enforcing not found, patching avc\n");
            fn = (void *) kallsyms_lookup_name("avc_has_perm_noaudit");
            if (fn) { patch_fn_ret_zero(fn); pr_info("dfroot: avc_has_perm_noaudit patched\n"); }
            fn = (void *) kallsyms_lookup_name("avc_has_perm");
            if (fn) { patch_fn_ret_zero(fn); pr_info("dfroot: avc_has_perm patched\n"); }
        }
    }
#else
    {
        bool *selinux_state = (bool *) kallsyms_lookup_name("selinux_state");
        if (selinux_state) {
            WRITE_ONCE(*selinux_state, false);
            pr_info("dfroot: selinux_state permissive\n");
        } else {
            pr_err("dfroot: selinux_state not found, patching avc\n");
            fn = (void *) kallsyms_lookup_name("avc_has_perm_noaudit");
            if (fn) { patch_fn_ret_zero(fn); pr_info("dfroot: avc_has_perm_noaudit patched\n"); }
            fn = (void *) kallsyms_lookup_name("avc_has_perm");
            if (fn) { patch_fn_ret_zero(fn); pr_info("dfroot: avc_has_perm patched\n"); }
        }
    }
#endif

    /* On SM-M215F (BUG2) writing selinux_enforcing = 0 flips getenforce to
     * Permissive, but AVC denials are still returned as -EACCES (observed:
     * kworker UMH exec of /system/bin/sh got execute_no_trans denied with
     * permissive=0). Bypass the AVC itself. The vendor binary has no
     * avc_denied symbol in kallsyms, so replace avc_has_perm_noaudit() - the
     * entry point used directly by inode permission checks - with a stub that
     * grants everything, and neutralize the audited/extended wrappers. */
    fn = (void *) kallsyms_lookup_name("avc_has_perm_noaudit");
    if (fn) {
        if (!patch_fn_insns(fn, avc_allow_all_insns,
                            ARRAY_SIZE(avc_allow_all_insns)))
            pr_info("dfroot: avc_has_perm_noaudit patched @ %px\n", fn);
        else
            pr_warn("dfroot: avc_has_perm_noaudit patch failed @ %px\n", fn);
    } else {
        pr_warn("dfroot: avc_has_perm_noaudit not found\n");
    }
    fn = (void *) kallsyms_lookup_name("avc_has_perm");
    if (fn && !patch_fn_ret_zero(fn))
        pr_info("dfroot: avc_has_perm patched @ %px\n", fn);
    fn = (void *) kallsyms_lookup_name("avc_has_perm_flags");
    if (fn && !patch_fn_ret_zero(fn))
        pr_info("dfroot: avc_has_perm_flags patched @ %px\n", fn);
    fn = (void *) kallsyms_lookup_name("avc_has_extended_perms");
    if (fn && !patch_fn_ret_zero(fn))
        pr_info("dfroot: avc_has_extended_perms patched @ %px\n", fn);

    /* Samsung DEFEX, when built in (CONFIG_SECURITY_DEFEX is off on M21). */
    fn = (void *) kallsyms_lookup_name("task_defex_enforce");
    if (fn) {
        patch_fn_ret_zero(fn);
        pr_info("dfroot: task_defex_enforce patched\n");
    }
    fn = (void *) kallsyms_lookup_name("task_defex_user_exec");
    if (fn) {
        patch_fn_ret_zero(fn);
        pr_info("dfroot: task_defex_user_exec patched\n");
    }

    // Run UMH command
    umh_setup = (umh_setup_t) kallsyms_lookup_name("call_usermodehelper_setup");
    umh_exec  = (umh_exec_t) kallsyms_lookup_name("call_usermodehelper_exec");
    if (!umh_setup || !umh_exec) {
        pr_err("dfroot: usermodehelper symbols missing (setup=%px exec=%px)\n",
               umh_setup, umh_exec);
        return -EINVAL;
    }

    info = umh_setup(sh, argv, envp, GFP_KERNEL, NULL, NULL, NULL);
    if (!info) {
        pr_err("dfroot: usermodehelper_setup: returned NULL\n");
        return -EINVAL;
    }
    // bypass CONFIG_STATIC_USERMODEHELPER_PATH="" overriding path to ""
    ((struct subprocess_info *) info)->path = sh;

    ret = umh_exec(info, UMH_WAIT_EXEC);
    pr_info("dfroot: usermodehelper_exec returned %d\n", ret);

    /* intentionally fail init to unload immediately */
    return -ENODEV;
}

static void __exit dfroot_exit(void) {}

module_init(dfroot_init);
module_exit(dfroot_exit);
