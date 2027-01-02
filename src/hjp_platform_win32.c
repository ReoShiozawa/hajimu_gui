/***********************************************************************
 * hjp_platform_win32.c — はじむGUI Windows プラットフォーム実装
 *
 * Win32 API + WGL + GDI フォントレンダリング
 * Win32 (x86) / Win64 (x86_64 / ARM64) 対応
 *
 * コンパイル依存:
 *   -lopengl32 -lgdi32 -luser32 -lkernel32 -lshell32
 *
 * Copyright (c) 2026 Reo Shiozawa — MIT License
 ***********************************************************************/

/*
 * ビルドターゲット判定:
 *   _WIN32  — Windows 32bit / 64bit 共通で定義される (MSVC/GCC/Clang)
 *   _WIN64  — 64bit ビルド時のみ定義される
 *
 * このファイルは Win64 (x86_64 / ARM64) を主ターゲットとしつつ、
 * Win32 (x86) でも正しく動くよう設計する。
 *
 * ポイント:
 *   - GWL_STYLE 等の操作は常に GetWindowLongPtrW / SetWindowLongPtrW を使用
 *   - ポインタサイズの整数は LONG_PTR / UINT_PTR を使用
 *   - size_t を使ったメモリ計算で 32bit でも 64bit でも安全な確保
 */

/* _WIN32 は Win32/Win64 両方で定義される */
#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <GL/gl.h>
#include <shellapi.h>
#include <commdlg.h>
#include <shlobj.h>
#include <imm.h>
#include <math.h>

/* WGL拡張 */
#include "hjp_platform.h"

/* GL関数ローダー */
#define HJP_GL_LOADER
#define HJP_GL_LOADER_IMPL
#include "hjp_gl_funcs.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <limits.h>
#include "hjp_native_queue.h"
#include "hjp_win_ime.h"
static int hjp_window_serial;

/* MSVC: 自動リンク */
#ifdef _MSC_VER
#  pragma comment(lib, "opengl32.lib")
#  pragma comment(lib, "gdi32.lib")
#  pragma comment(lib, "user32.lib")
#  pragma comment(lib, "shell32.lib")
#  pragma comment(lib, "kernel32.lib")
#  pragma comment(lib, "comdlg32.lib")
#  pragma comment(lib, "ole32.lib")
#  pragma comment(lib, "imm32.lib")
#endif

/* 型サイズの静的アサート */
#ifdef _WIN64
  typedef char hjp__check_ptr64[(sizeof(void*) == 8) ? 1 : -1];
#endif

/* =====================================================================
 * WGL拡張定数
 * ===================================================================*/
#ifndef WGL_DRAW_TO_WINDOW_ARB
#define WGL_DRAW_TO_WINDOW_ARB        0x2001
#define WGL_SUPPORT_OPENGL_ARB        0x2010
#define WGL_DOUBLE_BUFFER_ARB         0x2011
#define WGL_PIXEL_TYPE_ARB            0x2013
#define WGL_TYPE_RGBA_ARB             0x202B
#define WGL_COLOR_BITS_ARB            0x2014
#define WGL_DEPTH_BITS_ARB            0x2022
#define WGL_STENCIL_BITS_ARB          0x2023
#define WGL_ACCELERATION_ARB          0x2003
#define WGL_FULL_ACCELERATION_ARB     0x2027
#define WGL_SAMPLE_BUFFERS_ARB        0x2041
#define WGL_SAMPLES_ARB               0x2042
#endif

#ifndef WGL_CONTEXT_MAJOR_VERSION_ARB
#define WGL_CONTEXT_MAJOR_VERSION_ARB 0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB 0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB  0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB 0x00000001
#endif

/* =====================================================================
 * 内部構造体
 * ===================================================================*/

#define HJP_MAX_EVENTS HJP_NATIVE_EVENTS

struct HjpWindow {
    HWND    hwnd;
    HDC     hdc;
    HGLRC   hrc;
    int     width, height;
    int     fb_width, fb_height;
    int     id;
    WCHAR   surrogate_high; /* ウィンドウ単位のUTF-16未完ペア */
    bool    ime_composing;
    RECT    ime_rect;
    bool    fullscreen;
    RECT     pre_fullscreen_rect;  /* フルスクリーン前のウィンドウ位置 */
    LONG_PTR pre_fullscreen_style;  /* Win64: LONG_PTR で GWL_STYLE を保持 */
};

static struct {
    /* イベントリングバッファ */
    HjpNativeQueue queue;

    /* キーボード/マウス状態 */
    uint8_t     keys[512];
    int         mouseX, mouseY;
    uint32_t    mouseButtons;

    /* テキスト入力 */
    bool        text_input_active;


    /* クリップボード */
    char       *clipboard_text;

    /* 時刻基準 */
    LARGE_INTEGER perf_freq;
    LARGE_INTEGER start_time;

    /* ウィンドウクラス登録済み */
    bool        wc_registered;
    WNDCLASSEXW wc;

    bool        inited;

    /* 現在のウィンドウ (イベントコールバック用) */
    struct HjpWindow *current_win;
} g_hjp;

/* =====================================================================
 * イベントキュー
 * ===================================================================*/
static void push_event(const HjpEvent *ev) {
    hjp_native_push(&g_hjp.queue, ev);
}

static bool pop_event(HjpEvent *ev) {
    return hjp_native_pop(&g_hjp.queue, ev);
}

/* =====================================================================
 * VK → HJP キーコード変換
 * ===================================================================*/
static HjpKeycode vk_to_hjp(WPARAM vk) {
    if (vk >= 'A' && vk <= 'Z') return (HjpKeycode)(vk + 32); /* lowercase */
    if (vk >= '0' && vk <= '9') return (HjpKeycode)vk;
    switch (vk) {
        case VK_RETURN:     return HJPK_RETURN;
        case VK_ESCAPE:     return HJPK_ESCAPE;
        case VK_BACK:       return HJPK_BACKSPACE;
        case VK_TAB:        return HJPK_TAB;
        case VK_DELETE:     return HJPK_DELETE;
        case VK_LEFT:       return HJPK_LEFT;
        case VK_RIGHT:      return HJPK_RIGHT;
        case VK_UP:         return HJPK_UP;
        case VK_DOWN:       return HJPK_DOWN;
        case VK_HOME:       return HJPK_HOME;
        case VK_PRIOR:      return HJPK_PAGEUP;
        case VK_NEXT:       return HJPK_PAGEDOWN;
        case VK_END:        return HJPK_END;
        case VK_SPACE:      return ' ';
        default:            return (HjpKeycode)vk;
    }
}

