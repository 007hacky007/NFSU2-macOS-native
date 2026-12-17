/* gametools.h -- the Game Tools panel and quick chat for free roam with
 * other players (gametools.m).  The game side is roam_game.c; these are the
 * calls roam_bsd.c makes besides the roam_plat.h ones gametools.m answers. */
#pragma once
#include <stdint.h>
#ifdef __OBJC__
@class NSWindow, NSEvent;
/* main thread, once the game window exists: the overlay, the panel, the menu
 * item (only with NFSU2_ROAM=1) */
void gametools_install(NSWindow *game);
/* main thread, every key event before the game sees it: 1 when it is ours
 * (a quick chat pick, or typing in our panels, handed to AppKit) */
int  gametools_key(NSEvent *ev);
#endif
/* guest thread: the controller's state (DIJOYSTATE2: axes -10000..10000, Rx
 * [3], Ry [4]; buttons 0x80, 1 B, 9 the right stick's click), with what the
 * quick chat picker took out of it */
void gametools_filter_pad(int32_t *axes, unsigned char *buttons);
/* a notice over the game ("<name><what>"): a line in the panel's log */
void gametools_notice(const char *name, const char *what);
/* the session is up (say: it takes quick chat) or down (0) */
void gametools_set_network(int say);
/* a player left: their line over the car goes (0: every line) */
void gametools_forget(uint32_t id);
