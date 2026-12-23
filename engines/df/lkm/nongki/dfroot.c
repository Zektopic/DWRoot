// SPDX-License-Identifier: GPL-2.0
/*
 * DFRoot LKM for non-GKI vendor kernels (development build).
 *
 * The SM-M215F 4.14.113 kernel was built with CONFIG_ALWAYS_ENFORCE (Samsung
 * ccflag), so selinux_enforcing and permissive domains have no effect, and
 * text patching is unreliable across this big.LITTLE SoC's caches.  Instead
 * of patching text or unlinking SELinux hooks (which loses label/transition
 * state and breaks the property service), rewrite the function pointer of
 * every pure permission hook in security_hook_heads to a small allow stub.
 * The hook nodes stay in their lists, so all security blobs, inode labels,
 * domain transitions and socket peer contexts are still maintained.
 *
 * The module stays resident because the hook pointers refer to its text.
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
#include <linux/gfp.h>
#include <linux/slab.h>
#include <linux/list.h>
#include <linux/lsm_hooks.h>
#include <linux/bitops.h>
#include <linux/cred.h>
#include <linux/key.h>
#include <linux/sched.h>
#include <linux/rcupdate.h>
#include <linux/notifier.h>

#include <asm/fixmap.h>
#include <asm/memory.h>

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("DFRoot LKM (non-GKI, DWRoot)");

#ifndef __nocfi
#define __nocfi
#endif

extern unsigned long kallsyms_lookup_name(const char *name);

typedef void *(*umh_setup_t)(const char *path, char **argv, char **envp, gfp_t gfp,
                             void *init, void *cleanup, void *data);
typedef int (*umh_exec_t)(void *info, int wait);
typedef int (*kern_path_t)(const char *, unsigned int, struct path *);
typedef int (*invalidate_t)(struct address_space *);
typedef void (*path_put_t)(const struct path *);
typedef int (*security_syslog_t)(int type);
typedef void (*setfx_t)(int idx, phys_addr_t phys, pgprot_t prot);
typedef struct file *(*filp_open_t)(const char *, int, umode_t);
typedef int (*filp_close_t)(struct file *, fl_owner_t);
typedef ssize_t (*kernel_read_t)(struct file *, void *, size_t, loff_t *);
typedef ssize_t (*kernel_write_t)(struct file *, const void *, size_t, loff_t *);
typedef int (*ctx_to_sid_t)(const char *, u32, u32 *, gfp_t);
typedef struct task_struct *(*find_task_t)(pid_t);
typedef int (*ctx_force_t)(const char *, u32, u32 *);
typedef int (*setxattr_noperm_t)(struct dentry *, const char *, const void *,
                                 size_t, int);

/* SELinux inode security blob (security/selinux/include/objsec.h, 4.14). */
struct dfroot_isec {
    struct inode *inode;
    union {
        struct list_head list;
        struct rcu_head rcu;
    };
    u32 task_sid;
    u32 sid;
    u16 sclass;
    unsigned char initialized;
};

/* Allow stub placed in module text; returns 0 in w0 for any signature. */
extern int dfroot_ret0(void);
asm(".pushsection .text\n"
    ".global dfroot_ret0\n"
    ".type dfroot_ret0, %function\n"
    "dfroot_ret0:\n"
    "  mov w0, #0\n"
    "  ret\n"
    ".size dfroot_ret0, .-dfroot_ret0\n"
    ".popsection\n");

struct dfroot_tsec {
    u32 osid;
    u32 sid;
    u32 exec_sid;
    u32 create_sid;
    u32 keycreate_sid;
    u32 sockcreate_sid;
};

static u32 g_shell_sid;
static u32 g_sdf_sid;
static ctx_force_t g_ctx_force;
static setxattr_noperm_t g_vfs_setxattr_noperm;
static int g_fixing_xattr;
static const char g_sdf_con[] = "u:object_r:shell_data_file:s0";

/* Legacy 4.14 policy has no ksu_file type; ksud's lsetfilecon(KSU_CON) would
 * leave /data/adb/ksud unlabeled, which shell cannot execute under the real
 * bprm_set_creds transition checks we keep.  Map that context to
 * shell_data_file instead. */
