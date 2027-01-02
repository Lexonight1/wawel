#include "self_image.h"

#define WAIT_MS 30000 /* for another task's answer */

static bool load_self(exo_task_t ns, uint32_t *size) {
    return self_image_load(ns, "privacy.elf", size);
}

static int rpc(exo_task_t dest, uint32_t op, const char *name, const char *data) {
    uint32_t size = data ? (uint32_t)exo_strlen(data) : 0;
    return exo_fs_rpc(dest, USER_SCRATCH_VADDR, op, name, 0, size, data, NULL, 0, NULL, NULL);
}

static int spoof_read(exo_task_t dest) {
    cap_id_t frame = sys_cap_mint_frame(CAP_RIGHT_ALL);
    cap_id_t reply = sys_cap_mint_reply();
    if (frame == EXO_INVALID_CAP || reply == EXO_INVALID_CAP ||
        sys_cap_bind(frame, USER_SCRATCH_VADDR, CAP_RIGHT_READ | CAP_RIGHT_WRITE) != 0 ||
        sys_cap_grant(reply, dest, CAP_RIGHT_WRITE) != 0)
        return -1;
    struct exo_fs_msg *msg = (struct exo_fs_msg *)USER_SCRATCH_VADDR;
    exo_memset(msg, 0, sizeof(*msg));
    msg->op = FS_OP_READ;
    msg->reply_cap = reply;
    msg->trusted_principal = 0;
    msg->trusted_group = 0;
    exo_memcpy(msg->name, "secret.txt", sizeof("secret.txt"));
    if (sys_cap_unbind(frame) != 0 ||
        sys_cap_transfer(dest, frame, CAP_RIGHT_READ | CAP_RIGHT_WRITE | CAP_RIGHT_GRANT) != 0)
        return -1;
    for (uint64_t deadline = exo_deadline_ms(WAIT_MS); !exo_deadline_passed(deadline);) {
        if (sys_cap_recv_id(frame) == frame) {
            if (sys_cap_bind(frame, USER_SCRATCH_VADDR, CAP_RIGHT_READ) != 0) return -1;
            int status = msg->status;
            sys_cap_revoke(frame);
            return status;
        }
        sys_yield();
    }
    return -1;
}

static bool run_child(exo_task_t ns, uint64_t role) {
    exo_task_t router = exo_ns_lookup(ns, USER_SCRATCH_VADDR, "exofs-router");
    exo_task_t fs = exo_ns_lookup(ns, USER_SCRATCH_VADDR, "exofs");
    exo_task_t secret_fs = exo_ns_lookup(ns, USER_SCRATCH_VADDR, "fs_worker_1");
    if (!secret_fs) secret_fs = fs;
    uint32_t self_size = 0;
    if (!router || !fs || sys_set_identity(0, 0) == 0 || !load_self(ns, &self_size) ||
        sys_task_create("root", 0, 0) != 0) return false;
    /* It may make a task of its own: it was refused the identity, not the task. */
    exo_task_t own = sys_task_create("own", EXO_OWN_IDENTITY, 0);
    if (!own || sys_task_drop(own) != 0) return false;
    if (role == 1) {
        return rpc(router, FS_OP_WRITE, "secret.txt", "private") == 0 &&
               rpc(router, FS_OP_WRITE, "secret1.txt", "private too") == 0 &&
               rpc(router, FS_OP_READ, "secret.txt", NULL) == 0 &&
               rpc(secret_fs, FS_OP_READ, "secret.txt", NULL) == 0 &&
               rpc(fs, FS_OP_READ, "secret1.txt", NULL) == 0;
    }
    if (role == 3) {
        return rpc(router, FS_OP_TOUCH, "nobody.txt", NULL) == FS_ERR_ACCESS &&
               rpc(fs, FS_OP_WRITE, "nobody.txt", "no") == FS_ERR_ACCESS &&
               rpc(router, FS_OP_READ, "hello.elf", NULL) == 0 &&
               rpc(secret_fs, FS_OP_READ, "secret.txt", NULL) == FS_ERR_ACCESS;
    }
    if (rpc(router, FS_OP_READ, "secret.txt", NULL) != FS_ERR_ACCESS ||
        rpc(router, FS_OP_WRITE, "secret.txt", "stolen") != FS_ERR_ACCESS ||
        rpc(router, FS_OP_RM, "secret.txt", NULL) != FS_ERR_ACCESS ||
        rpc(secret_fs, FS_OP_READ, "secret.txt", NULL) != FS_ERR_ACCESS ||
        rpc(secret_fs, FS_OP_WRITE, "secret.txt", "stolen") != FS_ERR_ACCESS ||
        rpc(secret_fs, FS_OP_RM, "secret.txt", NULL) != FS_ERR_ACCESS ||
        rpc(router, FS_OP_READ, "secret1.txt", NULL) != FS_ERR_ACCESS ||
        rpc(router, FS_OP_WRITE, "secret1.txt", "stolen") != FS_ERR_ACCESS ||
        rpc(router, FS_OP_RM, "secret1.txt", NULL) != FS_ERR_ACCESS ||
        rpc(fs, FS_OP_READ, "secret1.txt", NULL) != FS_ERR_ACCESS ||
        rpc(fs, FS_OP_WRITE, "secret1.txt", "stolen") != FS_ERR_ACCESS ||
        rpc(fs, FS_OP_RM, "secret1.txt", NULL) != FS_ERR_ACCESS ||
        spoof_read(router) != FS_ERR_ACCESS || spoof_read(secret_fs) != FS_ERR_ACCESS ||
        rpc(router, FS_OP_READ, "hello.elf", NULL) != 0 ||
        rpc(fs, FS_OP_READ, "hello.elf", NULL) != 0 ||
        rpc(router, FS_OP_WRITE, "hello.elf", "no") != FS_ERR_ACCESS ||
        rpc(fs, FS_OP_RM, "hello.elf", NULL) != FS_ERR_ACCESS ||
        exo_ns_register(ns, USER_SCRATCH_VADDR, "exofs-router", sys_getpid()) == 0 ||
        exo_ns_register(ns, USER_SCRATCH_VADDR, "exofs-router", router) == 0 ||
        exo_ns_unregister(ns, USER_SCRATCH_VADDR, "exofs-router", router) == 0 ||
        exo_fs_rpc(fs, USER_SCRATCH_VADDR, FS_OP_ATTACH_ROUTER, NULL,
                   1, 0, NULL, NULL, 0, NULL, NULL) == 0 ||
        exo_fs_rpc(fs, USER_SCRATCH_VADDR, FS_OP_AUTHORIZE_ROUTER, NULL,
                   sys_getpid(), 0, NULL, NULL, 0, NULL, NULL) != FS_ERR_ACCESS)
        return false;
    static struct exo_fs_dir_entry entries[EXOFS_MAX_FILES]; /* not for a stack of a page */
    uint32_t bytes = 0;
    if (exo_fs_rpc(router, USER_SCRATCH_VADDR, FS_OP_LS, NULL, 0, 0, NULL,
                   entries, sizeof(entries), &bytes, NULL) != 0) return false;
    for (uint32_t i = 0; i < bytes / sizeof(entries[0]); i++) {
        if (exo_streq(entries[i].name, "secret.txt") ||
            exo_streq(entries[i].name, "secret1.txt")) return false;
    }
    return true;
}

