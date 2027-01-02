// White-box checks for the bounded preview and texture lifecycle under Xvfb.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include "native/sdl.c"

static void check_visible(int first, int count) {
    for (int i = 0; i < ROWS; ++i) {
        struct Label *p = &cache[FIXED + (first + i) % ROWS];
        if (i < count) {
            int w, h;
            assert(p->texture && !strcmp(p->text, rows[first + i]));
            assert(SDL_QueryTexture(p->texture, NULL, NULL, &w, &h) == 0);
            assert(w == width - 252 && h > 0);
        } else assert(!p->texture);
    }
}

int main(void) {
    assert(keydown((SDL_Keysym){.sym = SDLK_a}) == UNCHANGED);
    assert(keydown((SDL_Keysym){.sym = SDLK_BACKSPACE}) == UNCHANGED);
    assert(keydown((SDL_Keysym){.sym = SDLK_TAB}) == REPAINT && filtering);
    assert(keydown((SDL_Keysym){.sym = SDLK_f, .mod = KMOD_CTRL}) == UNCHANGED);
    assert(keydown((SDL_Keysym){.sym = SDLK_ESCAPE}) == 2 && !filtering);
    strcpy(message, "a\xc3\xa9");
    assert(keydown((SDL_Keysym){.sym = SDLK_BACKSPACE}) == REPAINT && !strcmp(message, "a"));
    rj_native_reset_entry();
    uint8_t input[2049];
    memset(input, 'W', sizeof input);
    assert(!rj_native_add_row(input, 2047, 2048));
    assert(!rj_native_add_row(input, sizeof input, 2049));
    input[1000] = 0;
    assert(!rj_native_add_row(input, sizeof input, 2048));
    input[1000] = 'W';
    assert(!used);
    for (int start = PREVIEW - 4; start <= PREVIEW; ++start) {
        memcpy(input + start, "\xf0\x9f\x8c\x8d", 4);
        assert(rj_native_add_row(input, sizeof input, 2048));
        size_t kept = start == PREVIEW - 4 ? PREVIEW : start;
        assert(strlen(rows[used - 1]) == kept && !memcmp(rows[used - 1], input, kept));
        memset(input + start, 'W', 4);
    }
    assert(rj_native_add_row(input, 0, 0) && !rows[used - 1][0]);
    rj_native_clear_rows();
    for (int i = 0; i < 80; ++i) {
        input[0] = 'A' + i / 10;
        input[1] = '0' + i % 10;
        assert(rj_native_add_row(input, sizeof input, 2048));
    }
    assert(!rj_native_add_row(input, sizeof input, 1));
    assert(rj_native_open_window("Relay test"));
    paint();
    int count = (height - 180) / 42;
    check_visible(0, count);
    SDL_Texture *same = cache[FIXED+3].texture;
    scroll = 3;
    paint();
    check_visible(3, count);
    assert(cache[FIXED+3].texture == same);
    scroll = ROWS - 1;
    paint();
    check_visible(scroll, count);
    discard();
    check_visible(0, 0);
    paint();
    check_visible(scroll, count);
    rj_native_clear_rows();
    paint();
    check_visible(0, 0);

    // Reproduce a Ctrl+1 text echo, then a real press of the same digit.
    strcpy(message, "draft");
    SDL_Event shortcut = {.type = SDL_KEYDOWN};
    shortcut.key.keysym = (SDL_Keysym){.sym = SDLK_1, .mod = KMOD_CTRL};
    SDL_Event digit = {.type = SDL_TEXTINPUT};
    strcpy(digit.text.text, "1");
    assert(SDL_PushEvent(&shortcut) == 1);
    assert(SDL_PushEvent(&digit) == 1);
    shortcut.key.keysym.mod = 0;
    assert(SDL_PushEvent(&shortcut) == 1);
    assert(SDL_PushEvent(&digit) == 1);
    shortcut.key.keysym.sym = SDLK_RETURN;
    assert(SDL_PushEvent(&shortcut) == 1);
    assert(rj_native_wait_event() == 3);
    assert(rj_native_wait_event() == 1 && !strcmp(message, "draft1"));
    close_window();
    return 0;
}
