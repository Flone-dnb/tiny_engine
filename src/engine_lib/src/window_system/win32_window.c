#include <window_system/win32_window.h>
#if defined(WIN32)

#if !defined(_MSC_VER)
/* we're on windows and not VC compiler */
#error "expected _MSC_VER to be defined"
#else
#if _MSC_VER <= 1200
#define WINDOWS_98_AND_BELOW
#endif
#endif

#include <stdlib.h>
#include <stdbool.h>
#include <math.h>
#include <io/log.h>
#include <misc/wchar_funcs.h>
#include <math/math_funcs.h>
#include <window_system/os_window.h>
#define NOMINMAX
#if defined(WINDOWS_98_AND_BELOW)
/* to support WM_MOUSEWHEEL event mark that we are targeting Windows 98 (will not work on Windows 95) */
#ifndef _WIN32_WINDOWS
#define _WIN32_WINDOWS 0x0410
#endif
#endif
#include <Windows.h>
#include <windowsx.h>
#include <glad/gl.h>
#include "wglext.h"

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "opengl32.lib") /* for wgl functions */

/* no XInput or raw input on VC 6.0 */
#if !defined(WINDOWS_98_AND_BELOW)
#define HAVE_XINPUT
#define HAVE_RAWINPUT
#endif

#if defined(HAVE_XINPUT)
#include <Xinput.h>
#pragma comment(lib, "XInput.lib")
#ifndef XUSER_MAX_COUNT
#define XUSER_MAX_COUNT 4
#endif
#endif

#if defined(WINDOWS_98_AND_BELOW)
#define GetWindowLongPtr GetWindowLong
#define SetWindowLongPtr SetWindowLong
#define GWLP_USERDATA GWL_USERDATA
#define LONG_PTR LONG
#endif

typedef BOOL(WINAPI* SetProcessDPIAwarePtr)(void);

typedef struct te_win32_window {
    HWND hwnd;
    HDC hdc;
    HGLRC hglrc;

    float cached_cursor_x;
    float cached_cursor_y;

    te_keyboard_modifiers keyboard_mods;

#if defined(HAVE_XINPUT)
    XINPUT_STATE xinput_state;
    unsigned char controller_id; /* 255 if not connected */
#endif

#if !defined(HAVE_RAWINPUT)
    int prev_cursor_x;
    int prev_cursor_y;
    unsigned int window_width;
    unsigned int window_height;
#endif

    bool capture_mouse;
    bool is_cached_cursor_pos_valid;

    bool vsync_enabled;
    bool has_focus;
} te_win32_window;

static PFNWGLCHOOSEPIXELFORMATARBPROC wglChoosePixelFormatARB = NULL;
static PFNWGLSWAPINTERVALEXTPROC wglSwapIntervalEXT = NULL;
static const char* window_class = "TinyEngineWindowClass";
static HMODULE opengl32dll = NULL;

static void
process_wm_char(te_os_window* os_window, wchar_t ch) {
    static char utf8[8];
    int n;

    if (ch == L'\b' || ch == L'\r' || ch == L'\t' || ch == L'\x1B') {
        return;
    }

    n = WideCharToMultiByte(CP_UTF8, 0, &ch, 1, utf8, sizeof(utf8), NULL, NULL);
    prv_os_window_get_callbacks(os_window)->on_text_input(os_window, &utf8[0]);
}

