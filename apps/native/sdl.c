// Alternate Relay window. All SDL state belongs to the event loop thread.
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <SDL_ttf.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { ROWS = 32, FIXED = 10, PREVIEW = 256 };
static SDL_Window *window;
static SDL_Renderer *renderer;
static TTF_Font *font;
static int width, height, used, scroll, scroll_max;
static char room[64], names[3][64], note[256], rows[80][PREVIEW+1], message[2049], query[513];
static bool filtering, visible;
// Some X11 input methods emit a text event for a channel shortcut. Its
// keydown has already returned to Ruin when that event reaches this loop.
static SDL_Keycode channel_key;

enum { WHITE = 0xe9eff5, MUTED = 0x9caec2, TEAL = 0x65e5c4, INK = 0x10161f, PANEL = 0x1d2937 };
static struct Label {
    SDL_Texture *texture;
    char text[PREVIEW+1];
    int color, w, h, limit;
} cache[FIXED + ROWS];

static void release(struct Label *p) {
    if (p->texture) SDL_DestroyTexture(p->texture);
    p->texture = NULL;
}

static void discard(void) {
    for (size_t i = 0; i < FIXED + ROWS; ++i) release(&cache[i]);
}

static void close_window(void) {
    SDL_StopTextInput();
    discard();
    if (font) TTF_CloseFont(font);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    if (TTF_WasInit()) TTF_Quit();
    SDL_Quit();
}

bool rj_native_open_window(const char *title) {
    SDL_SetMainReady();
    const char *path = getenv("RUIN_FONT");
#ifdef _WIN32
    if (!path) path = "C:\\Windows\\Fonts\\segoeui.ttf";
#elif defined(__APPLE__)
    if (!path) path = "/System/Library/Fonts/Supplemental/Arial.ttf";
#else
    if (!path) path = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
#endif
    SDL_RendererInfo info;
    const char *driver = SDL_GetHint(SDL_HINT_RENDER_DRIVER);
    bool software = driver && SDL_strcasecmp(driver, "software") == 0;
    Uint32 requested = software ? SDL_RENDERER_SOFTWARE : SDL_RENDERER_ACCELERATED;
    // A window surface can otherwise load a 3D driver for presentation.
    if (software) SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");
    if (SDL_Init(SDL_INIT_VIDEO) || TTF_Init() || !(font = TTF_OpenFont(path, 16))) goto error;
    window = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              960, 620, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN);
    if (!window) goto error;
    SDL_SetWindowMinimumSize(window, 720, 460);
    renderer = SDL_CreateRenderer(window, -1, requested);
    if (!renderer || SDL_GetRendererInfo(renderer, &info)) goto error;
    if (!(info.flags & requested)) {
        SDL_SetError("The selected renderer does not support the requested mode");
        goto error;
    }
    fprintf(stderr, "Relay renderer %s\n", info.name);
    SDL_StartTextInput();
    return true;
error:
    fprintf(stderr, "Relay SDL error %s (font %s)\n", SDL_GetError(), path);
    close_window();
    return false;
}

static void box(int x, int y, int w, int h, int color) {
    SDL_Rect rect = {x, y, w, h};
    SDL_SetRenderDrawColor(renderer, color >> 16, (color >> 8) & 255, color & 255, 255);
    SDL_RenderFillRect(renderer, &rect);
}

// Upload only visible pixels. The temporary view borrows the rendered line,
// including its original pitch. Keep the final pixels for a scrolling editor.
static SDL_Texture *upload(SDL_Surface *s, int width, bool tail) {
    if (s->w <= width) return SDL_CreateTextureFromSurface(renderer, s);
    if (SDL_LockSurface(s) < 0) return NULL;
    int x = tail ? s->w - width : 0;
    uint8_t *start = (uint8_t *)s->pixels + (size_t)x * s->format->BytesPerPixel;
    SDL_Surface *view = SDL_CreateRGBSurfaceWithFormatFrom(start, width, s->h,
        s->format->BitsPerPixel, s->pitch, s->format->format);
    SDL_Texture *texture = view ? SDL_CreateTextureFromSurface(renderer, view) : NULL;
    SDL_FreeSurface(view);
    SDL_UnlockSurface(s);
    return texture;
}

