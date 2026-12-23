// SPDX-License-Identifier: GPL-2.0
/*
 * DFRoot LKM for non-GKI vendor kernels (development build).
 *
 * The SM-M215F 4.14.113 kernel was built with CONFIG_ALWAYS_ENFORCE (Samsung
 * ccflag), so selinux_enforcing and permissive domains have no effect.  Text
 * patches are also unreliable on this kernel.  Instead, unlink SELinux's
 * entries from the built-in LSM hook lists.  Those lists live in
 * __ro_after_init memory, so each pointer store is done through the arm64
 * FIX_TEXT_POKE0 fixmap alias (writable mapping of the same physical page).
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

static int is_selinux_lsm(const char *s)
{
    return s && s[0] == 's' && s[1] == 'e' && s[2] == 'l' && s[3] == 'i' &&
           s[4] == 'n' && s[5] == 'u' && s[6] == 'x' && s[7] == '\0';
}

/* Keep the SELinux hooks that allocate/free/copy/interpret the security blobs
 * (cred->security must stay non-NULL for cred_prepare and for KernelSU's
 * selinux helpers) while dropping all permission-enforcing hooks. */
static int keep_selinux_head(struct security_hook_heads *h, struct list_head *head)
{
#define KEEP(f) do { if (head == &h->f) return 1; } while (0)
    KEEP(sb_alloc_security);
    KEEP(sb_free_security);
    KEEP(inode_alloc_security);
    KEEP(inode_free_security);
    KEEP(inode_init_security);
    KEEP(inode_post_setxattr);
    KEEP(inode_getsecurity);
    KEEP(inode_listsecurity);
    KEEP(inode_getsecid);
    KEEP(inode_setsecurity);
    KEEP(d_instantiate);
    KEEP(file_alloc_security);
    KEEP(file_free_security);
    KEEP(task_alloc);
    KEEP(task_getsecid);
    KEEP(cred_alloc_blank);
    KEEP(cred_free);
    KEEP(cred_prepare);
    KEEP(cred_transfer);
    KEEP(kernel_act_as);
    KEEP(kernel_create_files_as);
    KEEP(msg_msg_alloc_security);
    KEEP(msg_msg_free_security);
    KEEP(msg_queue_alloc_security);
    KEEP(msg_queue_free_security);
    KEEP(shm_alloc_security);
    KEEP(shm_free_security);
    KEEP(sem_alloc_security);
    KEEP(sem_free_security);
    KEEP(sk_alloc_security);
    KEEP(sk_free_security);
    KEEP(sk_clone_security);
    KEEP(sk_getsecid);
    KEEP(ipc_getsecid);
    KEEP(socket_getpeersec_stream);
    KEEP(socket_getpeersec_dgram);
    KEEP(getprocattr);
    KEEP(setprocattr);
    KEEP(ismaclabel);
    KEEP(secid_to_secctx);
    KEEP(secctx_to_secid);
    KEEP(release_secctx);
    KEEP(inode_invalidate_secctx);
    KEEP(inode_notifysecctx);
    KEEP(inode_setsecctx);
    KEEP(inode_getsecctx);
#undef KEEP
    return 0;
}

/* Write to a kernel-linear-map page that may be mapped read-only, through the
 * FIX_TEXT_POKE0 fixmap alias (same approach as arch/arm64/kernel/insn.c).
 * __pa() would pull unexported data symbols into the module, so resolve
 * memstart_addr/kimage_voffset at runtime and replicate __virt_to_phys. */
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
    int nlists, i, removed = 0, bad = 0;
    void *info;
    int ret;

    static const char sh[] = "/system/bin/sh";
    static char cmd[512];
    static char *envp[] = { "PATH=/system/bin", NULL };
    static char *argv[] = { (char *) sh, "-c", cmd, NULL };
    snprintf(cmd, sizeof(cmd),
             "touch /dev/dfm0; echo -n 'u:r:init:s0' > /proc/self/attr/exec; "
             "for d in /data/user_de/0/dw.root /data/user_de/0/df.root /data/local/tmp/dwroot; do "
             "  if [ -x $d/bootstrap ]; then exec $d/bootstrap; fi; "
             "done");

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
    pr_info("dfroot: heads=%px set_fixmap=%px syslog=%px memstart=%px kvoff=%px nlists=%zu\n",
            heads, setfx, syslog_fn, g_memstart, g_kvoffset,
            sizeof(struct security_hook_heads) / sizeof(struct list_head));
    if (panic_nh) {
        /* Skip Samsung's huge debug-snapshot panic dump so the panic banner
         * stays in the console/pstore ring buffer for post-mortem. */
        WRITE_ONCE(panic_nh->head, NULL);
        pr_info("dfroot: cleared panic_notifier_list @ %px\n", panic_nh);
    }
    if (g_memstart && g_kvoffset)
        pr_info("dfroot: memstart=%llx kimage_voffset=%llx heads_pa=%llx va_bits=%d\n",
                (unsigned long long) *g_memstart,
                (unsigned long long) *g_kvoffset,
                (unsigned long long) v2p((unsigned long) heads & PAGE_MASK),
                VA_BITS);
    if (syslog_fn)
        pr_info("dfroot: security_syslog(3) before = %d\n", syslog_fn(3));

    if (!heads || !setfx || !g_memstart || !g_kvoffset) {
        pr_err("dfroot: missing symbols\n");
        return -EINVAL;
    }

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
            } else if (is_selinux_lsm(P->lsm) && !keep_selinux_head(heads, head)) {
                /* list_del_rcu(P): prev->next = next; next->prev = prev;
                 * P->prev = LIST_POISON2; P->next left intact for RCU walkers. */
                ro_write64(setfx, &P->list.prev->next, (unsigned long) next);
                ro_write64(setfx, &P->list.next->prev,
                           (unsigned long) P->list.prev);
                ro_write64(setfx, &P->list.prev, (unsigned long) LIST_POISON2);
                removed++;
            }
            P = NP;
        }
    }
    pr_info("dfroot: unlinked %d selinux hooks (bad=%d)\n", removed, bad);
    if (syslog_fn)
        pr_info("dfroot: security_syslog(3) after = %d\n", syslog_fn(3));

    umh_setup = (umh_setup_t) kallsyms_lookup_name("call_usermodehelper_setup");
    umh_exec  = (umh_exec_t) kallsyms_lookup_name("call_usermodehelper_exec");
    if (!umh_setup || !umh_exec) {
        pr_err("dfroot: usermodehelper symbols missing\n");
        return -EINVAL;
    }
    info = umh_setup(sh, argv, envp, GFP_KERNEL, NULL, NULL, NULL);
    if (!info) {
        pr_err("dfroot: usermodehelper_setup: returned NULL\n");
        return -EINVAL;
    }
    ((struct subprocess_info *) info)->path = sh;
    ret = umh_exec(info, UMH_WAIT_EXEC);
    pr_info("dfroot: usermodehelper_exec returned %d\n", ret);
    if (syslog_fn)
        pr_info("dfroot: security_syslog(3) post-umh = %d\n", syslog_fn(3));

    return -ENODEV;
}

static void __exit dfroot_exit(void) {}

module_init(dfroot_init);
module_exit(dfroot_exit);