static LRESULT CALLBACK
wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    te_os_window* os_window = (te_os_window*)GetWindowLongPtr(hwnd, GWLP_USERDATA);
    if (os_window != NULL) {
        te_os_window_callbacks* callbacks = prv_os_window_get_callbacks(os_window);
        if (callbacks != NULL) {
            switch (msg) {
#if defined(HAVE_RAWINPUT)
                case WM_INPUT: {
                    te_win32_window* win32_window =
                        (te_win32_window*)prv_os_window_get_impl(os_window);

                    static BYTE buffer[sizeof(RAWINPUT)];
                    UINT size = sizeof(buffer);
                    RAWINPUT* raw;

                    if (GetRawInputData(
                            (HRAWINPUT)lparam, RID_INPUT, buffer, &size,
                            sizeof(RAWINPUTHEADER))
                        != size) {
                        return 0;
                    }

                    if (!win32_window->has_focus) {
                        /* if we lost focus (clicked on the second monitor) and click back on the app
                         * we won't receive focus (we have to click on the icon or explicitly alt tab)
                         * to fix this case: */
                        SetForegroundWindow(win32_window->hwnd);
                        SetActiveWindow(win32_window->hwnd);
                        win32_window->has_focus = true;
                    }

                    raw = (RAWINPUT*)buffer;
                    if (raw->header.dwType == RIM_TYPEMOUSE) {
                        RAWMOUSE* mouse = &raw->data.mouse;
                        te_win32_window* win32_window =
                            (te_win32_window*)prv_os_window_get_impl(os_window);

                        if ((mouse->usFlags & MOUSE_MOVE_ABSOLUTE) == 0) {
                            win32_window->is_cached_cursor_pos_valid = false;
                            callbacks->on_mouse_move(
                                os_window, (float)mouse->lLastX, (float)mouse->lLastY);
                        }

                        if (mouse->usButtonFlags & RI_MOUSE_LEFT_BUTTON_DOWN) {
                            callbacks->on_mouse_button_pressed(os_window, TE_MB_LEFT);
                        }
                        if (mouse->usButtonFlags & RI_MOUSE_LEFT_BUTTON_UP) {
                            callbacks->on_mouse_button_released(os_window, TE_MB_LEFT);
                        }
                        if (mouse->usButtonFlags & RI_MOUSE_RIGHT_BUTTON_DOWN) {
                            callbacks->on_mouse_button_pressed(os_window, TE_MB_RIGHT);
                        }
                        if (mouse->usButtonFlags & RI_MOUSE_RIGHT_BUTTON_UP) {
                            callbacks->on_mouse_button_released(os_window, TE_MB_RIGHT);
                        }
                        if (mouse->usButtonFlags & RI_MOUSE_MIDDLE_BUTTON_DOWN) {
                            callbacks->on_mouse_button_pressed(os_window, TE_MB_MIDDLE);
                        }
                        if (mouse->usButtonFlags & RI_MOUSE_MIDDLE_BUTTON_UP) {
                            callbacks->on_mouse_button_released(os_window, TE_MB_MIDDLE);
                        }
                        if (mouse->usButtonFlags & RI_MOUSE_BUTTON_4_DOWN) {
                            callbacks->on_mouse_button_pressed(os_window, TE_MB_X1);
                        }
                        if (mouse->usButtonFlags & RI_MOUSE_BUTTON_4_UP) {
                            callbacks->on_mouse_button_released(os_window, TE_MB_X1);
                        }
                        if (mouse->usButtonFlags & RI_MOUSE_BUTTON_5_DOWN) {
                            callbacks->on_mouse_button_pressed(os_window, TE_MB_X2);
                        }
                        if (mouse->usButtonFlags & RI_MOUSE_BUTTON_5_UP) {
                            callbacks->on_mouse_button_released(os_window, TE_MB_X2);
                        }

                        if (mouse->usButtonFlags & RI_MOUSE_WHEEL) {
                            callbacks->on_mouse_scroll_moved(
                                os_window, (float)mouse->usButtonData);
                        }

                        return 0;
                    }
                }
#else
                case WM_MOUSEMOVE: {
                    te_win32_window* win32_window =
                        (te_win32_window*)prv_os_window_get_impl(os_window);
                    int x, y, diff_x, diff_y;

                    if (!win32_window->has_focus) {
                        break;
                    }

                    x = LOWORD(lparam);
                    y = HIWORD(lparam);

                    if (win32_window->capture_mouse && x == win32_window->prev_cursor_x
                        && y == win32_window->prev_cursor_y) {
                        break;
                    }

                    diff_x = x - win32_window->prev_cursor_x;
                    diff_y = y - win32_window->prev_cursor_y;

                    if (win32_window->capture_mouse) {
                        win32_window_set_cursor_position(
                            os_window, (float)(win32_window->window_width / 2),
                            (float)(win32_window->window_height / 2));
                    } else {
                        win32_window->prev_cursor_x = x;
                        win32_window->prev_cursor_y = y;

                        win32_window->is_cached_cursor_pos_valid = false;
                    }

                    callbacks->on_mouse_move(os_window, (float)diff_x, (float)diff_y);
                    break;
                }
                case WM_LBUTTONDOWN: {
                    callbacks->on_mouse_button_pressed(os_window, TE_MB_LEFT);
                    break;
                }
                case WM_LBUTTONUP: {
                    callbacks->on_mouse_button_released(os_window, TE_MB_LEFT);
                    break;
                }
                case WM_RBUTTONDOWN: {
                    callbacks->on_mouse_button_pressed(os_window, TE_MB_RIGHT);
                    break;
                }
                case WM_RBUTTONUP: {
                    callbacks->on_mouse_button_released(os_window, TE_MB_RIGHT);
                    break;
                }
                case WM_MBUTTONDOWN: {
                    callbacks->on_mouse_button_pressed(os_window, TE_MB_MIDDLE);
                    break;
                }
                case WM_MBUTTONUP: {
                    callbacks->on_mouse_button_released(os_window, TE_MB_MIDDLE);
                    break;
                }
                case WM_MOUSEWHEEL: {
                    short delta = (short)HIWORD(wparam);
                    callbacks->on_mouse_scroll_moved(os_window, (float)delta);
                    break;
                }
#endif
                case WM_CHAR: {
                    process_wm_char(os_window, (wchar_t)wparam);
                    break;
                }
                case WM_KEYDOWN: {
                    enum te_keyboard_button button;

                    UINT scancode = (lparam >> 16) & 0xFF;
                    bool is_extended = (lparam & (1 << 24)) != 0;
                    UINT code = is_extended ? (0xE000u | scancode) : scancode;

                    bool is_repeat = (lparam & (1 << 30)) != 0;

                    /* update keyboard modifiers */
                    te_win32_window* win32_window =
                        (te_win32_window*)prv_os_window_get_impl(os_window);
                    button = (enum te_keyboard_button)(code);
                    if (button == TE_KB_LEFT_ALT) {
                        win32_window->keyboard_mods.bitmask |= 1;
                    } else if (button == TE_KB_LEFT_CONTROL) {
                        win32_window->keyboard_mods.bitmask |= 2;
                    } else if (button == TE_KB_LEFT_SHIFT) {
                        win32_window->keyboard_mods.bitmask |= 4;
                    }

                    callbacks->on_keyboard_button_pressed(
                        os_window, button, is_repeat, win32_window->keyboard_mods);
                    break;
                }
                case WM_KEYUP: {
                    enum te_keyboard_button button;

                    UINT scancode = (lparam >> 16) & 0xFF;
                    bool is_extended = (lparam & (1 << 24)) != 0;
                    UINT code = is_extended ? (0xE000u | scancode) : scancode;

                    /* update keyboard modifiers */
                    te_win32_window* win32_window =
                        (te_win32_window*)prv_os_window_get_impl(os_window);
                    button = (enum te_keyboard_button)(code);
                    if (button == TE_KB_LEFT_ALT) {
                        win32_window->keyboard_mods.bitmask &= ~1;
                    } else if (button == TE_KB_LEFT_CONTROL) {
                        win32_window->keyboard_mods.bitmask &= ~2;
                    } else if (button == TE_KB_LEFT_SHIFT) {
                        win32_window->keyboard_mods.bitmask &= ~4;
                    }

                    callbacks->on_keyboard_button_released(
                        os_window, button, win32_window->keyboard_mods);
                    break;
                }
                case WM_SETFOCUS: {
                    te_win32_window* win32_window =
                        (te_win32_window*)prv_os_window_get_impl(os_window);

                    if (win32_window->capture_mouse) {
                        win32_window_capture_mouse_cursor(os_window, true);
                    }

                    win32_window->has_focus = true;
                    callbacks->on_received_focus(os_window);
                    break;
                }
                case WM_KILLFOCUS: {
                    te_win32_window* win32_window =
                        (te_win32_window*)prv_os_window_get_impl(os_window);
                    win32_window->has_focus = false;
                    callbacks->on_lost_focus(os_window);

                    if (win32_window->capture_mouse) {
                        /* remove mouse capture on losing focus but restore it back when will get focus */
                        win32_window_capture_mouse_cursor(os_window, false);
                        win32_window->capture_mouse = true;
                    }
                    break;
                }
                case WM_SIZE: {
                    unsigned int width = (unsigned int)LOWORD(lparam);
                    unsigned int height = (unsigned int)HIWORD(lparam);
                    te_win32_window* win32_window =
                        (te_win32_window*)prv_os_window_get_impl(os_window);
#if !defined(HAVE_RAWINPUT)
                    win32_window->window_width = width;
                    win32_window->window_height = height;
#endif
                    prv_os_window_on_size_changed(os_window, width, height);
                    callbacks->on_resized(os_window, width, height);

                    if (win32_window->capture_mouse) {
                        /* recapture in case window moved to another monitor (needs clip rect update) */
                        win32_window_capture_mouse_cursor(os_window, false);
                        win32_window_capture_mouse_cursor(os_window, true);
                    }
                    break;
                }
#if defined(HAVE_XINPUT)
                case WM_DEVICECHANGE: {
                    te_win32_window* win32_window =
                        (te_win32_window*)prv_os_window_get_impl(os_window);
                    if (win32_window->controller_id == 255) {
                        DWORD i;
                        /* check if newly connected */
                        for (i = 0; i < XUSER_MAX_COUNT; i++) {
                            memset(&win32_window->xinput_state, 0, sizeof(XINPUT_STATE));
                            if (XInputGetState(i, &win32_window->xinput_state)
                                == ERROR_SUCCESS) {
                                win32_window->controller_id = (unsigned char)i;
                                log_info(__FILE__, __LINE__, "gamepad connected");
                                callbacks->on_gamepad_connected(os_window);
                                break;
                            }
                        }
                    } else {
                        /* check if disconnected */
                        memset(&win32_window->xinput_state, 0, sizeof(XINPUT_STATE));
                        if (XInputGetState(
                                win32_window->controller_id, &win32_window->xinput_state)
                            != ERROR_SUCCESS) {
                            win32_window->controller_id = 255;
                            log_info(__FILE__, __LINE__, "gamepad disconnected");
                            callbacks->on_gamepad_disconnected(os_window);
                        }
                    }
                    break;
                }
#endif
                case WM_SYSKEYDOWN: {
                    BOOL alt_down = (lparam & (1 << 29)) != 0;
                    if (wparam == VK_F4 && alt_down) {
                        PostMessageA(hwnd, WM_CLOSE, 0, 0);
                        return 0;
                    }
                    break;
                }
                case WM_CLOSE: {
                    os_window_close(os_window);
                    PostQuitMessage(0);
                    break;
                }
            }
        }
    }

    return DefWindowProcA(hwnd, msg, wparam, lparam);
}

