/* photo_mac.m -- the Mac side of photo mode (photo.c): the mouse, the app
 * menu's Photo Mode items, the help panel over the game, and the pictures.
 * Off unless NFSU2_PHOTO=1 (the launcher's "Photo mode" switch).
 *
 * The pictures: the frame as it goes to the screen, copied on the GPU right
 * before it is presented (metal.m calls photo_capture_frame), then written as
 * a PNG off the main thread to Application Support/NFSU2/Screenshots
 * (NFSU2_APPSUPPORT=<dir> in place of Application Support/NFSU2), a new
 * file each time.  The help panel is a view over the game's, so it is never
 * in them.  The launcher's Screenshots window shows that folder.
 *
 * The camera itself (photo.c) is ported from th0mk's nfsu2-web
 * runtime/photo.c (MIT). */
#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <ImageIO/ImageIO.h>
#include <pthread.h>
#include <stdatomic.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <time.h>

int photo_enabled(void);
int photo_status(float *fov, float *roll);
void photo_input(int cmd, int a, int b);
enum { PH_OPEN = 1, PH_DRAG = 5, PH_PAN = 6, PH_DOLLY = 7, PH_MODE = 10, PH_RESET = 11 };
enum { ST_CAN = 1, ST_ON = 2, ST_FREE = 4 };

static atomic_int g_want, g_busy;          /* a picture asked for; how many are being copied or written */
#define MAX_BUSY 4
static NSWindow *g_window;
static NSString *g_notice;                 /* the last picture's outcome, and when */
static double g_notice_at;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static double now(void){ return NSProcessInfo.processInfo.systemUptime; }
static void notice(NSString *s){ pthread_mutex_lock(&g_lock); g_notice = s; g_notice_at = now(); pthread_mutex_unlock(&g_lock); }

/* any thread: the next frame becomes a picture */
void photo_capture_request(void){ atomic_store(&g_want, 1); }

/* The folder, made if it is not there; never through a symbolic link. */
static int open_folder(NSString **path){
    const char *env = getenv("NFSU2_APPSUPPORT");
    NSString *base = env && *env ? [NSString stringWithUTF8String:env]
                   : [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support/NFSU2"];
    if (!base.isAbsolutePath || ![NSFileManager.defaultManager createDirectoryAtPath:base withIntermediateDirectories:YES
                                                                          attributes:nil error:NULL]) return -1;
    int parent = open(base.fileSystemRepresentation, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (parent < 0) return -1;
    if (mkdirat(parent, "Screenshots", 0755) && errno != EEXIST){ close(parent); return -1; }
    int dir = openat(parent, "Screenshots", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    close(parent);
    *path = [base stringByAppendingPathComponent:@"Screenshots"];
    return dir;
}

/* BGRA pixels -> a new PNG in the folder ("NFSU2 2026-10-31 at 14.05.09.png", "... (2).png" ...) */
static int save_png(const void *px, size_t w, size_t h, size_t stride, char *out, size_t cap){ @autoreleasepool {
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef cg = CGBitmapContextCreate((void *)px, w, h, 8, stride, cs, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(cs);
    if (!cg) return 0;
    CGImageRef img = CGBitmapContextCreateImage(cg);
    CGContextRelease(cg);
    if (!img) return 0;
    NSMutableData *png = [NSMutableData data];
    CGImageDestinationRef dst = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)png, CFSTR("public.png"), 1, NULL);
    BOOL done = NO;
    if (dst){ CGImageDestinationAddImage(dst, img, NULL); done = CGImageDestinationFinalize(dst); CFRelease(dst); }
    CGImageRelease(img);
    if (!done) return 0;
    NSString *folder = nil;
    int dir = open_folder(&folder);
    if (dir < 0) return 0;
    char stamp[64]; time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
    strftime(stamp, sizeof stamp, "NFSU2 %Y-%m-%d at %H.%M.%S", &tm);
    char name[96]; int fd = -1;
    for (int i = 1; i < 100 && fd < 0; i++){
        if (i == 1) snprintf(name, sizeof name, "%s.png", stamp); else snprintf(name, sizeof name, "%s (%d).png", stamp, i);
        fd = openat(dir, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
        if (fd < 0 && errno != EEXIST) break;
    }
    if (fd < 0){ close(dir); return 0; }
    const uint8_t *b = png.bytes; size_t left = png.length; int good = 1;
    while (left){
        ssize_t n = write(fd, b, left);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0){ good = 0; break; }
        left -= (size_t)n; b += n;
    }
    if (close(fd)) good = 0;
    if (!good) unlinkat(dir, name, 0);
    close(dir);
    if (good) snprintf(out, cap, "%s/%s", folder.fileSystemRepresentation, name);
    return good;
} }

/* metal.m, the presenter: the frame about to be presented (tex) into a picture, if one was asked for */
void photo_capture_frame(id<MTLCommandBuffer> cb, id<MTLTexture> tex){
    if (!atomic_load(&g_want) || !cb || !tex) return;
    if (tex.pixelFormat != MTLPixelFormatBGRA8Unorm && tex.pixelFormat != MTLPixelFormatBGRA8Unorm_sRGB) return;
    if (atomic_load(&g_busy) >= MAX_BUSY) return;      /* (waits for one to be written) */
    atomic_store(&g_want, 0);
    atomic_fetch_add(&g_busy, 1);
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:tex.pixelFormat
                                    width:tex.width height:tex.height mipmapped:NO];
    td.storageMode = MTLStorageModeShared; td.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> copy = [tex.device newTextureWithDescriptor:td];
    id<MTLBlitCommandEncoder> bl = copy ? [cb blitCommandEncoder] : nil;
    if (!bl){ atomic_fetch_sub(&g_busy, 1); notice(@"The picture could not be taken."); return; }
    [bl copyFromTexture:tex sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
             sourceSize:MTLSizeMake(tex.width, tex.height, 1) toTexture:copy destinationSlice:0
       destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    [bl endEncoding];
    notice(@"Saving the picture...");
    [cb addCompletedHandler:^(id<MTLCommandBuffer> done){
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            char path[1024] = "";
            int saved = 0;
            if (done.status == MTLCommandBufferStatusCompleted){
                size_t stride = copy.width * 4, bytes = stride * copy.height;
                void *px = malloc(bytes);
                if (px){
                    [copy getBytes:px bytesPerRow:stride fromRegion:MTLRegionMake2D(0, 0, copy.width, copy.height) mipmapLevel:0];
                    saved = save_png(px, copy.width, copy.height, stride, path, sizeof path);
                    free(px);
                }
            }
            notice(saved ? @"Picture saved to Screenshots." : @"The picture could not be saved.");
            if (saved) fprintf(stderr, "[photo] screenshot %zux%zu saved -> %s\n", (size_t)copy.width, (size_t)copy.height, path);
            else fprintf(stderr, "[photo] screenshot FAILED\n");
            atomic_fetch_sub(&g_busy, 1);
        });
    }];
}