static HjpKeymod get_modifiers(void) {
    HjpKeymod m = HJP_KMOD_NONE;
    if (GetKeyState(VK_SHIFT)   & 0x8000) m |= HJP_KMOD_SHIFT;
    if (GetKeyState(VK_CONTROL) & 0x8000) m |= HJP_KMOD_CTRL;
    if (GetKeyState(VK_MENU)    & 0x8000) m |= HJP_KMOD_ALT;
    if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) m |= HJP_KMOD_GUI;
    return m;
}

/* =====================================================================
 * ウィンドウプロシージャ
 * ===================================================================*/
static void hjp_win_ime_place(HjpWindow *window) {
    if (!window || GetFocus() != window->hwnd || !g_hjp.text_input_active) return;
    HIMC context = ImmGetContext(window->hwnd);
    if (!context) return;
    CANDIDATEFORM candidate = {0};
    candidate.dwStyle = CFS_EXCLUDE;
    candidate.ptCurrentPos = (POINT){window->ime_rect.left, window->ime_rect.top};
    candidate.rcArea = window->ime_rect;
    COMPOSITIONFORM composition = {0};
    composition.dwStyle = CFS_POINT; composition.ptCurrentPos = candidate.ptCurrentPos;
    ImmSetCandidateWindow(context, &candidate);
    ImmSetCompositionWindow(context, &composition);
    ImmReleaseContext(window->hwnd, context);
}

static void hjp_win_ime_clear(HjpWindow *window, bool cancel) {
    if (!window) return;
    bool active = window->ime_composing;
    window->ime_composing = false; window->surrogate_high = 0;
    if (active && cancel) {
        HIMC context = ImmGetContext(window->hwnd);
        if (context) { ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0); ImmReleaseContext(window->hwnd, context); }
    }
    HjpEvent event = {.type = HJP_EVENT_TEXTEDITING};
    event.source.window = window; event.source.generation = window->id;
    push_event(&event);
}

