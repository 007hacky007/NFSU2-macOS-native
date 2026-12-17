/* drift.h -- drift mode in free roam (drift.c) and its points panel (driftview.m). */
#pragma once

typedef struct {
    int    on;              /* the drift handling is on now (the panel shows) */
    int    level;           /* the multiplier, 1-5 */
    double gain;            /* the next level's points (0 at 5) */
    double pending;         /* the current drift's points so far */
    double total, best;     /* banked in drift mode since the game started, the most of one drift */
    double banked;          /* the last drift banked */
    int    feedback;        /* 0 none, 3 the last drift banked, 4 the last drift lost (a wall) */
    double feedback_at;     /* drift_clock() of that */
} DriftStatus;

int    drift_enabled(void);              /* NFSU2_DRIFT=1 (the launcher's switch) */
double drift_clock(void);                /* seconds, monotonic */
void   drift_status(DriftStatus *out);   /* any thread */

#ifdef __OBJC__
@class NSWindow;
void driftview_attach(NSWindow *window); /* main thread, once the game window is up */
#endif