static void __nocfi dfroot_post_setxattr(struct dentry *dentry, const char *name,
                                         const void *value, size_t size, int flags)
{
    static const char selinux_xattr[] = "security.selinux";
    static const char ksu_file_con[] = "u:object_r:ksu_file:s0";
    struct dfroot_isec *isec;
    struct inode *inode;
    u32 newsid = 0;
    int is_ksu_file = 0;
    size_t i;

    if (!name || !value)
        return;
    for (i = 0; i < sizeof(selinux_xattr) - 1; i++)
        if (name[i] != selinux_xattr[i])
            return;
    if (size >= sizeof(ksu_file_con) - 1) {
        for (i = 0; i < sizeof(ksu_file_con) - 1; i++)
            if (((const char *)value)[i] != ksu_file_con[i])
                break;
        if (i == sizeof(ksu_file_con) - 1) {
            newsid = g_sdf_sid;
            is_ksu_file = 1;
        }
    }
    if (!newsid) {
        if (!g_ctx_force || g_ctx_force(value, (u32)size, &newsid))
            return;
    }
    if (!newsid)
        return;
    inode = d_backing_inode(dentry);
    if (!inode || !inode->i_security)
        return;
    isec = (struct dfroot_isec *)inode->i_security;
    isec->sid = newsid;
    isec->initialized = 1; /* LABEL_INITIALIZED */

    /* The on-disk xattr still holds the invalid ksu_file context; rewrite it
     * to shell_data_file so an inode label reload does not revert to unlabeled. */
    if (is_ksu_file && !g_fixing_xattr && g_vfs_setxattr_noperm) {
        g_fixing_xattr = 1;
        g_vfs_setxattr_noperm(dentry, name, g_sdf_con, sizeof(g_sdf_con) - 1, 0);
        g_fixing_xattr = 0;
    }
}

static struct key *g_init_session_keyring;
static struct key *g_init_process_keyring;
static struct key *g_init_thread_keyring;

static struct key *dfroot_key_get(struct key *k)
{
    if (k) {
        if (!refcount_inc_not_zero(&k->usage))
            return NULL;
    }
    return k;
}

/* UMH credentials callback: start the helper in the shell domain, a domain
 * the policy allows to execute files staged under /data/local/tmp, and give
 * it init's keyrings so fscrypt keys for /data/adb are visible. */
static int __nocfi dfroot_umh_init(struct subprocess_info *info, struct cred *new_cred)
{
    struct dfroot_tsec *tsec = (struct dfroot_tsec *)new_cred->security;

    (void)info;
    if (!tsec || !g_shell_sid)
        return -EINVAL;
    tsec->osid = g_shell_sid;
    tsec->sid = g_shell_sid;
    tsec->exec_sid = 0;
    tsec->create_sid = 0;
    if (g_init_session_keyring)
        new_cred->session_keyring = dfroot_key_get(g_init_session_keyring);
    if (g_init_process_keyring)
        new_cred->process_keyring = dfroot_key_get(g_init_process_keyring);
    if (g_init_thread_keyring)
        new_cred->thread_keyring = dfroot_key_get(g_init_thread_keyring);
    return 0;
}

static int is_selinux_lsm(const char *s)
{
    return s && s[0] == 's' && s[1] == 'e' && s[2] == 'l' && s[3] == 'i' &&
           s[4] == 'n' && s[5] == 'u' && s[6] == 'x' && s[7] == '\0';
}

/* Hooks that maintain security state (labels, blobs, transitions) or provide
 * context conversion to userspace.  Everything else is a permission check and
 * is redirected to dfroot_ret0. */