static void
load_wgl_extensions(void) {
    HWND dummy;
    HDC dummy_dc;
    HGLRC dummy_rc;
    PIXELFORMATDESCRIPTOR pfd;
    int pf;

    WNDCLASSA wc = {0};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "DummyWindowClass";
    if (!RegisterClassA(&wc)) {
        log_error(__FILE__, __LINE__, "failed to register a dummy window class");
        abort();
    }

    dummy = CreateWindowExA(
        0, "DummyWindowClass", "", WS_OVERLAPPEDWINDOW, 0, 0, 1, 1, NULL, NULL, wc.hInstance,
        NULL);
    if (!dummy) {
        log_error(__FILE__, __LINE__, "failed to create a dummy window");
        abort();
    }
    dummy_dc = GetDC(dummy);

    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 8;
    pfd.cStencilBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;
    pf = ChoosePixelFormat(dummy_dc, &pfd);
    SetPixelFormat(dummy_dc, pf, &pfd);

    dummy_rc = wglCreateContext(dummy_dc);
    wglMakeCurrent(dummy_dc, dummy_rc);

    wglChoosePixelFormatARB =
        (PFNWGLCHOOSEPIXELFORMATARBPROC)wglGetProcAddress("wglChoosePixelFormatARB");
    if (wglChoosePixelFormatARB == NULL) {
        log_error(__FILE__, __LINE__, "failed to load wgl extension wglChoosePixelFormatARB");
        abort();
    }

    wglSwapIntervalEXT = (PFNWGLSWAPINTERVALEXTPROC)wglGetProcAddress("wglSwapIntervalEXT");
    if (wglSwapIntervalEXT == NULL) {
        log_warn(__FILE__, __LINE__, "wglSwapIntervalEXT not supported");
    }

    wglMakeCurrent(NULL, NULL);

    wglDeleteContext(dummy_rc);
    ReleaseDC(dummy, dummy_dc);
    DestroyWindow(dummy);
    UnregisterClassA("DummyWindowClass", wc.hInstance);
}