static LRESULT CALLBACK hjp_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    HjpEvent ev;
    memset(&ev, 0, sizeof(ev));
    HjpWindow *owner = (HjpWindow *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    ev.source.window = owner;
    ev.source.generation = owner ? owner->id : -1;

    switch (msg) {
        case WM_CLOSE:
            ev.type = HJP_EVENT_QUIT;
            push_event(&ev);
            return 0;

        case WM_SIZE:
            ev.type = HJP_EVENT_WINDOWEVENT;
            ev.window.event = HJP_WINDOWEVENT_SIZE_CHANGED;
            ev.window.data1 = LOWORD(lp);
            ev.window.data2 = HIWORD(lp);
            push_event(&ev);
            if (owner) {
                owner->width = LOWORD(lp);
                owner->height = HIWORD(lp);
                owner->fb_width = LOWORD(lp);
                owner->fb_height = HIWORD(lp);
            }
            break;

        case WM_SETFOCUS:
            ev.type = HJP_EVENT_WINDOWEVENT;
            ev.window.event = HJP_WINDOWEVENT_FOCUS_GAINED;
            push_event(&ev);
            break;

        case WM_KILLFOCUS:
            hjp_win_ime_clear(owner, true);
            ev.type = HJP_EVENT_WINDOWEVENT;
            ev.window.event = HJP_WINDOWEVENT_FOCUS_LOST;
            push_event(&ev);
            break;

        case WM_MOUSEMOVE:
            ev.type = HJP_EVENT_MOUSEMOTION;
            ev.motion.x = GET_X_LPARAM(lp);
            ev.motion.y = GET_Y_LPARAM(lp);
            g_hjp.mouseX = ev.motion.x;
            g_hjp.mouseY = ev.motion.y;
            push_event(&ev);
            break;

        case WM_LBUTTONDOWN:
            ev.button.mod = get_modifiers();
            ev.type = HJP_EVENT_MOUSEBUTTONDOWN;
            ev.button.button = HJP_BUTTON_LEFT;
            ev.button.x = GET_X_LPARAM(lp);
            ev.button.y = GET_Y_LPARAM(lp);
            g_hjp.mouseButtons |= (1 << 0);
            push_event(&ev);
            SetCapture(hwnd);
            break;
        case WM_LBUTTONUP:
            ev.button.mod = get_modifiers();
            ev.type = HJP_EVENT_MOUSEBUTTONUP;
            ev.button.button = HJP_BUTTON_LEFT;
            ev.button.x = GET_X_LPARAM(lp);
            ev.button.y = GET_Y_LPARAM(lp);
            g_hjp.mouseButtons &= ~(1 << 0);
            push_event(&ev);
            ReleaseCapture();
            break;

        case WM_RBUTTONDOWN:
            ev.button.mod = get_modifiers();
            ev.type = HJP_EVENT_MOUSEBUTTONDOWN;
            ev.button.button = HJP_BUTTON_RIGHT;
            ev.button.x = GET_X_LPARAM(lp);
            ev.button.y = GET_Y_LPARAM(lp);
            g_hjp.mouseButtons |= (1 << 2);
            push_event(&ev);
            break;
        case WM_RBUTTONUP:
            ev.button.mod = get_modifiers();
            ev.type = HJP_EVENT_MOUSEBUTTONUP;
            ev.button.button = HJP_BUTTON_RIGHT;
            ev.button.x = GET_X_LPARAM(lp);
            ev.button.y = GET_Y_LPARAM(lp);
            g_hjp.mouseButtons &= ~(1 << 2);
            push_event(&ev);
            break;

        case WM_MBUTTONDOWN:
            ev.button.mod = get_modifiers();
            ev.type = HJP_EVENT_MOUSEBUTTONDOWN;
            ev.button.button = HJP_BUTTON_MIDDLE;
            ev.button.x = GET_X_LPARAM(lp);
            ev.button.y = GET_Y_LPARAM(lp);
            g_hjp.mouseButtons |= (1 << 1);
            push_event(&ev);
            break;
        case WM_MBUTTONUP:
            ev.button.mod = get_modifiers();
            ev.type = HJP_EVENT_MOUSEBUTTONUP;
            ev.button.button = HJP_BUTTON_MIDDLE;
            ev.button.x = GET_X_LPARAM(lp);
            ev.button.y = GET_Y_LPARAM(lp);
            g_hjp.mouseButtons &= ~(1 << 1);
            push_event(&ev);
            break;

        case WM_MOUSEWHEEL:
            ev.type = HJP_EVENT_MOUSEWHEEL;
            ev.wheel.x = 0;
            ev.wheel.y = GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
            push_event(&ev);
            break;

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (wp < 512) g_hjp.keys[wp] = 1;
            if (owner && owner->ime_composing) break;
            ev.type = HJP_EVENT_KEYDOWN;
            ev.key.sym = vk_to_hjp(wp);
            ev.key.mod = get_modifiers();
            push_event(&ev);
            break;

        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (wp < 512) g_hjp.keys[wp] = 0;
            if (owner && owner->ime_composing) break;
            ev.type = HJP_EVENT_KEYUP;
            ev.key.sym = vk_to_hjp(wp);
            ev.key.mod = get_modifiers();
            push_event(&ev);
            break;

        case WM_IME_SETCONTEXT:
            if (g_hjp.text_input_active) lp &= ~ISC_SHOWUICOMPOSITIONWINDOW;
            return DefWindowProcW(hwnd, msg, wp, lp);
        case WM_IME_STARTCOMPOSITION:
            if (owner && g_hjp.text_input_active) {
                owner->ime_composing = true; owner->surrogate_high = 0;
                hjp_win_ime_place(owner);
                return 0;
            }
            break;
        case WM_IME_COMPOSITION: {
            if (!owner || !g_hjp.text_input_active) break;
            bool result = (lp & GCS_RESULTSTR) != 0;
            bool marked = (lp & (GCS_COMPSTR | GCS_COMPATTR | GCS_CURSORPOS | GCS_COMPCLAUSE)) != 0;
            if (!result && !marked) {
                if (lp == 0) { hjp_win_ime_clear(owner, false); return 0; }
                break;
            }
            if (hjp_native_free(&g_hjp.queue) < (result ? 2u : 1u)) return 0;
            HIMC context = ImmGetContext(hwnd);
            if (!context) return 0;
            HjpEvent committed = {.type = HJP_EVENT_TEXTINPUT}, pending = {.type = HJP_EVENT_TEXTEDITING};
            committed.source = pending.source = ev.source;
            bool ready = (!result || hjp_win_ime_read(context, GCS_RESULTSTR, &committed)) &&
                         (!marked || hjp_win_ime_read(context, GCS_COMPSTR, &pending));
            ImmReleaseContext(hwnd, context);
            if (!ready) { hjp_native_dispose(&committed); hjp_native_dispose(&pending); return 0; }
            if (result) push_event(&committed);
            push_event(&pending);
            owner->ime_composing = marked;
            return 0;
        }
        case WM_IME_ENDCOMPOSITION:
            if (owner && (owner->ime_composing || g_hjp.text_input_active)) {
                hjp_win_ime_clear(owner, false); return 0;
            }
            break;
        case WM_IME_CHAR:
            /* GCS_RESULTSTRで配送済み。DefWindowProcによるWM_CHARへの再配送を避ける。 */
            return 0;

        case WM_CHAR: {
            /* WM_CHAR は常に UTF-16 コードユニット (WCHAR 1文字分) を届ける。
             * BMP外文字 (U+10000〜) はサロゲートペア 2回の WM_CHAR になる。
             * Win64 でも WPARAM は下位16bit に値を持つ。 */
            WCHAR ch = (WCHAR)(wp & 0xFFFF);
            if (!owner) return 0;
            if (!g_hjp.text_input_active || owner->ime_composing) { owner->surrogate_high = 0; return 0; }

            /* 上位サロゲート (D800–DBFF) を蓄積 */
            if (ch >= 0xD800 && ch <= 0xDBFF) {
                owner->surrogate_high = ch;
                return 0;
            }

            uint32_t codepoint;
            if (ch >= 0xDC00 && ch <= 0xDFFF && owner->surrogate_high) {
                /* 下位サロゲート — ペアを結合して U+10000〜 を復元 */
                codepoint = 0x10000u +
                    ((uint32_t)(owner->surrogate_high - 0xD800u) << 10) +
                    (uint32_t)(ch - 0xDC00u);
                owner->surrogate_high = 0;
            } else {
                owner->surrogate_high = 0;
                codepoint = ch >= 0xdc00 && ch <= 0xdfff ? 0xfffd : (uint32_t)ch;
            }

            if (g_hjp.text_input_active && codepoint >= 32 && codepoint != 127) {
                ev.type = HJP_EVENT_TEXTINPUT;
                /* UTF-32 コードポイント → UTF-8 変換 */
                if (codepoint < 0x80u) {
                    ev.text.text[0] = (char)codepoint;
                } else if (codepoint < 0x800u) {
                    ev.text.text[0] = (char)(0xC0 | (codepoint >> 6));
                    ev.text.text[1] = (char)(0x80 | (codepoint & 0x3F));
                } else if (codepoint < 0x10000u) {
                    ev.text.text[0] = (char)(0xE0 | (codepoint >> 12));
                    ev.text.text[1] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
                    ev.text.text[2] = (char)(0x80 | (codepoint & 0x3F));
                } else {
                    /* BMP外: 4バイト UTF-8 (絵文字など) */
                    ev.text.text[0] = (char)(0xF0 | (codepoint >> 18));
                    ev.text.text[1] = (char)(0x80 | ((codepoint >> 12) & 0x3F));
                    ev.text.text[2] = (char)(0x80 | ((codepoint >>  6) & 0x3F));
                    ev.text.text[3] = (char)(0x80 | (codepoint & 0x3F));
                }
                push_event(&ev);
            }
            return 0;
        }

        case WM_DROPFILES: {
            /* Win64: HDROP は HANDLE (ポインタサイズ)。WPARAM から直接キャスト可 */
            HDROP hDrop = (HDROP)(UINT_PTR)wp;
            UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, NULL, 0);
            /* 一括の選択として扱い、上限と変換失敗は切詰めでなく拒否する。 */
            char *paths[HJP_DROP_FILES_MAX] = {0};
            bool valid = count > 0 && count <= HJP_DROP_FILES_MAX && count <= hjp_native_free(&g_hjp.queue);
            for (UINT i = 0; valid && i < count; i++) {
                UINT units = DragQueryFileW(hDrop, i, NULL, 0);
                if (!units || units >= HJP_DROP_PATH_MAX) { valid = false; break; }
                WCHAR *wide = calloc((size_t)units + 1, sizeof(WCHAR));
                if (!wide) { valid = false; break; }
                if (DragQueryFileW(hDrop, i, wide, units + 1) != units) { free(wide); valid = false; break; }
                int len = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, NULL, 0, NULL, NULL);
                if (len > 1 && len <= HJP_DROP_PATH_MAX) paths[i] = malloc((size_t)len);
                if (!paths[i] || WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, paths[i], len, NULL, NULL) != len)
                    valid = false;
                free(wide);
            }
            for (UINT i = 0; i < count && i < HJP_DROP_FILES_MAX; i++) {
                if (valid) {
                    ev.type = HJP_EVENT_DROPFILE;
                    ev.drop.file = paths[i];
                    push_event(&ev);
                } else free(paths[i]);
            }
            DragFinish(hDrop);
            return 0;
        }

        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* =====================================================================
 * 初期化/終了
 * ===================================================================*/