static int keep_selinux_head(struct security_hook_heads *h, struct list_head *head)
{
#define KEEP(f) do { if (head == &h->f) return 1; } while (0)
    /* exec transitions */
    KEEP(bprm_set_creds);
    KEEP(bprm_committing_creds);
    KEEP(bprm_committed_creds);
    /* superblock / mount labels */
    KEEP(sb_alloc_security);
    KEEP(sb_free_security);
    KEEP(sb_kern_mount);
    KEEP(sb_set_mnt_opts);
    KEEP(sb_clone_mnt_opts);
    KEEP(sb_parse_opts_str);
    /* inode labels */
    KEEP(d_instantiate);
    KEEP(dentry_init_security);
    KEEP(inode_alloc_security);
    KEEP(inode_free_security);
    KEEP(inode_init_security);
    KEEP(inode_getsecurity);
    KEEP(inode_listsecurity);
    KEEP(inode_getsecid);
    KEEP(inode_setsecurity);
    KEEP(inode_invalidate_secctx);
    KEEP(inode_notifysecctx);
    KEEP(inode_setsecctx);
    KEEP(inode_getsecctx);
    /* file blobs */
    KEEP(file_alloc_security);
    KEEP(file_free_security);
    KEEP(file_set_fowner);
    /* tasks and credentials */
    KEEP(task_alloc);
    KEEP(task_getsecid);
    KEEP(task_to_inode);
    KEEP(cred_alloc_blank);
    KEEP(cred_free);
    KEEP(cred_prepare);
    KEEP(cred_transfer);
    KEEP(kernel_act_as);
    KEEP(kernel_create_files_as);
    /* SysV IPC */
    KEEP(msg_msg_alloc_security);
    KEEP(msg_msg_free_security);
    KEEP(msg_queue_alloc_security);
    KEEP(msg_queue_free_security);
    KEEP(shm_alloc_security);
    KEEP(shm_free_security);
    KEEP(sem_alloc_security);
    KEEP(sem_free_security);
    KEEP(ipc_getsecid);
    /* sockets: labels and peer contexts */
    KEEP(sk_alloc_security);
    KEEP(sk_free_security);
    KEEP(sk_clone_security);
    KEEP(sk_getsecid);
    KEEP(sock_graft);
    KEEP(socket_post_create);
    KEEP(socket_accept);
    KEEP(unix_stream_connect);
    KEEP(inet_conn_request);
    KEEP(inet_csk_clone);
    KEEP(inet_conn_established);
    KEEP(socket_getpeersec_stream);
    KEEP(socket_getpeersec_dgram);
    KEEP(tun_dev_alloc_security);
    KEEP(tun_dev_free_security);
    /* proc attr / context conversion */
    KEEP(getprocattr);
    KEEP(setprocattr);
    KEEP(ismaclabel);
    KEEP(secid_to_secctx);
    KEEP(secctx_to_secid);
    KEEP(release_secctx);
    /* keys / bpf label storage */
    KEEP(key_alloc);
    KEEP(key_free);
    KEEP(key_getsecurity);
    KEEP(bpf_map_alloc_security);
    KEEP(bpf_prog_alloc_security);
    KEEP(bpf_map_free_security);
    KEEP(bpf_prog_free_security);
#undef KEEP
    return 0;
}

/* Write to a kernel-linear-map page that may be mapped read-only, through the
 * FIX_TEXT_POKE0 fixmap alias (same approach as arch/arm64/kernel/insn.c). */
static s64 *g_memstart;
static u64 *g_kvoffset;

static phys_addr_t v2p(unsigned long addr)
{
    if (addr & BIT(VA_BITS - 1))
        return (addr & ~PAGE_OFFSET) + (phys_addr_t) *g_memstart;
    return (phys_addr_t) (addr - *g_kvoffset);
}

static void ro_write64(setfx_t setfx, void *addr, unsigned long val)
{
    unsigned long page = (unsigned long) addr & PAGE_MASK;
    unsigned long off  = (unsigned long) addr & ~PAGE_MASK;
    void *va;

    setfx(FIX_TEXT_POKE0, v2p(page), FIXMAP_PAGE_NORMAL);
    va = (void *) fix_to_virt(FIX_TEXT_POKE0);
    *(volatile unsigned long *) ((char *) va + off) = val;
    smp_wmb();
    setfx(FIX_TEXT_POKE0, 0, __pgprot(0));
}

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

static char g_copybuf[65536];

static int copy_file(filp_open_t f_open, filp_close_t f_close,
                     kernel_read_t k_read, kernel_write_t k_write,
                     const char *src, const char *dst)
{
    struct file *fi, *fo;
    loff_t rpos = 0, wpos = 0;
    int rc = 0;

    fi = f_open(src, O_RDONLY, 0);
    if (IS_ERR(fi)) {
        pr_err("dfroot: open src %s failed\n", src);
        return -ENOENT;
    }
    fo = f_open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (IS_ERR(fo)) {
        pr_err("dfroot: open dst %s failed\n", dst);
        f_close(fi, NULL);
        return -EACCES;
    }
    for (;;) {
        ssize_t n = k_read(fi, g_copybuf, sizeof(g_copybuf), &rpos);
        if (n < 0) { rc = -EIO; break; }
        if (n == 0) break;
        if (k_write(fo, g_copybuf, (size_t)n, &wpos) != n) { rc = -EIO; break; }
    }
    f_close(fo, NULL);
    f_close(fi, NULL);
    pr_info("dfroot: copied %s -> %s rc=%d\n", src, dst, rc);
    return rc;
}