static GLADloadfunc
gladloadproc(const char* name) {
    GLADloadfunc func = (GLADloadfunc)wglGetProcAddress(name);
    if (func == NULL) {
        if (opengl32dll == NULL) {
            opengl32dll = LoadLibraryA("opengl32.dll");
            if (opengl32dll == NULL) {
                log_error(__FILE__, __LINE__, "failed to load opengl32.dll");
                abort();
            }
        }
        func = (GLADloadfunc)GetProcAddress(opengl32dll, name);
        /* note: don't check if this one is NULL, it can be a valid NULL */
    }

    return func;
}

void
win32_window_create(te_os_window* os_window, const char* title) {
    te_win32_window* win32_window;
    HINSTANCE hinstance;
    PIXELFORMATDESCRIPTOR pfd;
    WNDCLASSEXA wc = {0};
#if defined(HAVE_RAWINPUT)
    RAWINPUTDEVICE rid = {0};
#endif
    RECT rect;
    UINT num_formats;
    int screen_w;
    int screen_h;
    int width;
    int height;
    int pixel_format;

    const int pixel_attribs[] = {
        WGL_DRAW_TO_WINDOW_ARB,
        GL_TRUE,
        WGL_SUPPORT_OPENGL_ARB,
        GL_TRUE,
        WGL_DOUBLE_BUFFER_ARB,
        GL_TRUE,
        WGL_PIXEL_TYPE_ARB,
        WGL_TYPE_RGBA_ARB,
        WGL_COLOR_BITS_ARB,
        TE_OS_WINDOW_COLOR_BITS,
        WGL_DEPTH_BITS_ARB,
        TE_OS_WINDOW_DEPTH_BITS,
        WGL_STENCIL_BITS_ARB,
        TE_OS_WINDOW_STENCIL_BITS,
        TE_OS_WINDOW_MSAA > 1 ? WGL_SAMPLE_BUFFERS_ARB : 0,
        TE_OS_WINDOW_MSAA > 1 ? GL_TRUE : 0,
        TE_OS_WINDOW_MSAA > 1 ? WGL_SAMPLES_ARB : 0,
        TE_OS_WINDOW_MSAA > 1 ? TE_OS_WINDOW_MSAA : 0,
        0};

    const int context_attribs[] = {
        WGL_CONTEXT_MAJOR_VERSION_ARB,
        TE_OS_WINDOW_GL_MAJOR_VERSION,
        WGL_CONTEXT_MINOR_VERSION_ARB,
        TE_OS_WINDOW_GL_MINOR_VERSION,
        WGL_CONTEXT_PROFILE_MASK_ARB,
#if TE_OS_WINDOW_GL_PROFILE_COMPATIBILITY == 1
        WGL_CONTEXT_COMPATIBILITY_PROFILE_BIT_ARB,
#else
        WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
#endif
#if defined(DEBUG)
        WGL_CONTEXT_FLAGS_ARB,
        WGL_CONTEXT_DEBUG_BIT_ARB,
#endif
        0};

    /* check for SetProcessDPIAware (instead of calling directly) because on old Windows versions it does not exist */
    {
        HMODULE user32 = LoadLibrary("user32.dll");
        if (user32 != NULL) {
            SetProcessDPIAwarePtr func =
                (SetProcessDPIAwarePtr)GetProcAddress(user32, "SetProcessDPIAware");
            if (func != NULL) {
                func();
            }
            FreeLibrary(user32);
        }
    }

    load_wgl_extensions();

    win32_window = malloc(sizeof(te_win32_window));
    memset(win32_window, 0, sizeof(te_win32_window));
    prv_os_window_set_impl(os_window, win32_window);

    hinstance = GetModuleHandle(NULL);

    wc.cbSize = sizeof(WNDCLASSEXA);
    wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinstance;
    wc.hCursor = NULL;
    wc.lpszClassName = window_class;
    if (!RegisterClassExA(&wc)) {
        log_error(__FILE__, __LINE__, "failed to register window class");
        abort();
    }

    screen_w = GetSystemMetrics(SM_CXSCREEN);
    screen_h = GetSystemMetrics(SM_CYSCREEN);

    /* fullscreen borderless window */
    win32_window->hwnd = CreateWindowExA(
        WS_EX_APPWINDOW, window_class, title, WS_POPUP | WS_VISIBLE | WS_MAXIMIZE, 0, 0,
        screen_w, screen_h, NULL, NULL, hinstance, NULL);
    if (!win32_window->hwnd) {
        log_error(__FILE__, __LINE__, "failed to create window");
        abort();
    }

    SetWindowLongPtr(win32_window->hwnd, GWLP_USERDATA, (LONG_PTR)os_window);
    SetWindowPos(win32_window->hwnd, HWND_TOP, 0, 0, screen_w, screen_h, SWP_FRAMECHANGED);
    ShowWindow(win32_window->hwnd, SW_SHOWMAXIMIZED);
    SetForegroundWindow(win32_window->hwnd);

    win32_window->hdc = GetDC(win32_window->hwnd);

    if (!wglChoosePixelFormatARB(
            win32_window->hdc, pixel_attribs, NULL, 1, &pixel_format, &num_formats)
        || num_formats == 0) {
        /* fallback */
        pfd.nSize = sizeof(pfd);
        pfd.nVersion = 1;
        pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        pfd.iPixelType = PFD_TYPE_RGBA;
        pfd.cColorBits = TE_OS_WINDOW_COLOR_BITS;
        pfd.cDepthBits = TE_OS_WINDOW_DEPTH_BITS;
        pfd.cStencilBits = TE_OS_WINDOW_STENCIL_BITS;
        pfd.iLayerType = PFD_MAIN_PLANE;
        pixel_format = ChoosePixelFormat(win32_window->hdc, &pfd);
    } else {
        DescribePixelFormat(win32_window->hdc, pixel_format, sizeof(pfd), &pfd);
    }

    if (!SetPixelFormat(win32_window->hdc, pixel_format, &pfd)) {
        log_error(__FILE__, __LINE__, "failed to set pixel format");
        abort();
    }

    win32_window->hglrc = wglCreateContext(win32_window->hdc);
    if (win32_window->hglrc == NULL) {
#if defined(WIN32)
        MessageBoxA(NULL, "Error", "failed to create OpenGL context", MB_OK);
#endif
        log_error(__FILE__, __LINE__, "failed to create OpenGL context");
        abort();
    }

    wglMakeCurrent(win32_window->hdc, win32_window->hglrc);

    if (gladLoadGL((GLADloadfunc)gladloadproc) == 0) {
#if defined(WIN32)
        MessageBoxA(NULL, "Error", "failed to initialize OpenGL", MB_OK);
#endif
        log_error(__FILE__, __LINE__, "failed to initialize OpenGL");
        abort();
    }

    /* disable vsync */
    if (wglSwapIntervalEXT != NULL) {
        wglSwapIntervalEXT(0);
    }
    win32_window->vsync_enabled = false;

    win32_window->has_focus = true;

#if defined(HAVE_RAWINPUT)
    /* NOTE: RIDEV_NOLEGACY should only be used for fullscreen apps
     * because it disables lots of window events that are needed for windowed apps */
    rid.usUsagePage = 0x01;
    rid.usUsage = 0x02; /* mouse */
    rid.dwFlags =
        RIDEV_NOLEGACY; /* (see note from above) disable events like MOUSEMOVE for perf */
    rid.hwndTarget = win32_window->hwnd;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));