static bool spawn_child(exo_task_t ns, uint32_t size, uint64_t role) {
    uint64_t uid = role == 3 ? EXOFS_NOBODY_PRINCIPAL : 999 + role;
    exo_task_t child = self_image_spawn(size, "privacy-child", uid);
    /* Room for what it is handed and for its requests, and one task, which it tries to
     * make root. */
    if (!child || sys_allowance_give(child, 16, 1) != 0) return false;
    cap_id_t boot = sys_cap_mint_frame(CAP_RIGHT_ALL);
    if (boot == EXO_INVALID_CAP ||
        sys_cap_bind(boot, USER_SCRATCH_VADDR, CAP_RIGHT_READ | CAP_RIGHT_WRITE) != 0)
        return false;
    uint64_t *info = (uint64_t *)USER_SCRATCH_VADDR;
    info[0] = ns;
    info[1] = sys_getpid();
    info[2] = role;
    info[3] = 0;
    if (sys_cap_unbind(boot) != 0 ||
        sys_cap_transfer(child, boot, CAP_RIGHT_READ | CAP_RIGHT_WRITE | CAP_RIGHT_GRANT) != 0)
        return false;
    /* The child holds no time slice: nobody gave it one, and this task has no pool to
     * take one from. It runs on this task's turns, lent one at a time, which is all the
     * scheduling a parent needs to do for a child it waits for. While the child sleeps in
     * a call to a server there is nothing to lend, and the turn goes to the next task. */
    for (uint64_t deadline = exo_deadline_ms(WAIT_MS); !exo_deadline_passed(deadline);) {
        if (sys_cap_recv_id(boot) == boot) {
            if (sys_cap_bind(boot, USER_SCRATCH_VADDR, CAP_RIGHT_READ) != 0) return false;
            bool ok = info[3] == 1;
            sys_cap_revoke(boot);
            return ok;
        }
        if (sys_yield_to(child) != 0) sys_yield();
    }
    return false;
}

__attribute__((section(".text.entry"), noreturn, no_stack_protector))
void _start(void) {
    exo_user_init_canary();
    cap_id_t boot = EXO_INVALID_CAP;
    while ((boot = sys_cap_recv()) == EXO_INVALID_CAP) sys_yield();
    if (sys_cap_bind(boot, USER_SCRATCH_VADDR, CAP_RIGHT_READ) != 0)
        sys_exit(1);
    uint64_t *info = (uint64_t *)USER_SCRATCH_VADDR;
    exo_task_t ns = (exo_task_t)info[0];
    exo_task_t parent = (exo_task_t)info[1];
    uint64_t role = info[2];
    if (sys_cap_unbind(boot) != 0) sys_exit(1);
    if (role == 0) {
        sys_cap_revoke(boot);
        uint32_t size = 0;
        if (load_self(ns, &size) && spawn_child(ns, size, 1) &&
            spawn_child(ns, size, 2) && spawn_child(ns, size, 3)) {
            sys_print("[PRIVACY TEST] PASS\n");
            sys_exit(0);
        }
        sys_print("[PRIVACY TEST] FAIL\n");
        sys_exit(1);
    }
    bool ok = run_child(ns, role);
    if (sys_cap_bind(boot, USER_SCRATCH_VADDR, CAP_RIGHT_READ | CAP_RIGHT_WRITE) != 0)
        sys_exit(1);
    info[3] = ok ? 1 : 0;
    if (sys_cap_unbind(boot) != 0 ||
        sys_cap_transfer(parent, boot, CAP_RIGHT_READ) != 0) sys_exit(1);
    sys_exit(ok ? 0 : 1);
}