bool hjp_init(void) {
    if (g_hjp.inited) return true;
    memset(&g_hjp, 0, sizeof(g_hjp));

    QueryPerformanceFrequency(&g_hjp.perf_freq);
    QueryPerformanceCounter(&g_hjp.start_time);

    /* ウィンドウクラス登録 */
    if (!g_hjp.wc_registered) {
        memset(&g_hjp.wc, 0, sizeof(g_hjp.wc));
        g_hjp.wc.cbSize = sizeof(WNDCLASSEXW);
        g_hjp.wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
        g_hjp.wc.lpfnWndProc = hjp_wnd_proc;
        g_hjp.wc.hInstance = GetModuleHandle(NULL);
        g_hjp.wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        g_hjp.wc.lpszClassName = L"HjpWindowClass";
        RegisterClassExW(&g_hjp.wc);
        g_hjp.wc_registered = true;
    }

    /* DPI awareness (Windows 10+) */
    {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (user32) {
            typedef BOOL (WINAPI *SetProcessDPIAwarenessContextProc)(HANDLE);
            SetProcessDPIAwarenessContextProc fn =
                (SetProcessDPIAwarenessContextProc)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
            if (fn) fn((HANDLE)-4); /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */
        }
    }

    g_hjp.inited = true;
    return true;
}

void hjp_quit(void) {
    if (!g_hjp.inited) return;
    hjp_native_clear(&g_hjp.queue);
    free(g_hjp.clipboard_text);
    memset(&g_hjp, 0, sizeof(g_hjp));
}

/* =====================================================================
 * ウィンドウ
 * ===================================================================*/

HjpWindow *hjp_window_create(const char *title, int x, int y, int w, int h, uint32_t flags) {
    if (hjp_window_serial == INT_MAX) return NULL;
    /* タイトル UTF-8→UTF-16 (title が NULL の場合も安全に処理) */
    WCHAR *wtitle = NULL;
    if (title) {
        int wlen = MultiByteToWideChar(CP_UTF8, 0, title, -1, NULL, 0);
        if (wlen > 0) {
            wtitle = (WCHAR *)malloc((size_t)wlen * sizeof(WCHAR));
            if (wtitle)
                MultiByteToWideChar(CP_UTF8, 0, title, -1, wtitle, wlen);
        }
    }

    DWORD style = WS_OVERLAPPEDWINDOW;
    if (flags & HJP_WINDOW_BORDERLESS) style = WS_POPUP;

    RECT rc = { 0, 0, w, h };
    AdjustWindowRect(&rc, style, FALSE);

    int cx = (x == (int)HJP_WINDOWPOS_CENTERED) ? CW_USEDEFAULT : x;
    int cy = (y == (int)HJP_WINDOWPOS_CENTERED) ? CW_USEDEFAULT : y;

    HWND hwnd = CreateWindowExW(
        WS_EX_ACCEPTFILES,
        L"HjpWindowClass", wtitle ? wtitle : L"",
        style,
        cx, cy,
        rc.right - rc.left, rc.bottom - rc.top,
        NULL, NULL, GetModuleHandle(NULL), NULL
    );
    free(wtitle);
    if (!hwnd) return NULL;

    HDC hdc = GetDC(hwnd);
    if (!hdc) { DestroyWindow(hwnd); return NULL; }

    /* PixelFormat */
    PIXELFORMATDESCRIPTOR pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    int pf = ChoosePixelFormat(hdc, &pfd);
    if (pf == 0) { ReleaseDC(hwnd, hdc); DestroyWindow(hwnd); return NULL; }
    if (!SetPixelFormat(hdc, pf, &pfd)) { ReleaseDC(hwnd, hdc); DestroyWindow(hwnd); return NULL; }

    /* WGLコンテキスト (まず1.0で作成、それを使って3.2 Coreに昇格) */
    HGLRC tmp = wglCreateContext(hdc);
    if (!tmp) { ReleaseDC(hwnd, hdc); DestroyWindow(hwnd); return NULL; }
    wglMakeCurrent(hdc, tmp);

    /* wglCreateContextAttribsARB を取得 */
    typedef HGLRC (WINAPI *wglCreateContextAttribsARBProc)(HDC, HGLRC, const int*);
    wglCreateContextAttribsARBProc wglCreateContextAttribsARB =
        (wglCreateContextAttribsARBProc)wglGetProcAddress("wglCreateContextAttribsARB");

    HGLRC hrc = NULL;
    if (wglCreateContextAttribsARB) {
        int attribs[] = {
            WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
            WGL_CONTEXT_MINOR_VERSION_ARB, 2,
            WGL_CONTEXT_PROFILE_MASK_ARB,  WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
            0
        };
        hrc = wglCreateContextAttribsARB(hdc, NULL, attribs);
    }
    if (!hrc) hrc = tmp;
    else { wglMakeCurrent(NULL, NULL); wglDeleteContext(tmp); }

    wglMakeCurrent(hdc, hrc);

    /* GL関数ポインタロード */
    hjp_gl_load_functions();

    if (flags & HJP_WINDOW_SHOWN)
        ShowWindow(hwnd, SW_SHOW);

    HjpWindow *win = (HjpWindow *)calloc(1, sizeof(HjpWindow));
    if (!win) {
        /* OOM: GL コンテキストとウィンドウを解放して NULL を返す */
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(hrc);
        ReleaseDC(hwnd, hdc);
        DestroyWindow(hwnd);
        return NULL;
    }
    win->hwnd = hwnd;
    win->hdc  = hdc;
    win->hrc  = hrc;
    win->width    = w;
    win->height   = h;
    win->fb_width  = w;
    win->fb_height = h;
    win->id = ++hjp_window_serial;
    if (!hjp_native_register(&g_hjp.queue, win, win->id)) {
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(hrc); ReleaseDC(hwnd, hdc); DestroyWindow(hwnd); free(win); return NULL;
    }
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)win);
    g_hjp.current_win = win;

    return win;
}