#else
    win32_window->prev_cursor_x = 0;
    win32_window->prev_cursor_y = 0;
#endif

    win32_window->capture_mouse = false;
    win32_window->is_cached_cursor_pos_valid = false;
    win32_window->keyboard_mods.bitmask = 0;

    /* should return the actual pixel count
     * not affected by the DPI because we set DPI awareness */
    GetClientRect(win32_window->hwnd, &rect);
    width = rect.right - rect.left;
    height = rect.bottom - rect.top;
    /* set initial size */
    prv_os_window_on_size_changed(os_window, (unsigned int)width, (unsigned int)height);

    SetCursor(LoadCursor(NULL, IDC_ARROW));

#if defined(HAVE_XINPUT)
    {
        /* check controller */
        DWORD i;
        win32_window->controller_id = 255;
        for (i = 0; i < XUSER_MAX_COUNT; i++) {
            memset(&win32_window->xinput_state, 0, sizeof(XINPUT_STATE));
            if (XInputGetState(i, &win32_window->xinput_state) == ERROR_SUCCESS) {
                win32_window->controller_id = (unsigned char)i;
                log_info(__FILE__, __LINE__, "gamepad connected");
                /* note: don't trigger gamepad_connected callback here */
                break;
            }
        }
    }
#endif

#if !defined(HAVE_RAWINPUT)
    {
        float x, y;
        win32_window_get_cursor_position(os_window, &x, &y);
        win32_window->prev_cursor_x = (int)x;
        win32_window->prev_cursor_y = (int)y;

        os_window_get_size(
            os_window, &win32_window->window_width, &win32_window->window_height);
    }
