#include "download.h"

#include <3ds.h>
#ifdef USE_CURL
#include <curl/curl.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

// stb_image is downloaded by the GitHub build (public domain, single header).
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "stb_image.h"

#define MAX_DOWNLOAD   (3 * 1024 * 1024)
#define RETRY_MS       15000
#define CA_FILE        "romfs:/cacert.pem"

static const TokenDB *DB;
static Thread worker;
static LightLock lock;
static LightEvent wake;
static volatile bool quitting;

static int want = -1;          // token on screen
static int current = -1;       // being downloaded right now
static int *queue;             // background list
static int qHead, qLen, qTotal, qDone;
static u8 *state;              // 0 unknown, 1 on SD card, 2 failed
static u64 *failedAt;
static int finished[32];       // ring of tokens that just finished
static int finHead, finCount;
#ifdef USE_CURL
static bool haveCA;
#endif

void dl_image_path(const Token *t, char *out, size_t n)
{
    snprintf(out, n, IMG_DIR "/%s.tex", t->key);
}

void dl_key_path(const char *key, char *out, size_t n)
{
    snprintf(out, n, IMG_DIR "/%s.tex", key);
}

static bool file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && st.st_size == TEX_HEADER + TEX_DATA_SIZE;
}

bool dl_key_saved(const char *key)
{
    char path[160];
    dl_key_path(key, path, sizeof(path));
    return file_exists(path);
}

// ---- art picker previews ----
static char prevUrl[512];          // requested (main thread writes, worker takes)
static int prevTag = -1, prevWantTag = -1;
static bool prevPending;
static u16 *prevPix;               // PREV_TEX x PREV_TEX tiled RGB565
static int prevW, prevH, prevResultTag = -1, prevResult;   // 1 ok, -1 failed

// ---------------------------------------------------------------------------
// HTTP. Normally the 3DS's own HTTPS service (httpc, the same one FBI uses).
// If devkitPro's curl portlib is installed, the Makefile defines USE_CURL and
// libcurl + mbedTLS are used instead.
// ---------------------------------------------------------------------------
typedef struct { u8 *data; size_t len, cap; bool tooBig; } Buffer;

static bool grow(Buffer *b, size_t need)
{
    if (b->len + need > MAX_DOWNLOAD) { b->tooBig = true; return false; }
    if (b->len + need <= b->cap) return true;
    size_t cap = b->cap ? b->cap * 2 : 128 * 1024;
    while (cap < b->len + need) cap *= 2;
    if (cap > MAX_DOWNLOAD) cap = MAX_DOWNLOAD;
    u8 *grown = realloc(b->data, cap);
    if (!grown) return false;
    b->data = grown;
    b->cap = cap;
    return true;
}

#ifdef USE_CURL

static size_t on_data(void *ptr, size_t size, size_t nmemb, void *user)
{
    Buffer *b = user;
    size_t n = size * nmemb;
    if (!grow(b, n)) return 0;
    memcpy(b->data + b->len, ptr, n);
    b->len += n;
    return n;
}

static int on_progress(void *u, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d)
{
    (void)u; (void)a; (void)b; (void)c; (void)d;
    return quitting ? 1 : 0;   // non-zero aborts the transfer when the app closes
}

static bool http_get(const char *url, Buffer *out)
{
    CURL *c = curl_easy_init();
    if (!c) return false;
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "MTGTokens3DS/1.0 (homebrew)");
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, out);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, on_progress);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 45L);
    if (haveCA) {
        curl_easy_setopt(c, CURLOPT_CAINFO, CA_FILE);
    } else {
        // No certificate list in this build: still download (these are public images).
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
    }
    CURLcode res = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    return res == CURLE_OK && code == 200 && out->len > 0;
}

#else  // httpc

