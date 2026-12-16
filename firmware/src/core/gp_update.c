/* gp_update.c: see gp_update.h.
 *
 * The SDK's dual-bank library runs in a task of its own (gp_upd, a 4 KB
 * stack): called from the app task's poll, its init reset the chip
 * (2026-12-16, likely the app task's 2.5 KB stack). The poll only moves the
 * state on and wakes the task; the data op only copies into the ring. */
#include "system/includes.h"
#include "os/os_api.h"
#include "gamepad.h"
#include "gp_core.h"
#include "gp_config.h"
#include "gp_update.h"
#include "gp_log.h"
#include "dual_bank_updata_api.h"

/* Not in the SDK's header; in update.a (the findmy OTA example uses it):
 * checks the written bank by its own head CRCs, 0 = good. */
extern u32 dual_bank_update_verify_without_crc(int (*resume_hdl)(int priv));

#define UPD_PKT             1024        /* one write to the library */
#define UPD_RING            4096        /* received, not yet written (a multiple of UPD_PKT) */
#define UPD_BUSY            7           /* reply status: the ring is full, send it again */
#define UPD_TASK            "gp_upd"
#define UPD_STACK           1024        /* words */

static u8 upd_ring[UPD_RING];
static u8 upd_pkt[UPD_PKT];
static volatile u32 upd_in;             /* bytes received (the next offset expected) */
static volatile u32 upd_out;            /* bytes handed to the library */
static volatile u32 upd_size;
static volatile u8 upd_state = GP_UPD_IDLE;
static volatile u8 upd_writing;         /* the library has a packet */
static volatile u8 upd_err;
static volatile u8 upd_burn_done;
static volatile u8 upd_abort;
static u8 upd_inited;                   /* dual_bank_passive_update_init ran */
static u8 upd_task_up;
static OS_SEM upd_sem;
static u32 upd_done_ms;

static void put32(u8 *p, u32 v)
{
    p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static u32 get32(const u8 *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24);
}

/* ---- The task ---------------------------------------------------------- */

static void upd_exit(void)
{
    if (upd_inited) {
        upd_inited = 0;
        dual_bank_passive_update_exit(NULL);
    }
}

static void upd_fail(u8 err, const char *why)
{
    upd_err = err;
    upd_state = GP_UPD_ERR;
    gp_log("update: failed (%s, %u), the running firmware stays", why, err);
    upd_exit();
}

static int upd_write_cb(void *priv)
{
    if (priv) {
        upd_err = 10;
    }
    upd_writing = 0;
    os_sem_post(&upd_sem);
    return 0;
}

static int upd_resume(int priv)
{
    return 0;
}

static int upd_burn_cb(int err)
{
    upd_err = err ? 20 : 0;
    upd_burn_done = 1;
    os_sem_post(&upd_sem);
    return 0;
}

static void upd_step(void)
{
    if (upd_abort) {
        upd_abort = 0;
        upd_exit();
        if (upd_state != GP_UPD_DONE) {
            upd_state = GP_UPD_IDLE;
        }
        return;
    }
    switch (upd_state) {
    case GP_UPD_INIT: {
        gp_log("update: init");
        u32 r = dual_bank_passive_update_init(0, upd_size, UPD_PKT, NULL);
        gp_log("update: init %u (buffer %u)", (unsigned)r, (unsigned)get_dual_bank_passive_update_max_buf());
        if (r) {
            upd_fail(1, "init");
            return;
        }
        upd_inited = 1;
        r = dual_bank_update_allow_check(upd_size);
        if (r) {
            gp_log("update: %u bytes don't fit the other bank (%u)", (unsigned)upd_size, (unsigned)r);
            upd_fail(2, "size");
            return;
        }
        upd_state = GP_UPD_RECV;
        gp_log("update: receiving %u bytes into the other bank", (unsigned)upd_size);
        return;
    }
    case GP_UPD_RECV:
    case GP_UPD_FLUSH: {
        if (upd_err) {
            upd_fail(upd_err, "flash write");
            return;
        }
        if (upd_writing) {
            return;
        }
        u32 have = upd_in - upd_out;
        if (have >= UPD_PKT || (upd_state == GP_UPD_FLUSH && have)) {
            u32 n = MIN(have, UPD_PKT);
            memcpy(upd_pkt, upd_ring + upd_out % UPD_RING, n);   /* upd_out is a multiple of UPD_PKT: no wrap */
            upd_writing = 1;
            if (dual_bank_update_write(upd_pkt, n, upd_write_cb)) {
                upd_writing = 0;
                upd_fail(11, "write refused");
                return;
            }
            OS_ENTER_CRITICAL();
            upd_out += n;
            OS_EXIT_CRITICAL();
            return;
        }
        if (upd_state == GP_UPD_FLUSH && upd_out == upd_size) {
            upd_state = GP_UPD_VERIFY;
            os_sem_post(&upd_sem);
        }
        return;
    }
    case GP_UPD_VERIFY:
        gp_log("update: all %u bytes written, verifying", (unsigned)upd_size);
        if (dual_bank_update_verify_without_crc(upd_resume)) {
            upd_fail(12, "verify");
            return;
        }
        gp_log("update: verified, writing the boot info");
        upd_state = GP_UPD_BURN;
        if (dual_bank_update_burn_boot_info(upd_burn_cb)) {
            upd_fail(13, "boot info refused");
        }
        return;
    case GP_UPD_BURN:
        if (upd_burn_done) {
            if (upd_err) {
                upd_fail(upd_err, "boot info");
                return;
            }
            upd_done_ms = gp_ms();
            upd_state = GP_UPD_DONE;
            gp_log("update: done, restarting into the new firmware");
        }
        return;
    default:
        return;
    }
}