#endif
}

void
win32_window_destroy(te_os_window* os_window) {
    te_win32_window* wnd = prv_os_window_get_impl(os_window);
    SetWindowLongPtr(wnd->hwnd, GWLP_USERDATA, (LONG_PTR)NULL);

    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(wnd->hglrc);

    ReleaseDC(wnd->hwnd, wnd->hdc);

    DestroyWindow(wnd->hwnd);
    UnregisterClassA(window_class, GetModuleHandle(NULL));

    free(wnd);
    prv_os_window_set_impl(os_window, NULL);

    if (opengl32dll != NULL) {
        FreeLibrary(opengl32dll);
        opengl32dll = NULL;
    }
}

#if defined(HAVE_XINPUT)
static void
trigger_gamepad_button_events(
    te_os_window* os_window, te_os_window_callbacks* callbacks, DWORD prev_state,
    DWORD new_state) {
    bool was_pressed, now_pressed;

#define CHECK_GAMEPAD_BUTTON(xbutton, engine_button)                                          \
    was_pressed = (bool)(prev_state & xbutton);                                               \
    now_pressed = (bool)(new_state & xbutton);                                                \
    if (!was_pressed && now_pressed) {                                                        \
        callbacks->on_gamepad_button_pressed(os_window, engine_button);                       \
    } else if (was_pressed && !now_pressed) {                                                 \
        callbacks->on_gamepad_button_released(os_window, engine_button);                      \
    }

    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_X, TE_GB_LEFT);
    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_Y, TE_GB_UP);
    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_B, TE_GB_RIGHT);
    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_A, TE_GB_DOWN);
    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_START, TE_GB_START);
    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_BACK, TE_GB_BACK);
    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_DPAD_LEFT, TE_GB_DPAD_LEFT);
    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_DPAD_UP, TE_GB_DPAD_UP);
    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_DPAD_RIGHT, TE_GB_DPAD_RIGHT);
    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_DPAD_DOWN, TE_GB_DPAD_DOWN);
    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_LEFT_THUMB, TE_GB_LEFT_STICK);
    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_RIGHT_THUMB, TE_GB_RIGHT_STICK);
    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_LEFT_SHOULDER, TE_GB_LEFT_SHOULDER);
    CHECK_GAMEPAD_BUTTON(XINPUT_GAMEPAD_RIGHT_SHOULDER, TE_GB_RIGHT_SHOULDER);
}