/* metal.m's event loop, before its own handling: in photo mode the mouse moves the camera, not the game's pointer.
 * 1: the event was taken. */
int photo_event(NSEvent *ev){
    if (!g_window || !(photo_status(NULL, NULL) & ST_ON)) return 0;
    NSEventType t = ev.type;
    int drag = t == NSEventTypeLeftMouseDragged || t == NSEventTypeRightMouseDragged || t == NSEventTypeOtherMouseDragged;
    int wheel = t == NSEventTypeScrollWheel;
    int press = t == NSEventTypeLeftMouseDown || t == NSEventTypeRightMouseDown || t == NSEventTypeOtherMouseDown;
    if (!drag && !wheel && !press) return 0;
    if (ev.window != g_window || !NSPointInRect(ev.locationInWindow, g_window.contentView.frame)) return 0;
    if (drag){
        CGFloat h = MAX(1, g_window.contentView.bounds.size.height);
        photo_input(t == NSEventTypeLeftMouseDragged ? PH_DRAG : PH_PAN, (int)(ev.deltaX * 10000 / h), (int)(ev.deltaY * 10000 / h));
    }
    if (wheel) photo_input(PH_DOLLY, (int)((ev.hasPreciseScrollingDeltas ? ev.scrollingDeltaY / 10.0 : ev.scrollingDeltaY) * 1000), 0);
    return 1;
}

/* ---- the help panel ----------------------------------------------------------------- */
@interface PhotoPanel : NSView
@property (copy) NSString *text;
@end
@implementation PhotoPanel
- (NSView *)hitTest:(NSPoint)p { (void)p; return nil; }
- (void)drawRect:(NSRect)r {
    (void)r;
    if (!self.text.length) return;
    [[NSColor colorWithWhite:0.04 alpha:0.8] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:self.bounds xRadius:10 yRadius:10] fill];
    [self.text drawInRect:NSInsetRect(self.bounds, 14, 10)
           withAttributes:@{NSFontAttributeName: [NSFont monospacedDigitSystemFontOfSize:13 weight:NSFontWeightMedium],
                            NSForegroundColorAttributeName: NSColor.whiteColor}];
}
@end
static PhotoPanel *g_panel;