static bool http_get(const char *url, Buffer *out)
{
    char cur[1024];
    snprintf(cur, sizeof(cur), "%s", url);
    for (int hop = 0; hop < 5; hop++) {          // follow up to 5 redirects
        httpcContext ctx;
        if (R_FAILED(httpcOpenContext(&ctx, HTTPC_METHOD_GET, cur, 1))) return false;
        // the 3DS's built-in certificate list is old; these are public images
        httpcSetSSLOpt(&ctx, SSLCOPT_DisableVerify);
        httpcSetKeepAlive(&ctx, HTTPC_KEEPALIVE_DISABLED);
        httpcAddRequestHeaderField(&ctx, "User-Agent", "MTGTokens3DS/1.0 (homebrew)");
        httpcAddRequestHeaderField(&ctx, "Accept", "image/jpeg,image/*");
        httpcAddRequestHeaderField(&ctx, "Connection", "close");

        u32 code = 0;
        if (R_FAILED(httpcBeginRequest(&ctx)) ||
            R_FAILED(httpcGetResponseStatusCodeTimeout(&ctx, &code, 20ULL * 1000 * 1000 * 1000))) {
            httpcCloseContext(&ctx);
            return false;
        }
        if (code >= 301 && code <= 308) {
            char loc[1024] = "";
            httpcGetResponseHeader(&ctx, "Location", loc, sizeof(loc));
            httpcCloseContext(&ctx);
            if (!loc[0]) return false;
            snprintf(cur, sizeof(cur), "%s", loc);
            continue;
        }
        if (code != 200) { httpcCloseContext(&ctx); return false; }

        Result r;
        do {
            if (quitting || !grow(out, 64 * 1024)) { httpcCloseContext(&ctx); return false; }
            u32 got = 0;
            r = httpcDownloadData(&ctx, out->data + out->len, out->cap - out->len, &got);
            out->len += got;
        } while (r == (Result)HTTPC_RESULTCODE_DOWNLOADPENDING);
        httpcCloseContext(&ctx);
        return R_SUCCEEDED(r) && out->len > 0;
    }
    return false;
}

#endif

// ---------------------------------------------------------------------------
// Image processing
// ---------------------------------------------------------------------------

// Box-filter shrink of an RGB image (good quality for ~2x reductions).
static void shrink(const u8 *src, int sw, int sh, u8 *dst, int dw, int dh)
{
    for (int dy = 0; dy < dh; dy++) {
        int y0 = dy * sh / dh, y1 = (dy + 1) * sh / dh;
        if (y1 <= y0) y1 = y0 + 1;
        for (int dx = 0; dx < dw; dx++) {
            int x0 = dx * sw / dw, x1 = (dx + 1) * sw / dw;
            if (x1 <= x0) x1 = x0 + 1;
            u32 r = 0, g = 0, b = 0, n = 0;
            for (int y = y0; y < y1; y++) {
                const u8 *p = src + (y * sw + x0) * 3;
                for (int x = x0; x < x1; x++, p += 3) { r += p[0]; g += p[1]; b += p[2]; n++; }
            }
            u8 *q = dst + (dy * dw + dx) * 3;
            q[0] = r / n; q[1] = g / n; q[2] = b / n;
        }
    }
}

// Position of pixel (x, y) in the GPU's tiled layout: 8x8 tiles, Morton order inside.
static inline u32 tile_index_w(u32 x, u32 y, u32 texW)
{
    return ((((y >> 3) * (texW >> 3) + (x >> 3)) << 6) +
            ((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3)));
}

static inline u32 tile_index(u32 x, u32 y)
{
    return ((((y >> 3) * (TEX_PX_W >> 3) + (x >> 3)) << 6) +
            ((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3)));
}

static bool save_texture(const char *path, const u8 *rgb, int w, int h)
{
    u8 *file = calloc(1, TEX_HEADER + TEX_DATA_SIZE);
    if (!file) return false;
    file[0] = w & 0xFF; file[1] = w >> 8;
    file[2] = h & 0xFF; file[3] = h >> 8;
    u16 *tex = (u16 *)(file + TEX_HEADER);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const u8 *p = rgb + (y * w + x) * 3;
            tex[tile_index(x, y)] = ((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3);
        }
    }
    // write to a temporary name first so a half-written file is never loaded
    char tmp[176];
    snprintf(tmp, sizeof(tmp), "%s.part", path);
    FILE *f = fopen(tmp, "wb");
    bool ok = f && fwrite(file, 1, TEX_HEADER + TEX_DATA_SIZE, f) == TEX_HEADER + TEX_DATA_SIZE;
    if (f) fclose(f);
    free(file);
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }
    if (!ok) remove(tmp);
    return ok;
}