static void
check_thumbstick_changes(
    te_os_window* os_window, te_os_window_callbacks* callbacks, XINPUT_GAMEPAD* prev_state,
    XINPUT_GAMEPAD* new_state) {
#define CHECK_GAMEPAD_AXIS(xaxis, engine_axis, sign)                                          \
    if (prev_state->xaxis != new_state->xaxis) {                                              \
        float prev_abs_norm = math_abs(math_max(-1, (float)prev_state->xaxis / 32767));       \
        float norm = math_max(-1, (float)new_state->xaxis / 32767);                           \
        float abs_norm = math_abs(norm);                                                      \
        if (prev_abs_norm > TE_OS_WINDOW_GAMEPAD_AXIS_DEADZONE                                \
            || abs_norm > TE_OS_WINDOW_GAMEPAD_AXIS_DEADZONE) {                               \
            float pos = abs_norm < TE_OS_WINDOW_GAMEPAD_AXIS_DEADZONE                         \
                            ? 0.0f                                                            \
                            : (abs_norm - TE_OS_WINDOW_GAMEPAD_AXIS_DEADZONE)                 \
                                  * (norm < 0.0f ? -1.0f : 1.0f);                             \
            pos /= 1.0f - TE_OS_WINDOW_GAMEPAD_AXIS_DEADZONE;                                 \
            callbacks->on_gamepad_axis_moved(os_window, engine_axis, pos* sign);              \
        }                                                                                     \
    }

    CHECK_GAMEPAD_AXIS(sThumbLX, TE_GA_LEFT_STICK_X, 1);
    CHECK_GAMEPAD_AXIS(sThumbLY, TE_GA_LEFT_STICK_Y, -1);
    CHECK_GAMEPAD_AXIS(sThumbRX, TE_GA_RIGHT_STICK_X, 1);
    CHECK_GAMEPAD_AXIS(sThumbRY, TE_GA_RIGHT_STICK_Y, -1);
}
#endif

void
win32_window_poll_event(te_os_window* os_window) {
    MSG msg;

    te_win32_window* win32_window = prv_os_window_get_impl(os_window);
    win32_window->is_cached_cursor_pos_valid = false;

    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            os_window_should_close(os_window);
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

#if defined(HAVE_XINPUT)
    /* check gamepad input changes */
    if (win32_window->controller_id != 255) {
        XINPUT_GAMEPAD prev_state = win32_window->xinput_state.Gamepad;
        memset(&win32_window->xinput_state, 0, sizeof(XINPUT_STATE));
        if (XInputGetState(win32_window->controller_id, &win32_window->xinput_state)
            == ERROR_SUCCESS) {
            te_os_window_callbacks* callbacks = prv_os_window_get_callbacks(os_window);
            XINPUT_GAMEPAD* new_state = &win32_window->xinput_state.Gamepad;

            if (prev_state.wButtons != new_state->wButtons) {
                trigger_gamepad_button_events(
                    os_window, callbacks, prev_state.wButtons, new_state->wButtons);
            }
            if (prev_state.bLeftTrigger != new_state->bLeftTrigger) {
                callbacks->on_gamepad_axis_moved(
                    os_window, TE_GA_LEFT_TRIGGER, (float)new_state->bLeftTrigger / 255.0f);
            }
            if (prev_state.bRightTrigger != new_state->bRightTrigger) {
                callbacks->on_gamepad_axis_moved(
                    os_window, TE_GA_RIGHT_TRIGGER, (float)new_state->bRightTrigger / 255.0f);
            }
            check_thumbstick_changes(os_window, callbacks, &prev_state, new_state);
        } else {
            win32_window->controller_id = 255;
            log_info(__FILE__, __LINE__, "gamepad disconnected");
            prv_os_window_get_callbacks(os_window)->on_gamepad_disconnected(os_window);
        }
    }
#endif
}