/* metal.m's draw loop, on the main thread: the panel as photo mode is */
void photo_pump(void){
    if (!g_panel) return;
    float fov = 0, roll = 0;
    int st = photo_status(&fov, &roll);
    pthread_mutex_lock(&g_lock); NSString *n = g_notice; double at = g_notice_at; pthread_mutex_unlock(&g_lock);
    int fresh = n && now() - at < 3.0;
    NSRect b = g_window.contentView.bounds;
    NSString *text = nil; CGFloat h = 0;
    if (st & ST_ON){
        text = [NSString stringWithFormat:@"PHOTO MODE - %@ camera     field of view %.1f     tilt %.1f\n"
                    "WASD move | E / Q up / down | arrows turn | Shift faster\n"
                    "Mouse: drag turn | right drag pan | scroll closer\n"
                    "[ / ] field of view | Z / C tilt | Tab orbit / free | R reset\n"
                    "F12 or Space save picture | Esc back to the game\n"
                    "Controller: sticks move / turn | LB / RB down / up | triggers distance\n"
                    "A save | B back | X camera | Y reset | d-pad field of view / tilt\n%@",
                    (st & ST_FREE) ? @"free" : @"orbit", fov, roll, fresh ? n : @""];
        h = 158;
    } else if (fresh){ text = n; h = 38; }
    g_panel.hidden = !text;
    if (!text) return;
    g_panel.frame = NSMakeRect(16, 16, MAX(0, MIN(text.length > 60 ? 660 : 300, b.size.width - 32)), h);
    if (![g_panel.text isEqualToString:text]){ g_panel.text = text; g_panel.needsDisplay = YES; }
}

/* ---- the app menu ------------------------------------------------------------------- */
@interface PhotoMenu : NSObject <NSMenuItemValidation>
@end
@implementation PhotoMenu
- (void)open:(id)s    { (void)s; photo_input(PH_OPEN, 1, 0); }
- (void)capture:(id)s { (void)s; photo_capture_request(); }
- (void)mode:(id)s    { (void)s; photo_input(PH_MODE, 2, 0); }
- (void)reset:(id)s   { (void)s; photo_input(PH_RESET, 0, 0); }
- (void)close:(id)s   { (void)s; photo_input(PH_OPEN, 0, 0); }
- (BOOL)validateMenuItem:(NSMenuItem *)it {
    int st = photo_status(NULL, NULL);
    if (it.action == @selector(capture:)) return YES;
    if (it.action == @selector(open:)) return (st & ST_CAN) != 0;
    return (st & ST_ON) != 0;
}
@end
static PhotoMenu *g_menu;

/* metal.m's menu setup: a Photo Mode submenu in the app menu, and the help panel over the game's view */
void photo_menu_install(NSMenu *appMenu, NSWindow *win){
    if (!photo_enabled() || g_menu) return;
    g_window = win; g_menu = [PhotoMenu new];
    NSMenu *sub = [[NSMenu alloc] initWithTitle:@"Photo Mode"];
    NSString *titles[] = { @"Enter Photo Mode", @"Save Picture (F12)", @"Switch Orbit / Free Camera", @"Reset Camera", @"Leave Photo Mode" };
    SEL acts[] = { @selector(open:), @selector(capture:), @selector(mode:), @selector(reset:), @selector(close:) };
    for (int i = 0; i < 5; i++){
        NSMenuItem *it = [[NSMenuItem alloc] initWithTitle:titles[i] action:acts[i] keyEquivalent:i == 0 ? @"p" : @""];
        if (i == 0) it.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift;
        it.target = g_menu;
        [sub addItem:it];
    }
    NSMenuItem *entry = [[NSMenuItem alloc] initWithTitle:@"Photo Mode" action:nil keyEquivalent:@""];
    entry.submenu = sub;
    NSInteger at = MAX(0, appMenu.numberOfItems - 2);     /* above the separator before Quit */
    [appMenu insertItem:[NSMenuItem separatorItem] atIndex:at];
    [appMenu insertItem:entry atIndex:at + 1];
    g_panel = [[PhotoPanel alloc] initWithFrame:NSZeroRect];
    g_panel.hidden = YES;
    [win.contentView addSubview:g_panel];
}
