// One blocking libcurl session. Reuse the handle for successive calls.
// Only a direct HTTP(S) response is accepted. No redirect or credential handling.
#include <curl/curl.h>
#include <string.h>

static CURL *client;
static long status;
struct Body {
    uint8_t *dst;
    size_t used, capacity;
    bool full;
};

static size_t receive(char *src, size_t width, size_t count, void *ctx) {
    struct Body *body = ctx;
    if (width && count > (body->capacity - body->used) / width) {
        body->full = true;
        return 0;
    }
    size_t size = width * count;
    if (size) memcpy(body->dst + body->used, src, size);
    body->used += size;
    return size;
}

void rj_native_http_close(void) {
    if (!client) return;
    curl_easy_cleanup(client);
    curl_global_cleanup();
    client = NULL;
}

bool rj_native_http_open(void) {
    if (client || curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return false;
    client = curl_easy_init();
    if (!client) {
        curl_global_cleanup();
        return false;
    }
    if (curl_easy_setopt(client, CURLOPT_PROTOCOLS_STR, "http,https") ||
        curl_easy_setopt(client, CURLOPT_DISALLOW_USERNAME_IN_URL, 1L) ||
        curl_easy_setopt(client, CURLOPT_CONNECTTIMEOUT_MS, 4000L) ||
        curl_easy_setopt(client, CURLOPT_TIMEOUT_MS, 12000L) ||
        curl_easy_setopt(client, CURLOPT_WRITEFUNCTION, receive)) {
        rj_native_http_close();
        return false;
    }
    return true;
}

uint64_t rj_native_http_status(void) {
    return status > 0 ? (uint64_t)status : 0;
}

int64_t rj_native_http_get(const char *url, uint8_t *dst, uint64_t cap) {
    status = 0;
    if (!client || cap > SIZE_MAX || cap > INT64_MAX) return -1;
    struct Body body = {dst, 0, (size_t)cap, false};
    if (curl_easy_setopt(client, CURLOPT_URL, url) ||
        curl_easy_setopt(client, CURLOPT_WRITEDATA, &body)) return -1;
    CURLcode rc = curl_easy_perform(client);
    curl_easy_setopt(client, CURLOPT_WRITEDATA, NULL);
    if (body.full) return -2;
    if (rc || curl_easy_getinfo(client, CURLINFO_RESPONSE_CODE, &status)) return -1;
    return (int64_t)body.used;
}