void
win32_window_set_cursor_position(te_os_window* os_window, float x, float y) {
    te_win32_window* win32_window = prv_os_window_get_impl(os_window);

    POINT p = {(long)x, (long)y};
    ClientToScreen(win32_window->hwnd, &p);
    SetCursorPos(p.x, p.y);
}

void
win32_window_get_cursor_position(te_os_window* os_window, float* x, float* y) {
    te_win32_window* win32_window = prv_os_window_get_impl(os_window);

    if (win32_window->is_cached_cursor_pos_valid) {
        (*x) = win32_window->cached_cursor_x;
        (*y) = win32_window->cached_cursor_y;
    } else {
        POINT p;
        GetCursorPos(&p);
        ScreenToClient(win32_window->hwnd, &p);
        (*x) = (float)p.x;
        (*y) = (float)p.y;

        win32_window->cached_cursor_x = (*x);
        win32_window->cached_cursor_y = (*y);
        win32_window->is_cached_cursor_pos_valid = true;
    }
}

unsigned int
win32_window_get_refresh_rate(te_os_window* os_window) {
    te_win32_window* win32_window = prv_os_window_get_impl(os_window);

    int refresh = GetDeviceCaps(win32_window->hdc, VREFRESH);
    if (refresh < 60) {
        refresh = 60;
    }

    return (unsigned int)refresh;
}

void
win32_window_set_enable_vsync(struct te_os_window* os_window, bool enable) {
    te_win32_window* win32_window = prv_os_window_get_impl(os_window);

    if (wglSwapIntervalEXT == NULL) {
        return;
    }

    wglSwapIntervalEXT(enable ? 1 : 0);
    win32_window->vsync_enabled = enable;
}

bool
win32_window_is_vsync_enabled(struct te_os_window* os_window) {
    te_win32_window* win32_window = prv_os_window_get_impl(os_window);
    return win32_window->vsync_enabled;
}

void
win32_window_capture_mouse_cursor(te_os_window* os_window, bool capture) {
    te_win32_window* win32_window = prv_os_window_get_impl(os_window);

    /* note: don't check if capture is the same as we have,
     * we call this function from msg loop internally */

    win32_window->capture_mouse = capture;

    if (capture) {
#if defined(HAVE_RAWINPUT)
        RECT client_rect;

        GetClientRect(win32_window->hwnd, &client_rect);
        MapWindowPoints(win32_window->hwnd, NULL, (POINT*)&client_rect, 2);

        ClipCursor(&client_rect);
#else
        win32_window->prev_cursor_x = win32_window->window_width / 2;
        win32_window->prev_cursor_y = win32_window->window_height / 2;
        win32_window_set_cursor_position(
            os_window, (float)win32_window->prev_cursor_x, (float)win32_window->prev_cursor_y);
#endif

        ShowCursor(FALSE);
    } else {
        RECT client_rect;

#if defined(HAVE_RAWINPUT)
        ClipCursor(NULL);
#else
        ReleaseCapture();
#endif

        /* show cursor in center */
        GetClientRect(win32_window->hwnd, &client_rect);
        MapWindowPoints(win32_window->hwnd, NULL, (POINT*)&client_rect, 2);

        SetCursorPos(
            client_rect.left + (client_rect.right - client_rect.left) / 2,
            client_rect.top + (client_rect.bottom - client_rect.top) / 2);

        ShowCursor(TRUE);
    }
}

bool
win32_window_is_gamepad_connected(te_os_window* os_window) {
#if defined(HAVE_XINPUT)
    te_win32_window* win32_window = prv_os_window_get_impl(os_window);

    return win32_window->controller_id != 255;
#else
    (void)os_window;
    return false;
#endif
}

void
win32_window_swap_buffers(struct te_os_window* os_window) {
    te_win32_window* win32_window = prv_os_window_get_impl(os_window);

    SwapBuffers(win32_window->hdc);
}

#endif
