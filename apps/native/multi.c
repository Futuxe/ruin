// One event loop, explicit request slots, no callbacks into Ruin. No pointer
// into a Ruin buffer survives a native call. libcurl copies CURLOPT_URL.
#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>

enum { SLOTS = 8, LIMIT = 32768 };
struct request {
    CURL *easy;
    uint8_t *bytes;
    size_t used;
    int64_t result;
    bool full;
};
static struct request slots[SLOTS];
static CURLM *pool;

static size_t receive(char *src, size_t width, size_t count, void *ctx) {
    struct request *r = ctx;
    if (width && count > (LIMIT - r->used) / width) {
        r->full = true;
        return 0;
    }
    size_t n = count * width;
    if (n) memcpy(r->bytes + r->used, src, n);
    r->used += n;
    return n;
}

static void release(struct request *r) {
    curl_easy_cleanup(r->easy);
    free(r->bytes);
    *r = (struct request){0};
}

bool rj_native_net_open(void) {
    if (pool || curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return false;
    pool = curl_multi_init();
    if (!pool) curl_global_cleanup();
    return pool != NULL;
}

bool rj_native_net_start(uint64_t slot, const char *url) {
    if (!pool || slot >= SLOTS || slots[slot].easy) return false;
    struct request *r = &slots[slot];
    CURL *h = r->easy = curl_easy_init();
    if (!h) return false;
    r->bytes = malloc(LIMIT);
    if (!r->bytes ||
        curl_easy_setopt(h, CURLOPT_URL, url) ||
        curl_easy_setopt(h, CURLOPT_PROTOCOLS_STR, "http,https") ||
        curl_easy_setopt(h, CURLOPT_DISALLOW_USERNAME_IN_URL, 1L) ||
        curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT_MS, 4000L) ||
        curl_easy_setopt(h, CURLOPT_TIMEOUT_MS, 12000L) ||
        curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, receive) ||
        curl_easy_setopt(h, CURLOPT_WRITEDATA, r) ||
        curl_multi_add_handle(pool, h) != CURLM_OK) {
        release(r);
        return false;
    }
    return true;
}

static int64_t advance(int *running) {
    if (curl_multi_perform(pool, running) != CURLM_OK) return -1;
    int left;
    int64_t completed = 0;
    CURLMsg *msg;
    while ((msg = curl_multi_info_read(pool, &left))) {
        if (msg->msg != CURLMSG_DONE) continue;
        for (int i = 0; i < SLOTS; ++i) {
            struct request *r = &slots[i];
            if (r->easy != msg->easy_handle) continue;
            long code = 0;
            if (r->full) r->result = -2;
            else if (msg->data.result != CURLE_OK ||
                     curl_easy_getinfo(r->easy, CURLINFO_RESPONSE_CODE, &code) || code <= 0)
                r->result = -1;
            else r->result = code;
            ++completed;
            break;
        }
    }
    return completed;
}

int64_t rj_native_net_poll(uint64_t timeout_ms) {
    if (!pool || timeout_ms > 12000) return -1;
    int running = 0;
    int64_t n = advance(&running);
    if (n || !timeout_ms || !running) return n;
    if (curl_multi_poll(pool, NULL, 0, (int)timeout_ms, NULL) != CURLM_OK) return -1;
    return advance(&running);
}

int64_t rj_native_net_status(uint64_t slot) {
    return slot < SLOTS && slots[slot].easy ? slots[slot].result : -1;
}

int64_t rj_native_net_read(uint64_t slot, uint8_t *dst, uint64_t cap) {
    if (slot >= SLOTS) return -1;
    struct request *r = &slots[slot];
    if (r->result < 200 || r->result >= 300 || r->used > cap) return -1;
    if (r->used) memcpy(dst, r->bytes, r->used);
    return (int64_t)r->used;
}

bool rj_native_net_cancel(uint64_t slot) {
    if (!pool || slot >= SLOTS || !slots[slot].easy) return false;
    if (curl_multi_remove_handle(pool, slots[slot].easy) != CURLM_OK) return false;
    release(&slots[slot]);
    return true;
}

void rj_native_net_close(void) {
    if (!pool) return;
    for (int i = 0; i < SLOTS; ++i) rj_native_net_cancel(i);
    curl_multi_cleanup(pool);
    for (int i = 0; i < SLOTS; ++i) if (slots[i].easy) release(&slots[i]);
    curl_global_cleanup();
    pool = NULL;
}
