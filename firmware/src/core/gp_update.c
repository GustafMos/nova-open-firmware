/* gp_update.c: see gp_update.h. */
#include "system/includes.h"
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

static u8 upd_ring[UPD_RING];
static u8 upd_pkt[UPD_PKT];
static volatile u32 upd_in;             /* bytes received (the next offset expected) */
static volatile u32 upd_out;            /* bytes handed to the library */
static u32 upd_size;
static volatile u8 upd_state = GP_UPD_IDLE;
static volatile u8 upd_writing;         /* the library has a packet */
static volatile u8 upd_err;
static volatile u8 upd_burn_done;
static u32 upd_done_ms;

static void put32(u8 *p, u32 v)
{
    p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static u32 get32(const u8 *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24);
}

static void upd_fail(u8 err, const char *why)
{
    upd_err = err;
    upd_state = GP_UPD_ERR;
    gp_log("update: failed (%s, %u), the running firmware stays", why, err);
    dual_bank_passive_update_exit(NULL);
}

static int upd_write_cb(void *priv)
{
    if (priv) {
        upd_err = 10;                                    /* the poll sees it */
    }
    upd_writing = 0;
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
    return 0;
}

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
        dual_bank_passive_update_exit(NULL);
        upd_state = GP_UPD_IDLE;
        if (size < 0x1000 || size > 0x7C000) {
            return GP_CFG_ERR_VALUE;
        }
        u32 r = dual_bank_passive_update_init(0, size, UPD_PKT, NULL);
        if (!r) {
            r = dual_bank_update_allow_check(size);
        }
        put32(out, r);
        if (r) {
            gp_log("update: %u bytes don't fit the other bank (%u)", (unsigned)size, (unsigned)r);
            dual_bank_passive_update_exit(NULL);
            return GP_CFG_ERR_VALUE;
        }
        OS_ENTER_CRITICAL();
        upd_size = size;
        upd_in = upd_out = 0;
        upd_writing = upd_err = upd_burn_done = 0;
        upd_state = GP_UPD_RECV;
        OS_EXIT_CRITICAL();
        gp_log("update: receiving %u bytes into the other bank", (unsigned)size);
        return GP_CFG_OK;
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
        dual_bank_passive_update_exit(NULL);
        upd_state = GP_UPD_IDLE;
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
        if (upd_err) {
            upd_fail(upd_err, "flash write");
            return;
        }
        if (upd_writing) {
            return;
        }
        {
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
        }
        if (upd_state == GP_UPD_FLUSH && upd_out == upd_size) {
            upd_state = GP_UPD_VERIFY;
        }
        return;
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
            upd_state = GP_UPD_DONE;
            upd_done_ms = gp_ms();
            gp_log("update: done, restarting into the new firmware");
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
