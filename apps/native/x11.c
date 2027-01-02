// Alternate Relay adapter. Native X11 and Xft, no animation timer or worker thread.
#include <X11/Xft/Xft.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <inttypes.h>
#include <locale.h>
#include <stdio.h>
#include <string.h>

enum { BG, RAIL, CARD, TEXT, MUTED, ACCENT, INK, COLORS };
static const char *palette[] = {"#16191f","#101217","#252a33","#edf1fa","#abb6c9","#86e4cc","#132722"};
static Display *d;
static Window window;
static GC gc;
static Atom close_atom;
static XIM im;
static XIC ic;
static XftFont *body, *bold;
static XftColor color[COLORS];
static XftDraw *canvas;
static Pixmap back;
static int screen, w, h, scroll, scroll_max;
static char room[64], names[3][64], note[192], rows[80][2049];
static uint16_t scalars[80];
static unsigned used;
static char message[2049], query[513];
static bool filtering;

static void rect(int c, int x, int y, int width, int height) {
    if (width > 0 && height > 0) XftDrawRect(canvas, &color[c], x, y, width, height);
}

static void text(XftFont *font, int c, int x, int y, const char *s) {
    XftDrawStringUtf8(canvas, &color[c], font, x, y, (const FcChar8 *)s, (int)strlen(s));
}

// Split on UTF-8 scalar boundaries. The body uses a fixed-width font.
static size_t prefix(const char *s, int columns) {
    size_t i = 0;
    while (s[i] && columns-- > 0) {
        ++i;
        while ((s[i] & 0xc0) == 0x80) ++i;
    }
    return i;
}

static void field(int x, int y, int width, bool active, const char *s, const char *hint) {
    rect(CARD, x, y, width, 42);
    int chars = (width - 32) / body->max_advance_width;
    size_t start = strlen(s);
    while (start && chars-- > 0) {
        do { --start; } while (start && (s[start] & 0xc0) == 0x80);
    }
    text(body, *s ? TEXT : MUTED, x + 12, y + 26, *s ? s + start : hint);
    if (active) rect(ACCENT, x, y + 40, width, 2);
}

static void present(int x, int y, int width, int height) {
    XCopyArea(d, back, window, gc, x, y, width, height, x, y);
    XFlush(d);
}

static void composer(void) {
    field(214, h - 65, w - 350, !filtering, message, "Write a message...");
}

static void paint(void) {
    rect(BG, 0, 0, w, h);
    rect(RAIL, 0, 0, 190, h);
    text(bold, ACCENT, 24, 46, "Relay");
    text(body, MUTED, 24, 88, "LOCAL CHANNELS");
    for (int i = 0; i < 3; ++i) {
        int y = 104 + i * 48;
        bool active = !strcmp(names[i], room);
        if (active) {
            rect(CARD, 14, y, 162, 40);
            rect(ACCENT, 14, y, 3, 40);
        }
        text(body, active ? ACCENT : MUTED, 31, y + 25, names[i]);
    }
    text(bold, TEXT, 214, 46, room);
    field(w - 313, 18, 289, filtering, query, "Search recent messages");
    XRectangle clip = {214, 80, (unsigned short)(w - 238), (unsigned short)(h - 194)};
    XftDrawSetClipRectangles(canvas, 0, 0, &clip, 1);
    int y = 80 - scroll, columns = (w - 278) / body->max_advance_width;
    if (columns < 1) columns = 1;
    for (unsigned i = 0; i < used; ++i) {
        // Even an empty message occupies one line. Keep the exact scroll extent
        // without walking the UTF-8 bytes of cards outside the viewport.
        int lines = scalars[i] ? (scalars[i] + columns - 1) / columns : 1;
        int top = y, card = 28 + lines * 22;
        y += card + 8;
        if (top + card <= 80 || top >= h - 114) continue;
        rect(CARD, 214, top, w - 238, card);
        const char *s = rows[i];
        for (int line = top + 14; line < top + card - 14 && line < h - 114; line += 22) {
            size_t n = prefix(s, columns);
            if (line + 22 > 80)
                XftDrawStringUtf8(canvas, &color[TEXT], body, 232, line + 15,
                                  (const FcChar8 *)s, (int)n);
            s += n;
        }
        rect(ACCENT, 214, top, 2, card);
    }
    XftDrawSetClip(canvas, NULL);
    scroll_max = y + scroll - (h - 114);
    if (scroll_max < 0) scroll_max = 0;
    text(body, MUTED, 214, h - 86, note);
    composer();
    rect(ACCENT, w - 121, h - 65, 97, 42);
    text(body, INK, w - 90, h - 39, "Post");
    present(0, 0, w, h);
}