void hjp_window_destroy(HjpWindow *win) {
    if (!win) return;
    hjp_win_ime_clear(win, true);
    hjp_native_unregister(&g_hjp.queue, win);
    SetWindowLongPtrW(win->hwnd, GWLP_USERDATA, 0);
    wglMakeCurrent(NULL, NULL);
    if (win->hrc) wglDeleteContext(win->hrc);
    if (win->hdc) ReleaseDC(win->hwnd, win->hdc);
    DestroyWindow(win->hwnd);
    if (g_hjp.current_win == win) g_hjp.current_win = NULL;
    free(win);
}

void hjp_window_set_title(HjpWindow *win, const char *title) {
    if (!win || !title) return;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, title, -1, NULL, 0);
    if (wlen <= 0) { SetWindowTextW(win->hwnd, L""); return; }
    WCHAR *wt = (WCHAR *)malloc((size_t)wlen * sizeof(WCHAR));
    if (!wt) return;
    MultiByteToWideChar(CP_UTF8, 0, title, -1, wt, wlen);
    SetWindowTextW(win->hwnd, wt);
    free(wt);
}

void hjp_window_set_size(HjpWindow *win, int w, int h) {
    if (!win || w <= 0 || h <= 0) return;
    RECT rc = {0, 0, w, h};
    /* Win64互換: GetWindowLongPtrW を使用 */
    AdjustWindowRect(&rc, (DWORD)GetWindowLongPtrW(win->hwnd, GWL_STYLE), FALSE);
    SetWindowPos(win->hwnd, NULL, 0, 0, rc.right-rc.left, rc.bottom-rc.top,
                 SWP_NOMOVE | SWP_NOZORDER);
    win->width = w; win->height = h;
    win->fb_width = w; win->fb_height = h;
}

void hjp_window_get_size(HjpWindow *win, int *w, int *h) {
    if (!win) { if (w) *w = 0; if (h) *h = 0; return; }
    RECT rc;
    GetClientRect(win->hwnd, &rc);
    win->width = rc.right - rc.left;
    win->height = rc.bottom - rc.top;
    if (w) *w = win->width;
    if (h) *h = win->height;
}