// Reuse unchanged glyph textures. Clip a bounded UTF-8 preview per visible
// line and keep the end of the active editor in view.
static void label(int slot, int x, int y, int w, const char *text, int color, bool tail) {
    struct Label *p = &cache[slot];
    if (!*text || w < 1) {
        release(p);
        return;
    }
    size_t n = strlen(text);
    if (n > PREVIEW && tail) {
        text += n - PREVIEW;
        while ((*text & 0xc0) == 0x80) ++text;
        n = strlen(text);
    }
    // Non-editor sources are bounded at ingestion.
    if (!p->texture || p->limit != w || p->color != color || strcmp(text, p->text)) {
        release(p);
        if (n > PREVIEW) return;
        p->limit = w;
        memcpy(p->text, text, n);
        p->text[n] = 0;
        p->color = color;
        SDL_Color rgb = {color >> 16, (color >> 8) & 255, color & 255, 255};
        SDL_Surface *s = TTF_RenderUTF8_Blended(font, p->text, rgb);
        if (!s) return;
        p->w = s->w < w ? s->w : w;
        p->h = s->h;
        p->texture = upload(s, w, tail);
        SDL_FreeSurface(s);
        if (!p->texture) return;
    }
    SDL_Rect dst = {x, y - p->h/2, p->w, p->h};
    SDL_RenderCopy(renderer, p->texture, NULL, &dst);
}

static void paint(void) {
    SDL_GetWindowSize(window, &width, &height);
    int w = width, h = height;
    int lines = (h - 180) / 42;
    if (lines > ROWS) lines = ROWS;
    if (lines < 1) lines = 1;
    scroll_max = used > lines ? used - lines : 0;
    if (scroll > scroll_max) scroll = scroll_max;
    if (scroll < 0) scroll = 0;
    box(0, 0, w, h, 0x151e2a);
    box(0, 0, 188, h, INK);
    label(0, 24, 36, 140, "R E L A Y", TEAL, false);
    label(1, 24, 85, 140, "Channels", MUTED, false);
    for (int i = 0; i < 3; ++i) {
        bool active = !strcmp(names[i], room);
        if (active) {
            box(12, 104+i*48, 164, 44, 0x173b40);
            box(12, 104+i*48, 3, 44, TEAL);
        }
        label(2+i, 28, 126+i*48, 140, names[i], active ? TEAL : WHITE, false);
    }
    char heading[96];
    snprintf(heading, sizeof heading, "%s   /   %d", room, used);
    label(5, 212, 36, w-510, heading, WHITE, false);
    box(w-282, 16, 258, 40, PANEL);
    label(6, w-270, 36, 234, *query ? query : "Search messages", *query ? WHITE : MUTED, true);
    // A row keeps its slot when its position in the viewport changes.
    // The visible range has at most ROWS entries, so no two slots alias.
    for (int i = 0; i < ROWS; ++i) {
        int row = scroll + i, slot = FIXED + row % ROWS;
        if (i >= lines || row >= used) {
            release(&cache[slot]);
            continue;
        }
        box(212, 74+i*42, 3, 28, 0x345465);
        label(slot, 228, 88+i*42, w-252, rows[row], WHITE, false);
    }
    label(7, 212, h-90, w-236, note, MUTED, false);
    box(212, h-68, w-336, 46, PANEL);
    label(8, 226, h-45, w-364, *message ? message : "Write a message", *message ? WHITE : MUTED, true);
    if (filtering) box(w-282, 54, 258, 2, TEAL);
    else box(212, h-24, w-336, 2, TEAL);
    box(w-112, h-68, 88, 46, TEAL);
    label(9, w-85, h-45, 54, "Post", INK, false);
    SDL_RenderPresent(renderer);
    if (!visible) { SDL_ShowWindow(window); visible = true; }
}
void rj_native_add_channel(const char *s, uint64_t id) {
    if (id < 3) snprintf(names[id], sizeof names[id], "%s", s);
}

void rj_native_heading(const char *name, uint64_t count) {
    char title[160];
    snprintf(room, sizeof room, "%s", name);
    snprintf(title, sizeof title, "Relay / %s / %" PRIu64, room, count);
    SDL_SetWindowTitle(window, title);
}