static const char *const copy_names[] = { "bootstrap", "ksud", "dwroot.conf" };

static int __nocfi __init dfroot_init(void)
{
    umh_setup_t umh_setup;
    umh_exec_t umh_exec;
    kern_path_t kern_path_fn;
    invalidate_t invalidate_fn;
    path_put_t path_put_fn;
    security_syslog_t syslog_fn;
    setfx_t setfx;
    struct security_hook_heads *heads;
    struct atomic_notifier_head *panic_nh;
    struct list_head *first;
    int nlists, i, replaced = 0, bad = 0;
    void *info;
    int ret;
    filp_open_t f_open;
    filp_close_t f_close;
    kernel_read_t k_read;
    kernel_write_t k_write;
    ctx_to_sid_t ctx_to_sid;
    find_task_t find_task;
    struct task_struct *t1;
    u32 shell_sid = 0;
    static const char shell_ctx[] = "u:r:shell:s0";

    static const char sh[] = "/system/bin/sh";
    static char cmd[256];
    static char *envp[] = { "PATH=/system/bin:/system/xbin", NULL };
    static char *argv[] = { (char *) sh, "-c", cmd, NULL };
    snprintf(cmd, sizeof(cmd),
             "touch /dev/dfm0; exec /data/local/tmp/bootstrap");

    kern_path_fn  = (kern_path_t) kallsyms_lookup_name("kern_path");
    invalidate_fn = (invalidate_t) kallsyms_lookup_name("invalidate_inode_pages2");
    path_put_fn   = (path_put_t) kallsyms_lookup_name("path_put");
    drop_page_cache("/apex/com.android.runtime/bin/crash_dump64",
                    kern_path_fn, invalidate_fn, path_put_fn);
    drop_page_cache("/system/bin/crash_dump64",
                    kern_path_fn, invalidate_fn, path_put_fn);

    syslog_fn   = (security_syslog_t) kallsyms_lookup_name("security_syslog");
    setfx       = (setfx_t) kallsyms_lookup_name("__set_fixmap");
    heads       = (struct security_hook_heads *) kallsyms_lookup_name("security_hook_heads");
    g_memstart  = (s64 *) kallsyms_lookup_name("memstart_addr");
    g_kvoffset  = (u64 *) kallsyms_lookup_name("kimage_voffset");
    panic_nh    = (struct atomic_notifier_head *) kallsyms_lookup_name("panic_notifier_list");
    pr_info("dfroot: heads=%px set_fixmap=%px syslog=%px memstart=%px kvoff=%px\n",
            heads, setfx, syslog_fn, g_memstart, g_kvoffset);
    if (panic_nh) {
        WRITE_ONCE(panic_nh->head, NULL);
        pr_info("dfroot: cleared panic_notifier_list @ %px\n", panic_nh);
    }
    if (!heads || !setfx || !g_memstart || !g_kvoffset) {
        pr_err("dfroot: missing symbols\n");
        return -EINVAL;
    }

    /* Resolve the shell SID before replacing hooks. */
    ctx_to_sid = (ctx_to_sid_t) kallsyms_lookup_name("security_context_to_sid");
    if (ctx_to_sid) {
        ctx_to_sid(shell_ctx, sizeof(shell_ctx) - 1, &shell_sid, GFP_KERNEL);
        ctx_to_sid(g_sdf_con, sizeof(g_sdf_con) - 1, &g_sdf_sid, GFP_KERNEL);
    }
    g_ctx_force = (ctx_force_t) kallsyms_lookup_name("security_context_to_sid_force");
    g_vfs_setxattr_noperm =
        (setxattr_noperm_t) kallsyms_lookup_name("__vfs_setxattr_noperm");
    pr_info("dfroot: shell sid=%u shell_data_file sid=%u force=%px\n",
            shell_sid, g_sdf_sid, g_ctx_force);

    /* Borrow init's keyrings so the UMH helper can look up fscrypt keys. */
    find_task = (find_task_t) kallsyms_lookup_name("find_task_by_vpid");
    if (find_task) {
        rcu_read_lock();
        t1 = find_task(1);
        if (t1 && t1->cred) {
            const struct cred *c = t1->cred;
            g_init_session_keyring = dfroot_key_get(c->session_keyring);
            g_init_process_keyring = dfroot_key_get(c->process_keyring);
            g_init_thread_keyring = dfroot_key_get(c->thread_keyring);
        }
        rcu_read_unlock();
    }
    pr_info("dfroot: init keyrings %px %px %px\n", g_init_session_keyring,
            g_init_process_keyring, g_init_thread_keyring);

    /* Redirect every pure SELinux permission hook to dfroot_ret0 while
     * keeping the state-maintaining hooks (and all list links) intact. */
    first = (struct list_head *) heads;
    nlists = sizeof(struct security_hook_heads) / sizeof(struct list_head);
    for (i = 0; i < nlists; i++) {
        struct list_head *head = first + i;
        struct security_hook_list *P = list_entry(head->next,
                                                  struct security_hook_list, list);
        while (&P->list != head) {
            struct list_head *next = P->list.next;
            struct security_hook_list *NP = list_entry(next,
                                                       struct security_hook_list, list);
            if (P->head != head) {
                bad++;
            } else if (is_selinux_lsm(P->lsm)) {
                if (head == &heads->inode_post_setxattr) {
                    ro_write64(setfx, &P->hook, (unsigned long)&dfroot_post_setxattr);
                    replaced++;
                } else if (!keep_selinux_head(heads, head)) {
                    ro_write64(setfx, &P->hook, (unsigned long)&dfroot_ret0);
                    replaced++;
                }
            }
            P = NP;
        }
    }
    pr_info("dfroot: redirected %d selinux permission hooks (bad=%d)\n", replaced, bad);
    if (syslog_fn)
        pr_info("dfroot: security_syslog(3) after = %d\n", syslog_fn(3));

    /* Copy the app-staged bootstrap, ksud and config into /data/local/tmp so
     * the shell-domain UMH helper can execute them. */
    f_open    = (filp_open_t) kallsyms_lookup_name("filp_open");
    f_close   = (filp_close_t) kallsyms_lookup_name("filp_close");
    k_read    = (kernel_read_t) kallsyms_lookup_name("kernel_read");
    k_write   = (kernel_write_t) kallsyms_lookup_name("kernel_write");
    if (f_open && f_close && k_read && k_write) {
        for (i = 0; i < (int)(sizeof(copy_names) / sizeof(copy_names[0])); i++) {
            char src[128], dst[128];
            snprintf(src, sizeof(src), "/data/user_de/0/dw.root/%s", copy_names[i]);
            snprintf(dst, sizeof(dst), "/data/local/tmp/%s", copy_names[i]);
            copy_file(f_open, f_close, k_read, k_write, src, dst);
        }
    } else {
        pr_err("dfroot: file copy symbols missing\n");
    }

    umh_setup = (umh_setup_t) kallsyms_lookup_name("call_usermodehelper_setup");
    umh_exec  = (umh_exec_t) kallsyms_lookup_name("call_usermodehelper_exec");
    g_shell_sid = shell_sid;
    if (!umh_setup || !umh_exec || !g_shell_sid) {
        pr_err("dfroot: usermodehelper symbols missing (setup=%px exec=%px sid=%u)\n",
               umh_setup, umh_exec, g_shell_sid);
        return -EINVAL;
    }
    info = umh_setup(sh, argv, envp, GFP_KERNEL, dfroot_umh_init, NULL, NULL);
    if (!info) {
        pr_err("dfroot: usermodehelper_setup: returned NULL\n");
        return -EINVAL;
    }
    ((struct subprocess_info *) info)->path = sh;
    ret = umh_exec(info, UMH_WAIT_EXEC);
    pr_info("dfroot: usermodehelper_exec returned %d\n", ret);

    /* Stay loaded: the SELinux hook list now points at our stub. */
    return 0;
}

static void __exit dfroot_exit(void) {}

module_init(dfroot_init);
module_exit(dfroot_exit);
