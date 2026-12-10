/* Insert Coin - the camera: QR scan screen (camera.c). */
#ifndef IC_CAMERA_H
#define IC_CAMERA_H
#include "ui.h"
#include "scan.h"

/* called after the scan screen has gone, with what was read (freed after) */
typedef void (*scan_done_fn)(const scanned *res, void *arg);
#define ACCEPT(k) (1u << (k))

/* accept: ACCEPT(SC_ADDRESS) | ...; 0 takes anything. tab_label/tab_fn: the
 * TAB (ZR / R) way out, e.g. "TYPE IT" (NULL: none) */
screen *scan_screen(const char *title, const char *hint, unsigned accept, scan_done_fn done, void *arg,
                    const char *tab_label, void (*tab_fn)(void *arg));
int camera_available(void);       /* this device has a camera to scan with */

extern const uint8_t *cam_sub_frame;   /* the live picture, for the top screen */
extern unsigned cam_sub_count;
#endif