void hjp_window_set_position(HjpWindow *win, int x, int y) {
    if (!win) return;
    SetWindowPos(win->hwnd, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}

void hjp_window_maximize(HjpWindow *win) {
    if (!win) return;
    ShowWindow(win->hwnd, SW_MAXIMIZE);
}

void hjp_window_minimize(HjpWindow *win) {
    if (!win) return;
    ShowWindow(win->hwnd, SW_MINIMIZE);
}

void hjp_window_set_fullscreen(HjpWindow *win, bool on) {
    if (!win) return;
    if (on && !win->fullscreen) {
        /* Win64互換: GetWindowLongPtrW / SetWindowLongPtrW */
        win->pre_fullscreen_style = GetWindowLongPtrW(win->hwnd, GWL_STYLE);
        GetWindowRect(win->hwnd, &win->pre_fullscreen_rect);
        SetWindowLongPtrW(win->hwnd, GWL_STYLE,
                          win->pre_fullscreen_style & ~(LONG_PTR)WS_OVERLAPPEDWINDOW);
        MONITORINFO mi = { sizeof(mi) };
        GetMonitorInfo(MonitorFromWindow(win->hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
        SetWindowPos(win->hwnd, HWND_TOP,
                     mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        win->fullscreen = true;
    } else if (!on && win->fullscreen) {
        SetWindowLongPtrW(win->hwnd, GWL_STYLE, win->pre_fullscreen_style);
        SetWindowPos(win->hwnd, NULL,
                     win->pre_fullscreen_rect.left, win->pre_fullscreen_rect.top,
                     win->pre_fullscreen_rect.right - win->pre_fullscreen_rect.left,
                     win->pre_fullscreen_rect.bottom - win->pre_fullscreen_rect.top,
                     SWP_NOOWNERZORDER | SWP_FRAMECHANGED | SWP_NOZORDER);
        win->fullscreen = false;
    }
}

void hjp_window_set_opacity(HjpWindow *win, float op) {
    if (!win) return;
    /* op を [0.0, 1.0] にクランプしてからBYTEに変換 */
    if (op < 0.0f) op = 0.0f;
    if (op > 1.0f) op = 1.0f;
    /* Win64互換: GetWindowLongPtrW / SetWindowLongPtrW */
    SetWindowLongPtrW(win->hwnd, GWL_EXSTYLE,
                      GetWindowLongPtrW(win->hwnd, GWL_EXSTYLE) | WS_EX_LAYERED);
    SetLayeredWindowAttributes(win->hwnd, 0, (BYTE)(op * 255.0f), LWA_ALPHA);
}

void hjp_window_set_bordered(HjpWindow *win, bool on) {
    if (!win) return;
    /* Win64互換: LONG_PTR で取得・設定 */
    LONG_PTR style = GetWindowLongPtrW(win->hwnd, GWL_STYLE);
    if (on) style |= WS_CAPTION | WS_THICKFRAME;
    else    style &= ~(LONG_PTR)(WS_CAPTION | WS_THICKFRAME);
    SetWindowLongPtrW(win->hwnd, GWL_STYLE, style);
    SetWindowPos(win->hwnd, NULL, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
}

void hjp_window_set_always_on_top(HjpWindow *win, bool on) {
    if (!win) return;
    SetWindowPos(win->hwnd, on ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
}

int hjp_window_get_id(HjpWindow *win) {
    return win ? win->id : 0;
}

/* =====================================================================
 * OpenGL コンテキスト
 * ===================================================================*/

HjpGLContext hjp_gl_create_context(HjpWindow *win) {
    return win ? (HjpGLContext)win->hrc : NULL;
}

void hjp_gl_delete_context(HjpGLContext ctx) { (void)ctx; }

void hjp_gl_make_current(HjpWindow *win, HjpGLContext ctx) {
    if (!win) return;
    wglMakeCurrent(win->hdc, (HGLRC)ctx);
}

void hjp_gl_set_swap_interval(int interval) {
    typedef BOOL (WINAPI *wglSwapIntervalEXTProc)(int);
    static wglSwapIntervalEXTProc fn = NULL;
    static bool loaded = false;
    if (!loaded) {
        fn = (wglSwapIntervalEXTProc)wglGetProcAddress("wglSwapIntervalEXT");
        loaded = true;
    }
    if (fn) fn(interval);
}

void hjp_gl_swap_window(HjpWindow *win) {
    if (!win) return;
    SwapBuffers(win->hdc);
}

void hjp_gl_get_drawable_size(HjpWindow *win, int *w, int *h) {
    if (!win) { if (w) *w = 0; if (h) *h = 0; return; }
    RECT rc;
    GetClientRect(win->hwnd, &rc);
    if (w) *w = rc.right - rc.left;
    if (h) *h = rc.bottom - rc.top;
}

/* =====================================================================
 * イベント
 * ===================================================================*/

void hjp_pump_events(void) {
    MSG msg;
    unsigned pumped = 0;
    while (pumped++ < HJP_NATIVE_EVENTS && PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            HjpEvent quit = {.type = HJP_EVENT_QUIT}; push_event(&quit); continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}
bool hjp_poll_queued_event(HjpEvent *event) { return pop_event(event); }
bool hjp_poll_event(HjpEvent *event) { hjp_pump_events(); return hjp_poll_queued_event(event); }

/* =====================================================================
 * タイマー
 * ===================================================================*/

HjpTicks hjp_get_ticks(void) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (HjpTicks)((now.QuadPart - g_hjp.start_time.QuadPart) * 1000 /
                       g_hjp.perf_freq.QuadPart);
}

void hjp_delay(uint32_t ms) {
    Sleep(ms);
}

/* =====================================================================
 * クリップボード
 * ===================================================================*/

char *hjp_get_clipboard_text(void) {
    if (!OpenClipboard(NULL)) return strdup("");
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (!hData) { CloseClipboard(); return strdup(""); }
    WCHAR *wtext = (WCHAR *)GlobalLock(hData);
    if (!wtext) { CloseClipboard(); return strdup(""); }
    int len = WideCharToMultiByte(CP_UTF8, 0, wtext, -1, NULL, 0, NULL, NULL);
    char *text;
    if (len <= 0) {
        text = strdup(""); /* 変換失敗: 空文字列を返す */
    } else {
        text = (char *)malloc((size_t)len);
        if (text) {
            WideCharToMultiByte(CP_UTF8, 0, wtext, -1, text, len, NULL, NULL);
        } else {
            text = strdup(""); /* OOM フォールバック */
        }
    }
    GlobalUnlock(hData);
    CloseClipboard();
    return text;
}

void hjp_set_clipboard_text(const char *text) {
    if (!text) return;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    if (wlen <= 0) return;
    /* メモリ確保をOpenClipboard前に行い、失敗時はクリップボードを汚染しない */
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, (size_t)wlen * sizeof(WCHAR));
    if (!hMem) return;
    WCHAR *dst = (WCHAR *)GlobalLock(hMem);
    if (!dst) { GlobalFree(hMem); return; }
    MultiByteToWideChar(CP_UTF8, 0, text, -1, dst, wlen);
    GlobalUnlock(hMem);
    if (!OpenClipboard(NULL)) { GlobalFree(hMem); return; }
    EmptyClipboard();
    /* SetClipboardData成功時はhMemの所有権がOSに移る */
    if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
        GlobalFree(hMem);
    }
    CloseClipboard();
}

/* =====================================================================
 * テキスト入力
 * ===================================================================*/

void hjp_start_text_input(void) { g_hjp.text_input_active = true; }
void hjp_stop_text_input(void) {
    g_hjp.text_input_active = false;
    HWND focused = GetFocus();
    for (int i = 0; i < HJP_NATIVE_WINDOWS; i++) {
        HjpWindow *owner = g_hjp.queue.lanes[i].window;
        if (owner && owner->hwnd == focused) { hjp_win_ime_clear(owner, true); break; }
    }
}
void hjp_set_text_input_rect(HjpWindow *window, float x, float y, float w, float h) {
    if (!window || window->width <= 0 || window->height <= 0 ||
        !isfinite(x) || !isfinite(y) || !isfinite(w) || !isfinite(h) || w <= 0 || h <= 0) return;
    double left = fmax(0, fmin((double)x, (double)window->width - 1));
    double top = fmax(0, fmin((double)y, (double)window->height - 1));
    window->ime_rect = (RECT){(LONG)left, (LONG)top,
        (LONG)fmin((double)window->width, left + w), (LONG)fmin((double)window->height, top + h)};
    hjp_win_ime_place(window);
}
void hjp_reset_input(HjpWindow *window) {
    memset(g_hjp.keys, 0, sizeof(g_hjp.keys));
    g_hjp.mouseButtons = 0;
    if (window) {
        hjp_win_ime_clear(window, true);
        window->surrogate_high = 0;
        if (GetCapture() == window->hwnd) ReleaseCapture();
    }
}

/* =====================================================================
 * キーボード/マウス状態
 * ===================================================================*/

const uint8_t *hjp_get_keyboard_state(int *numkeys) {
    if (numkeys) *numkeys = 512;
    return g_hjp.keys;
}

uint32_t hjp_get_mouse_state(int *x, int *y) {
    if (x) *x = g_hjp.mouseX;
    if (y) *y = g_hjp.mouseY;
    return g_hjp.mouseButtons;
}

/* =====================================================================
 * カーソル
 * ===================================================================*/

HjpCursor hjp_create_system_cursor(int id) {
    LPCTSTR cur;
    switch (id) {
        case HJP_CURSOR_HAND:      cur = IDC_HAND; break;
        case HJP_CURSOR_IBEAM:     cur = IDC_IBEAM; break;
        case HJP_CURSOR_CROSSHAIR: cur = IDC_CROSS; break;
        case HJP_CURSOR_SIZEALL:   cur = IDC_SIZEALL; break;
        case HJP_CURSOR_SIZEWE:    cur = IDC_SIZEWE; break;
        case HJP_CURSOR_SIZENS:    cur = IDC_SIZENS; break;
        default:                   cur = IDC_ARROW; break;
    }
    return (HjpCursor)LoadCursor(NULL, cur);
}

void hjp_set_cursor(HjpCursor cursor) {
    SetCursor((HCURSOR)cursor);
}

void hjp_free_cursor(HjpCursor cursor) {
    /* システムカーソルは DestroyCursor 不要 */
    (void)cursor;
}

/* =====================================================================
 * ディスプレイ情報
 * ===================================================================*/

int hjp_get_num_displays(void) {
    return GetSystemMetrics(SM_CMONITORS);
}

void hjp_get_current_display_mode(int display_index, HjpDisplayMode *mode) {
    if (!mode) return;
    (void)display_index;
    DEVMODEW dm;
    memset(&dm, 0, sizeof(dm));
    dm.dmSize = sizeof(dm);
    EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm);
    mode->w = dm.dmPelsWidth;
    mode->h = dm.dmPelsHeight;
    mode->refresh_rate = dm.dmDisplayFrequency;
}

void hjp_get_display_dpi(int display_index, float *ddpi, float *hdpi, float *vdpi) {
    (void)display_index;
    HDC hdc = GetDC(NULL);
    float h = (float)GetDeviceCaps(hdc, LOGPIXELSX);
    float v = (float)GetDeviceCaps(hdc, LOGPIXELSY);
    ReleaseDC(NULL, hdc);
    if (ddpi) *ddpi = (h + v) / 2.0f;
    if (hdpi) *hdpi = h;
    if (vdpi) *vdpi = v;
}

/* =====================================================================
 * メモリ
 * ===================================================================*/
void hjp_free(void *ptr) { free(ptr); }

/* =====================================================================
 * フォント (GDI + Uniscribe ベース)
 * ===================================================================*/

typedef struct {
    HFONT   hfont;
    HDC     hdc;     /* メモリDC */
    HBITMAP hbmp;
    int     bmp_w, bmp_h;
    unsigned char *bits;
    float   pixel_size;
} HjpFontInternal;

HjpFont hjp_font_create_from_file(const char *path) {
    if (!path) return NULL;
    /* WindowsではAddFontResourceExでシステムに登録 */
    int wlen = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    if (wlen <= 0) return NULL;
    WCHAR *wpath = (WCHAR *)malloc((size_t)wlen * sizeof(WCHAR));
    if (!wpath) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, wlen);
    int added = AddFontResourceExW(wpath, FR_PRIVATE, 0);
    free(wpath);
    if (added == 0) return NULL;

    HjpFontInternal *f = (HjpFontInternal *)calloc(1, sizeof(HjpFontInternal));
    if (!f) return NULL;
    f->hdc = CreateCompatibleDC(NULL);
    if (!f->hdc) { free(f); return NULL; }
    f->pixel_size = 16;

    /* デフォルトフォント名取得 (最初の登録フォントを使う) */
    f->hfont = CreateFontW(-(int)f->pixel_size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, NULL);
    if (!f->hfont) { DeleteDC(f->hdc); free(f); return NULL; }
    SelectObject(f->hdc, f->hfont);
    return (HjpFont)f;
}

HjpFont hjp_font_create_from_mem(const unsigned char *data, int ndata) {
    /* メモリからフォント追加 */
    DWORD numFonts = 0;
    HANDLE hMem = AddFontMemResourceEx((void *)data, ndata, NULL, &numFonts);
    if (!hMem || numFonts == 0) return NULL;

    HjpFontInternal *f = (HjpFontInternal *)calloc(1, sizeof(HjpFontInternal));
    if (!f) return NULL;
    f->hdc = CreateCompatibleDC(NULL);
    if (!f->hdc) { free(f); return NULL; }
    f->pixel_size = 16;
    f->hfont = CreateFontW(-(int)f->pixel_size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, NULL);
    if (!f->hfont) { DeleteDC(f->hdc); free(f); return NULL; }
    SelectObject(f->hdc, f->hfont);
    return (HjpFont)f;
}

void hjp_font_destroy(HjpFont font) {
    if (!font) return;
    HjpFontInternal *f = (HjpFontInternal *)font;
    if (f->hdc) {
        /* DC が保持している GDI オブジェクトを先にストックオブジェクトに
         * 差し替えてから DeleteObject する (select 中に Delete するとリーク) */
        SelectObject(f->hdc, GetStockObject(SYSTEM_FONT));
        SelectObject(f->hdc, GetStockObject(DEFAULT_GUI_FONT));
        if (f->hbmp)  { SelectObject(f->hdc, GetStockObject(NULL_BRUSH)); DeleteObject(f->hbmp); }
        if (f->hfont) { DeleteObject(f->hfont); }
        DeleteDC(f->hdc);
    }
    free(f);
}

static void ensure_font_size(HjpFontInternal *f, float size) {
    if (f->pixel_size != size) {
        HFONT newfont = CreateFontW(-(int)size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, NULL);
        if (!newfont) return; /* フォント作成失敗時は変更しない */
        HFONT old = f->hfont;
        f->hfont = newfont;
        f->pixel_size = size;
        SelectObject(f->hdc, f->hfont);
        if (old) DeleteObject(old);
    }
}

int hjp_font_get_glyph(HjpFont font, float size, uint32_t codepoint,
                        unsigned char **bitmap, int *w, int *h,
                        int *xoff, int *yoff, float *advance) {
    if (!font) return 0;
    HjpFontInternal *f = (HjpFontInternal *)font;
    ensure_font_size(f, size);

    /* codepoint → WCHAR */
    WCHAR wch[2] = {0};
    int wchLen = 1;
    if (codepoint < 0x10000) {
        wch[0] = (WCHAR)codepoint;
    } else {
        /* サロゲートペア */
        codepoint -= 0x10000;
        wch[0] = (WCHAR)(0xD800 + (codepoint >> 10));
        wch[1] = (WCHAR)(0xDC00 + (codepoint & 0x3FF));
        wchLen = 2;
    }

    /* テキスト幅をGetTextExtentPoint32Wで取得 */
    SIZE textSize;
    GetTextExtentPoint32W(f->hdc, wch, wchLen, &textSize);

    int gw = textSize.cx;
    int gh = textSize.cy;
    if (gw <= 0 || gh <= 0) { gw = 1; gh = 1; }

    /* DIBSection を作成してグリフを描画 */
    if (f->bmp_w < gw || f->bmp_h < gh) {
        /* 旧BMPを先にDCから切り離してからDeleteObject (GDI破損防止) */
        SelectObject(f->hdc, GetStockObject(BLACK_BRUSH));
        if (f->hbmp) { DeleteObject(f->hbmp); f->hbmp = NULL; }
        f->bits = NULL;
        BITMAPINFO bmi;
        memset(&bmi, 0, sizeof(bmi));
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = gw;
        bmi.bmiHeader.biHeight = -gh; /* top-down */
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        f->hbmp = CreateDIBSection(f->hdc, &bmi, DIB_RGB_COLORS, (void **)&f->bits, NULL, 0);
        if (!f->hbmp || !f->bits) return 0; /* DIBSection作成失敗 */
        SelectObject(f->hdc, f->hbmp);
        /* フォントを再選択 (SelectObject(BLACK_BRUSH) でフォントが外れる場合に備える) */
        SelectObject(f->hdc, f->hfont);
        f->bmp_w = gw;
        f->bmp_h = gh;
    }

    /* DIBSectionを黒でクリア (前フレームのゴースト防止) */
    memset(f->bits, 0, (size_t)f->bmp_w * (size_t)f->bmp_h * 4);

    /* 黒背景に白文字で描画 */
    RECT rc = {0, 0, gw, gh};
    SetBkColor(f->hdc, RGB(0, 0, 0));
    SetTextColor(f->hdc, RGB(255, 255, 255));
    ExtTextOutW(f->hdc, 0, 0, ETO_OPAQUE, &rc, wch, wchLen, NULL);
    GdiFlush();

    /* アルファマップ抽出 (整数オーバーフロー対策: size_t で計算) */
    if (bitmap) {
        size_t npx = (size_t)gw * (size_t)gh;
        *bitmap = (unsigned char *)malloc(npx);
        if (!*bitmap) return 0;
        for (int row = 0; row < gh; row++) {
            for (int col = 0; col < gw; col++) {
                /* BGRAの R チャンネルをアルファとして使用 */
                const unsigned char *px = f->bits + ((size_t)row * (size_t)gw + (size_t)col) * 4;
                (*bitmap)[(size_t)row * (size_t)gw + (size_t)col] = px[2]; /* R */
            }
        }
    }
    if (w) *w = gw;
    if (h) *h = gh;
    if (xoff) *xoff = 0;
    if (yoff) *yoff = 0;
    if (advance) *advance = (float)textSize.cx;

    return 1;
}

void hjp_font_metrics(HjpFont font, float size,
                      float *ascent, float *descent, float *line_gap) {
    if (!font) {
        if (ascent) *ascent = size * 0.8f;
        if (descent) *descent = size * 0.2f;
        if (line_gap) *line_gap = size * 0.1f;
        return;
    }
    HjpFontInternal *f = (HjpFontInternal *)font;
    ensure_font_size(f, size);
    TEXTMETRICW tm;
    GetTextMetricsW(f->hdc, &tm);
    if (ascent)   *ascent   = (float)tm.tmAscent;
    if (descent)  *descent  = (float)tm.tmDescent;
    if (line_gap) *line_gap = (float)tm.tmExternalLeading;
}

float hjp_font_text_width(HjpFont font, float size, const char *str, const char *end) {
    if (!font || !str) return 0;
    HjpFontInternal *f = (HjpFontInternal *)font;
    ensure_font_size(f, size);

    int len = end ? (int)(end - str) : (int)strlen(str);
    if (len <= 0) return 0;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, str, len, NULL, 0);
    if (wlen <= 0) return 0;
    WCHAR *wstr = (WCHAR *)malloc(((size_t)wlen + 1) * sizeof(WCHAR));
    if (!wstr) return 0;
    MultiByteToWideChar(CP_UTF8, 0, str, len, wstr, wlen);
    wstr[wlen] = L'\0';

    SIZE textSize;
    GetTextExtentPoint32W(f->hdc, wstr, wlen, &textSize);
    free(wstr);
    return (float)textSize.cx;
}

/* =====================================================================
 * 画像読み込み (WIC — Windows Imaging Component)
 * ===================================================================*/

unsigned char *hjp_image_load_mem(const unsigned char *data, int ndata,
                                  int *w, int *h) {
    if (!data || ndata < 8) return NULL;

    /* フォールバック: 1x1 透明ピクセル
       完全なWIC実装は大規模なため、将来的に対応 */
    *w = 1; *h = 1;
    unsigned char *px = (unsigned char *)calloc(4, 1);
    return px;
}

void hjp_image_free(unsigned char *pixels) { free(pixels); }


int hjp_choose_file(HjpWindow *window,int mode,const char *const *extension,int count,char **path){
    *path=NULL;
    wchar_t *buffer=calloc(32768,sizeof(wchar_t));if(!buffer)return -1;
    int status=-1;
    if(mode==2){
        /* SHBrowseForFolderWは従来APIで、MAX_PATH超の取得は保証しない。 */
        BROWSEINFOW info={0};info.hwndOwner=window?window->hwnd:NULL;
        info.ulFlags=BIF_RETURNONLYFSDIRS;LPITEMIDLIST item=SHBrowseForFolderW(&info);
        if(!item)status=0;else{if(SHGetPathFromIDListW(item,buffer))status=1;CoTaskMemFree(item);}
    }else{
        wchar_t filter[256]={0};size_t at=0;
        /* Win32フィルタはname NUL mask NUL NUL の配列。 */
        const wchar_t *label=count?L"Files":L"All files";
        while(*label)filter[at++]=*label++;at++;
        if(!count){filter[at++]=L'*';filter[at++]=L'.';filter[at++]=L'*';}
        else for(int i=0;i<count;i++){
            if(i)filter[at++]=L';';filter[at++]=L'*';filter[at++]=L'.';
            for(const char*p=extension[i];*p;p++)filter[at++]=(wchar_t)(unsigned char)*p;
        }
        OPENFILENAMEW dialog={0};dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=window?window->hwnd:NULL;
        dialog.lpstrFilter=filter;dialog.nFilterIndex=1;dialog.lpstrFile=buffer;dialog.nMaxFile=32768;
        dialog.Flags=OFN_EXPLORER|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|(mode==1?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
        wchar_t def[16]={0};if(mode==1&&count){for(int i=0;extension[0][i];i++)def[i]=(wchar_t)(unsigned char)extension[0][i];dialog.lpstrDefExt=def;}
        BOOL picked=mode==1?GetSaveFileNameW(&dialog):GetOpenFileNameW(&dialog);
        status=picked?1:(CommDlgExtendedError()==0?0:-1);
    }
    if(status==1){
        int size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,buffer,-1,NULL,0,NULL,NULL);
        if(size<=0||!(*path=malloc((size_t)size)))status=-1;
        else if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,buffer,-1,*path,size,NULL,NULL)){free(*path);*path=NULL;status=-1;}
    }
    free(buffer);return status;
}

#endif /* _WIN32 */
