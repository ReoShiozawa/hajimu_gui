/**
 * hjp_hotreload.c — ホットリロード実装 (stat() mtime ポーリング)
 */
#include "hjp_hotreload.h"
#include "hjp_platform.h"
#include "hajimu_plugin.h"

#include <sys/stat.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <math.h>
#include <errno.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define DEFAULT_POLL_MS 500

/* グローバルホットリローダー */
static HjpHotReloader g_reloader;
HjpHotReloader *hjp_get_global_reloader(void) { return &g_reloader; }

/* ===================================================================
 * 初期化
 * =================================================================*/
void hjp_hotreload_init(HjpHotReloader *hr, uint32_t poll_ms) {
    memset(hr, 0, sizeof(HjpHotReloader));
    hr->poll_interval_ms = (poll_ms > 0) ? poll_ms : DEFAULT_POLL_MS;
    hr->last_poll_tick   = 0;
}

/* ===================================================================
 * ファイル追加
 * =================================================================*/
static long stamp_nsec(const struct stat *st) {
#if defined(__APPLE__) && defined(_POSIX_C_SOURCE) && !defined(_DARWIN_C_SOURCE)
    return st->st_mtimensec;
#elif defined(__APPLE__)
    return st->st_mtimespec.tv_nsec;
#elif defined(__linux__) && defined(__USE_XOPEN2K8)
    return st->st_mtim.tv_nsec;
#else
    (void)st; return 0;
#endif
}

static HjpWatchedFile *find_watch(HjpHotReloader *hr, int id) {
    for (int i=0; hr && i<hr->watch_count; ++i)
        if (hr->watches[i].active && hr->watches[i].id==id) return &hr->watches[i];
    return NULL;
}

int hjp_hotreload_watch(HjpHotReloader *hr, const char *path) {
    if (!hr || !path || !*path || strlen(path)>=sizeof(hr->watches[0].path) || hr->next_id==INT_MAX) return -1;
    int slot=0;
    while (slot<hr->watch_count && hr->watches[slot].active) ++slot;
    if (slot>=HJP_HOTRELOAD_MAX_WATCHES) return -1;
    if (slot==hr->watch_count) ++hr->watch_count;
    int id=hr->next_id++;
    HjpWatchedFile *wf=&hr->watches[slot];
    *wf=(HjpWatchedFile){.id=id,.active=true};
    memcpy(wf->path,path,strlen(path)+1);
    struct stat st;
    if (stat(path,&st)==0) {
        wf->exists=true; wf->last_mtime=st.st_mtime; wf->last_nsec=stamp_nsec(&st); wf->last_size=st.st_size;
    }
    return id;
}

/* ===================================================================
 * ウォッチ解除
 * =================================================================*/
void hjp_hotreload_unwatch(HjpHotReloader *hr, int watch_id) {
    HjpWatchedFile *wf=find_watch(hr,watch_id);
    if (wf) wf->active=false;
}

/* ===================================================================
 * ポーリング実行
 * =================================================================*/
int hjp_hotreload_poll(HjpHotReloader *hr, uint32_t current_tick) {
    /* ポーリング間隔チェック */
    if (!hr || !hr->watch_count || current_tick - hr->last_poll_tick < hr->poll_interval_ms) {
        return 0;
    }
    hr->last_poll_tick = current_tick;

    int changed_count = 0;
    for (int i = 0; i < hr->watch_count; i++) {
        HjpWatchedFile *wf = &hr->watches[i];
        if (!wf->active) continue;

        struct stat st;
        bool exists = stat(wf->path,&st)==0;
        if (!exists && errno!=ENOENT && errno!=ENOTDIR) continue;
        if (wf->exists!=exists || (exists && (wf->last_mtime!=st.st_mtime ||
                wf->last_size!=st.st_size || wf->last_nsec!=stamp_nsec(&st)))) {
            wf->exists = exists;
            if (exists) {
                wf->last_mtime=st.st_mtime; wf->last_nsec=stamp_nsec(&st); wf->last_size=st.st_size;
            }
            wf->changed    = true;
            changed_count++;
            if (hr->total_reloads<INT_MAX) ++hr->total_reloads;
            printf("[hotreload] 変更検知: %s\n", wf->path);
            if (hr->on_change) {
                hr->on_change(wf->path, hr->user_data);
            }
        }
    }
    return changed_count;
}