static void resize(int width, int height) {
    if (width == w && height == h) return;
    if (canvas) XftDrawDestroy(canvas);
    if (back) XFreePixmap(d, back);
    w = width < 670 ? 670 : width > 4096 ? 4096 : width;
    h = height < 360 ? 360 : height > 2160 ? 2160 : height;
    scroll = 0;
    back = XCreatePixmap(d, window, w, h, DefaultDepth(d, screen));
    canvas = XftDrawCreate(d, back, DefaultVisual(d, screen), DefaultColormap(d, screen));
}

static void shutdown_ui(void) {
    if (ic) XDestroyIC(ic);
    if (im) XCloseIM(im);
    if (canvas) XftDrawDestroy(canvas);
    if (back) XFreePixmap(d, back);
    if (body) XftFontClose(d, body);
    if (bold) XftFontClose(d, bold);
    if (window) XDestroyWindow(d, window);
    XCloseDisplay(d);
}

bool rj_native_open_window(const char *title) {
    setlocale(LC_CTYPE, "");
    XSetLocaleModifiers("");
    d = XOpenDisplay(NULL);
    if (!d) return false;
    screen = DefaultScreen(d);
    gc = DefaultGC(d, screen);
    body = XftFontOpenName(d, screen, "monospace:pixelsize=14");
    bold = XftFontOpenName(d, screen, "sans:bold:pixelsize=24");
    if (!body || !bold || body->max_advance_width <= 0) {
        shutdown_ui();
        return false;
    }
    for (int i = 0; i < COLORS; ++i) {
        if (!XftColorAllocName(d, DefaultVisual(d, screen), DefaultColormap(d, screen),
                               palette[i], &color[i])) {
            shutdown_ui();
            return false;
        }
    }
    window = XCreateSimpleWindow(d, RootWindow(d, screen), 0, 0, 920, 600, 0, 0, color[BG].pixel);
    XSizeHints hints = {.flags = PMinSize, .min_width = 670, .min_height = 360};
    XSetWMNormalHints(d, window, &hints);
    XStoreName(d, window, title);
    close_atom = XInternAtom(d, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(d, window, &close_atom, 1);
    XSelectInput(d, window, ExposureMask | StructureNotifyMask | KeyPressMask | ButtonPressMask |
                             FocusChangeMask);
    im = XOpenIM(d, NULL, NULL, NULL);
    if (im) ic = XCreateIC(im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                            XNClientWindow, window, XNFocusWindow, window, NULL);
    resize(920, 600);
    XMapWindow(d, window);
    return true;
}

void rj_native_add_channel(const char *s, uint64_t id) {
    if (id < 3) snprintf(names[id], sizeof names[id], "%s", s);
}

void rj_native_heading(const char *name, uint64_t count) {
    char title[160];
    snprintf(room, sizeof room, "%s", name);
    snprintf(title, sizeof title, "Relay / %s / %" PRIu64, room, count);
    XStoreName(d, window, title);
}

void rj_native_status(const char *text) { snprintf(note, sizeof note, "%s", text); }
void rj_native_clear_rows(void) { used = 0; scroll = 0; }

bool rj_native_add_row(uint8_t *data, uint64_t cap, uint64_t n) {
    if (used == 80 || n > cap || n > 2048 || memchr(data, 0, n)) return false;
    // Match prefix(): the first byte starts a group even for malformed input.
    uint16_t count = n != 0;
    for (size_t i = 1; i < n; ++i) count += (data[i] & 0xc0) != 0x80;
    scalars[used] = count;
    memcpy(rows[used], data, n);
    rows[used++][n] = 0;
    return true;
}

uint64_t rj_native_input(bool filter, uint8_t *dst, uint64_t cap) {
    const char *s = filter ? query : message;
    size_t n = strlen(s);
    if (n > cap) return 0;
    memcpy(dst, s, n);
    return n;
}

void rj_native_reset_entry(void) {
    query[0] = message[0] = 0;
    filtering = false;
}

// Non-negative results cross the Ruin event boundary.
enum { UNCHANGED = -3, DRAFT = -2, REPAINT = -1 };

static int keyboard(XKeyEvent *key) {
    KeySym sym = NoSymbol;
    Status status = 0;
    char data[64];
    int n = ic ? Xutf8LookupString(ic, key, data, sizeof data, &sym, &status)
               : XLookupString(key, data, sizeof data, &sym, NULL);
    if (status == XBufferOverflow || n < 0 || (size_t)n > sizeof data) return UNCHANGED;
    if (key->state & ControlMask) {
        if (sym == XK_q) return 0;
        if (sym == XK_f && !filtering) { filtering = true; return REPAINT; }
        if (sym >= XK_1 && sym <= XK_3) { filtering = false; return 3 + (int)(sym - XK_1); }
        return UNCHANGED;
    }
    if (sym == XK_Escape) { query[0] = 0; filtering = false; return 2; }
    if (sym == XK_Tab) { filtering = !filtering; return REPAINT; }
    if (sym == XK_Return || sym == XK_KP_Enter) return filtering ? 2 : 1;
    char *s = filtering ? query : message;
    size_t size = strlen(s);
    if (sym == XK_BackSpace && size) {
        do { --size; } while (size && (s[size] & 0xc0) == 0x80);
        s[size] = 0;
    } else if (n && (unsigned char)data[0] >= 32 && (ic || (unsigned char)data[0] < 128) &&
               size + (size_t)n < (filtering ? sizeof query : sizeof message)) {
        memcpy(s + size, data, (size_t)n);
        s[size + n] = 0;
    } else return UNCHANGED;
    return filtering ? 2 : DRAFT;
}

uint64_t rj_native_wait_event(void) {
    paint();
    for (;;) {
        XEvent e;
        XNextEvent(d, &e);
        if (XFilterEvent(&e, None)) continue;
        int result = REPAINT;
        switch (e.type) {
            case FocusIn: if (ic) XSetICFocus(ic); continue;
            case FocusOut: if (ic) XUnsetICFocus(ic); continue;
            case ClientMessage:
                if ((Atom)e.xclient.data.l[0] != close_atom) continue;
                result = 0;
                break;
            case Expose:
                if (!e.xexpose.count) present(0, 0, w, h);
                continue;
            case ConfigureNotify:
                if (e.xconfigure.width == w && e.xconfigure.height == h) continue;
                resize(e.xconfigure.width, e.xconfigure.height);
                break;
            case KeyPress: result = keyboard(&e.xkey); break;
            case ButtonPress: {
                int x = e.xbutton.x, y = e.xbutton.y;
                int old_scroll = scroll;
                if (e.xbutton.button == 4) scroll = scroll > 70 ? scroll - 70 : 0;
                else if (e.xbutton.button == 5) scroll = scroll + 70 < scroll_max ? scroll + 70 : scroll_max;
                else if (e.xbutton.button == 1) {
                    if (x < 190 && y >= 104 && y < 248) {
                        filtering = false;
                        result = 3 + (y - 104) / 48;
                    } else if (y >= h - 65 && x >= w - 121) result = 1;
                    else {
                        bool search = y < 75 && x > w - 313;
                        if (search == filtering) continue;
                        filtering = search;
                    }
                } else continue;
                if (e.xbutton.button != 1 && scroll == old_scroll) continue;
                break;
            }
            default: continue;
        }
        if (result == 0) shutdown_ui();
        if (result >= 0) return (uint64_t)result;
        if (result == DRAFT) {
            composer();
            present(214, h - 65, w - 350, 42);
        } else if (result == REPAINT) paint();
    }
}