static void upd_task(void *p)
{
    for (;;) {
        os_sem_pend(&upd_sem, 0);
        upd_step();
    }
}

/* ---- The protocol side ------------------------------------------------- */

u8 gp_update_busy(void)
{
    return upd_state != GP_UPD_IDLE && upd_state != GP_UPD_ERR;
}

u8 gp_update_data(const u8 *a, int alen, u8 *out)
{
    if (alen < 5) {
        return GP_CFG_ERR_LEN;
    }
    u32 off = get32(a);
    u8 n = a[4];
    if (n > GP_UPD_DATA_MAX || alen < 5 + n) {
        return GP_CFG_ERR_LEN;
    }
    u8 st = GP_CFG_OK;
    OS_ENTER_CRITICAL();
    if (upd_state != GP_UPD_RECV) {
        st = GP_CFG_ERR_STATE;
    } else if (off != upd_in) {
        st = GP_CFG_ERR_STATE;                           /* a packet lost or sent twice: resend from upd_in */
    } else if (off + n > upd_size) {
        st = GP_CFG_ERR_VALUE;
    } else if (upd_in + n - upd_out > UPD_RING) {
        st = UPD_BUSY;
    } else {
        u32 at = upd_in % UPD_RING, k = MIN(n, UPD_RING - at);
        memcpy(upd_ring + at, a + 5, k);
        memcpy(upd_ring, a + 5 + k, n - k);
        upd_in += n;
    }
    put32(out, upd_in);
    OS_EXIT_CRITICAL();
    return st;
}

u8 gp_update_op(u8 op, const u8 *a, int alen, u8 *out)
{
    switch (op) {
    case GP_CFG_OP_UPD_BEGIN: {
        if (alen < 4) {
            return GP_CFG_ERR_LEN;
        }
        u32 size = get32(a);
        if (upd_state != GP_UPD_IDLE && upd_state != GP_UPD_ERR) {
            return GP_CFG_ERR_STATE;                     /* one running: ABORT it first */
        }
        if (size < 0x1000 || size > 0x7C000) {
            return GP_CFG_ERR_VALUE;
        }
        if (!upd_task_up) {
            os_sem_create(&upd_sem, 0);
            if (os_task_create(upd_task, NULL, 1, UPD_STACK, 0, UPD_TASK)) {
                gp_log("update: no task");
                return GP_CFG_ERR_STATE;
            }
            upd_task_up = 1;
        }
        OS_ENTER_CRITICAL();
        upd_size = size;
        upd_in = upd_out = 0;
        upd_writing = upd_err = upd_burn_done = upd_abort = 0;
        upd_state = GP_UPD_INIT;
        OS_EXIT_CRITICAL();
        gp_log("update: start, %u bytes", (unsigned)size);
        os_sem_post(&upd_sem);
        return GP_CFG_OK;                                /* STATUS says when it's RECV */
    }
    case GP_CFG_OP_UPD_END:
        if (upd_state != GP_UPD_RECV) {
            return GP_CFG_ERR_STATE;
        }
        if (upd_in != upd_size) {
            put32(out, upd_in);
            return GP_CFG_ERR_STATE;                     /* not all of it yet */
        }
        upd_state = GP_UPD_FLUSH;
        os_sem_post(&upd_sem);
        return GP_CFG_OK;
    case GP_CFG_OP_UPD_STATUS:
        out[0] = upd_state;
        put32(out + 1, upd_in);
        put32(out + 5, upd_out);
        out[9] = upd_err;
        put32(out + 10, upd_size);
        return GP_CFG_OK;
    case GP_CFG_OP_UPD_ABORT:
        if (upd_state == GP_UPD_BURN || upd_state == GP_UPD_DONE) {
            return GP_CFG_ERR_STATE;                     /* too late: it is the new firmware now */
        }
        if (upd_task_up) {
            upd_abort = 1;
            os_sem_post(&upd_sem);
        } else {
            upd_state = GP_UPD_IDLE;
        }
        gp_log("update: aborted");
        return GP_CFG_OK;
    }
    return GP_CFG_ERR_OP;
}

void gp_update_poll(void)
{
    switch (upd_state) {
    case GP_UPD_RECV:
    case GP_UPD_FLUSH:
        if (!upd_writing && upd_in - upd_out >= (upd_state == GP_UPD_FLUSH ? 0 : UPD_PKT)) {
            os_sem_post(&upd_sem);                       /* data waiting: the task writes it */
        }
        return;
    case GP_UPD_DONE:
        if (gp_ms() - upd_done_ms >= 1500) {             /* the client's STATUS sees DONE first */
            gp_core_restart("update");
        }
        return;
    default:
        return;
    }
}