/* ===================================================================
 * 変更確認 / リセット
 * =================================================================*/
bool hjp_hotreload_changed(HjpHotReloader *hr, int watch_id) {
    HjpWatchedFile *wf=find_watch(hr,watch_id);
    return wf && wf->changed;
}

void hjp_hotreload_reset(HjpHotReloader *hr, int watch_id) {
    HjpWatchedFile *wf=find_watch(hr,watch_id);
    if (wf) wf->changed=false;
}

void hjp_hotreload_reset_all(HjpHotReloader *hr) {
    for (int i = 0; i < hr->watch_count; i++) {
        hr->watches[i].changed = false;
    }
}

/* ===================================================================
 * UIステート シリアライズ (簡易実装)
 * =================================================================*/
void hjp_hotreload_save_state(const char *state, char *buf, int buf_size) {
    if (!state || !buf || buf_size <= 0) return;
    strncpy(buf, state, buf_size - 1);
    buf[buf_size - 1] = '\0';
}

void hjp_hotreload_restore_state(const char *buf, char *state_out, int state_size) {
    if (!buf || !state_out || state_size <= 0) return;
    strncpy(state_out, buf, state_size - 1);
    state_out[state_size - 1] = '\0';
}

/* ===================================================================
 * はじむ API
 * =================================================================*/

/* The monitor also works before a graphics window and its clock exist. */
void hjp_hotreload_poll_now(void) {
    if (!g_reloader.watch_count) return;
#ifdef _WIN32
    uint32_t tick = (uint32_t)GetTickCount64();
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC,&now)) return;
    uint32_t tick = (uint32_t)((uint64_t)now.tv_sec*1000u + now.tv_nsec/1000000u);
#endif
    hjp_hotreload_poll(&g_reloader,tick);
}

/* ホットリロード開始(ポーリング間隔ms=500) */
Value fn_ホットリロード開始(int argc, Value *argv) {
    uint32_t interval = 500;
    if (argc>=1 && argv[0].type==VALUE_NUMBER && argv[0].number>=1 && argv[0].number<=UINT32_MAX)
        interval=(uint32_t)argv[0].number;
    hjp_hotreload_init(&g_reloader, interval);
    return hajimu_null();
}

/* ホットリロード監視(パス文字列) → ウォッチID */
Value fn_ホットリロード監視(int argc, Value *argv) {
    if (argc < 1) return hajimu_number(-1);
    const char *path = (argv[0].type == VALUE_STRING && argv[0].string.data)
        ? argv[0].string.data : "";
    int id = hjp_hotreload_watch(&g_reloader, path);
    return hajimu_number(id);
}

/* ホットリロード確認(ウォッチID) → 真偽値 */
Value fn_ホットリロード確認(int argc, Value *argv) {
    if (argc<1 || argv[0].type!=VALUE_NUMBER || !(argv[0].number>=0 && argv[0].number<=INT_MAX)
        || floor(argv[0].number)!=argv[0].number) return hajimu_bool(false);
    hjp_hotreload_poll_now();
    int id = (int)argv[0].number;
    bool changed = hjp_hotreload_changed(&g_reloader, id);
    if (changed) hjp_hotreload_reset(&g_reloader, id);
    return hajimu_bool(changed);
}

/* ホットリロードリセット() */
Value fn_ホットリロードリセット(int argc, Value *argv) {
    (void)argc; (void)argv;
    hjp_hotreload_reset_all(&g_reloader);
    return hajimu_null();
}

/* ホットリロード回数() → 累計リロード数 */
Value fn_ホットリロード回数(int argc, Value *argv) {
    (void)argc; (void)argv;
    hjp_hotreload_poll_now();
    return hajimu_number(g_reloader.total_reloads);
}
