/*
 * gp_update.h: firmware updates over the configuration protocol (Bluetooth
 * or USB), into the flash's other bank (the SDK's dual-bank passive update).
 *
 * The file is a bank image: what nova_slotA.bin holds from its start (the
 * bank's directory head) to the end of its last file, as the SDK's verify
 * expects. The running bank is never touched: a cut-off or bad update
 * leaves it as it was, and only a verified image gets the boot info.
 *
 * Client side, one request at a time (gp_config.h):
 *   UPD_BEGIN size32                -> status; then STATUS until RECV (ERR: doesn't fit)
 *   UPD_DATA  offset32 len8 data    -> received32; BUSY: send it again soon,
 *                                      ERR_STATE + received32: resend from there
 *   UPD_END                         -> the rest is written, then verified and
 *   UPD_STATUS                      -> state, received32, written32, err8
 *                                      (state DONE: the pad restarts into it)
 *   UPD_ABORT
 */
#ifndef GP_UPDATE_H
#define GP_UPDATE_H

#include "typedef.h"

#define GP_UPD_DATA_MAX     39          /* bytes of data in one UPD_DATA (47-byte request: 3 + offset 4 + count 1) */

enum gp_upd_state {
    GP_UPD_IDLE, GP_UPD_INIT, GP_UPD_RECV, GP_UPD_FLUSH, GP_UPD_VERIFY, GP_UPD_BURN, GP_UPD_DONE, GP_UPD_ERR,
};

u8   gp_update_op(u8 op, const u8 *a, int alen, u8 *out);   /* poll context: BEGIN, END, STATUS, ABORT */
u8   gp_update_data(const u8 *a, int alen, u8 *out);        /* any context: UPD_DATA, only copies */
void gp_update_poll(void);                                   /* every GP_POLL_MS: feeds the flash writer */
u8   gp_update_busy(void);                                   /* an update is running: no idle-off */

#endif