void rj_native_status(const char *text) { snprintf(note, sizeof note, "%s", text); }
void rj_native_clear_rows(void) { used = 0; scroll = 0; }

bool rj_native_add_row(uint8_t *data, uint64_t cap, uint64_t n) {
    if (used == 80 || n > cap || n > 2048 || memchr(data, 0, n)) return false;
    // Validate the entire input above, then retain only the single-line preview.
    if (n > PREVIEW) {
        n = PREVIEW;
        while (n && (data[n] & 0xc0) == 0x80) --n;
    }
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

// A printable key is followed by SDL_TEXTINPUT. Only the latter changes
// the draft. Reserve non-negative results for the Ruin event loop.
enum { UNCHANGED = -2, REPAINT = -1 };

static int keydown(SDL_Keysym key) {
    channel_key = 0;
    if (key.mod & (KMOD_CTRL | KMOD_GUI)) {
        if (key.sym == SDLK_q) return 0;
        if (key.sym == SDLK_f && !filtering) { filtering = true; return REPAINT; }
        if (key.sym >= SDLK_1 && key.sym <= SDLK_3) {
            filtering = false;
            channel_key = key.sym;
            return 3 + (key.sym - SDLK_1);
        }
    } else if (key.sym == SDLK_ESCAPE) {
        query[0] = 0;
        filtering = false;
        return 2;
    } else if (key.sym == SDLK_TAB) {
        filtering = !filtering;
        return REPAINT;
    }
    else if (key.sym == SDLK_RETURN || key.sym == SDLK_KP_ENTER) return filtering ? 2 : 1;
    else if (key.sym == SDLK_BACKSPACE) {
        char *s = filtering ? query : message;
        size_t n = strlen(s);
        if (n) {
            do { --n; } while (n && (s[n] & 0xc0) == 0x80);
            s[n] = 0;
            return filtering ? 2 : REPAINT;
        }
    }
    return UNCHANGED;
}

uint64_t rj_native_wait_event(void) {
    paint();
    SDL_Event e;
    while (SDL_WaitEvent(&e)) {
        int result = REPAINT;
        switch (e.type) {
        case SDL_QUIT: result = 0; break;
        case SDL_RENDER_DEVICE_RESET: discard(); break;
        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) channel_key = 0;
            if (e.window.event == SDL_WINDOWEVENT_CLOSE) result = 0;
            else if (e.window.event != SDL_WINDOWEVENT_EXPOSED &&
                     e.window.event != SDL_WINDOWEVENT_SIZE_CHANGED) continue;
            break;
        case SDL_KEYDOWN:
            result = keydown(e.key.keysym);
            if (result == UNCHANGED) continue;
            break;
        case SDL_KEYUP:
            if (e.key.keysym.sym == channel_key) channel_key = 0;
            continue;
        case SDL_TEXTINPUT: {
            SDL_Keycode shortcut = channel_key;
            channel_key = 0;
            if (shortcut && e.text.text[0] == shortcut && !e.text.text[1]) continue;
            char *s = filtering ? query : message;
            size_t n = strlen(s), extra = strlen(e.text.text);
            if (!extra || n + extra >= (filtering ? sizeof query : sizeof message)) continue;
            memcpy(s+n, e.text.text, extra+1);
            if (filtering) result = 2;
            break;
        }
        case SDL_MOUSEWHEEL:
            if (e.wheel.y > 0 && scroll > 0) scroll -= 3;
            else if (e.wheel.y < 0 && scroll < scroll_max) scroll += 3;
            else continue;
            break;
        case SDL_MOUSEBUTTONDOWN: {
            if (e.button.button != SDL_BUTTON_LEFT) continue;
            int x = e.button.x, y = e.button.y;
            if (x < 188 && y >= 104 && y < 248) {
                filtering = false;
                result = 3 + (y-104)/48;
            } else if (x >= width-112 && x < width-24 && y >= height-68 && y < height-22)
                result = 1;
            else {
                bool search = y < 65 && x >= width-282;
                if (search == filtering) continue;
                filtering = search;
            }
            break;
        }
        default: continue;
        }
        if (!result) break;
        if (result > 0) return (uint64_t)result;
        paint();
    }
    close_window();
    return 0;
}
