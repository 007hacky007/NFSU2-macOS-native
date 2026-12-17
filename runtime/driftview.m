/* driftview.m -- the points panel of drift mode in free roam (drift.c).
 *
 * Free roam's HUD has no place for the drift event's numbers, so a small
 * native panel over the game window shows them while the drift handling is
 * on: the current drift's points and its multiplier, the points to the next
 * multiplier (with a bar), the best drift and the total banked, and for two
 * seconds after a drift ends "Banked +N" or "Drift lost!".  It is hidden
 * whenever the handling is off (a menu or the map over the HUD, an outrun,
 * leaving free roam, X again).  It is an AppKit view on top of the game's
 * Metal view, so it is in no game frame and in no DUMPFRAME dump.  Without
 * NFSU2_DRIFT=1 nothing is added to the window. */
#import <Cocoa/Cocoa.h>
#include "drift.h"

@interface DriftPanelView : NSView
@property NSString *text;
@property double progress;
@end
@implementation DriftPanelView
- (NSView *)hitTest:(NSPoint)point { (void)point; return nil; }   /* the mouse goes to the game */
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    if (!self.text.length) return;
    [[NSColor colorWithWhite:0.04 alpha:0.8] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:self.bounds xRadius:10 yRadius:10] fill];
    [self.text drawInRect:NSInsetRect(self.bounds, 14, 10)
           withAttributes:@{ NSFontAttributeName: [NSFont monospacedDigitSystemFontOfSize:13 weight:NSFontWeightMedium],
                             NSForegroundColorAttributeName: NSColor.whiteColor }];
    if (self.progress >= 0) {
        NSRect bar = NSMakeRect(14, 6, MAX(0, (self.bounds.size.width - 28) * MIN(1, self.progress)), 3);
        [[NSColor colorWithSRGBRed:0.3 green:0.85 blue:1 alpha:1] setFill];
        NSRectFill(bar);
    }
}
@end

@interface DriftPanel : NSObject
@property (weak) NSWindow *window;
@property DriftPanelView *view;
@end
@implementation DriftPanel
- (void)tick:(NSTimer *)timer {
    (void)timer;
    NSWindow *w = self.window;
    if (!w) return;
    DriftStatus s; drift_status(&s);
    NSRect b = w.contentView.bounds;
    self.view.frame = NSMakeRect(MAX(16, (b.size.width - 350) / 2), MAX(16, b.size.height - 126),
                                 MIN(350, b.size.width - 32), 110);
    BOOL hide = !s.on || !w.isVisible;
    if (self.view.hidden != hide) self.view.hidden = hide;
    if (hide) return;
    NSString *result = @"";
    if (s.feedback && drift_clock() - s.feedback_at < 2.0)
        result = s.feedback == 4 ? @"Drift lost!" : [NSString stringWithFormat:@"Banked +%.0f", s.banked];
    int lvl = MAX(1, s.level);
    NSString *next = lvl >= 5 ? @"Maximum multiplier" : [NSString stringWithFormat:@"Next x%d: %.0f points", lvl + 1, MAX(0, s.gain)];
    NSString *text = [NSString stringWithFormat:@"DRIFT  %.0f points   x%d\n%@\nTotal %.0f   Best %.0f\n%@",
                      s.pending, lvl, next, s.total, s.best, result];
    double progress = lvl >= 5 ? 1 : s.gain > 0 ? MIN(1, s.pending / s.gain) : 0;
    if (![text isEqualToString:self.view.text] || progress != self.view.progress) {
        self.view.text = text; self.view.progress = progress; self.view.needsDisplay = YES;
    }
}
@end

static DriftPanel *g_panel;

void driftview_attach(NSWindow *window) {
    if (g_panel || !window || !drift_enabled()) return;
    g_panel = [DriftPanel new];
    g_panel.window = window;
    g_panel.view = [[DriftPanelView alloc] initWithFrame:NSZeroRect];
    g_panel.view.progress = -1;
    g_panel.view.hidden = YES;
    [window.contentView addSubview:g_panel.view];
    /* 20 updates a second; the game's event loop runs the run loop's default mode, a live resize the
     * tracking one */
    NSTimer *t = [NSTimer timerWithTimeInterval:0.05 target:g_panel selector:@selector(tick:) userInfo:nil repeats:YES];
    [[NSRunLoop mainRunLoop] addTimer:t forMode:NSRunLoopCommonModes];
}