static bool fetch_token(int idx)
{
    const Token *t = &DB->items[idx];
    if (!t->url || !t->url[0]) return false;
    char path[160];
    dl_image_path(t, path, sizeof(path));
    if (file_exists(path)) return true;

    Buffer buf = {0};
    bool ok = http_get(t->url, &buf);
    if (ok) {
        int w, h, comp;
        u8 *img = stbi_load_from_memory(buf.data, (int)buf.len, &w, &h, &comp, 3);
        ok = img != NULL;
        if (ok) {
            float sx = (float)CARD_PX_W / w, sy = (float)CARD_PX_H / h, s = sx < sy ? sx : sy;
            int dw = (int)(w * s + 0.5f), dh = (int)(h * s + 0.5f);
            if (dw > CARD_PX_W) dw = CARD_PX_W;
            if (dh > CARD_PX_H) dh = CARD_PX_H;
            if (dw < 1) dw = 1;
            if (dh < 1) dh = 1;
            u8 *small = malloc(dw * dh * 3);
            ok = small != NULL;
            if (ok) {
                shrink(img, w, h, small, dw, dh);
                ok = save_texture(path, small, dw, dh);
                free(small);
            }
            stbi_image_free(img);
        }
    }
    free(buf.data);
    return ok;
}

// Downloads Scryfall's small version of an image into prevPix (not saved).
static void fetch_preview(const char *normalUrl, int tag)
{
    char url[600];
    const char *at = strstr(normalUrl, "/normal/");
    if (at) snprintf(url, sizeof(url), "%.*s/small/%s", (int)(at - normalUrl), normalUrl, at + 8);
    else snprintf(url, sizeof(url), "%s", normalUrl);

    Buffer buf = {0};
    int result = -1, w = 0, h = 0;
    static u16 pix[PREV_TEX * PREV_TEX];
    if (http_get(url, &buf)) {
        int comp;
        u8 *img = stbi_load_from_memory(buf.data, (int)buf.len, &w, &h, &comp, 3);
        if (img) {
            // fit into the preview texture (Scryfall small is 146x204, so normally as-is)
            float s = 1.0f;
            if (w > PREV_TEX || h > PREV_TEX) { float sx = (float)PREV_TEX / w, sy = (float)PREV_TEX / h; s = sx < sy ? sx : sy; }
            int dw = (int)(w * s), dh = (int)(h * s);
            if (dw < 1) dw = 1;
            if (dh < 1) dh = 1;
            u8 *src = img, *small = NULL;
            if (dw != w || dh != h) {
                small = malloc(dw * dh * 3);
                if (small) { shrink(img, w, h, small, dw, dh); src = small; }
                else dw = w > PREV_TEX ? PREV_TEX : w, dh = h > PREV_TEX ? PREV_TEX : h;
            }
            memset(pix, 0, sizeof(pix));
            for (int y = 0; y < dh; y++)
                for (int x = 0; x < dw; x++) {
                    const u8 *p = src + (y * (src == img ? w : dw) + x) * 3;
                    pix[tile_index_w(x, y, PREV_TEX)] = ((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3);
                }
            free(small);
            stbi_image_free(img);
            w = dw; h = dh;
            result = 1;
        }
    }
    free(buf.data);
    LightLock_Lock(&lock);
    if (tag == prevWantTag) {           // still the one on screen
        if (result == 1 && prevPix) memcpy(prevPix, pix, sizeof(pix));
        prevW = w; prevH = h;
        prevResult = result;
        prevResultTag = tag;
    }
    LightLock_Unlock(&lock);
}

void dl_preview(const char *normalUrl, int tag)
{
    if (!worker || !normalUrl || !normalUrl[0]) return;
    LightLock_Lock(&lock);
    if (tag != prevWantTag) {
        snprintf(prevUrl, sizeof(prevUrl), "%s", normalUrl);
        prevTag = tag;
        prevWantTag = tag;
        prevPending = true;
        prevResultTag = -1;
    }
    LightLock_Unlock(&lock);
    LightEvent_Signal(&wake);
}

int dl_preview_take(int tag, unsigned short *tiled, int *w, int *h)
{
    int r = 0;
    LightLock_Lock(&lock);
    if (prevResultTag == tag && tag == prevWantTag) {
        r = prevResult;
        if (r == 1 && prevPix) memcpy(tiled, prevPix, PREV_TEX * PREV_TEX * 2);
        *w = prevW; *h = prevH;
        prevResultTag = -1;             // hand it over once
    }
    LightLock_Unlock(&lock);
    return r;
}

// ---------------------------------------------------------------------------
// Worker thread
// ---------------------------------------------------------------------------
static void worker_main(void *arg)
{
    (void)arg;
    while (!quitting) {
        LightEvent_Wait(&wake);
        for (;;) {
            if (quitting) return;
            int job = -1;
            bool fromList = false;
            LightLock_Lock(&lock);
            if (prevPending) {
                // a preview for the art picker comes first (it's small)
                char url[512];
                int tag = prevTag;
                snprintf(url, sizeof(url), "%s", prevUrl);
                prevPending = false;
                LightLock_Unlock(&lock);
                fetch_preview(url, tag);
                continue;
            }
            if (want >= 0) { job = want; want = -1; }
            else if (qLen > 0) { job = queue[qHead++]; qLen--; fromList = true; }
            current = job;
            LightLock_Unlock(&lock);
            if (job < 0) break;

            bool ok = (state[job] == 1) || fetch_token(job);

            LightLock_Lock(&lock);
            state[job] = ok ? 1 : 2;
            if (!ok) failedAt[job] = osGetTime();
            current = -1;
            if (fromList) qDone++;
            if (qLen == 0 && fromList) { /* list finished; total stays for the UI */ }
            finished[(finHead + finCount) % 32] = job;
            if (finCount < 32) finCount++; else finHead = (finHead + 1) % 32;
            LightLock_Unlock(&lock);
        }
    }
}

bool dl_init(const TokenDB *db)
{
    DB = db;
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/mtgtokens", 0777);
    mkdir(IMG_DIR, 0777);

    state = calloc(db->count, 1);
    failedAt = calloc(db->count, sizeof(u64));
    queue = malloc(db->count * sizeof(int));
    prevPix = malloc(PREV_TEX * PREV_TEX * 2);
    if (!state || !failedAt || !queue || !prevPix) return false;

#ifdef USE_CURL
    FILE *ca = fopen(CA_FILE, "rb");
    haveCA = ca != NULL;
    if (ca) fclose(ca);
    curl_global_init(CURL_GLOBAL_DEFAULT);
#else
    if (R_FAILED(httpcInit(0))) return false;
#endif
    LightLock_Init(&lock);
    LightEvent_Init(&wake, RESET_ONESHOT);

    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    worker = threadCreate(worker_main, NULL, 256 * 1024, prio + 1, -2, false);
    return worker != NULL;
}

void dl_exit(void)
{
    if (worker) {
        quitting = true;
        LightEvent_Signal(&wake);
        threadJoin(worker, U64_MAX);
        threadFree(worker);
        worker = NULL;
    }
#ifdef USE_CURL
    curl_global_cleanup();
#else
    httpcExit();
#endif
    free(state); free(failedAt); free(queue); free(prevPix);
    state = NULL; failedAt = NULL; queue = NULL; prevPix = NULL;
}

void dl_forget(int idx)
{
    if (!state || idx < 0 || idx >= DB->count) return;
    LightLock_Lock(&lock);
    state[idx] = 0;
    failedAt[idx] = 0;
    LightLock_Unlock(&lock);
}

void dl_want(int idx)
{
    if (!worker || idx < 0 || idx >= DB->count) return;
    LightLock_Lock(&lock);
    bool skip = state[idx] == 1 || current == idx ||
                (state[idx] == 2 && osGetTime() - failedAt[idx] < RETRY_MS);
    if (!skip) want = idx;
    LightLock_Unlock(&lock);
    if (!skip) LightEvent_Signal(&wake);
}

void dl_queue(const int *idx, int count)
{
    if (!worker) return;
    LightLock_Lock(&lock);
    qHead = 0; qLen = 0; qDone = 0;
    for (int i = 0; i < count; i++) {
        int t = idx[i];
        if (t < 0 || t >= DB->count) continue;
        if (state[t] == 2) state[t] = 0;   // a list retries earlier failures
        queue[qLen++] = t;
    }
    qTotal = qLen;
    LightLock_Unlock(&lock);
    LightEvent_Signal(&wake);
}

void dl_cancel_queue(void)
{
    LightLock_Lock(&lock);
    qLen = 0; qTotal = 0; qDone = 0;
    LightLock_Unlock(&lock);
}

void dl_progress(int *done, int *total)
{
    LightLock_Lock(&lock);
    *done = qDone;
    *total = qTotal;
    if (qLen == 0 && current < 0) qTotal = 0;   // finished: report once, then clear
    LightLock_Unlock(&lock);
}

bool dl_busy_with(int idx)
{
    LightLock_Lock(&lock);
    bool busy = current == idx || want == idx;
    LightLock_Unlock(&lock);
    return busy;
}

int dl_take_finished(void)
{
    int t = -1;
    LightLock_Lock(&lock);
    if (finCount > 0) { t = finished[finHead]; finHead = (finHead + 1) % 32; finCount--; }
    LightLock_Unlock(&lock);
    return t;
}
