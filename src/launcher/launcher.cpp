// The launcher: checks the game files, edits the settings file the game reads, and starts the game.
//
// It sits beside Castlevania.exe and writes the same castlevania.toml, keeping any keys it does not know. The game
// files are checked as the game checks them: assets beside the exe or in a folder above it, and default.xbe there or
// on a disc image (.iso) in it must have the SHA-1 the exe was recompiled from, once a patched certificate is put back
// (the SDK's runtime/app/game_files.cpp).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef _WIN32
#include <bcrypt.h>
#include <commdlg.h>
#include <d3d11.h>
#include <d3d12.h>
#include <dwmapi.h>
#include <dxgi1_6.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>
#include <wininet.h>
#include <wrl/client.h>

#include "miniz.h"  // the zip reader for a download Windows' tar did not unpack (Unzip)
#else
// Linux: an SDL window drawn with OpenGL, the graphics cards Vulkan's, pictures stb's (the SDK's linux/)
#include <SDL3/SDL.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vkd3d.h>
#include <vulkan/vulkan.h>

#include "kernel/crypto.h"
#include "linux/image.h"
#include "linux/sdl_app.h"
extern char** environ;
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <cwchar>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#ifdef _WIN32
#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>
#else
#include <backends/imgui_impl_opengl3.h>
#include <backends/imgui_impl_opengl3_loader.h>
#endif
#include <toml++/toml.hpp>

#include "app/app.h"
#include "app/settings_file.h"
#include "app/window_icon.h"
#ifdef _WIN32
#include "gpu/framegen.h"
#endif
#include "kernel/disc.h"
#include "../common/crest.h"
#include "../common/keys.h"
#include "../common/marks.h"
#include "../common/presence_rules.h"
#include "../common/settings_version.h"
#include "../common/translation_packs.h"
#include "../common/words.h"

#ifdef _WIN32
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);
void LauncherPadsInit();
void LauncherPadsFrame(bool focused);
void LauncherPadsShutdown();
#ifdef CV_LAUNCHER_TEST
int ListLauncherPads();
#endif
#endif
// each release's xbe (its SHA-1, its certificate's title name, media, region and ratings) and the executable it was
// recompiled into, written by CMake: the USA one first, then the European one
extern const app::GameInfo::Release kReleases[];
extern const unsigned kReleaseCount;

namespace {

namespace fs = std::filesystem;

// the keyboard's key last pressed down, as the game reads keys (common/keys.h: a virtual key code, Shift, Ctrl and Alt
// by their side), 0 none: the window's messages (Windows) and SDL's events (Linux) set it, the Controls page takes
// it for the key it waits for (Launcher::TakeKey)
std::atomic<uint32_t> g_key_pressed{0};
bool g_key_waiting = false;  // the Controls page waits for a key: F11 and Alt+Enter are its, not full screen's
using words::F;
using words::T;
// a phrase as each system has it: Windows's, Linux's (Vulkan for Direct3D 12, no .exe, / in paths)
#ifdef _WIN32
#define CV_WIN_LINUX(win, linux_text) win
#else
#define CV_WIN_LINUX(win, linux_text) linux_text
#endif

constexpr char kSettings[] = "castlevania.toml";
constexpr char kXbe[] = "default.xbe";
#ifdef _WIN32
constexpr wchar_t kSaves[] = L"hdd\\E\\UDATA\\4b4e002d";
#else
constexpr char kSaves[] = "hdd/E/UDATA/4b4e002d";
#endif

#ifdef _WIN32
// D3D11 and the window

ID3D11Device* g_dev = nullptr;
ID3D11DeviceContext* g_ctx = nullptr;
IDXGISwapChain* g_swap = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;
HWND g_hwnd = nullptr;
bool g_activated = false;  // the window came back to the front: the files are looked at again (a pack added meanwhile)
// the launcher's layout at 100%: everything it shows fits this, and the window scales it to whatever size it has
constexpr float kBaseW = 1060, kBaseH = 690;
constexpr float kMinZoom = 0.6f;  // the smallest the window shrinks to, a part of that
bool g_sizing = false;            // the window's edge is being dragged: frames come from a timer (WM_TIMER)
bool g_full = false;              // full screen (F11, Alt+Enter): the window borderless over its monitor
WINDOWPLACEMENT g_placement{sizeof(WINDOWPLACEMENT)};  // where it was before full screen
void (*g_paint)() = nullptr;      // one frame of the launcher, for the timer while sizing
bool g_toggle_full = false;       // the button asked for full screen: between frames, not in the middle of one

float WindowDpi(HWND hwnd) { return float(GetDpiForWindow(hwnd)) / 96.0f; }

// full screen: borderless over the whole monitor the window is on; again, back as it was
void ToggleFullScreen() {
    LONG style = GetWindowLongW(g_hwnd, GWL_STYLE);
    if (!g_full) {
        MONITORINFO mi{sizeof(mi)};
        if (!GetWindowPlacement(g_hwnd, &g_placement) ||
            !GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi))
            return;
        SetWindowLongW(g_hwnd, GWL_STYLE, (style & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
        const RECT& m = mi.rcMonitor;
        SetWindowPos(g_hwnd, HWND_TOP, m.left, m.top, m.right - m.left, m.bottom - m.top,
                     SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        g_full = true;
    } else {
        SetWindowLongW(g_hwnd, GWL_STYLE, (style & ~WS_POPUP) | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(g_hwnd, &g_placement);
        SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        g_full = false;
    }
}

void MakeTarget() {
    ID3D11Texture2D* bb = nullptr;
    g_swap->GetBuffer(0, IID_PPV_ARGS(&bb));
    g_dev->CreateRenderTargetView(bb, nullptr, &g_rtv);
    bb->Release();
}

bool CreateDevice(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R10G10B10A2_UNORM;  // 10 bits: no bands in the gradients
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    D3D_FEATURE_LEVEL got;
    const D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, want, 2, D3D11_SDK_VERSION,
                                               &sd, &g_swap, &g_dev, &got, &g_ctx);
    // no GPU driver: the software rasterizer still draws a launcher
    if (FAILED(hr))
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, want, 2, D3D11_SDK_VERSION, &sd,
                                           &g_swap, &g_dev, &got, &g_ctx);
    if (FAILED(hr)) return false;
    MakeTarget();
    return true;
}

// a key message's key as GetAsyncKeyState knows it (the game's keyboard.cpp): Shift, Ctrl and Alt by their side
uint32_t KeyOfMessage(WPARAM wp, LPARAM lp) {
    bool extended = (lp >> 24) & 1;
    switch (wp) {
        case VK_SHIFT: return MapVirtualKeyW(UINT(lp >> 16) & 0xFF, MAPVK_VSC_TO_VK_EX);
        case VK_CONTROL: return extended ? VK_RCONTROL : VK_LCONTROL;
        case VK_MENU: return extended ? VK_RMENU : VK_LMENU;
        default: return uint32_t(wp);
    }
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && !(lp & (1 << 30))) g_key_pressed = KeyOfMessage(wp, lp);
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
    switch (msg) {
        case WM_SIZE:
            if (g_dev && wp != SIZE_MINIMIZED && LOWORD(lp) && HIWORD(lp)) {
                g_ctx->OMSetRenderTargets(0, nullptr, nullptr);  // nothing may hold the buffers as they are resized
                if (g_rtv) g_rtv->Release(), g_rtv = nullptr;
                g_swap->ResizeBuffers(0, LOWORD(lp), HIWORD(lp), DXGI_FORMAT_UNKNOWN, 0);
                MakeTarget();
            }
            return 0;
        case WM_SYSCOMMAND:
            if ((wp & 0xFFF0) == SC_KEYMENU) return 0;  // Alt alone
            break;
        case WM_GETMINMAXINFO: {
            // no smaller than the layout at kMinZoom, its frame added
            float dpi = WindowDpi(hwnd);
            RECT r{0, 0, LONG(kBaseW * kMinZoom * dpi), LONG(kBaseH * kMinZoom * dpi)};
            AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(hwnd));
            auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
            mm->ptMinTrackSize = {r.right - r.left, r.bottom - r.top};
            return 0;
        }
        case WM_DPICHANGED: {
            // to another monitor: the size Windows suggests there
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_ENTERSIZEMOVE:
            // Windows keeps the message loop while an edge is dragged: a timer draws the frames meanwhile
            g_sizing = true;
            SetTimer(hwnd, 1, 16, nullptr);
            return 0;
        case WM_EXITSIZEMOVE:
            g_sizing = false;
            KillTimer(hwnd, 1);
            return 0;
        case WM_TIMER:
            if (wp == 1 && g_paint) g_paint();
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            // F11, or Alt+Enter as games have it: full screen and back
            if (!g_key_waiting &&
                ((wp == VK_F11 && msg == WM_KEYDOWN) || (wp == VK_RETURN && msg == WM_SYSKEYDOWN && (lp & (1 << 29))))) {
                if (!(lp & (1 << 30))) ToggleFullScreen();  // not again while held
                return 0;
            }
            break;
        case WM_ACTIVATEAPP:
            if (wp) g_activated = true;
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
#else
// Linux: SDL's window and an OpenGL context
SDL_Window* g_window = nullptr;
bool g_activated = false;  // the window came back to the front: the files are looked at again (a pack added meanwhile)
bool g_full = false;         // full screen (F11, Alt+Enter, the button beside the language)
bool g_toggle_full = false;  // the button asked for full screen: between frames, not in the middle of one

void ToggleFullScreen() {
    g_full = !g_full;
    SDL_SetWindowFullscreen(g_window, g_full);
}
#endif

// files

#ifndef _WIN32
// the launcher's own file as it was at the start: /proc/self/exe follows the launcher's file when an update renames it
// into update/previous, and the restart then started the launcher from before the update from there (and a shortcut
// made after a failed restart pointed there)
const fs::path& StartExe() {
    static const fs::path exe = [] {
        std::error_code ec;
        return fs::read_symlink("/proc/self/exe", ec);
    }();
    return exe;
}
#endif

fs::path ExeDir() {
#ifdef _WIN32
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    return fs::path(p).parent_path();
#else
    return StartExe().parent_path();
#endif
}

// --- a desktop shortcut (issue 33) -------------------------------------------------------------------------------
// A shortcut to the launcher with the game's crest as its icon. A release's programs carry no icon of their own (they
// pack nothing of the game), so the icon is a file made here, beside the launcher, from the crest the launcher makes
// of the player's own files (MakeCrest): castlevania.ico on Windows, the shortcut a .lnk on the desktop; on Linux
// castlevania.png and a desktop entry in the applications menu's folder, and a copy on the desktop where there is a
// Desktop folder. CV_SHORTCUT_DIR, for tests: that folder stands for the desktop (and its "applications" for the
// menu's), so a run leaves the PC's own alone.

// an .ico of a square 32-bit picture (BGRA, top row first) at 256, 48, 32 and 16 pixels: each an uncompressed bitmap,
// bottom row first, with its mask of no bits after it
bool WriteIco(const fs::path& to, const std::vector<uint8_t>& bgra, int size) {
    if (size <= 0 || bgra.size() < size_t(size) * size * 4) return false;
    constexpr int kSizes[] = {256, 48, 32, 16};
    auto put = [](std::vector<uint8_t>& out, uint32_t v, int bytes) {
        for (int i = 0; i < bytes; i++) out.push_back(uint8_t(v >> (8 * i)));
    };
    std::vector<std::vector<uint8_t>> images;
    for (int n : kSizes) {
        std::vector<uint8_t> img;
        put(img, 40, 4);
        put(img, uint32_t(n), 4);
        put(img, uint32_t(n * 2), 4);  // the picture's rows and the mask's
        put(img, 1, 2);
        put(img, 32, 2);
        for (int i = 0; i < 6; i++) put(img, 0, 4);
        for (int y = n - 1; y >= 0; y--)
            for (int x = 0; x < n; x++) {
                // the mean of the pixels this one covers
                int x0 = x * size / n, x1 = std::max((x + 1) * size / n, x0 + 1), y0 = y * size / n,
                    y1 = std::max((y + 1) * size / n, y0 + 1);
                uint32_t sum[4] = {}, count = 0, alpha = 0;
                for (int sy = y0; sy < y1; sy++)
                    for (int sx = x0; sx < x1; sx++) {
                        const uint8_t* p = &bgra[(size_t(sy) * size + sx) * 4];
                        for (int c = 0; c < 3; c++) sum[c] += uint32_t(p[c]) * p[3];
                        alpha += p[3];
                        count++;
                    }
                for (int c = 0; c < 3; c++) img.push_back(alpha ? uint8_t(sum[c] / alpha) : 0);
                img.push_back(uint8_t(alpha / count));
            }
        img.insert(img.end(), size_t((n + 31) / 32 * 4) * n, 0);
        images.push_back(std::move(img));
    }
    std::vector<uint8_t> out;
    put(out, 0, 2);
    put(out, 1, 2);
    put(out, uint32_t(std::size(kSizes)), 2);
    uint32_t at = 6 + 16 * uint32_t(std::size(kSizes));
    for (size_t i = 0; i < images.size(); i++) {
        out.push_back(uint8_t(kSizes[i] & 0xFF));  // 0 stands for 256
        out.push_back(uint8_t(kSizes[i] & 0xFF));
        put(out, 0, 2);
        put(out, 1, 2);
        put(out, 32, 2);
        put(out, uint32_t(images[i].size()), 4);
        put(out, at, 4);
        at += uint32_t(images[i].size());
    }
    for (const auto& img : images) out.insert(out.end(), img.begin(), img.end());
    std::ofstream f(to, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(out.data()), std::streamsize(out.size()));
    return bool(f);
}

// the shortcut made: to this launcher, in its folder, its icon the crest's pixels (256 across; none: the program's own)
bool MakeShortcut(const std::vector<uint8_t>& crest) {
    std::error_code ec;
    fs::path dir = ExeDir();
#ifdef _WIN32
    fs::path desktop;
    if (const wchar_t* test = _wgetenv(L"CV_SHORTCUT_DIR"); test && *test) {
        desktop = test;
    } else {
        PWSTR known = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &known))) desktop = known;
        CoTaskMemFree(known);
    }
    if (desktop.empty() || !fs::is_directory(desktop, ec)) return false;
    // the launcher's own path, whole: one cut short at MAX_PATH would make a shortcut to nothing
    std::wstring exe(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, exe.data(), DWORD(exe.size()));
        if (!n) return false;
        if (n < exe.size()) {
            exe.resize(n);
            break;
        }
        if (exe.size() >= 32768) return false;
        exe.resize(exe.size() * 2);
    }
    fs::path icon = dir / L"castlevania.ico";
    bool own_icon = !crest.empty() && WriteIco(icon, crest, 256);
    HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool made = false;
    IShellLinkW* link = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                   reinterpret_cast<void**>(&link))) && link) {
        bool aimed = SUCCEEDED(link->SetPath(exe.c_str())) && SUCCEEDED(link->SetWorkingDirectory(dir.c_str()));
        link->SetDescription(L"Castlevania: Curse of Darkness");
        if (own_icon) link->SetIconLocation(icon.c_str(), 0);
        IPersistFile* file = nullptr;
        if (aimed && SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file))) && file) {
            made = SUCCEEDED(file->Save((desktop / L"Castlevania Curse of Darkness.lnk").c_str(), TRUE));
            file->Release();
        }
        link->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return made;
#else
    fs::path exe = StartExe();  // the launcher's fixed place, as the restart uses (not update/previous after an update)
    if (exe.empty()) return false;
    fs::path icon = dir / "castlevania.png";
    bool own_icon = !crest.empty() && linuximage::WritePng(icon, crest.data(), 256, 256, 256 * 4);
    const char* test = std::getenv("CV_SHORTCUT_DIR");
    const char* home = std::getenv("HOME");
    const char* data = std::getenv("XDG_DATA_HOME");
    fs::path menu, desktop;
    if (test && *test) {
        menu = fs::path(test) / "applications";
        desktop = test;
    } else if (home && *home) {
        menu = (data && *data ? fs::path(data) : fs::path(home) / ".local" / "share") / "applications";
        if (FILE* p = popen("xdg-user-dir DESKTOP 2>/dev/null", "r")) {
            char line[1024] = {};
            if (std::fgets(line, sizeof(line), p)) {
                std::string s(line);
                while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
                // without a desktop folder of its own xdg-user-dir answers the home folder
                if (!s.empty() && fs::path(s) != fs::path(home)) desktop = s;
            }
            pclose(p);
        }
        if (desktop.empty()) desktop = fs::path(home) / "Desktop";
    }
    if (menu.empty()) return false;
    // a desktop entry's Exec: in double quotes, with a backslash before each of the characters the quotes keep special,
    // and a percent sign doubled (a single one starts a field code: a folder named "100%fun" would have %f in it)
    auto quoted = [](const std::string& s) {
        std::string out = "\"";
        for (char c : s) {
            if (c == '"' || c == '`' || c == '$' || c == '\\') out += '\\';
            if (c == '%') out += '%';
            out += c;
        }
        return out + "\"";
    };
    // a desktop entry's value: a backslash, a new line, a tab and a return written as their escapes, so a path with one
    // in it stays one value on its line
    auto value = [](const std::string& s) {
        std::string out;
        for (char c : s) {
            if (c == '\\') out += "\\\\";
            else if (c == '\n') out += "\\n";
            else if (c == '\t') out += "\\t";
            else if (c == '\r') out += "\\r";
            else out += c;
        }
        return out;
    };
    std::string entry = "[Desktop Entry]\nType=Application\nName=Castlevania: Curse of Darkness\nExec=" +
                        value(quoted(exe.string())) + "\nPath=" + value(dir.string()) + "\n" +
                        (own_icon ? "Icon=" + value(icon.string()) + "\n" : std::string()) +
                        "Terminal=false\nCategories=Game;\n";
    auto write = [&](const fs::path& folder) {
        fs::path to = folder / "castlevania-cod-pc.desktop";
        std::ofstream f(to, std::ios::binary | std::ios::trunc);
        f << entry;
        f.close();
        if (!f) return false;
        fs::permissions(to, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, ec);
        return true;
    };
    fs::create_directories(menu, ec);
    bool made = write(menu);
    if (fs::is_directory(desktop, ec)) made = write(desktop) || made;
    return made;
#endif
}

// the game's own search: assets beside the exe or in any folder above it
fs::path FindAssets() {
    fs::path dir = ExeDir();
    std::error_code ec;
    for (int i = 0; i < 6; i++) {
        if (fs::is_directory(dir / "assets", ec)) return dir / "assets";
        if (!dir.has_parent_path() || dir.parent_path() == dir) break;
        dir = dir.parent_path();
    }
    return {};
}

std::string Sha1(const std::vector<uint8_t>& data) {
    uint8_t digest[20];
#ifdef _WIN32
    if (BCryptHash(BCRYPT_SHA1_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(data.data()), ULONG(data.size()), digest, 20) != 0)
        return {};
#else
    alignas(8) uint8_t ctx[128];  // the SDK's, as the game hashes it (runtime/kernel/crypto.cpp)
    crypto::ShaInit(ctx);
    crypto::ShaUpdate(ctx, data.data(), uint32_t(data.size()));
    crypto::ShaFinal(ctx, digest);
#endif
    std::string hex;
    for (uint8_t b : digest) {
        hex += "0123456789abcdef"[b >> 4];
        hex += "0123456789abcdef"[b & 15];
    }
    return hex;
}

std::string Utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(size_t(std::max(n, 1)) - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring Wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(size_t(std::max(n, 1)) - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

void Open(const fs::path& p) { ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

// The graphics the game draws with, as the SDK picks them (runtime/gpu/d3d12.cpp): the card the settings name (gpu)
// if it has Direct3D 12, else the fastest, else the default one, at feature level 11_0. Windows 10 and 11 all have
// Direct3D 12, but only graphics with a driver for it run it. CV_NO_D3D12=1 pretends none does, to see the warning.
struct Gpu {
    std::string name;
    bool d3d12 = false;
    bool software = false;  // Windows' own renderer on the CPU, no graphics driver installed
    // the card and its driver as the game's pipeline cache names them (vendor:device:driver version), which its
    // shaders were last prepared for when cache/shaders/pipelines.stamp says so
    std::string identity;
};

#ifdef _WIN32
// a null device: only whether one would be made; a null adapter is the default one
bool RunsD3D12(IDXGIAdapter1* a) {
    static const bool none = GetEnvironmentVariableW(L"CV_NO_D3D12", nullptr, 0) != 0;
    return !none && SUCCEEDED(D3D12CreateDevice(a, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr));
}

Gpu Describe(IDXGIAdapter1* a, bool d3d12) {
    Gpu g{{}, d3d12};
    DXGI_ADAPTER_DESC1 d{};
    if (a && SUCCEEDED(a->GetDesc1(&d))) {
        g.name = Utf8(d.Description);
        g.software = (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
        // as the SDK's runtime/gpu/d3d12.cpp writes it (DeviceIdentity)
        LARGE_INTEGER umd{};
        a->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd);
        char id[96];
        std::snprintf(id, sizeof(id), "%04x:%04x:%u.%u.%u.%u", d.VendorId, d.DeviceId, unsigned(umd.HighPart >> 16),
                      unsigned(umd.HighPart & 0xFFFF), unsigned(umd.LowPart >> 16), unsigned(umd.LowPart & 0xFFFF));
        g.identity = id;
    }
    return g;
}

// the graphics cards to choose from, the fastest first, without Windows' software renderer
std::vector<Gpu> Gpus() {
    std::vector<Gpu> list;
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    Microsoft::WRL::ComPtr<IDXGIFactory6> f6;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> a;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return list;
    factory.As(&f6);
    for (UINT i = 0;; i++) {
        HRESULT hr = f6 ? f6->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a))
                        : factory->EnumAdapters1(i, &a);
        if (FAILED(hr)) break;
        Gpu g = Describe(a.Get(), RunsD3D12(a.Get()));
        if (!g.software) list.push_back(g);
    }
    return list;
}

// the primary display, where the game opens: in Windows HDR mode or not, and its reported peak in nits; asked again
// every two seconds, so switching HDR in Windows shows
struct DisplayHdr {
    bool hdr = false;
    uint32_t peak = 0;
};
DisplayHdr PrimaryHdr() {
    static DisplayHdr last;
    static ULONGLONG asked = 0;
    ULONGLONG now = GetTickCount64();
    if (asked && now - asked < 2000) return last;
    asked = now;
    last = {};
    HMONITOR mon = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return last;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> a;
    for (UINT i = 0; factory->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; i++) {
        Microsoft::WRL::ComPtr<IDXGIOutput> o;
        for (UINT j = 0; a->EnumOutputs(j, &o) != DXGI_ERROR_NOT_FOUND; j++) {
            Microsoft::WRL::ComPtr<IDXGIOutput6> o6;
            DXGI_OUTPUT_DESC1 d{};
            if (FAILED(o.As(&o6)) || FAILED(o6->GetDesc1(&d)) || d.Monitor != mon) continue;
            last.hdr = d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            last.peak = uint32_t(d.MaxLuminance + 0.5f);
        }
    }
    return last;
}

// Whether a graphics card traces rays as the game's renderer does (runtime/gpu/raytrace.cpp): DXR 1.1 and shader
// model 6.5. Asked once a card, by its name (empty: the fastest). CV_NO_RAYS=1 pretends none does
bool TracesRays(const std::string& name) {
    static std::vector<std::pair<std::string, bool>> known;
    for (auto& k : known)
        if (k.first == name) return k.second;
    bool yes = false;
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    Microsoft::WRL::ComPtr<IDXGIFactory6> f6;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> a;
    if (!GetEnvironmentVariableW(L"CV_NO_RAYS", nullptr, 0) && SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        factory.As(&f6);
        for (UINT i = 0;; i++) {
            HRESULT hr = f6 ? f6->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a))
                            : factory->EnumAdapters1(i, &a);
            if (FAILED(hr)) break;
            Gpu g = Describe(a.Get(), true);
            if (g.software || (!name.empty() && g.name != name)) continue;
            Microsoft::WRL::ComPtr<ID3D12Device> dev;
            if (SUCCEEDED(D3D12CreateDevice(a.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)))) {
                D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5{};
                D3D12_FEATURE_DATA_SHADER_MODEL sm{D3D_SHADER_MODEL_6_5};
                yes = SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof(o5))) &&
                      o5.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1 &&
                      SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm))) &&
                      sm.HighestShaderModel >= D3D_SHADER_MODEL_6_5;
                break;
            }
            if (!name.empty()) break;
        }
    }
    known.push_back({name, yes});
    return yes;
}

// what the game takes with no card named: the fastest, else the default adapter
Gpu Automatic() {
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    Microsoft::WRL::ComPtr<IDXGIFactory6> f6;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return {};
    if (SUCCEEDED(factory.As(&f6))) f6->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));
    if (RunsD3D12(adapter.Get())) return Describe(adapter.Get(), true);
    bool d3d12 = RunsD3D12(nullptr);  // the game's second try
    adapter.Reset();
    factory->EnumAdapters1(0, &adapter);
    return Describe(adapter.Get(), d3d12);
}
#else
// Linux: the Vulkan devices, as the game takes them (the SDK's linux/present.cpp): the card the settings name, else a
// discrete one over an integrated one over the rest. A card runs the game when vkd3d makes a D3D12 device on it;
// CV_NO_D3D12=1 pretends none does, to see the warning.
struct VulkanCards {
    vkd3d_instance* instance = nullptr;
    std::vector<VkPhysicalDevice> cards;
    VulkanCards() {
        vkd3d_instance_create_info ici{};
        ici.type = VKD3D_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        ici.pfn_signal_event = [](HANDLE) -> HRESULT { return S_OK; };
        ici.wchar_size = sizeof(WCHAR);
        if (FAILED(vkd3d_create_instance(&ici, &instance))) return;
        VkInstance vki = vkd3d_instance_get_vk_instance(instance);
        uint32_t n = 0;
        vkEnumeratePhysicalDevices(vki, &n, nullptr);
        cards.resize(n);
        vkEnumeratePhysicalDevices(vki, &n, cards.data());
    }
    ~VulkanCards() {
        if (instance) vkd3d_instance_decref(instance);
    }
    bool Runs(VkPhysicalDevice pd) const {
        static const bool none = std::getenv("CV_NO_D3D12") != nullptr;
        if (none || !instance) return false;
        vkd3d_device_create_info dci{};
        dci.type = VKD3D_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        dci.minimum_feature_level = D3D_FEATURE_LEVEL_11_0;
        dci.instance = instance;
        dci.vk_physical_device = pd;
        ID3D12Device* dev = nullptr;
        if (FAILED(vkd3d_create_device(&dci, __uuidof(ID3D12Device), reinterpret_cast<void**>(&dev)))) return false;
        dev->Release();
        return true;
    }
    static Gpu Describe(VkPhysicalDevice pd, bool runs) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(pd, &p);
        return {p.deviceName, runs, p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU};
    }
    static int Rank(VkPhysicalDevice pd) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(pd, &p);
        return p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 3
               : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
               : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU            ? 0
                                                                        : 1;
    }
};

// the graphics cards to choose from, the fastest first, without a renderer on the processor
std::vector<Gpu> Gpus() {
    VulkanCards v;
    std::vector<VkPhysicalDevice> cards = v.cards;
    std::stable_sort(cards.begin(), cards.end(), [](VkPhysicalDevice a, VkPhysicalDevice b) {
        return VulkanCards::Rank(a) > VulkanCards::Rank(b);
    });
    std::vector<Gpu> list;
    for (VkPhysicalDevice pd : cards) {
        Gpu g = VulkanCards::Describe(pd, v.Runs(pd));
        if (!g.software) list.push_back(g);
    }
    return list;
}

// the primary display, where the game opens: HDR on in its desktop or not (SDL's display property, from Wayland's colour
// management), asked again every two seconds. Its peak is not told: the game's default, 1000 nits, stands for it
struct DisplayHdr {
    bool hdr = false;
    uint32_t peak = 0;
};
DisplayHdr PrimaryHdr() {
    static DisplayHdr last;
    static Uint64 asked = 0;
    Uint64 now = SDL_GetTicks();
    if (asked && now - asked < 2000) return last;
    asked = now;
    last = {};
    last.hdr = SDL_GetBooleanProperty(SDL_GetDisplayProperties(SDL_GetPrimaryDisplay()),
                                      SDL_PROP_DISPLAY_HDR_ENABLED_BOOLEAN, false);
    last.peak = last.hdr ? 1000 : 0;
    return last;
}

// what the game takes with no card named: the fastest, the processor's renderer last
Gpu Automatic() {
    VulkanCards v;
    VkPhysicalDevice best = VK_NULL_HANDLE;
    for (VkPhysicalDevice pd : v.cards)
        if (!best || VulkanCards::Rank(pd) > VulkanCards::Rank(best)) best = pd;
    if (!best) return {};
    return VulkanCards::Describe(best, v.Runs(best));
}

// Linux's build has no ray tracing (its shaders are made by the Windows SDK's dxc): no card traces rays here
bool TracesRays(const std::string&) { return false; }

#endif

// The game's check: an xbe one of the executables was made from, or that with the certificate's title, media and
// region patched; which release it is (kReleases), and so which executable plays it
enum class Release { Missing, Match, Patched, Other };
struct Copy {
    Release release = Release::Missing;  // Missing: no Xbox disc, or no default.xbe on it
    int which = -1;                       // the release in kReleases
    bool europe() const { return which > 0; }
};

Copy Check(const std::vector<uint8_t>& xbe) {
    std::string sha = Sha1(xbe);
    for (unsigned i = 0; i < kReleaseCount; i++)
        if (sha == kReleases[i].sha1) return {Release::Match, int(i)};
    uint32_t base = 0, cert = 0;
    if (xbe.size() >= 0x11C) {
        memcpy(&base, &xbe[0x104], 4);
        memcpy(&cert, &xbe[0x118], 4);
    }
    if (cert < base || uint64_t(cert - base) + 0xA8 > xbe.size()) return {Release::Other};
    for (unsigned i = 0; i < kReleaseCount; i++) {
        std::vector<uint8_t> copy = xbe;
        memcpy(&copy[cert - base + 0x0C], kReleases[i].certificate, 80);
        memcpy(&copy[cert - base + 0x9C], kReleases[i].certificate + 80, 12);
        if (Sha1(copy) == kReleases[i].sha1) return {Release::Patched, int(i)};
    }
    return {Release::Other};
}

fs::path ReleaseExe(int which) { return ExeDir() / app::ExeFile(kReleases[which].exe); }

// what the game will find
// the textures folder the game looks for, found the same way as assets
fs::path FindTextures() {
    fs::path dir = ExeDir();
    std::error_code ec;
    for (int i = 0; i < 6; i++) {
        if (fs::is_directory(dir / "textures", ec)) return dir / "textures";
        if (!dir.has_parent_path() || dir.parent_path() == dir) break;
        dir = dir.parent_path();
    }
    return {};
}

struct Files {
    fs::path assets;
    Copy xbe;
    struct Image {
        fs::path path;
        Copy copy;
    };
    std::vector<Image> isos;
    bool exe = false;  // Castlevania.exe, the USA release's, which the other starts when it has no game of its own
    fs::path textures;
    size_t pictures = 0;      // .png and .dds in textures and the folders inside it
    bool movies = false;       // a movie pack beside the game: movies\movies.toml (movies.cpp)
    fs::path logo;             // the title logo among them, for the home page
    fs::path crest, runes;     // the crest's picture among them and its ring of runes (src/common/crest.h)
    fs::path title;            // a copy's xbe, whose title image is the crest without a pack: assets', or a disc image

    void Scan() {
        textures = FindTextures();
        pictures = 0;
        logo.clear();
        crest.clear();
        runes.clear();
        title.clear();
        if (!textures.empty()) {
            std::error_code ec;
            for (auto it = fs::recursive_directory_iterator(textures, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                std::wstring ext = it->path().extension().wstring();
                std::transform(ext.begin(), ext.end(), ext.begin(), towlower);
                if (ext != L".png" && ext != L".dds") continue;
                pictures++;
                std::wstring name = it->path().filename().wstring();
                // the SLUS-21168 pack has it twice, the same picture
                if (logo.empty() && (name.rfind(L"b0f0108366aad095-5623c99b0b0ecf41-", 0) == 0 ||
                                     name.rfind(L"fe15d42446e1b4e5-5623c99b0b0ecf41-", 0) == 0))
                    logo = it->path();
                if (crest.empty() && name.rfind(L"491259d6fb7d9dfb-76ee38f652e03516-", 0) == 0) crest = it->path();
                if (runes.empty() && name.rfind(L"491259d6fb7d9dfb-53eede86787ea4c9-", 0) == 0) runes = it->path();
            }
        }
        {
            std::error_code ec;
            movies = fs::is_regular_file(ExeDir() / "movies" / "movies.toml", ec);
        }
        assets = FindAssets();
        xbe = {};
        isos.clear();
        exe = fs::exists(ReleaseExe(0));
        if (assets.empty()) return;
        std::error_code ec;
        if (std::ifstream f{assets / kXbe, std::ios::binary}) xbe = Check({std::istreambuf_iterator<char>(f), {}});
        if (Good(xbe)) title = assets / kXbe;
        for (auto& e : fs::directory_iterator(assets, ec)) {
            std::wstring ext = e.path().extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), towlower);
            if (ext != L".iso" || !e.is_regular_file(ec)) continue;
            Image image{e.path()};
            kernel::Disc disc;
            std::string error;
            std::vector<uint8_t> data;
            if (disc.Open(e.path(), error) && disc.Load(kXbe, data)) image.copy = Check(data);
            if (title.empty() && Good(image.copy)) title = e.path();
            isos.push_back(image);
        }
        std::sort(isos.begin(), isos.end(), [](const Image& a, const Image& b) { return a.path < b.path; });
    }
    static bool Good(const Copy& c) { return c.release == Release::Match || c.release == Release::Patched; }
    // the releases a copy here plays, with their executables there: kReleases' order, the USA one first
    std::vector<int> Releases() const {
        std::vector<int> list;
        for (unsigned which = 0; which < kReleaseCount; which++) {
            bool found = (Good(xbe) && xbe.which == int(which)) ||
                         std::any_of(isos.begin(), isos.end(), [&](const Image& i) { return Good(i.copy) && i.copy.which == int(which); });
            std::error_code ec;
            if (found && fs::exists(ReleaseExe(int(which)), ec)) list.push_back(int(which));
        }
        return list;
    }
    // The release Play starts: the one chosen (Settings::release, by its executable's name) when there is a copy of it,
    // else the one each executable picks (the SDK's game_files.cpp), the USA release first; -1 with none.
    int Played(const std::string& chosen) const {
        std::vector<int> list = Releases();
        for (int which : list)
            if (chosen == kReleases[which].exe) return which;
        return list.empty() ? -1 : list[0];
    }
    fs::path Player(const std::string& chosen) const {
        int which = Played(chosen);
        return which < 0 ? fs::path() : ReleaseExe(which);
    }
    bool Playable() const { return !Releases().empty(); }
};

// a disc image into assets: a hard link on the same drive, a copy with progress otherwise
struct Import {
    std::atomic<bool> running{false};
    std::atomic<float> progress{0};
    std::string result;
    std::thread worker;

#ifdef _WIN32
    static DWORD CALLBACK Progress(LARGE_INTEGER total, LARGE_INTEGER done, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD,
                                  HANDLE, HANDLE, LPVOID self) {
        static_cast<Import*>(self)->progress = total.QuadPart ? float(double(done.QuadPart) / double(total.QuadPart)) : 0;
        return PROGRESS_CONTINUE;
    }
#else
    // Linux: a copy in 4 MB pieces, its progress as it goes; false with the error
    bool Copy(const fs::path& from, const fs::path& to, std::string& error) {
        std::error_code ec;
        if (fs::exists(to, ec)) {
            error = "exists";
            return false;
        }
        uint64_t total = fs::file_size(from, ec), done = 0;
        std::ifstream in(from, std::ios::binary);
        std::ofstream out(to, std::ios::binary);
        std::vector<char> buf(4 << 20);
        while (in && out) {
            in.read(buf.data(), std::streamsize(buf.size()));
            out.write(buf.data(), in.gcount());
            done += uint64_t(in.gcount());
            progress = total ? float(double(done) / double(total)) : 0;
        }
        if (!out || done != total) {
            error = std::strerror(errno);
            out.close();
            fs::remove(to, ec);
            return false;
        }
        return true;
    }
#endif

    void Start(fs::path from, fs::path to) {
        if (running) return;
        if (worker.joinable()) worker.join();
        running = true;
        progress = 0;
        result.clear();
        worker = std::thread([this, from, to] {
            std::error_code ec;
            fs::create_directories(to.parent_path(), ec);
#ifdef _WIN32
            if (CreateHardLinkW(to.c_str(), from.c_str(), nullptr)) {
                result = F("Linked {} into assets.", {Utf8(to.filename().wstring())});
            } else if (CopyFileExW(from.c_str(), to.c_str(), Progress, this, nullptr, COPY_FILE_FAIL_IF_EXISTS)) {
                result = F("Copied {} into assets.", {Utf8(to.filename().wstring())});
            } else {
                result = F("Could not copy the disc image (error {}).", {std::to_string(GetLastError())});
            }
#else
            std::string error;
            if (fs::create_hard_link(from, to, ec), !ec) {
                result = F("Linked {} into assets.", {to.filename().string()});
            } else if (Copy(from, to, error)) {
                result = F("Copied {} into assets.", {to.filename().string()});
            } else {
                result = F("Could not copy the disc image (error {}).", {error});
            }
#endif
            running = false;
        });
    }
    ~Import() {
        if (worker.joinable()) worker.join();
    }
};

// The European release's languages, as the console's (XGetLanguage), each by its name in itself; the USA release
// plays English
struct GameLanguage {
    uint32_t console;
    const char* name;
    const char* launcher;  // the launcher's language that picks it at first (words.h)
};
const GameLanguage kGameLanguages[] = {
    {1, "English", "en"}, {3, "Deutsch", "de"}, {5, "Español", "es"}, {4, "Français", "fr"}, {6, "Italiano", "it"},
};

// a player who reads the launcher in one of the game's languages plays in it, until they choose
uint32_t GameLanguageFor(const std::string& launcher) {
    for (const GameLanguage& g : kGameLanguages)
        if (launcher == g.launcher) return g.console;
    return 1;
}

// The game's shaders prepared for this PC's graphics card before it starts (the SDK's runtime/gpu/pipeline_cache.h):
// every pipeline the game draws with is listed (the release's pipelines.list, and the player's own in cache/shaders),
// and made for a card and driver once; the stamp beside them says which. On a first run, another card or a new
// driver, Play runs the game with --prepare-shaders first, which makes them all on every core and ends, so no room's
// first frame waits for one (each took 10-25 ms, a hitch). Its progress is in cache/shaders/prepare.txt
#ifdef _WIN32
// start run unless an update is being put in place on this install (PlaceLock, below: held while start runs); false,
// start not run, when another launcher places files
bool UnlessPlacing(const std::function<void()>& start);

struct Prepare {
    std::atomic<bool> running{false};
    std::atomic<uint32_t> done{0}, total{0};
    std::atomic<bool> skip{false};
    std::atomic<bool> busy{false};  // the last Start's: not started, an update was being put in place
    std::thread worker;

    static fs::path CacheDir() {
        if (const wchar_t* v = _wgetenv(L"XBE_SHADER_CACHE"); v && *v) return v;
        return ExeDir() / "cache" / "shaders";
    }
    // whether the card's pipelines need making: the stamp missing or for another card, driver or release list
    static bool Needed(const Gpu& gpu) {
        if (gpu.identity.empty() || GetEnvironmentVariableW(L"CV_NO_PREPARE", nullptr, 0)) return false;
        std::error_code ec;
        fs::path shipped = ExeDir() / "pipelines.list", own = CacheDir() / "pipelines.list";
        bool any = fs::exists(shipped, ec) || fs::exists(own, ec);
        if (!any) return false;  // nothing listed yet: the game lists them as it draws
        uint64_t n = fs::file_size(shipped, ec);
        std::string want = gpu.identity + "\nlist " + std::to_string(ec ? 0 : n) + "\n", have;
        if (FILE* f = _wfopen((CacheDir() / "pipelines.stamp").c_str(), L"rb")) {
            char buf[256];
            size_t got = std::fread(buf, 1, sizeof(buf), f);
            have.assign(buf, got);
            std::fclose(f);
        }
        return have != want;
    }

    void Start(const fs::path& exe) {
        if (running) return;
        if (worker.joinable()) worker.join();
        running = true;
        skip = false;
        busy = false;
        done = total = 0;
        worker = std::thread([this, exe] {
            std::wstring cmd = L"\"" + exe.wstring() + L"\" --prepare-shaders";
            STARTUPINFOW si{sizeof(si)};
            PROCESS_INFORMATION pi{};
            // the game's program not started while another launcher places an update's files, as Play's own start
            // (through 1.15.1's first build this start went ahead whatever the update did)
            bool started = false;
            if (!UnlessPlacing([&] {
                    started = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                                          CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr,
                                          exe.parent_path().c_str(), &si, &pi) != FALSE;
                }))
                busy = true;
            if (!started) {
                running = false;
                return;
            }
            CloseHandle(pi.hThread);
            fs::path progress = CacheDir() / "prepare.txt";
            for (;;) {
                DWORD w = WaitForSingleObject(pi.hProcess, 100);
                if (FILE* f = _wfopen(progress.c_str(), L"rb")) {
                    unsigned d = 0, t = 0;
                    if (std::fscanf(f, "%u %u", &d, &t) == 2) {
                        done = d;
                        total = t;
                    }
                    std::fclose(f);
                }
                if (w == WAIT_OBJECT_0) break;
                // skipped: the game makes the rest as it runs (in the background, before most are drawn)
                if (skip) {
                    TerminateProcess(pi.hProcess, 1);
                    WaitForSingleObject(pi.hProcess, 2000);
                    break;
                }
            }
            CloseHandle(pi.hProcess);
            running = false;
        });
    }
    float Fraction() const { return total ? std::min(1.0f, float(done) / float(total)) : 0.0f; }
    ~Prepare() {
        skip = true;
        if (worker.joinable()) worker.join();
    }
};
#else
// Linux: no step of its own (the SDK's pipeline library is D3D12's on Windows); the game makes its pipelines as it runs
struct Prepare {
    std::atomic<bool> running{false};
    std::atomic<uint32_t> done{0}, total{0};
    std::atomic<bool> skip{false};
    std::atomic<bool> busy{false};
    static bool Needed(const Gpu&) { return false; }
    void Start(const fs::path&) {}
    float Fraction() const { return 0.0f; }
};
#endif

// Frame generation's libraries (the SDK's runtime/gpu/framegen.h), which this game's download does not carry: the
// player's own copy, downloaded from the vendor's official GitHub release into the game's folder with their licences.
// AMD FSR 3: its signed DLLs beside the game, the loader, frame generation and the upscaler (the game's
// anti-aliasing). NVIDIA DLSS: Streamline's release, its DLSS-G, DLSS and DLSS-RR files in streamline\ (frame
// generation, the game's anti-aliasing and upscaling, and its Ray Reconstruction with ray tracing on).
constexpr const wchar_t* kFsrRaw = L"https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/v2.3.0/Kits/FidelityFX/";
constexpr const char* kFsrLicence = "https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/v2.3.0/Kits/FidelityFX/docs/license.md";
constexpr const wchar_t* kDlssZip = L"https://github.com/NVIDIA-RTX/Streamline/releases/download/v2.14.1/streamline-sdk-v2.14.1.zip";
constexpr const char* kDlssLicence = "https://github.com/NVIDIA-RTX/Streamline/blob/v2.14.1/license.txt";
const wchar_t* const kFsrFiles[] = {L"amd_fidelityfx_loader_dx12.dll", L"amd_fidelityfx_framegeneration_dx12.dll",
                                    L"amd_fidelityfx_upscaler_dx12.dll"};
// the last two DLSS Ray Reconstruction's (ray tracing's light denoised by DLSS)
const wchar_t* const kDlssFiles[] = {L"sl.interposer.dll", L"sl.common.dll",   L"sl.dlss_g.dll", L"sl.reflex.dll",
                                     L"sl.pcl.dll",       L"nvngx_dlssg.dll", L"sl.dlss.dll",   L"nvngx_dlss.dll",
                                     L"sl.dlss_d.dll",    L"nvngx_dlssd.dll"};

#ifndef _WIN32
// Linux: NVIDIA DLSS's files from NVIDIA's DLSS SDK on GitHub, which the game builds its bridge to NVIDIA's NGX from on
// this PC (the SDK's runtime/linux/dlss_vk.h): its headers, its NGX loader and the DLSS library, each pinned by its
// SHA-256 and size, and NVIDIA's licence. AMD FSR is built into the game there
constexpr const char* kDlssSdkRaw = "https://raw.githubusercontent.com/NVIDIA/DLSS/v310.9.16/";
constexpr const char* kDlssSdkLicence = "https://github.com/NVIDIA/DLSS/blob/v310.9.16/LICENSE.txt";
struct DlssSdkFile {
    const char* from;  // in the SDK
    const char* to;    // in the game's folder
    const char* sha256;
    uint64_t size;
};
const DlssSdkFile kDlssSdkFiles[] = {
    {"LICENSE.txt", "licences/NVIDIA-DLSS-SDK-licence.txt",
     "d4216e39ebef5f9b50a6712ebb37beeb5379862a67733a9999c651f21592aaf0", 26620},
    {"include/nvsdk_ngx.h", "dlss/include/nvsdk_ngx.h",
     "dc38e7467cf415379c9d12ae1b6e4a494c453ed92720fb53e92aecb523e7b848", 40289},
    {"include/nvsdk_ngx_defs.h", "dlss/include/nvsdk_ngx_defs.h",
     "ea23f33497cd274860d1c25a97644fce807dcb0037c594547203343103fad03e", 44313},
    {"include/nvsdk_ngx_defs_vk.h", "dlss/include/nvsdk_ngx_defs_vk.h",
     "0a24d0861ace7d6b9362a67b7f08bea1b33ea123c5ce730b19133de8a891d031", 3196},
    {"include/nvsdk_ngx_helpers.h", "dlss/include/nvsdk_ngx_helpers.h",
     "5bcbadfe7478b802cf6d3aca4dc5ddd7d0889b99726e69c63f9e9bd555f44471", 5317},
    {"include/nvsdk_ngx_helpers_cuda.h", "dlss/include/nvsdk_ngx_helpers_cuda.h",
     "f2851a76107bdf4fbcb7b261f3c35573c312d8ecb4bc18fb02d9e2cec7705042", 3593},
    {"include/nvsdk_ngx_helpers_d3d.h", "dlss/include/nvsdk_ngx_helpers_d3d.h",
     "ec75224f36ed6580baaf250fa83620405ad81a1d98c2c436654a0c9cf6a6b8ba", 31976},
    {"include/nvsdk_ngx_helpers_vk.h", "dlss/include/nvsdk_ngx_helpers_vk.h",
     "c192bff72138f12f770db48e12c1d8f712dfc81ea0e8e055ebb27d8dd1b31623", 19720},
    {"include/nvsdk_ngx_params.h", "dlss/include/nvsdk_ngx_params.h",
     "943bc8cc5cdae03b6303016fbad3183636f2335ae27a2d18776798c3b4efabbc", 7744},
    {"include/nvsdk_ngx_vk.h", "dlss/include/nvsdk_ngx_vk.h",
     "2d364ce7132881eb669e9498fd570d74cba563b1fbebc82c235f8e1ad2dd8b6d", 38382},
    {"lib/Linux_x86_64/libnvsdk_ngx.a", "dlss/libnvsdk_ngx.a",
     "d3c50bb0d9624fc35e502a8e929b8fc1e2b505017ebdb84c0d5b627e11a235df", 89002},
    {"lib/Linux_x86_64/rel/libnvidia-ngx-dlss.so.310.9.16", "dlss/libnvidia-ngx-dlss.so.310.9.16",
     "30982c937afed85c96b8d313323de9a650a2eec6de1bb0f714b21750f4ce98f6", 59481944},
};
#endif

// the kinds whose files are downloaded (1 AMD FSR, 2 NVIDIA DLSS): on Windows both, AMD's and NVIDIA's libraries; on
// Linux NVIDIA DLSS's, AMD FSR being built into the game there
bool NeedsFiles(uint32_t kind) {
#ifdef _WIN32
    return kind == 1 || kind == 2;
#else
    return kind == 2;
#endif
}

// all of a kind's files there: beside the game (FSR) or in its streamline folder (DLSS); on Linux DLSS's in dlss
bool HaveFrameGen(const fs::path& game, uint32_t kind) {
    std::error_code ec;
#ifndef _WIN32
    if (kind != 2) return true;
    for (const DlssSdkFile& f : kDlssSdkFiles)
        if (!fs::is_regular_file(game / f.to, ec)) return false;
    return true;
#endif
    if (kind == 1) {
        for (const wchar_t* f : kFsrFiles)
            if (!fs::is_regular_file(game / f, ec)) return false;
        return true;
    }
    for (const wchar_t* f : kDlssFiles)
        if (!fs::is_regular_file(game / L"streamline" / f, ec)) return false;
    return true;
}

#ifdef _WIN32
// Older downloads may have DLSS without its denoiser. Frame generation
// has separate dependencies and is optional on every supported card.
bool HaveDlssUpscaler() {
    std::error_code ec;
    const fs::path dir = ExeDir() / L"streamline";
    for (auto file : {L"sl.interposer.dll", L"sl.common.dll", L"sl.dlss.dll", L"nvngx_dlss.dll"})
        if (!fs::is_regular_file(dir / file, ec)) return false;
    return true;
}

bool HaveRayReconstruction() {
    const char* e = std::getenv("XBE_DLSS_RR");
    if (e && std::atoi(e) == 0) return false;
    std::error_code ec;
    const fs::path dir = ExeDir() / L"streamline";
    return HaveDlssUpscaler() && fs::is_regular_file(dir / L"sl.dlss_d.dll", ec) &&
           fs::is_regular_file(dir / L"nvngx_dlssd.dll", ec);
}
#endif

// a GeForce RTX 40 or 50: DLSS frame generation's cards
bool DlssCard(const std::string& name) {
    size_t at = name.find("RTX ");
    return at != std::string::npos && at + 5 < name.size() && (name[at + 4] == '4' || name[at + 4] == '5') &&
           std::isdigit(static_cast<unsigned char>(name[at + 5]));
}

// any GeForce RTX (or NVIDIA RTX workstation card): DLSS anti-aliasing's
bool RtxCard(const std::string& name) {
    return name.find("NVIDIA") != std::string::npos && name.find("RTX") != std::string::npos;
}

// The port's own updates (Updater, below): the newest release of the port on GitHub, looked up when the launcher
// starts and offered on the Home page when it is not the one here. The release here is version.txt beside the
// launcher, which release.bat and release.sh write into the packages (the tag without its v: 1.8.10); a build without
// one is a developer's and is never offered an update. An update replaces the program files alone (the exes, the
// launcher, the compiler folder, the docs): the saves (hdd), castlevania.toml, the textures and the game files are never
// touched. The look is one request to GitHub's API a launcher start (it answers an address without an account 60 an
// hour), which gives the package's size and SHA-256 too: a package is never used without them matching. When GitHub
// turns the request away (its limit reached, or busy) the Home page says so, apart from not reaching it at all
constexpr const char* kUpdateRepo = "jmafort/CastlevaniaCOD-PC";
constexpr const char* kUpdateApi = "https://api.github.com/repos/jmafort/CastlevaniaCOD-PC/releases?per_page=10";
constexpr const char* kUpdateReleases = "https://github.com/jmafort/CastlevaniaCOD-PC/releases";
constexpr const char* kVersionFile = "version.txt";

// a release of the port as GitHub's API lists it
struct PortRelease {
    std::string tag;        // without its v
    std::string date;       // published, YYYY-MM-DD
    std::string published;  // and the whole time, for the order
    std::string page;       // its page on GitHub
    std::string url;        // the package's download
    std::string asset;      // the package's file name
    std::string sha256;     // its digest as GitHub gives it (empty: none, and then it is not offered)
    uint64_t size = 0;
};

// the release here (version.txt beside the launcher), empty for a developer's build
std::string OwnRelease() {
    std::ifstream f(ExeDir() / kVersionFile);
    std::string v;
    if (!f || !std::getline(f, v)) return {};
    while (!v.empty() && (v.back() == '\r' || v.back() == ' ' || v.back() == '\t')) v.pop_back();
    while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.erase(v.begin());
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) v.erase(v.begin());
    return v;
}

// GitHub's JSON, read for the few fields the update needs rather than parsed whole: a key's value in an object (a
// string without its quotes and with \" \\ \/ \n undone, a number or true/false as written; empty when not there),
// and an array's objects one by one, by their brackets, strings skipped
namespace json {

std::string Value(std::string_view obj, std::string_view key) {
    std::string quoted = "\"" + std::string(key) + "\"";
    size_t at = 0;
    while ((at = obj.find(quoted, at)) != std::string_view::npos) {
        size_t p = at + quoted.size();
        while (p < obj.size() && (obj[p] == ' ' || obj[p] == '\t' || obj[p] == '\n' || obj[p] == '\r')) p++;
        if (p >= obj.size() || obj[p] != ':') {  // the key as a value, somewhere else
            at = p;
            continue;
        }
        p++;
        while (p < obj.size() && (obj[p] == ' ' || obj[p] == '\t' || obj[p] == '\n' || obj[p] == '\r')) p++;
        if (p >= obj.size()) return {};
        if (obj[p] == '"') {
            std::string out;
            for (p++; p < obj.size() && obj[p] != '"'; p++) {
                if (obj[p] == '\\' && p + 1 < obj.size()) {
                    char e = obj[++p];
                    out += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e;  // \u is left as it is
                } else {
                    out += obj[p];
                }
            }
            return out;
        }
        size_t e = p;
        while (e < obj.size() && obj[e] != ',' && obj[e] != '}' && obj[e] != ']' && obj[e] != ' ' && obj[e] != '\n')
            e++;
        return std::string(obj.substr(p, e - p));
    }
    return {};
}

// the objects of the array that starts at obj[from] (its [), each with its brackets; the nested ones are inside them
std::vector<std::string_view> Objects(std::string_view obj, size_t from) {
    std::vector<std::string_view> out;
    if (from >= obj.size() || obj[from] != '[') return out;
    int depth = 0;
    size_t start = 0;
    bool in_string = false;
    for (size_t i = from + 1; i < obj.size(); i++) {
        char c = obj[i];
        if (in_string) {
            if (c == '\\') i++;
            else if (c == '"') in_string = false;
            continue;
        }
        if (c == '"') in_string = true;
        else if (c == '{' || c == '[') {
            if (depth++ == 0) start = i;
        } else if (c == '}' || c == ']') {
            if (depth == 0) break;  // the array's own ]
            if (--depth == 0) out.push_back(obj.substr(start, i + 1 - start));
        }
    }
    return out;
}

// the array a key holds, as its objects
std::vector<std::string_view> Array(std::string_view obj, std::string_view key) {
    std::string quoted = "\"" + std::string(key) + "\"";
    size_t at = obj.find(quoted);
    if (at == std::string_view::npos) return {};
    size_t p = obj.find('[', at);
    return p == std::string_view::npos ? std::vector<std::string_view>{} : Objects(obj, p);
}

}  // namespace json

// this system's package among a release's files: Windows' zip, or Linux's archive
bool OwnPackage(const std::string& name) {
    if (name.compare(0, 17, "CastlevaniaCOD-PC") != 0) return false;
#ifdef _WIN32
    return name.size() > 4 && name.compare(name.size() - 4, 4, ".zip") == 0 && name.find("linux") == std::string::npos;
#else
    constexpr std::string_view kEnd = "-linux.tar.xz";
    return name.size() > kEnd.size() && name.compare(name.size() - kEnd.size(), kEnd.size(), kEnd) == 0;
#endif
}

// the newest release of the port in GitHub's list, by when it was published (the list's own order is by the commit
// each was tagged on, which a release made from an older commit falls behind in): a draft or a prerelease left out
// (the port publishes none), and only one whose package for this system GitHub gives a digest of. False when none
bool NewestRelease(const std::string& list, PortRelease& out) {
    bool found = false;
    for (std::string_view r : json::Objects(list, list.find('['))) {
        if (json::Value(r, "draft") == "true" || json::Value(r, "prerelease") == "true") continue;
        PortRelease rel;
        rel.tag = json::Value(r, "tag_name");
        if (!rel.tag.empty() && (rel.tag[0] == 'v' || rel.tag[0] == 'V')) rel.tag.erase(rel.tag.begin());
        if (rel.tag.empty()) continue;
        std::string published = json::Value(r, "published_at");  // ISO 8601, UTC: its order is the text's
        rel.date = published.substr(0, 10);
        rel.page = json::Value(r, "html_url");
        for (std::string_view a : json::Array(r, "assets")) {
            std::string name = json::Value(a, "name");
            if (!OwnPackage(name)) continue;
            rel.asset = name;
            rel.url = json::Value(a, "browser_download_url");
            rel.size = std::strtoull(json::Value(a, "size").c_str(), nullptr, 10);
            std::string digest = json::Value(a, "digest");  // "sha256:<hex>"
            if (digest.compare(0, 7, "sha256:") == 0) rel.sha256 = digest.substr(7);
            break;
        }
        if (rel.url.empty() || rel.sha256.empty()) continue;
        if (!found || published > out.published) {
            out = rel;
            out.published = published;
            found = true;
        }
    }
    return found;
}

// Why a download (the vendors' files, an update's package), its unpacking or its copy failed, as the player's one
// sentence says it (Say): the step, and the cause where it is known, with its own number. Through 1.15.0 each said "The
// download failed (error N)", most with Windows' E_FAIL, whatever the step (issue 38)
enum class Failure {
    None,
    Connect,   // no answer from the server: no connection, its name not found, a proxy or a secure channel that
               // failed (the system's error; on Linux curl's or wget's exit code)
    Status,    // the server answered something else than the file: its HTTP status
    Cut,       // the connection cut or stalled once the file was coming, and again on each retry
    DiskFull,  // the disk full while it was saved
    Folder,    // the file not made, written or put in place in its folder (read-only, not allowed): the system's error
    Digest,    // not the file pinned, or not the size and SHA-256 GitHub gives: never used
    NoTar,     // the system's tar, which unpacks it, not there
    Unpack,    // tar failed: its exit code, or the system's error when it could not be started
    Copy,      // a file not copied into its place (in use, held by an antivirus): the system's error
    NoTool,    // Linux: neither curl nor wget, which download, there
    Package,   // the update's package (whole and as GitHub gives it) without the launcher or the game in it
    Place,     // the update's files not put in place (PutInPlace's error; what it had moved is put back)
    Restart,   // the update in place, the new launcher not started: the system's error
    Busy,      // another launcher (another window on the same install) is downloading or updating: one at a time
    Refused,   // an address the launcher may not ask: not https where it must be (a redirect from https to http, an
               // update's package not on https), or a test's server switch in another form than its own
    NoStart,   // Linux: curl or wget there, but not started (not allowed, no memory): the system's error
    Rollback,  // the update's files not put in place, and what it had moved not all put back: what is still to be put
               // back is in update/previous (the error of the roll-back's step that failed last)
    Unzip,     // Windows: tar missing or failed, and the launcher's own unpacking (Unzip) failed too: its error
    Stopped,   // the launcher closed meanwhile
};
// each by name, for the tests' report (--fetch, --update-apply's check.txt) and CV_NOTE_SHOW
constexpr const char* kFailureNames[] = {"none",    "connect", "status",   "cut",      "disk-full", "folder",
                                         "digest",  "no-tar",  "unpack",   "copy",     "no-tool",   "package",
                                         "place",   "restart", "busy",     "refused",  "no-start",  "rollback",
                                         "unzip",   "stopped"};
static_assert(std::size(kFailureNames) == size_t(Failure::Stopped) + 1);
struct Failed {
    Failure why = Failure::None;
    uint64_t code = 0;
    explicit operator bool() const { return why != Failure::None; }
};

// where an update stands (the Home page's card says it); the same on both systems
enum class UpdateState {
    Idle, Off, Developer, Checking, Unreachable, Busy, UpToDate, Available, Downloading, Installing, Restart, Failed,
    NoLookup  // the release list not asked for: no curl or wget (Linux), or its address refused (the updater's failed)
};

// an HTTP request's answer: its status (0: none came) and where a redirect sends to; for a download's same-file
// checks also its body's length, its Content-Range (first and last byte, whole size: UINT64_MAX, UINT64_MAX, 0 when
// none or not valid), ETag and Last-Modified, and (Linux) every Location on the way. A release lookup's that could not
// be made says why in failed (no curl or wget, an address refused, the launcher closed)
struct HttpAnswer {
    int status = 0;
    std::string location;
    uint64_t length = 0, first = UINT64_MAX, last = UINT64_MAX, whole = 0;
    std::string etag, modified;
    std::vector<std::string> locations;
    Failed failed;
};
// the release list's address: GitHub's API (a test's own server, in the test launcher alone)
std::string UpdateApi();
struct Cancel;
// the request, by each system's own means (below): a redirect followed only when follow, the body into to (when given)
// only for a 200 that came whole; ended by cancel's Stop (the launcher's close)
HttpAnswer HttpRequest(const std::string& url, const fs::path* to, bool follow, Cancel* cancel);

// GitHub turning a request away: its API's limit for an address without an account (403, 429), or the site busy (503)
bool GitHubBusy(int status) { return status == 403 || status == 429 || status == 503; }

// a release is a later one than another, by their numbers ("1.14.0" than "1.13.0", "1.10" than "1.9.2"): false when
// either is not numbers between dots. A build of a release not yet published (a test of the next one) is not offered
// the newest published one as its update, which would put the older one in its place
bool LaterRelease(const std::string& a, const std::string& b) {
    auto parts = [](const std::string& v, std::vector<uint32_t>& out) {
        uint32_t n = 0;
        bool digit = false;
        for (char c : v) {
            if (c >= '0' && c <= '9') {
                if (n > 100000) return false;
                n = n * 10 + uint32_t(c - '0');
                digit = true;
            } else if (c == '.' && digit) {
                out.push_back(n);
                n = 0;
                digit = false;
            } else {
                return false;
            }
        }
        if (!digit) return false;
        out.push_back(n);
        return true;
    };
    std::vector<uint32_t> x, y;
    if (!parts(a, x) || !parts(b, y)) return false;
    x.resize((std::max)(x.size(), y.size()));
    y.resize(x.size());
    return x > y;
}

// this process's number, for files of its own (two launchers on one install never share one)
uint64_t ProcessNumber() {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return uint64_t(getpid());
#endif
}

// the newest release, from GitHub's API (one request): Busy when GitHub turns it away, Unreachable when no answer comes
// (or no release is there), NoLookup (failed says why) when it could not be asked. Ended by cancel's Stop
UpdateState LookUpLatest(const std::string& own, PortRelease& out, Cancel* cancel, Failed& failed) {
    std::error_code ec;
    fs::path dir = ExeDir() / "update";
    fs::create_directories(dir, ec);
    fs::path list = dir / ("releases-" + std::to_string(ProcessNumber()) + ".json");
    std::string api = UpdateApi();
    HttpAnswer a = api.empty() ? HttpAnswer{} : HttpRequest(api, &list, true, cancel);
    if (api.empty()) a.failed = {Failure::Refused, 0};
    std::string text;
    {
        std::ifstream f(list, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(f), {});
    }
    fs::remove(list, ec);
    failed = {};
    if (a.failed.why == Failure::NoTool || a.failed.why == Failure::NoStart || a.failed.why == Failure::Refused) {
        failed = a.failed;
        return UpdateState::NoLookup;
    }
    if (GitHubBusy(a.status)) return UpdateState::Busy;
    if (a.status != 200 || !NewestRelease(text, out)) return UpdateState::Unreachable;
    return out.tag == own || LaterRelease(own, out.tag) ? UpdateState::UpToDate : UpdateState::Available;
}

// what an update leaves alone: the player's own places and files, by their first folder or name under the game's
// folder (the package has the assets and textures folders' notes only, which a player's folders need not take; mods,
// the translations' folder, is the player's whatever a package brings)
bool UpdateKeeps(const fs::path& rel) {
    static const char* const kKeep[] = {"assets", "textures", "hdd", "logs", "streamline", "licences",
                                        "castlevania.toml", "update", "backup", "mods"};
    std::string first = rel.begin()->string();
    for (char& c : first) c = char(std::tolower(uint8_t(c)));
    for (const char* k : kKeep)
        if (first == k) return true;
    return false;
}

// text written into a file whole, every write and the close checked: 0, or the error (a full disk says so at the close
// of a file this small)
int WriteWhole(const fs::path& file, const std::string& text) {
    errno = 0;
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    if (f) f << text;
    if (f) f.flush();
    bool ok = bool(f);
    if (f.is_open()) f.close();
    if (ok && !f.fail()) return 0;
    return errno ? errno : 5;
}

// The version file's new text, written beside it under a name of this attempt's own: <file>.new-<process>[-<n>], made
// exclusively (never a file a player, the game or an attempt before left there, which stays as it is), the text written
// whole, flushed and closed, each step checked. made: that name once this attempt made it (empty when it made none):
// what the caller renames, or removes, and nothing else. 0, or the system's error
int WriteNew(const fs::path& file, const std::string& text, fs::path& made) {
    made.clear();
    for (int n = 0; n < 100; n++) {
        fs::path p = file;
        p += ".new-" + std::to_string(ProcessNumber()) + (n ? "-" + std::to_string(n) : std::string());
#ifdef _WIN32
        HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            DWORD e = GetLastError();
            if (e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS) continue;
            return int(e);
        }
        made = p;
        DWORD w = 0, e = 0;
        if (!WriteFile(h, text.data(), DWORD(text.size()), &w, nullptr) || w != text.size())
            e = GetLastError() ? GetLastError() : ERROR_WRITE_FAULT;
        if (!e && !FlushFileBuffers(h)) e = GetLastError();
        if (!CloseHandle(h) && !e) e = GetLastError();
        return int(e);
#else
        int fd = open(p.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            return errno;
        }
        made = p;
        int e = 0;
        for (size_t at = 0; !e && at < text.size();) {
            ssize_t w = write(fd, text.data() + at, text.size() - at);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) e = w < 0 ? errno : EIO;
            else at += size_t(w);
        }
        if (!e && fsync(fd) != 0) e = errno;
        if (close(fd) != 0 && !e) e = errno;
        return e;
#endif
    }
    return CV_WIN_LINUX(ERROR_FILE_EXISTS, EEXIST);
}

// an entry at a path: true when something is there, a link that leads nowhere included (it is moved aside and put back
// as any file); false when nothing is, and ec the system's error when it could not be told
bool Present(const fs::path& p, std::error_code& ec) {
    fs::file_status s = fs::symlink_status(p, ec);
    if (s.type() == fs::file_type::not_found) {
        ec.clear();
        return false;
    }
    return !ec;
}

// What an update put at a name (a file it moved or copied into place): its size, its write time and, for a file of 1 MiB
// or less, a hash of its bytes. The roll-back moves away or removes an entry only while it is still that one: a file a
// player or the game put at that name meanwhile stays (through 1.15.1's first build it was deleted with the update's)
struct Put {
    bool ok = false;  // a regular file, all of it read
    uint64_t size = 0;
    fs::file_time_type time{};
    bool hashed = false;
    uint64_t hash = 0;
    bool operator==(const Put& o) const {
        return ok && o.ok && size == o.size && time == o.time && hashed == o.hashed && hash == o.hash;
    }
};

Put WhatIsAt(const fs::path& p) {
    Put w;
    std::error_code ec;
    fs::file_status s = fs::symlink_status(p, ec);
    if (ec || !fs::is_regular_file(s)) return w;
    w.size = fs::file_size(p, ec);
    if (!ec) w.time = fs::last_write_time(p, ec);
    if (ec) return w;
    if (w.size <= (1u << 20)) {
        std::ifstream f(p, std::ios::binary);
        uint64_t h = 1469598103934665603ull, n = 0;  // FNV-1a
        char buf[65536];
        while (f) {
            f.read(buf, sizeof(buf));
            for (std::streamsize i = 0; i < f.gcount(); i++) h = (h ^ uint8_t(buf[i])) * 1099511628211ull;
            n += uint64_t(f.gcount());
        }
        if (!f.eof() || n != w.size) return w;
        w.hashed = true;
        w.hash = h;
    }
    w.ok = true;
    return w;
}

// what PutInPlace did: 0, or the failing step's error code; and, on a failure, whether everything was put back as it
// was (false: the files from before are in previous, and the attempt's mark is kept)
struct Placed {
    int error = 0;
    bool undone = true;
};

// an update's files (the package unpacked in from) into the game's folder, each by two renames: the file here into
// previous (a file in use, the launcher that runs and the libraries it loaded, may be renamed though not written), then
// the unpacked one into its place (on the same volume: a rename). Nothing is copied over anything, so nothing is left
// half written. Then the assets and textures folders' notes where those folders are not there yet, and version.txt
// for the release it now is, written beside under a name of this attempt's own (WriteNew) and renamed over it (a full
// disk never leaves an empty one, and with it an install that is never offered an update again). On a failure at any
// step, the update's files go back into from, what was moved aside returns to its place, and what this attempt made
// (its version file, the notes' files, its folders while empty) is removed: the install as it was, with anything a
// player or the game added meanwhile. The renames' order is the one every update since 1.10 has used.
// The window of a kill: between a file leaving its name (into previous) and the new one taking it, two renames
// apart, the name is not there. For the launcher itself that is microseconds once in an update; if it ever happened
// the launcher from before is update\previous\CastlevaniaLauncher.exe (the README's updates paragraph says so).
// update/placing marks an attempt under way, from before its first rename until it ended placed or undone: an attempt
// that finds it (the one before was killed, or could not put everything back) keeps that backup as previous-<n> and
// starts a fresh previous, so the files from before are never deleted
Placed PutInPlace(const fs::path& from, const fs::path& game, const fs::path& previous, const std::string& tag) {
    std::error_code ec;
    fs::path mark = previous.parent_path() / "placing";
    if (fs::exists(mark, ec)) {
        // the attempt before did not end placed or undone: its backup kept, under a name of its own
        if (fs::exists(previous, ec)) {
            fs::path kept;
            for (int n = 1; n < 1000 && (kept.empty() || fs::exists(kept, ec)); n++)
                kept = previous.parent_path() / (previous.filename().string() + "-" + std::to_string(n));
            fs::rename(previous, kept, ec);
            if (ec) return {ec.value() ? ec.value() : 1, true};
        }
    } else {
        fs::remove_all(previous, ec);
    }
    if (fs::exists(previous, ec)) return {ec ? ec.value() : 17, true};  // the old backup not removed: nothing done
    fs::create_directories(previous, ec);
    if (ec) return {ec.value(), true};
    if (int e = WriteWhole(mark, tag + "\n")) return {e, true};
    struct Step {
        fs::path rel;
        bool had = false;     // an entry was there (a link that leads nowhere too): moved into previous
        bool placed = false;  // the update's file took its name
        Put put;              // what it was once there
    };
    std::vector<Step> steps;
    std::vector<fs::path> made;  // the folders the update made in the game's folder, in the order made
    std::vector<std::pair<fs::path, Put>> copied;  // the files it copied there (the assets and textures folders' notes)
    const std::error_code odd = std::make_error_code(std::errc::invalid_argument);
    // a folder made, and noted, only when it was not there (one that appeared meanwhile is not the update's)
    auto new_folder = [&](const fs::path& dir) {
        std::error_code e;
        if (fs::create_directory(dir, e)) made.push_back(dir);
        else if (!e) e = std::make_error_code(std::errc::file_exists);
        return e;
    };
    // a file's folder, made with every folder above it that is not there yet (each noted)
    auto make_folder = [&](const fs::path& dir) {
        std::vector<fs::path> missing;
        std::error_code e;
        for (fs::path d = dir; !d.empty() && d != game; d = d.parent_path()) {
            bool there = Present(d, e);
            if (e) return e;
            if (there) break;
            missing.push_back(d);
        }
        for (auto it = missing.rbegin(); it != missing.rend(); ++it)
            if ((e = new_folder(*it))) return e;
        return std::error_code{};
    };
    int failed = 0;
    auto fail = [&](const std::error_code& e) { failed = e.value() ? e.value() : 1; };
#ifdef CV_LAUNCHER_TEST
    // CV_TEST_WALK_FAILS=1 (the test launcher alone, tools/cvtest/update_fail_test.py on Windows, where a test cannot
    // make a staged folder unreadable during the placement): the walk's step after the first file placed fails, as a
    // folder that cannot be read fails it
    const bool test_walk_fails = std::getenv("CV_TEST_WALK_FAILS") != nullptr;
#else
    constexpr bool test_walk_fails = false;
#endif
    // the package's files, every error of the walk checked where it happens (each next step, the last one included,
    // an entry's type, its name): one that fails fails the placement, which is then taken back (through 1.15.1's first
    // build a folder that could not be read ended the walk as if it were done, and the release's tag was written over a
    // part of its files). A link or another kind of entry than a file or a folder is not the port's: refused
    fs::recursive_directory_iterator it(from, ec), end;
    if (ec) fail(ec);
    while (!failed && it != end) {
        const fs::directory_entry& e = *it;
        fs::file_status st = e.symlink_status(ec);
        if (ec) {
            fail(ec);
            break;
        }
        if (fs::is_regular_file(st)) {
            fs::path rel = e.path().lexically_relative(from);
            if (rel.empty() || rel.is_absolute() || *rel.begin() == "..") {
                fail(odd);
                break;
            }
            // the compiler's work folder (not in a package): the recompiled objects stay, and the game's next start
            // builds again only what the new executable changes
            bool work = rel.begin()->string() == "compiler" && std::next(rel.begin()) != rel.end() &&
                        std::next(rel.begin())->string() == "work";
            if (!work && !UpdateKeeps(rel)) {
                fs::path target = game / rel;
                steps.push_back({rel});
                bool there = Present(target, ec);
                if (!ec && there) {
                    fs::create_directories((previous / rel).parent_path(), ec);
                    if (!ec) fs::rename(target, previous / rel, ec);
                    if (!ec) steps.back().had = true;
                }
                if (ec) {
                    fail(ec);
                    break;
                }
                if (std::error_code e2 = make_folder(target.parent_path())) {
                    fail(e2);
                    break;
                }
                fs::rename(e.path(), target, ec);
                if (ec) {
                    fail(ec);
                    break;
                }
                steps.back().placed = true;
                steps.back().put = WhatIsAt(target);
            }
        } else if (!fs::is_directory(st)) {
            fail(odd);
            break;
        }
        it.increment(ec);
        if (!ec && test_walk_fails && steps.size() == 1) ec = std::make_error_code(std::errc::permission_denied);
        if (ec) {
            fail(ec);
            break;
        }
    }
    // the assets and textures folders' notes where those folders are not there: copied file by file into folders the
    // update makes, each noted (nothing copied over a file there)
    auto copy_notes = [&](const fs::path& src, const fs::path& dst) {
        std::error_code e = new_folder(dst);
        fs::recursive_directory_iterator w;
        if (!e) w = fs::recursive_directory_iterator(src, e);
        while (!e && w != fs::recursive_directory_iterator()) {
            fs::file_status s = w->symlink_status(e);
            if (e) break;
            fs::path to = dst / w->path().lexically_relative(src);
            if (fs::is_directory(s)) {
                e = new_folder(to);
            } else if (fs::is_regular_file(s)) {
                fs::copy_file(w->path(), to, fs::copy_options::none, e);
                if (!e) copied.push_back({to, WhatIsAt(to)});
            } else {
                e = odd;
            }
            if (!e) w.increment(e);
        }
        return e;
    };
    if (!failed) {
        for (const char* d : {"assets", "textures"}) {
            bool here = Present(game / d, ec), staged = !ec && !here && Present(from / d, ec);
            if (!ec && staged) ec = copy_notes(from / d, game / d);
            if (ec) {
                fail(ec);
                break;
            }
        }
    }
#ifdef CV_LAUNCHER_TEST
    // CV_TEST_PLACE_WAIT=<file> (the test launcher alone, tools/cvtest/update_fail_test.py's note-replaced): once the
    // files and notes are placed, <file> is made and the placement waits while it is there (2 minutes at most), so that
    // the test can change what the update put in place as a player would, before a later step fails
    if (const char* w = std::getenv("CV_TEST_PLACE_WAIT"); w && *w && !failed && !WriteWhole(fs::path(w), "placed\n")) {
        std::error_code e;
        for (int t = 0; t < 1200 && fs::exists(fs::path(w), e); t++)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
#endif
    fs::path fresh;  // this attempt's own new version file (WriteNew): renamed over version.txt, else removed
    if (!failed) {
        int e = WriteNew(game / kVersionFile, tag + "\n", fresh);
#ifdef CV_LAUNCHER_TEST
        // CV_TEST_VERSION_FAILS=1 (the test launcher alone): the version file's close fails, as on a full disk
        if (!e && std::getenv("CV_TEST_VERSION_FAILS")) e = CV_WIN_LINUX(ERROR_DISK_FULL, ENOSPC);
#endif
        if (e) {
            failed = e;
        } else {
            fs::rename(fresh, game / kVersionFile, ec);
            if (ec) fail(ec);
            else fresh.clear();
        }
    }
    if (!failed) {
        fs::remove(mark, ec);
        return {};
    }
    // back as it was, the last step first: what this attempt made removed (its version file, the notes it copied), the
    // update's files back into from, the ones from before back to their names, then the folders it made, each only
    // while empty and still a folder: nothing that was there before, nor anything a player or the game put there
    // meanwhile, is deleted. A file the update put at a name that is no longer what it put there (WhatIsAt) stays where
    // it is, the one from before with it in previous, and that is a roll-back not whole ("not everything was put back",
    // never "nothing changed"). When a step of this fails, what the player is told is that error (the last one)
    bool undone = true;
    int last = 0;
    auto undo_failed = [&](const std::error_code& e) {
        undone = false;
        last = e.value() ? e.value() : 1;
    };
    const std::error_code changed = std::make_error_code(std::errc::file_exists);
    if (!fresh.empty()) {
        std::error_code e;
        fs::remove(fresh, e);
        if (e) undo_failed(e);
    }
    for (auto f = copied.rbegin(); f != copied.rend(); ++f) {
        if (!(WhatIsAt(f->first) == f->second)) {
            undo_failed(changed);  // another file at its name now: kept
            continue;
        }
        std::error_code e;
        fs::remove(f->first, e);
        if (e) undo_failed(e);
    }
#ifdef CV_LAUNCHER_TEST
    // CV_TEST_UNDO_FAILS=1 (the test launcher alone, tools/cvtest/update_fail_test.py): the first file from before is
    // not put back, as a roll-back that fails, to see what the player is told
    bool test_undo_fails = std::getenv("CV_TEST_UNDO_FAILS") != nullptr;
#else
    constexpr bool test_undo_fails = false;
#endif
    for (auto s = steps.rbegin(); s != steps.rend(); ++s) {
        fs::path target = game / s->rel;
        if (s->placed) {
            if (!(WhatIsAt(target) == s->put)) {
                undo_failed(changed);  // another file at its name now: kept, the one from before stays in previous
                continue;
            }
            std::error_code e;
            fs::create_directories((from / s->rel).parent_path(), e);
            fs::rename(target, from / s->rel, e);
            if (e) {
                e.clear();
                fs::remove(target, e);  // the update's own file, not taken back into from
            }
            if (e) {
                undo_failed(e);
                continue;  // the update's file still there: the one from before stays in previous
            }
        }
        if (s->had) {
            std::error_code e;
            if (test_undo_fails && undone) e = std::make_error_code(std::errc::permission_denied);
            else if (Present(target, e)) e = changed;  // something at its name meanwhile: not replaced
            else if (!e) fs::rename(previous / s->rel, target, e);
            if (e) undo_failed(e);
        }
    }
    for (auto d = made.rbegin(); d != made.rend(); ++d) {
        std::error_code e;
        fs::file_status st = fs::symlink_status(*d, e);
        if (st.type() == fs::file_type::not_found) continue;  // gone already
        if (!e && !fs::is_directory(st)) e = changed;  // no longer a folder: what is there now stays
        if (!e) fs::remove(*d, e);  // a folder alone, and only while empty
        if (e) undo_failed(e);
    }
    std::error_code ignore;
    if (undone) fs::remove(mark, ignore);
    return {undone ? failed : last, undone};
}

// the package's folder once unpacked: its one folder (a folder, not a link to one), else its root; empty when it is not
// the port's: its launcher and USA executable not in it as regular files (a folder or a link of that name is not them),
// or, on Linux, not programs that run (checked before anything is moved: through 1.15.1's first build a package whose
// two programs had lost their x bits was placed, and its launcher then did not start)
fs::path PackageFolder(const fs::path& unpacked) {
    std::error_code ec;
    int folders = 0, files = 0;
    fs::path only, from = unpacked;
    fs::directory_iterator it(unpacked, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        fs::file_status s = it->symlink_status(ec);
        if (ec) break;
        if (fs::is_directory(s)) {
            folders++;
            only = it->path();
        } else {
            files++;
        }
    }
    if (ec) return {};
    if (folders == 1 && files == 0) from = only;
#ifdef _WIN32
    const char* launcher = "CastlevaniaLauncher.exe";
    const char* usa = "Castlevania.exe";
#else
    const char* launcher = "CastlevaniaLauncher";
    const char* usa = "Castlevania";
#endif
    for (const char* name : {launcher, usa}) {
        fs::file_status s = fs::symlink_status(from / name, ec);
        if (ec || !fs::is_regular_file(s)) return {};
#ifndef _WIN32
        if ((s.permissions() & fs::perms::owner_exec) == fs::perms::none) return {};
#endif
    }
    return from;
}

// A fresh staging folder (the update's unpacked one): one left from before removed, and made again empty; false when
// that cannot be (something of the old one would be unpacked over and placed with the release)
bool FreshFolder(const fs::path& dir, std::error_code& ec) {
    ec.clear();
    fs::remove_all(dir, ec);
    if (fs::exists(dir, ec)) {
        if (!ec) ec = std::make_error_code(std::errc::directory_not_empty);
        return false;
    }
    if (!fs::create_directories(dir, ec) || ec) {
        if (!ec) ec = std::make_error_code(std::errc::file_exists);
        return false;
    }
    return true;
}

// an HTTP status that waiting may change (the server busy or failing for a moment), which a download asks again;
// any other (a file not there, not allowed, a proxy that wants a password) is the same answer later
bool PassingStatus(uint64_t status) { return status >= 500 || status == 408 || status == 429; }

// the failure as the player reads it, one short sentence (the sidebar's note and the update's row are narrow); empty
// for none or Stopped. Each says no more than the launcher knows: "try again later" only for an answer that waiting
// may change, "check the connection" only for the connection
std::string Say(const Failed& f) {
    std::string n = std::to_string(f.code);
    switch (f.why) {
        case Failure::Connect: return F("The download could not connect (error {}): check the connection.", {n});
        case Failure::Status:
            return PassingStatus(f.code) ? F("The download failed: the server answered {}. Try again later.", {n})
                                         : F("The download failed: the server answered {}.", {n});
        case Failure::Cut: return F("The download was cut off (error {}): check the connection and try again.", {n});
        case Failure::DiskFull: return T("The download failed: the disk is full.");
        case Failure::Folder: return F("The download could not be saved in the game's folder (error {}).", {n});
        case Failure::Digest: return T("The download is not the expected file: it was not used.");
        case Failure::NoTar:
            return T(CV_WIN_LINUX("Windows' tar.exe, which unpacks the download, is missing.",
                                  "The system's tar, which unpacks the download, is missing."));
        case Failure::Unpack: return F("The download could not be unpacked (error {}).", {n});
        case Failure::Unzip: return F("Neither tar nor the launcher could unpack the download (error {}).", {n});
        case Failure::Copy: return F("The files could not be copied into the game's folder (error {}).", {n});
        case Failure::NoTool: return T("Neither curl nor wget, which download it, is installed.");
        case Failure::Package: return T("The update's package is incomplete: nothing was changed.");
        case Failure::Place: return F("The update could not place its files (error {}): nothing changed.", {n});
        case Failure::Restart: return F("Updated, but the new launcher did not start (error {}): open it again.", {n});
        case Failure::Busy: return T("Another launcher window is busy with this: wait for it to finish.");
        case Failure::Refused: return T("The download was refused: its address is not allowed.");
        case Failure::NoStart: return F("curl or wget, which download it, could not be started (error {}).", {n});
        case Failure::Rollback:
            return F(CV_WIN_LINUX("Update not installed; not all was put back (error {}): see update\\previous.",
                                  "Update not installed; not all was put back (error {}): see update/previous."),
                     {n});
        default: return {};
    }
}

// a test's server on this PC, given as http://127.0.0.1:<port> or https://127.0.0.1:<port> (a / after it allowed) and
// nothing else: no user, no other host, no other form (http://127.0.0.1:1@elsewhere would ask elsewhere). Its base,
// without the /; false for anything else
bool LoopbackServer(const char* v, std::string& base) {
    std::string_view s = v ? v : "";
    size_t start = 0;
    for (std::string_view k : {std::string_view("http://127.0.0.1:"), std::string_view("https://127.0.0.1:")})
        if (s.substr(0, k.size()) == k) start = k.size();
    if (!start) return false;
    size_t p = start, digits = 0;
    uint32_t port = 0;
    while (p < s.size() && s[p] >= '0' && s[p] <= '9' && digits < 5) port = port * 10 + uint32_t(s[p++] - '0'), digits++;
    if (!digits || port == 0 || port > 65535) return false;
    if (p < s.size() && s[p] == '/') p++;
    if (p != s.size()) return false;
    base = std::string(s.substr(0, start + digits));
    return true;
}

// an address that is https (the scheme's case aside)
bool Secure(std::string_view url) {
    if (url.size() < 8) return false;
    std::string s(url.substr(0, 8));
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s == "https://";
}

// CV_DOWNLOAD_FROM=http://127.0.0.1:<port> (or https), for tests (tools/cvtest/download_test.py): the vendors' files
// asked of the test's own server on this PC, by the same paths, instead of their hosts. Any other value set is refused:
// the download then asks nothing of anyone and fails (an empty url: Refused). Their pins hold as ever: a file that is
// not the vendor's is never used, so this switch cannot bring a player a file the vendor did not release
std::string DownloadFrom(const std::string& url) {
    const char* from = std::getenv("CV_DOWNLOAD_FROM");
    if (!from) return url;
    std::string base;
    if (!LoopbackServer(from, base)) return {};
    size_t host = url.find("://");
    size_t path = host == std::string::npos ? std::string::npos : url.find('/', host + 3);
    if (path == std::string::npos) return {};
    return base + url.substr(path);
}

// the release list's address: GitHub's API, always, in the launcher that is released. The release list names the
// update's package and gives its size and SHA-256, so whoever answers it decides what an update installs: no switch
// of a player's launcher may name another. In the launcher built for the tests alone (CMakeLists.txt's
// CastlevaniaLauncherTest, CV_LAUNCHER_TEST, never packed by release.bat or tools/linux/release.sh),
// CV_UPDATE_FROM=http(s)://127.0.0.1:<port> (tools/cvtest/update_fail_test.py) asks the test's own server on this PC
// (its /repos/<repo>/releases) instead; any other value is refused (empty: the list is not asked for)
std::string UpdateApi() {
#ifdef CV_LAUNCHER_TEST
    if (const char* from = std::getenv("CV_UPDATE_FROM")) {
        std::string base;
        if (!LoopbackServer(from, base)) return {};
        return base + "/repos/" + kUpdateRepo + "/releases?per_page=10";
    }
#endif
    return kUpdateApi;
}

// an address as the trace writes it: its scheme and host alone (no user, no path, no query: a signed address's
// signature is in its query, a proxy's password in its user)
std::string TraceHost(std::string_view url) {
    size_t s = url.find("://");
    size_t from = s == std::string_view::npos ? 0 : s + 3;
    size_t end = url.find_first_of("/?#", from);
    std::string_view host = url.substr(from, end == std::string_view::npos ? std::string_view::npos : end - from);
    if (size_t at = host.rfind('@'); at != std::string_view::npos) host.remove_prefix(at + 1);
    return std::string(url.substr(0, from)) + std::string(host);
}

// CV_DOWNLOAD_TRACE=1, for tests and a support question: each request a download makes (its scheme and host, from
// which byte, whether it carried If-Range), each answer (its status, the host a redirect sends to, its Content-Range,
// whether it had an ETag and a date) and each retry, a line each in update/download-trace.txt. Nothing else of the
// headers is copied (no cookie, no query, no proxy's words), and the file is kept small: past 256 KiB it starts again,
// the one before kept as download-trace.old.txt; on Linux only its owner may read it. always: written without the
// switch too (Windows: an unpacking tar failed, what tar said and both ways' outcomes, for a player to attach)
void Trace(const std::string& line, bool always = false) {
    static const bool on = [] {
        const char* v = std::getenv("CV_DOWNLOAD_TRACE");
        return v && *v && *v != '0';
    }();
    if (!on && !always) return;
    static std::mutex m;
    std::lock_guard<std::mutex> l(m);
    std::error_code ec;
    fs::path dir = ExeDir() / "update", file = dir / "download-trace.txt";
    fs::create_directories(dir, ec);
    uint64_t size = fs::file_size(file, ec);
    if (!ec && size > (256u << 10)) fs::rename(file, dir / "download-trace.old.txt", ec);
#ifdef _WIN32
    std::ofstream out(file, std::ios::binary | std::ios::app);
    out << line << "\n";
#else
    // made for its owner alone from the start (through 1.15.1's first build it was made as the umask let it and only
    // then narrowed)
    int fd = open(file.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd < 0) return;
    fchmod(fd, 0600);  // one made by an earlier build
    std::string text = line + "\n";
    for (size_t at = 0; at < text.size();) {
        ssize_t w = write(fd, text.data() + at, text.size() - at);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) break;
        at += size_t(w);
    }
    close(fd);
#endif
}

// A download's checks that what comes on after a cut is the rest of the same file (both systems; through 1.15.1's first
// build a weak case passed: a vanished ETag, an unknown whole size, a range of the right start but another end).
// The answer that began the part gives the whole size and its validators; a cut part is continued only when it has
// both a size and a validator (a strong ETag, else Last-Modified) to ask If-Range with, else it starts again from 0
struct Begun {
    uint64_t total = 0;  // the whole file's size, as that answer said it (0: not said)
    std::string etag, modified;
};
// what If-Range carries: a strong ETag, else the date; empty for none
std::string Validator(const Begun& b) {
    if (!b.etag.empty() && b.etag.compare(0, 2, "W/") != 0) return b.etag;
    return b.modified;
}
bool Continuable(const Begun& b) { return b.total && !Validator(b).empty(); }

// Content-Range's value: "bytes <first>-<last>/<whole>" (first, last and whole set), or "bytes */<whole>" (a 416's: whole
// alone). False for anything else, or a whole of "*" (not known) or a last before the first or past the whole: then
// nothing of it is given (first, last UINT64_MAX, whole 0). The numbers are read into this function's own and given
// only once the whole field was read (through 1.15.1's first build a field with the right numbers and something else
// after them was refused, but its numbers were given and checked as a valid range)
bool ParseContentRange(std::string_view v, uint64_t& first_out, uint64_t& last_out, uint64_t& whole_out) {
    first_out = last_out = UINT64_MAX;
    whole_out = 0;
    uint64_t first = UINT64_MAX, last = UINT64_MAX, whole = 0;
    while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.remove_prefix(1);
    if (v.substr(0, 6) != "bytes ") return false;
    v.remove_prefix(6);
    auto number = [&](uint64_t& out) {
        size_t n = 0;
        uint64_t x = 0;
        while (n < v.size() && v[n] >= '0' && v[n] <= '9' && n < 19) x = x * 10 + uint64_t(v[n++] - '0');
        if (!n) return false;
        out = x;
        v.remove_prefix(n);
        return true;
    };
    if (!v.empty() && v.front() == '*') {
        v.remove_prefix(1);
    } else {
        if (!number(first) || v.empty() || v.front() != '-') return false;
        v.remove_prefix(1);
        if (!number(last) || last < first) return false;
    }
    if (v.empty() || v.front() != '/') return false;
    v.remove_prefix(1);
    if (!number(whole) || !whole) return false;
    while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '\r')) v.remove_suffix(1);
    if (!v.empty()) return false;
    if (last != UINT64_MAX && last >= whole) return false;
    first_out = first;
    last_out = last;
    whole_out = whole;
    return true;
}

// a Content-Range as the trace writes it: its numbers once read whole ("range <first>-<last>/<whole>", "range
// */<whole>"), "range not valid" for one that was not; nothing of the header's own text
std::string TraceRange(bool said, const HttpAnswer& a) {
    if (!said) return {};
    if (!a.whole) return ", range not valid";
    return ", range " + (a.first == UINT64_MAX ? std::string("*") : std::to_string(a.first) + "-" + std::to_string(a.last)) +
           "/" + std::to_string(a.whole);
}

// a 206 to "Range: bytes=<have>-" with If-Range (Validator(b)) is the rest of the same file: its range from have to the
// file's last byte, of the whole size and (when said) the length that leaves, and its validator the first answer's
// (an ETag: the same one, there; a date: If-Range's own promise, and the same date when one is given)
bool RestOf(const Begun& b, uint64_t have, const HttpAnswer& a) {
    if (!b.total || a.first != have || a.whole != b.total || a.last != b.total - 1) return false;
    if (a.length && a.length != b.total - have) return false;
    if (!b.etag.empty() && b.etag.compare(0, 2, "W/") != 0) return a.etag == b.etag;
    return a.modified.empty() || a.modified == b.modified;
}

// a 416 to it ("bytes */<whole>"): the part was whole already, the same file (a validator it gives, the first's)
bool WholeAlready(const Begun& b, uint64_t have, const HttpAnswer& a) {
    if (!b.total || have != b.total || a.whole != have || a.first != UINT64_MAX) return false;
    if (!a.etag.empty() && !b.etag.empty() && a.etag != b.etag) return false;
    return a.modified.empty() || b.modified.empty() || a.modified == b.modified;
}

// a 206 to a request without Range (some servers send one): taken as the whole file only when its range is all of it
bool WholeRange(const HttpAnswer& a) {
    return a.first == 0 && a.whole && a.last == a.whole - 1 && (!a.length || a.length == a.whole);
}

// the trace's words for an answer's validators
std::string Validators(const HttpAnswer& a) {
    return std::string(a.etag.empty() ? "" : ", ETag") + (a.modified.empty() ? "" : ", date");
}

// CV_TEST_CUT_AT=<bytes>, for tests: a download's connection cut by the launcher itself once that many bytes of it
// came, the first time only (a real download from a real host cut partway, to see it continued)
bool TestCutNow(uint64_t have) {
    static const uint64_t at = [] {
        const char* v = std::getenv("CV_TEST_CUT_AT");
        return v && *v ? std::strtoull(v, nullptr, 10) : UINT64_MAX;
    }();
    static std::atomic<bool> done{false};
    if (have < at || done.exchange(true)) return false;
    Trace("test: the connection cut at " + std::to_string(have) + " bytes (CV_TEST_CUT_AT)");
    return true;
}

// what a download must be, checked on its .part before it takes its name (a file of that name is then always one that
// passed): its SHA-256 (empty: not checked) and its size (0: not checked)
struct Expect {
    std::string sha256;
    uint64_t size = 0;
};

// A download's retries: a cut connection, a timeout or a server busy for a moment tried again after a short wait,
// continued from where it stopped; kTries times in a row without a byte more, kMaxTries in all. A server never reached
// (no answer at all) is asked kConnectTries times, each given kConnectSeconds: a connection a firewall drops in
// silence says so within a minute, not three
constexpr int kTries = 5, kMaxTries = 40, kConnectTries = 2, kConnectSeconds = 20;
// a connection that brings less than kTrickleBytes in kTrickleSeconds (a trickle, which no timeout ends) is a cut
constexpr uint64_t kTrickleBytes = 16 << 10;
constexpr int kTrickleSeconds = 60;
int RetryWait(int failures) {
    static const int kMs[] = {1000, 2000, 4000, 4000};
    return kMs[std::min<size_t>(size_t(std::max(failures, 1) - 1), std::size(kMs) - 1)];
}

// a download's way to stop when the launcher closes: Stop ends at once a transfer that waits on the network (Windows:
// its WinINet handles closed from the closing thread, which ends a call that waits on them; Linux: curl or wget ended),
// and the worker's next step sees stop. The launcher's close then does not wait for the download to end
struct Cancel {
    std::atomic<bool> stop{false};
    std::mutex m;
#ifdef _WIN32
    HINTERNET net = nullptr, request = nullptr;
#else
    pid_t pid = 0;
#endif
    void Stop() {
        stop = true;
        std::lock_guard<std::mutex> l(m);
#ifdef _WIN32
        if (request) InternetCloseHandle(request);
        if (net) InternetCloseHandle(net);
        request = net = nullptr;
#else
        if (pid > 0) kill(pid, SIGTERM);
#endif
    }
    // a wait of ms, cut short by Stop; false when stopped
    bool Wait(int ms) {
        for (int t = 0; t < ms && !stop; t += 50) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        return !stop;
    }
};

// A lock file of the install's (update/lock, update/place-lock) taken by this process, without waiting: Held (this
// process owns it until Release, or until it ends however it ends: no lock is ever left behind by a crash), Busy
// (another launcher holds it), or None (no lock can be had here: error says why). The file is opened shared and locked
// by the system's lock: Windows, every sharing allowed (an antivirus, a backup or a sync program that reads it changes
// nothing) and a non-blocking exclusive LockFileEx of its first byte; Linux, opened without waiting (O_NONBLOCK: a FIFO
// there never holds Play), a regular file or nothing (fstat), and flock, which works on a file opened for reading as
// well. Only that lock refused (ERROR_LOCK_VIOLATION, EWOULDBLOCK) is Busy: whatever else happens (the file cannot be
// opened, is not a file, is held by another program, the file system has no locks) is None, and the caller goes on as
// 1.15.0 did, so a lock is never what keeps a player from playing (through 1.15.1's first build an exclusive open met
// any program reading the file, and Play was refused for as long as it read). A lock file this user may not write
// (read-only, another user's) is opened for reading and locked so. On Linux the file is made readable and writable for
// every user of the install when it is made (a shared install's first user's 0644 kept the others out of it)
enum class Lock { Held, Busy, None };
#ifdef _WIN32
using LockHandle = HANDLE;
const LockHandle kNoLock = INVALID_HANDLE_VALUE;
#else
using LockHandle = int;
constexpr LockHandle kNoLock = -1;
#endif

Lock TakeLock(const fs::path& file, LockHandle& out, int& error) {
    out = kNoLock;
    error = 0;
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
#ifdef _WIN32
    const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, share, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        h = CreateFileW(file.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            error = int(e);  // (a sharing violation too: another program's open, not a launcher's)
            return Lock::None;
        }
    }
    OVERLAPPED at{};
    if (!LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &at)) {
        DWORD e = GetLastError();
        CloseHandle(h);
        if (e == ERROR_LOCK_VIOLATION || e == ERROR_IO_PENDING) return Lock::Busy;
        error = int(e);
        return Lock::None;
    }
#else
    int h = open(file.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NONBLOCK, 0666);
    if (h >= 0) {
        fchmod(h, 0666);  // the umask aside: every user of the install may open it for writing too
    } else if (errno == EEXIST) {
        h = open(file.c_str(), O_RDWR | O_CLOEXEC | O_NONBLOCK);
        if (h < 0 && (errno == EACCES || errno == EPERM || errno == EROFS))
            h = open(file.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    }
    if (h < 0) {
        error = errno;
        return Lock::None;
    }
    struct stat st;
    if (int bad = fstat(h, &st) != 0 ? errno : S_ISREG(st.st_mode) ? 0 : EINVAL) {  // a FIFO, a folder: no lock here
        error = bad;
        close(h);
        return Lock::None;
    }
    if (flock(h, LOCK_EX | LOCK_NB) != 0) {
        int e = errno;
        close(h);
        if (e == EWOULDBLOCK || e == EAGAIN) return Lock::Busy;
        error = e;  // a file system without flock
        return Lock::None;
    }
#endif
    out = h;
    return Lock::Held;
}

void ReleaseLock(LockHandle& h) {
    if (h == kNoLock) return;
#ifdef _WIN32
    CloseHandle(h);
#else
    close(h);  // the flock goes with it
#endif
    h = kNoLock;
}

// One owner per install for its downloads and its update: update/lock (TakeLock), held from the start of a download
// (the vendors' files) or of an update until its files are placed. A second launcher on the same install (two windows
// opened) is refused while the first works: through 1.15.1's first build both used the same part, archive, unpacked and
// backup paths, and one could replace the other's checked file between its check and its use. Within one launcher its
// own downloads and update share it (they use paths of their own). Take: false when another launcher holds it. Where
// no lock can be had at all (Lock::None: an update folder that cannot be written, where the download's own write then
// fails and says so; a file system without flock), the download or update goes on without it, as every release up to
// 1.15.0 did: a player keeps the downloads and updates that work today
struct InstallLock {
    static std::mutex& Mutex() {
        static std::mutex m;
        return m;
    }
    static int& Count() {
        static int n = 0;
        return n;
    }
    static LockHandle& Handle() {
        static LockHandle h = kNoLock;
        return h;
    }
    static bool Take() {
        std::lock_guard<std::mutex> l(Mutex());
        if (Count()) {
            Count()++;
            return true;
        }
        int error = 0;
        if (TakeLock(ExeDir() / "update" / "lock", Handle(), error) == Lock::Busy) return false;
        Count() = 1;
        return true;
    }
    static void Give() {
        std::lock_guard<std::mutex> l(Mutex());
        if (!Count() || --Count()) return;
        ReleaseLock(Handle());
    }
};

// No game started from a launcher while an update is being put in place on its install: update/place-lock (TakeLock),
// held by the updater from its last look for the game until its files are placed or taken back, and by Play for the
// moment the game takes to start. Through 1.15.1's first build Play stayed on during the placement, and another window
// could start the game too, after the updater's last look: a game of two releases' files, or (Windows) a file the
// placement or its roll-back needed held. A lock that cannot be had at all (a read-only install) never keeps the game
// from starting
struct PlaceLock {
    LockHandle h = kNoLock;
    Lock state = Lock::None;
    PlaceLock() {
        int error = 0;
        state = TakeLock(ExeDir() / "update" / "place-lock", h, error);
    }
    // the updater's: a Play in another window holds it for a moment; given a few seconds
    explicit PlaceLock(int wait_ms) : PlaceLock() {
        for (int t = 0; state == Lock::Busy && t < wait_ms; t += 100) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            int error = 0;
            state = TakeLock(ExeDir() / "update" / "place-lock", h, error);
        }
    }
    bool Busy() const { return state == Lock::Busy; }
    ~PlaceLock() { ReleaseLock(h); }
    PlaceLock(const PlaceLock&) = delete;
    PlaceLock& operator=(const PlaceLock&) = delete;
};

#ifdef _WIN32
bool UnlessPlacing(const std::function<void()>& start) {
    PlaceLock placing;
    if (placing.Busy()) return false;
    start();
    return true;
}
#endif

#ifdef _WIN32
// each download's SHA-256 as AMD and NVIDIA released it at those versions: a file that differs (a changed or broken
// download) is deleted, never used
struct Pinned {
    const wchar_t* name;
    const char* sha256;
};
const Pinned kPinned[] = {
    {L"amd_fidelityfx_loader_dx12.dll", "e2d85aa05a9bd9ed8b38935fdf5199372cca6f74c12015143bb6f945ee1608aa"},
    {L"amd_fidelityfx_framegeneration_dx12.dll", "02297beedd285e822d3a64f314cf00faf378dcec0edc47ff0c4dd71b3a8c2f18"},
    {L"amd_fidelityfx_upscaler_dx12.dll", "d0dcccc74a43c44ba435b7a369b456e0970d8a4464e4bd683119b374f2c9fb46"},
    {L"streamline.zip", "92c4d954631a1710da86ca3fa8d5034f2b9503838c95fc4ae977ae149319781b"},
};

// a file's SHA-256 in hex, read a megabyte at a time; empty when it cannot be read
std::string Sha256File(const fs::path& file) {
    std::ifstream f(file, std::ios::binary);
    BCRYPT_HASH_HANDLE h = nullptr;
    if (!f || BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h, nullptr, 0, nullptr, 0, 0) != 0) return {};
    std::vector<char> buf(1 << 20);
    bool ok = true;
    while (ok && f) {
        f.read(buf.data(), std::streamsize(buf.size()));
        if (f.gcount() > 0)
            ok = BCryptHashData(h, reinterpret_cast<PUCHAR>(buf.data()), ULONG(f.gcount()), 0) == 0;
    }
    ok = ok && f.eof() && !f.bad();  // read to its end, not stopped by an error midway
    uint8_t digest[32];
    ok = ok && BCryptFinishHash(h, digest, 32, 0) == 0;
    BCryptDestroyHash(h);
    if (!ok) return {};
    std::string hex;
    for (uint8_t b : digest) {
        hex += "0123456789abcdef"[b >> 4];
        hex += "0123456789abcdef"[b & 15];
    }
    return hex;
}

// the SHA-256 pinned for a download's name (kPinned), empty for none
std::string PinFor(const std::wstring& name) {
    for (const Pinned& p : kPinned)
        if (name == p.name) return p.sha256;
    return {};
}

// a downloaded file as it must be (Expect): nothing, Digest when it is not, Folder with the system's error when it
// cannot be read (an antivirus that holds it)
Failed CheckFile(const fs::path& file, const Expect& e) {
    std::error_code ec;
    uint64_t size = fs::file_size(file, ec);
    if (ec) return {Failure::Folder, uint64_t(ec.value())};  // not read: not "not the expected file"
    if (e.size && size != e.size) return {Failure::Digest, uint32_t(TRUST_E_BAD_DIGEST)};
    if (e.sha256.empty()) return {};
    std::string got = Sha256File(file);
    if (got.empty()) {
        HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        DWORD err = h == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_READ_FAULT;
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        return {Failure::Folder, err};
    }
    return got == e.sha256 ? Failed{} : Failed{Failure::Digest, uint32_t(TRUST_E_BAD_DIGEST)};
}

// CV_TEST_DISK_FULL=<bytes>, for tests (tools/cvtest/download_test.py): a download's write past that many bytes fails as
// on a full disk (Windows' tests cannot fill a disk without an administrator's rights; Linux's fill a small tmpfs)
uint64_t TestDiskFull() {
    const char* v = std::getenv("CV_TEST_DISK_FULL");
    return v && *v ? std::strtoull(v, nullptr, 10) : UINT64_MAX;
}

Failed WriteFailed(DWORD e) {
    return {e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL ? Failure::DiskFull : Failure::Folder, e};
}

// a header of the answer a request handle has, as text; empty when not there
std::wstring HeaderOf(HINTERNET h, DWORD which) {
    std::wstring v(1024, L'\0');
    DWORD len = DWORD(v.size() * sizeof(wchar_t));
    if (!HttpQueryInfoW(h, which, v.data(), &len, nullptr)) {
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) return {};
        v.assign(len / sizeof(wchar_t) + 1, L'\0');
        if (!HttpQueryInfoW(h, which, v.data(), &len, nullptr)) return {};
    }
    v.resize(len / sizeof(wchar_t));
    return v;
}

// url into to by WinINet, as the release lookup asks GitHub (HttpRequest): the system's proxy settings, nothing kept
// in the internet cache (urlmon's URLDownloadToFile, used through 1.15.0, downloaded through it, could not continue a
// cut download and said little more than E_FAIL). Written straight into <to>.part, checked against expect there, and
// only then given to's name (over the file there before, by one rename), so a file of that name is whole and checked
// or not there; its progress from from to from + span. A cut connection, a timeout, a trickle or a server busy for a
// moment is tried again after a short wait, continued from where it stopped by a Range request (GitHub's hosts take
// them; from the start where the server does not), with If-Range and the first answer's size checked so that what
// comes is the rest of the same file: one that changed meanwhile, or another range than asked, is downloaded again
// from the start, never spliced. Redirects are followed here, one by one, each attempt again from url (GitHub sends a
// release's file on to its asset host by a signed address that expires), so that the Range reaches the host that
// sends the file; never from https to http
Failed Download(const std::wstring& url, const fs::path& to, std::atomic<float>& progress, float from, float span,
                Cancel& cancel, const Expect& expect = {}) {
    if (url.empty()) return {Failure::Refused, ERROR_INTERNET_INVALID_URL};  // DownloadFrom's refusal: nothing asked
    // an https address stays https on every hop (a redirect to http is refused before it is asked)
    const bool secure = Secure(Utf8(url));
    fs::path part = to;
    part += L".part";
    std::error_code ec;
    fs::remove(part, ec);
    HINTERNET net = InternetOpenW(L"CastlevaniaLauncher", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    if (!net) return {Failure::Connect, GetLastError()};
    DWORD ms = kConnectSeconds * 1000;
    InternetSetOptionW(net, INTERNET_OPTION_CONNECT_TIMEOUT, &ms, sizeof(ms));
    ms = 30000;
    InternetSetOptionW(net, INTERNET_OPTION_RECEIVE_TIMEOUT, &ms, sizeof(ms));
    {
        std::lock_guard<std::mutex> l(cancel.m);
        if (cancel.stop) {
            InternetCloseHandle(net);
            return {Failure::Stopped};
        }
        cancel.net = net;
    }
    // a handle closed by the worker, unless Stop closed it already
    auto close = [&](HINTERNET& slot, HINTERNET h) {
        std::lock_guard<std::mutex> l(cancel.m);
        if (slot == h && h) InternetCloseHandle(h);
        if (slot == h) slot = nullptr;
    };
    const DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_PRAGMA_NOCACHE |
                        INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_UI | INTERNET_FLAG_NO_AUTO_REDIRECT;
    const uint64_t full = TestDiskFull();
    HANDLE file = INVALID_HANDLE_VALUE;
    uint64_t have = 0;      // the part's bytes
    Begun begun;            // the whole file's size, ETag and date, as the answer that began the part said them
    bool answered = false;  // the server answered once: a later failure to reach it is a cut, not no connection
    bool done = false;
    int failures = 0;       // in a row without going further
    uint64_t best = 0;      // the furthest the part got
    Failed fail;
    std::vector<char> buf(1 << 16);
    // the part emptied, to start again from the file's first byte
    auto restart = [&]() {
        have = 0;
        begun = {};
        if (file == INVALID_HANDLE_VALUE) return true;
        LARGE_INTEGER zero{};
        if (SetFilePointerEx(file, zero, nullptr, FILE_BEGIN) && SetEndOfFile(file)) return true;
        fail = WriteFailed(GetLastError());
        return false;
    };
    Trace("download from " + TraceHost(Utf8(url)) + " into " + Utf8(to.filename().wstring()));
    for (int attempt = 0; attempt < kMaxTries && !done; attempt++) {
        if (attempt && !cancel.Wait(RetryWait(failures))) {
            fail = {Failure::Stopped};
            break;
        }
        // a part without a size and a validator to ask If-Range with is not continued: what came on could not be
        // told to be the same file's rest
        if (have && !Continuable(begun)) {
            Trace("     no size or validator to continue by: from the start");
            if (!restart()) break;
        }
        // the request, and each redirect's, by hand: the Range (and If-Range) sent to every host on the way
        std::wstring at = url, headers;
        if (have) headers = L"Range: bytes=" + std::to_wstring(have) + L"-\r\nIf-Range: " + Wide(Validator(begun)) + L"\r\n";
        HINTERNET h = nullptr;
        DWORD status = 0, err = 0;
        bool insecure = false;
        for (int hop = 0; hop <= 10; hop++) {
            Trace("  GET " + TraceHost(Utf8(at)) + (have ? " from " + std::to_string(have) + ", If-Range" : ""));
            h = InternetOpenUrlW(net, at.c_str(), headers.empty() ? nullptr : headers.c_str(),
                                 headers.empty() ? 0 : DWORD(-1), flags, 0);
            if (!h) {
                err = GetLastError();
                Trace("  no answer: error " + std::to_string(err));
                break;
            }
            {
                std::lock_guard<std::mutex> l(cancel.m);
                if (cancel.stop) {
                    // Stop closed the session, and with it this request: not closed again here
                    h = nullptr;
                    break;
                }
                cancel.request = h;
            }
            status = 0;
            DWORD len = sizeof(status);
            HttpQueryInfoW(h, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &len, nullptr);
            bool redirect = status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
            std::wstring location = redirect ? HeaderOf(h, HTTP_QUERY_LOCATION) : std::wstring();
            if (!redirect || location.empty() || hop == 10) break;
            // the next address, Location taken against this one (it may be relative)
            std::wstring next(4096, L'\0');
            DWORD n = DWORD(next.size());
            if (!InternetCombineUrlW(at.c_str(), location.c_str(), next.data(), &n, ICU_NO_ENCODE)) {
                next.assign(n + 1, L'\0');
                if (!InternetCombineUrlW(at.c_str(), location.c_str(), next.data(), &n, ICU_NO_ENCODE)) break;
            }
            next.resize(n);
            Trace("  -> " + std::to_string(status) + " to " + TraceHost(Utf8(next)));
            close(cancel.request, h);
            h = nullptr;
            if (secure && !Secure(Utf8(next))) {
                insecure = true;  // a secure download sent on to an insecure address: not asked
                break;
            }
            at = next;
        }
        if (cancel.stop) {
            if (h) close(cancel.request, h);
            fail = {Failure::Stopped};
            break;
        }
        if (insecure) {
            Trace("  refused: from https to http");
            fail = {Failure::Refused, ERROR_INTERNET_HTTPS_TO_HTTP_ON_REDIR};
            break;
        }
        if (!h) {
            fail = {answered ? Failure::Cut : Failure::Connect, err};
            if (++failures >= (answered ? kTries : kConnectTries)) break;
            continue;
        }
        answered = true;
        HttpAnswer a;
        a.status = int(status);
        std::wstring text = HeaderOf(h, HTTP_QUERY_CONTENT_LENGTH);
        if (!text.empty()) a.length = std::wcstoull(text.c_str(), nullptr, 10);
        text = HeaderOf(h, HTTP_QUERY_CONTENT_RANGE);
        if (!text.empty()) ParseContentRange(Utf8(text), a.first, a.last, a.whole);
        a.etag = Utf8(HeaderOf(h, HTTP_QUERY_ETAG));
        a.modified = Utf8(HeaderOf(h, HTTP_QUERY_LAST_MODIFIED));
        Trace("  -> " + std::to_string(status) + TraceRange(!text.empty(), a) +
              (a.length ? ", length " + std::to_string(a.length) : "") + Validators(a));
        if (have && status == 206 && RestOf(begun, have, a)) {
            // the rest of the same file, from where the part stopped
        } else if (have && status == 416 && WholeAlready(begun, have, a)) {
            close(cancel.request, h);
            done = true;  // the part was whole already
            break;
        } else if (status == 200 || (status == 206 && WholeRange(a))) {
            // the whole file (again): from the start, the part's bytes so far dropped. A server that takes no Range,
            // or (If-Range) a file that changed since the part began
            if (have) Trace("     the whole file again: from the start");
            if (!restart()) {
                close(cancel.request, h);
                break;
            }
            begun = {status == 206 ? a.whole : a.length, a.etag, a.modified};
        } else if (status == 206 || (status == 416 && have)) {
            // another range than asked, of another file (its size or validator not the first answer's), or a range
            // not said whole: never spliced
            Trace("     not the rest of the same file: from the start");
            close(cancel.request, h);
            if (!restart()) break;
            fail = {Failure::Cut, ERROR_INTERNET_CONNECTION_ABORTED};
            if (++failures >= kTries) break;
            continue;
        } else {
            close(cancel.request, h);
            fail = {Failure::Status, status};
            // a server busy or failing for a moment is asked again; a file not there (404), not allowed, is not
            if (!PassingStatus(status) || ++failures >= kTries) break;
            continue;
        }
        if (file == INVALID_HANDLE_VALUE) {
            file = CreateFileW(part.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                               nullptr);
            if (file == INVALID_HANDLE_VALUE) {
                fail = WriteFailed(GetLastError());
                close(cancel.request, h);
                break;
            }
        }
        LARGE_INTEGER pos;
        pos.QuadPart = LONGLONG(have);
        if (!SetFilePointerEx(file, pos, nullptr, FILE_BEGIN) || !SetEndOfFile(file)) {
            fail = WriteFailed(GetLastError());
            close(cancel.request, h);
            break;
        }
        DWORD cut = 0;  // the read's error: the connection cut, stalled or trickling
        bool wrote = true, overrun = false;
        auto window = std::chrono::steady_clock::now();
        uint64_t window_bytes = 0;
        for (;;) {
            // what has come, read as it comes (a read of a whole buffer would wait for all of it): a trickle is seen
            DWORD avail = 0, n = 0;
            if (!InternetQueryDataAvailable(h, &avail, 0, 0)) {
                cut = GetLastError();
                break;
            }
            if (avail == 0) break;  // the end
            if (!InternetReadFile(h, buf.data(), (std::min)(avail, DWORD(buf.size())), &n)) {
                cut = GetLastError();
                break;
            }
            if (n == 0) break;
            if (begun.total && have + n > begun.total) {
                overrun = true;  // more than the size said: not that file
                break;
            }
            DWORD w = 0;
            if (have + n > full) {
                SetLastError(ERROR_DISK_FULL);
                wrote = false;
            } else {
                wrote = WriteFile(file, buf.data(), n, &w, nullptr) && w == n;
            }
            if (!wrote) {
                fail = WriteFailed(GetLastError());
                break;
            }
            have += n;
            window_bytes += n;
            if (begun.total) progress = from + span * float(double(std::min(have, begun.total)) / double(begun.total));
            if (cancel.stop) break;
            if (TestCutNow(have)) {
                cut = ERROR_INTERNET_CONNECTION_ABORTED;
                break;
            }
            // a minute from the last kTrickleBytes that came (as on Linux), not by fixed minutes: a trickle that
            // begins mid-minute is seen a minute after it began, not two
            auto now = std::chrono::steady_clock::now();
            if (window_bytes >= kTrickleBytes) {
                window = now;
                window_bytes = 0;
            } else if (now - window >= std::chrono::seconds(kTrickleSeconds)) {
                Trace("     a trickle: " + std::to_string(window_bytes) + " bytes in " + std::to_string(kTrickleSeconds) +
                      " s");
                cut = ERROR_INTERNET_TIMEOUT;
                break;
            }
        }
        close(cancel.request, h);
        if (!wrote) break;
        if (cancel.stop) {
            fail = {Failure::Stopped};
            break;
        }
        if (overrun) {
            Trace("     more than the size said: from the start");
            if (!restart()) break;
            fail = {Failure::Cut, ERROR_INTERNET_CONNECTION_ABORTED};
            if (++failures >= kTries) break;
            continue;
        }
        // an end before the length said (the connection closed early), or nothing at all, is a cut too. A body of no
        // length said that ends early cannot be told from a whole one here: the size and SHA-256 checked after say
        if (!cut && ((begun.total && have < begun.total) || have == 0)) cut = ERROR_INTERNET_CONNECTION_ABORTED;
        if (!cut) {
            done = true;
            break;
        }
        Trace("     cut at " + std::to_string(have) + " bytes: error " + std::to_string(cut));
        fail = {Failure::Cut, cut};
        if (have > best) {
            best = have;
            failures = 0;  // further than ever: the count starts again
        }
        if (++failures >= kTries) break;
    }
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    close(cancel.net, net);
    if (done) {
        fail = CheckFile(part, expect);  // checked before it takes the name the game, or the update, uses
        if (!fail) {
            fs::rename(part, to, ec);  // over the file there before, if any: one step
            if (ec) fail = {Failure::Folder, uint64_t(ec.value())};
        }
    }
    if (fail) fs::remove(part, ec);
    Trace(std::string("  outcome: ") + kFailureNames[int(fail.why)] + " " + std::to_string(fail.code));
    return fail;
}

// Windows' own tar (System32's, in Windows 10 since 1803) takes the named files out of a zip (all of them with none
// named). It runs in the folder it unpacks into, given the zip by a path relative to it: Windows 10's tar (bsdtar 3.3)
// takes its command line in the ANSI code page, so a folder named outside it (a user's name in another script) would
// reach it as question marks. Its outcome: NoTar when it is not there, else its exit code; what it wrote (its error
// output and its output, the last 16 KiB) in said, for the trace (through 1.15.1's first build its words were lost and
// a player read "could not be unpacked (error 1)" alone)
Failed Tar(const fs::path& zip, const fs::path& into, const std::vector<std::wstring>& names, Cancel* cancel,
           const fs::path& tar_exe, std::string& said) {
    said.clear();
    fs::path tar = tar_exe;
    if (tar.empty()) {
        wchar_t sys[MAX_PATH] = {};
        GetSystemDirectoryW(sys, MAX_PATH);
        tar = fs::path(sys) / L"tar.exe";
    }
    std::error_code ec;
    if (!fs::is_regular_file(tar, ec)) return {Failure::NoTar, ERROR_FILE_NOT_FOUND};
    fs::path rel = fs::relative(zip, into, ec);
    if (ec || rel.empty()) rel = zip;
    std::wstring cmd = L"\"" + tar.wstring() + L"\" -xf \"" + rel.wstring() + L"\"";
    for (const std::wstring& n : names) cmd += L" \"" + n + L"\"";
    // its output and error output into a pipe of ours, its input from NUL: those two handles alone are inherited
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE pipe_in = nullptr, pipe_out = nullptr;
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    if (!CreatePipe(&pipe_in, &pipe_out, &sa, 0)) pipe_in = pipe_out = nullptr;
    else SetHandleInformation(pipe_in, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    std::vector<char> attributes;
    HANDLE inherit[2] = {pipe_out, nul};
    bool redirect = pipe_in && nul != INVALID_HANDLE_VALUE;
    if (redirect) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        attributes.resize(size);
        auto list = LPPROC_THREAD_ATTRIBUTE_LIST(attributes.data());
        redirect = InitializeProcThreadAttributeList(list, 1, 0, &size);
        if (redirect) {
            si.lpAttributeList = list;
            redirect = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof(inherit),
                                                 nullptr, nullptr);
        }
        if (redirect) {
            si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            si.StartupInfo.hStdInput = nul;
            si.StartupInfo.hStdOutput = si.StartupInfo.hStdError = pipe_out;
        }
    }
    PROCESS_INFORMATION pi{};
    BOOL started = CreateProcessW(tar.c_str(), cmd.data(), nullptr, nullptr, redirect,
                                  CREATE_NO_WINDOW | (redirect ? EXTENDED_STARTUPINFO_PRESENT : 0), nullptr,
                                  into.c_str(), &si.StartupInfo, &pi);
    DWORD e = started ? 0 : GetLastError();
    if (si.lpAttributeList) DeleteProcThreadAttributeList(si.lpAttributeList);
    if (pipe_out) CloseHandle(pipe_out);  // ours: the pipe ends with tar
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    // what tar wrote so far: only what is in the pipe already, never a read that waits. Once tar has ended all it
    // wrote is there, and a read to the pipe's end would wait on any other program that got hold of the pipe's
    // writing end (one started by another of the launcher's threads at that moment) for as long as it runs
    auto drain = [&] {
        if (!pipe_in) return;
        char buf[4096];
        for (;;) {
            DWORD ready = 0, got = 0;
            if (!PeekNamedPipe(pipe_in, nullptr, 0, nullptr, &ready, nullptr) || !ready) return;
            if (!ReadFile(pipe_in, buf, std::min<DWORD>(ready, sizeof(buf)), &got, nullptr) || !got) return;
            said.append(buf, got);
            if (said.size() > (16u << 10)) said.erase(0, said.size() - (16u << 10));
        }
    };
    if (!started) {
        if (pipe_in) CloseHandle(pipe_in);
        return {e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? Failure::NoTar : Failure::Unpack, e};
    }
    while (WaitForSingleObject(pi.hProcess, 100) == WAIT_TIMEOUT) {
        drain();
        if (cancel && cancel->stop) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 5000);
            break;
        }
    }
    drain();
    if (pipe_in) CloseHandle(pipe_in);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (cancel && cancel->stop) return {Failure::Stopped};
    return code == 0 ? Failed{} : Failed{Failure::Unpack, code};
}

// bytes in the ANSI code page (what tar writes) as text
std::wstring FromAnsi(const std::string& raw) {
    if (raw.empty()) return {};
    int n = MultiByteToWideChar(CP_ACP, 0, raw.data(), int(raw.size()), nullptr, 0);
    std::wstring w(size_t(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_ACP, 0, raw.data(), int(raw.size()), w.data(), n);
    return w;
}

// Words for the trace that may hold a path (what tar said, a member's name), as it keeps them: read in the ANSI code
// page (raw) or as given, a control character a space, and nothing that could name the player: the folder unpacked
// into, the launcher's own, the user's profile and temporary folders (each as written, with either slash, in its short
// 8.3 form and as the ANSI code page spells it, so also the question marks tar got for letters outside it) become
// <folder>, <game>, <profile>, <temp>, and then the user's name itself <user>. Its last lines, 8 at most, 240
// characters each
std::vector<std::string> TraceWords(std::wstring w, const fs::path& into) {
    auto lower = [](std::wstring s) {
        if (!s.empty()) CharLowerBuffW(s.data(), DWORD(s.size()));
        return s;
    };
    auto replace = [&](std::wstring what, const wchar_t* with) {
        while (what.size() > 3 && (what.back() == L'\\' || what.back() == L'/')) what.pop_back();
        if (what.size() < 3) return;
        std::wstring low = lower(w), find = lower(what), out;
        size_t at = 0;
        for (size_t f; (f = low.find(find, at)) != std::wstring::npos; at = f + find.size())
            out += w.substr(at, f - at) + with;
        w = out + w.substr(at);
    };
    auto forms = [&](const std::wstring& p, const wchar_t* with) {
        if (p.empty()) return;
        std::vector<std::wstring> all{p};
        std::vector<wchar_t> shortened(32768);
        if (DWORD n = GetShortPathNameW(p.c_str(), shortened.data(), 32768); n && n < 32768)
            all.push_back(std::wstring(shortened.data(), n));
        for (size_t i = 0, n = all.size(); i < n; i++) {
            std::string ansi(all[i].size() * 2 + 1, '\0');
            int m = WideCharToMultiByte(CP_ACP, 0, all[i].c_str(), int(all[i].size()), ansi.data(), int(ansi.size()),
                                        nullptr, nullptr);
            std::wstring back = FromAnsi(ansi.substr(0, size_t(std::max(m, 0))));
            if (back != all[i]) all.push_back(back);
        }
        // and without the drive (tar takes it off a member's name)
        for (size_t i = 0, n = all.size(); i < n; i++)
            if (all[i].size() > 3 && all[i][1] == L':' && all[i][2] == L'\\') all.push_back(all[i].substr(3));
        for (size_t i = 0, n = all.size(); i < n; i++) {
            std::wstring slashed = all[i];
            std::replace(slashed.begin(), slashed.end(), L'\\', L'/');
            all.push_back(slashed);
        }
        std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.size() > b.size(); });
        for (const std::wstring& f : all) replace(f, with);
    };
    auto env = [](const wchar_t* name) {
        std::vector<wchar_t> v(32768);
        DWORD n = GetEnvironmentVariableW(name, v.data(), 32768);
        return n && n < 32768 ? std::wstring(v.data(), n) : std::wstring();
    };
    std::error_code ec;
    forms(fs::absolute(into, ec).wstring(), L"<folder>");
    forms(ExeDir().wstring(), L"<game>");
    for (const wchar_t* t : {L"TEMP", L"TMP"}) forms(env(t), L"<temp>");
    forms(env(L"USERPROFILE"), L"<profile>");
    wchar_t user[257];
    DWORD size = 257;
    if (GetUserNameW(user, &size) && size > 1) forms(std::wstring(user, size - 1), L"<user>");
    forms(env(L"USERNAME"), L"<user>");
    std::vector<std::string> lines;
    std::wstring line;
    auto keep = [&] {
        while (!line.empty() && line.back() == L' ') line.pop_back();
        if (!line.empty()) lines.push_back(Utf8(line.substr(0, 240)));
        line.clear();
    };
    for (wchar_t c : w) {
        if (c == L'\n') keep();
        else if (c != L'\r') line += c < 32 || c == 127 ? L' ' : c;
    }
    keep();
    if (lines.size() > 8) lines.erase(lines.begin(), lines.end() - 8);
    return lines;
}

// a path as Windows takes it past MAX_PATH and without reading the name its own way (no "." or ".." taken out, no
// trailing dot or space dropped): \\?\ before the absolute path, \\?\UNC\ for a share
std::wstring LongPath(const fs::path& p) {
    std::wstring s = p.wstring();
    std::replace(s.begin(), s.end(), L'/', L'\\');
    if (s.rfind(L"\\\\?\\", 0) == 0) return s;
    std::error_code ec;
    fs::path a = fs::absolute(p, ec);
    s = (ec ? p : a).lexically_normal().wstring();
    std::replace(s.begin(), s.end(), L'/', L'\\');
    if (s.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + s.substr(2);
    return L"\\\\?\\" + s;
}

// the staging folder emptied of what a failed tar left (nothing half-written by it is placed), the zip kept when it
// lies there (the vendors' zip is unpacked beside itself); false when something of it could not be removed
bool EmptyFolder(const fs::path& dir, const fs::path& keep, std::error_code& ec) {
    ec.clear();
    fs::path at(LongPath(dir)), zip(LongPath(keep));
    std::vector<fs::path> gone;
    for (fs::directory_iterator it(at, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code same;
        if (!fs::equivalent(it->path(), zip, same)) gone.push_back(it->path());
    }
    for (const fs::path& p : gone)
        if (!ec) fs::remove_all(p, ec);  // a link tar made is removed, never followed
    return !ec;
}

// The second way to unpack (Windows, issue 38: a player's tar.exe failed, for a reason not known here): the launcher
// reads the zip itself with miniz. Used only when tar is missing or failed, never when the player stopped it. The same
// members as tar takes (all, or the named ones and what a named folder holds), each named one there or nothing is
// done. Every chosen member's path is checked before anything is written: none absolute, with a drive or a stream, a
// part of dots alone (".." or what Windows reads as it), or a link (the zip's Unix mode); the folders on its way are
// folders, not links, so nothing is written outside into. Stored and deflated members, zip64 as miniz reads it, the
// names in UTF-8 (the zip's flag) or code page 437, any length (\\?\). Each member's CRC-32 and size checked. A stop
// by the player is seen between two blocks of at most 64 KiB. On any failure or a stop what it wrote is removed
struct ZipSource {
    HANDLE file = INVALID_HANDLE_VALUE;
    DWORD error = 0;  // the last read's that failed
};
size_t ZipRead(void* opaque, mz_uint64 at, void* buf, size_t n) {
    auto& src = *static_cast<ZipSource*>(opaque);
    size_t done = 0;
    while (done < n) {
        OVERLAPPED o{};
        uint64_t from = at + done;
        o.Offset = DWORD(from);
        o.OffsetHigh = DWORD(from >> 32);
        DWORD got = 0;
        DWORD want = DWORD(std::min<size_t>(n - done, 1u << 24));
        if (!ReadFile(src.file, static_cast<char*>(buf) + done, want, &got, &o)) {
            if (GetLastError() != ERROR_HANDLE_EOF) src.error = GetLastError();
            break;
        }
        if (!got) break;
        done += got;
    }
    return done;
}
struct ZipTarget {
    HANDLE file;
    Cancel* cancel;
    uint32_t crc = MZ_CRC32_INIT;
    uint64_t written = 0;
    DWORD error = 0;
    bool stopped = false;
};
size_t ZipWrite(void* opaque, mz_uint64, const void* buf, size_t n) {
    auto& t = *static_cast<ZipTarget*>(opaque);
    if (t.cancel && t.cancel->stop) {
        t.stopped = true;
        return 0;
    }
    for (size_t at = 0; at < n;) {
        DWORD put = 0;
        if (!WriteFile(t.file, static_cast<const char*>(buf) + at, DWORD(std::min<size_t>(n - at, 1u << 24)), &put,
                       nullptr) ||
            !put) {
            t.error = GetLastError() ? GetLastError() : ERROR_WRITE_FAULT;
            return 0;
        }
        at += put;
    }
    t.crc = uint32_t(mz_crc32(t.crc, static_cast<const unsigned char*>(buf), n));
    t.written += n;
    return n;
}
// miniz's error as the player's number: a read that failed its own error, a method or feature not read
// ERROR_NOT_SUPPORTED, no memory ERROR_NOT_ENOUGH_MEMORY, anything else (not a zip, cut, damaged) ERROR_FILE_CORRUPT
uint64_t ZipError(mz_zip_error e, DWORD read_error) {
    switch (e) {
        case MZ_ZIP_FILE_READ_FAILED:
        case MZ_ZIP_FILE_SEEK_FAILED:
        case MZ_ZIP_FILE_STAT_FAILED: return read_error ? read_error : ERROR_FILE_CORRUPT;
        case MZ_ZIP_UNSUPPORTED_METHOD:
        case MZ_ZIP_UNSUPPORTED_ENCRYPTION:
        case MZ_ZIP_UNSUPPORTED_FEATURE:
        case MZ_ZIP_UNSUPPORTED_MULTIDISK:
        case MZ_ZIP_UNSUPPORTED_CDIR_SIZE: return ERROR_NOT_SUPPORTED;
        case MZ_ZIP_ALLOC_FAILED: return ERROR_NOT_ENOUGH_MEMORY;
        default: return ERROR_FILE_CORRUPT;
    }
}
// a member's name: UTF-8 when the zip's flag (bit 11) says so, else ASCII as it is and anything else in code page
// 437, the zip format's own; false for UTF-8 that is not
bool MemberName(const std::string& raw, uint16_t flags, std::wstring& out) {
    out.clear();
    if (raw.empty()) return true;
    bool ascii = std::all_of(raw.begin(), raw.end(), [](char c) { return uint8_t(c) < 128; });
    UINT page = (flags & 0x800) ? CP_UTF8 : ascii ? CP_ACP : 437;
    DWORD strict = page == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0;
    int n = MultiByteToWideChar(page, strict, raw.data(), int(raw.size()), nullptr, 0);
    if (n <= 0) return false;
    out.resize(size_t(n));
    MultiByteToWideChar(page, strict, raw.data(), int(raw.size()), out.data(), n);
    return true;
}
// a member's parts between / or \, "." and empty ones dropped (folder: it ends with one); false for a name that would
// leave the folder or that Windows would read otherwise: absolute, a drive or a stream (any :), a part of dots and
// spaces alone but ".", a character no file name may hold
bool MemberParts(const std::wstring& name, std::vector<std::wstring>& parts, bool& folder) {
    parts.clear();
    folder = !name.empty() && (name.back() == L'/' || name.back() == L'\\');
    if (!name.empty() && (name[0] == L'/' || name[0] == L'\\')) return false;
    std::wstring part;
    bool safe = true;
    auto end = [&] {
        if (part.empty() || part == L".") {
        } else if (part.find_first_not_of(L". ") == std::wstring::npos) {
            safe = false;
        } else {
            parts.push_back(part);
        }
        part.clear();
    };
    for (wchar_t c : name) {
        if (c == L'/' || c == L'\\') end();
        else if (c < 32 || std::wcschr(L":<>\"|?*", c)) safe = false;
        else part += c;
    }
    end();
    return safe;
}

Failed Unzip(const fs::path& zip, const fs::path& into, const std::vector<std::wstring>& names, Cancel* cancel) {
    auto say = [&](const std::string& line) {
        for (const std::string& l : TraceWords(Wide(line), into)) Trace("  launcher: " + l, true);
    };
    ZipSource src;
    src.file = CreateFileW(LongPath(zip).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (src.file == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        say("the zip not opened: error " + std::to_string(e));
        return {Failure::Unzip, e};
    }
    LARGE_INTEGER size{};
    GetFileSizeEx(src.file, &size);
    mz_zip_archive za{};
    za.m_pRead = ZipRead;
    za.m_pIO_opaque = &src;
    std::vector<std::wstring> made_folders, made_files;
    bool open = false;
    // the end of it: the zip closed, and on a failure or a stop what it wrote removed (folders while empty)
    auto finish = [&](Failed f, const std::string& why) {
        if (open) mz_zip_reader_end(&za);
        CloseHandle(src.file);
        if (f) {
            for (auto it = made_files.rbegin(); it != made_files.rend(); ++it) DeleteFileW(it->c_str());
            for (auto it = made_folders.rbegin(); it != made_folders.rend(); ++it) RemoveDirectoryW(it->c_str());
        }
        say(why);
        return f;
    };
    auto fail = [&](uint64_t code, const std::string& why) { return finish({Failure::Unzip, code}, why); };
    if (!(open = mz_zip_reader_init(&za, mz_uint64(size.QuadPart), 0))) {
        mz_zip_error e = mz_zip_get_last_error(&za);
        return fail(ZipError(e, src.error), std::string("not a zip it can read: ") + mz_zip_get_error_string(e));
    }
    struct Member {
        mz_uint index;
        std::vector<std::wstring> parts;
        bool folder;
    };
    std::vector<Member> take;
    std::vector<std::wstring> wanted;
    for (std::wstring n : names) {
        std::replace(n.begin(), n.end(), L'\\', L'/');
        while (!n.empty() && n.back() == L'/') n.pop_back();
        wanted.push_back(n);
    }
    std::vector<bool> found(wanted.size());
    mz_uint count = mz_zip_reader_get_num_files(&za);
    for (mz_uint i = 0; i < count; i++) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&za, i, &st)) {
            mz_zip_error e = mz_zip_get_last_error(&za);
            return fail(ZipError(e, src.error), "member " + std::to_string(i) + ": " + mz_zip_get_error_string(e));
        }
        std::string raw(mz_zip_reader_get_filename(&za, i, nullptr, 0), '\0');
        if (!raw.empty()) raw.resize(mz_zip_reader_get_filename(&za, i, raw.data(), mz_uint(raw.size())) - 1);
        std::wstring name;
        if (!MemberName(raw, st.m_bit_flag, name))
            return fail(ERROR_INVALID_NAME, "member " + std::to_string(i) + ": its name is not UTF-8");
        Member m{i, {}, false};
        bool safe = MemberParts(name, m.parts, m.folder);
        std::wstring key, plain = name;
        std::replace(plain.begin(), plain.end(), L'\\', L'/');
        for (const std::wstring& p : m.parts) key += (key.empty() ? L"" : L"/") + p;
        bool chosen = wanted.empty();
        for (size_t k = 0; k < wanted.size(); k++) {
            for (const std::wstring& s : {key, plain}) {
                if (s == wanted[k] || (s.size() > wanted[k].size() && s.compare(0, wanted[k].size(), wanted[k]) == 0 &&
                                       s[wanted[k].size()] == L'/'))
                    chosen = true, found[k] = true;
            }
        }
        if (!chosen) continue;
        std::string which = "member " + std::to_string(i) + " (" + Utf8(name) + ")";
        if (!safe) return fail(ERROR_BAD_PATHNAME, which + " would leave the folder: nothing unpacked");
        if ((st.m_version_made_by >> 8) == 3 && ((st.m_external_attr >> 16) & 0xF000) == 0xA000)
            return fail(ERROR_BAD_PATHNAME, which + " is a link: nothing unpacked");
        m.folder = m.folder || st.m_is_directory;
        if (!m.folder && !st.m_is_supported)
            return fail(ERROR_NOT_SUPPORTED, which + ": its method " + std::to_string(st.m_method) + " or encryption");
        if (m.parts.empty()) {
            if (m.folder) continue;  // "./": the folder itself
            return fail(ERROR_BAD_PATHNAME, which + " has no name");
        }
        take.push_back(std::move(m));
    }
    for (size_t k = 0; k < wanted.size(); k++)
        if (!found[k]) return fail(ERROR_FILE_NOT_FOUND, Utf8(names[k]) + " not in the zip");
    std::wstring base = LongPath(into);
    if (base.back() != L'\\') base += L'\\';
    // a folder on a member's way: made, or one there already that is a folder and not a link
    auto folder = [&](const std::wstring& p) -> DWORD {
        if (CreateDirectoryW(p.c_str(), nullptr)) {
            made_folders.push_back(p);
            return 0;
        }
        DWORD e = GetLastError();
        if (e != ERROR_ALREADY_EXISTS) return e;
        DWORD a = GetFileAttributesW(p.c_str());
        if (a == INVALID_FILE_ATTRIBUTES) return GetLastError();
        if (a & FILE_ATTRIBUTE_REPARSE_POINT) return ERROR_BAD_PATHNAME;
        return a & FILE_ATTRIBUTE_DIRECTORY ? 0 : ERROR_DIRECTORY;
    };
    size_t files = 0;
    for (const Member& m : take) {
        if (cancel && cancel->stop) return finish({Failure::Stopped}, "stopped");
        std::string which = "member " + std::to_string(m.index);
        std::wstring path = base;
        for (size_t p = 0; p + (m.folder ? 0 : 1) < m.parts.size(); p++) {
            path += m.parts[p];
            if (DWORD e = folder(path)) return fail(e, which + ": its folder, error " + std::to_string(e));
            path += L'\\';
        }
        if (m.folder) continue;
        path += m.parts.back();
        DWORD a = GetFileAttributesW(path.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)))
            return fail(ERROR_BAD_PATHNAME, which + ": a folder or a link at its name");
        HANDLE out =
            CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (out == INVALID_HANDLE_VALUE) {
            DWORD e = GetLastError();
            return fail(e, which + ": not made, error " + std::to_string(e));
        }
        if (std::find(made_files.begin(), made_files.end(), path) == made_files.end()) made_files.push_back(path);
        mz_zip_archive_file_stat st;
        mz_zip_reader_file_stat(&za, m.index, &st);
        ZipTarget t{out, cancel};
        bool ok = mz_zip_reader_extract_to_callback(&za, m.index, ZipWrite, &t, 0);
        mz_zip_error e = mz_zip_get_last_error(&za);
        if (!CloseHandle(out) && ok && !t.error) t.error = GetLastError();
        if (t.stopped) return finish({Failure::Stopped}, "stopped");
        if (t.error) return fail(t.error, which + ": not written, error " + std::to_string(t.error));
        if (!ok && (t.written != st.m_uncomp_size || t.crc == st.m_crc32))
            return fail(ZipError(e, src.error), which + ": " + mz_zip_get_error_string(e));
        if (t.written != st.m_uncomp_size || t.crc != st.m_crc32)
            return fail(ERROR_CRC, which + ": its CRC-32 or size not the zip's");
        files++;
    }
    return finish({}, "unpacked: " + std::to_string(files) + " files");
}

// A download unpacked into its folder: by Windows' tar, and when tar is missing or fails (never when the player
// stopped it), by the launcher itself (Unzip) in the same folder emptied first. When tar failed, what it said and both
// ways' outcomes go into update/download-trace.txt, written without CV_DOWNLOAD_TRACE too, so a player can attach it.
// Its outcome: none when either way unpacked it, Stopped, else Unzip with the second way's error
Failed Extract(const fs::path& zip, const fs::path& into, const std::vector<std::wstring>& names, Cancel* cancel,
               const fs::path& tar_exe = {}) {
    std::string said;
    Failed f = Tar(zip, into, names, cancel, tar_exe, said);
    if (!f || f.why == Failure::Stopped) return f;
    Trace("unpack " + Utf8(zip.filename().wstring()) + " by Windows' tar: " + kFailureNames[int(f.why)] + " " +
              std::to_string(f.code),
          true);
    for (const std::string& line : TraceWords(FromAnsi(said), into)) Trace("  tar: " + line, true);
    Trace("unpack by the launcher's own reader (miniz 3.0.2)", true);
    std::error_code ec;
    if (!EmptyFolder(into, zip, ec)) {
        f = {Failure::Unzip, uint64_t(ec.value())};
        Trace("  launcher: the folder not emptied of what tar left: error " + std::to_string(ec.value()), true);
    } else {
        f = Unzip(zip, into, names, cancel);
    }
    Trace(std::string("  outcome: ") + kFailureNames[int(f.why)] + " " + std::to_string(f.code), true);
    return f;
}

struct FrameGenDownload {
    std::atomic<bool> running{false};
    std::atomic<float> progress{0};
    std::atomic<uint32_t> kind{0};
    std::string result;
    Failed failed;  // the last download's, for the tests' --download-framegen
    std::thread worker;
    Cancel cancel;

    void Start(uint32_t k, fs::path game) {
        if (running) return;
        if (worker.joinable()) worker.join();
        progress = 0;
        kind = k;
        result.clear();
        // one launcher at a time on this install (InstallLock): another window busy with it is said, nothing done
        if (!InstallLock::Take()) {
            failed = {Failure::Busy};
            result = Say(failed);
            return;
        }
        running = true;
        worker = std::thread([this, k, game] {
            std::error_code ec;
            Failed f;
            fs::create_directories(game / L"licences", ec);
            auto url = [](const std::wstring& u) { return Wide(DownloadFrom(Utf8(u))); };
            if (k == 1) {
                f = Download(url(std::wstring(kFsrRaw) + L"docs/license.md"), game / L"licences" / L"AMD-FidelityFX-licence.md",
                             progress, 0, 0.02f, cancel);
                constexpr int n = int(std::size(kFsrFiles));
                // each DLL checked against its pin while it is still a .part, then put over the one there (if any) by
                // a rename: the game never finds an unchecked DLL, and a good one is not lost to a bad download
                for (int i = 0; !f && i < n; i++)
                    f = Download(url(std::wstring(kFsrRaw) + L"signedbin/" + kFsrFiles[i]), game / kFsrFiles[i], progress,
                                 0.02f + 0.98f * float(i) / n, 0.98f / n, cancel, {PinFor(kFsrFiles[i])});
            } else {
                fs::path tmp = game / L"streamline-download";
                fs::create_directories(tmp, ec);
                fs::path zip = tmp / L"streamline.zip";
                f = Download(url(kDlssZip), zip, progress, 0, 0.95f, cancel, {PinFor(L"streamline.zip")});
                std::vector<std::wstring> names{L"license.txt", L"bin/x64/nvngx_dlss.license.txt", L"bin/x64/reflex.license.txt"};
                for (const wchar_t* d : kDlssFiles) names.push_back(std::wstring(L"bin/x64/") + d);
                if (!f) f = Extract(zip, tmp, names, &cancel);
                if (!f) {
                    // each (out of the pinned zip) copied beside its place as <name>.new, then put over the one there
                    // by a rename: a copy cut short is never under the name the game loads. The first that fails says
                    // why (a file in use, held by an antivirus)
                    auto copy = [&](const fs::path& a, const fs::path& b) {
                        fs::path fresh = b;
                        fresh += L".new";
                        std::error_code e;
                        fs::copy_file(a, fresh, fs::copy_options::overwrite_existing, e);
                        if (!e) fs::rename(fresh, b, e);
                        if (e) {
                            std::error_code ignore;
                            fs::remove(fresh, ignore);
                            if (!f) f = {Failure::Copy, uint64_t(e.value())};
                        }
                    };
                    fs::create_directories(game / L"streamline", ec);
                    for (const wchar_t* d : kDlssFiles) copy(tmp / L"bin" / L"x64" / d, game / L"streamline" / d);
                    copy(tmp / L"license.txt", game / L"licences" / L"NVIDIA-Streamline-licence.txt");
                    copy(tmp / L"bin" / L"x64" / L"nvngx_dlss.license.txt", game / L"licences" / L"NVIDIA-DLSS-licence.txt");
                    copy(tmp / L"bin" / L"x64" / L"reflex.license.txt", game / L"licences" / L"NVIDIA-Reflex-licence.txt");
                }
                fs::remove_all(tmp, ec);
            }
            progress = 1;
            failed = f;
            result = !f ? T("Downloaded. The game uses them from its next start.") : Say(f);
            InstallLock::Give();
            running = false;
        });
    }
    ~FrameGenDownload() {
        cancel.Stop();
        if (worker.joinable()) worker.join();
    }
};

// an HTTP request by WinINet: its status and Location, a redirect followed only when follow (WinINet's own, which
// never follows https to http), the body into to (when given) for a 200 that came whole (a read that failed midway:
// status 0, nothing parsed). Its handles registered with cancel: the launcher's close ends it at once (through
// 1.15.1's first build a lookup could hold the closing window for minutes)
HttpAnswer HttpRequest(const std::string& url, const fs::path* to, bool follow, Cancel* cancel) {
    HttpAnswer a;
    HINTERNET net = InternetOpenW(L"CastlevaniaLauncher", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    if (!net) return a;
    DWORD ms = 30000;
    InternetSetOptionW(net, INTERNET_OPTION_CONNECT_TIMEOUT, &ms, sizeof(ms));
    InternetSetOptionW(net, INTERNET_OPTION_RECEIVE_TIMEOUT, &ms, sizeof(ms));
    if (cancel) {
        std::lock_guard<std::mutex> l(cancel->m);
        if (cancel->stop) {
            InternetCloseHandle(net);
            a.failed = {Failure::Stopped};
            return a;
        }
        cancel->net = net;
    }
    // a handle closed here, unless Stop closed it already
    auto close = [&](HINTERNET h, bool session) {
        if (!cancel) {
            InternetCloseHandle(h);
            return;
        }
        std::lock_guard<std::mutex> l(cancel->m);
        HINTERNET& slot = session ? cancel->net : cancel->request;
        if (slot == h && h) InternetCloseHandle(h);
        if (slot == h) slot = nullptr;
    };
    DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_PRAGMA_NOCACHE |
                  INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_UI | (follow ? 0 : INTERNET_FLAG_NO_AUTO_REDIRECT);
    if (HINTERNET h = InternetOpenUrlW(net, Wide(url).c_str(), nullptr, 0, flags, 0)) {
        bool stopped = false;
        if (cancel) {
            std::lock_guard<std::mutex> l(cancel->m);
            if (cancel->stop) stopped = true;  // Stop closed the session and with it this request
            else cancel->request = h;
        }
        if (!stopped) {
            DWORD code = 0, len = sizeof(code);
            if (HttpQueryInfoW(h, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &code, &len, nullptr)) a.status = int(code);
            std::wstring loc(2048, L'\0');
            len = DWORD(loc.size() * sizeof(wchar_t));
            if (HttpQueryInfoW(h, HTTP_QUERY_LOCATION, loc.data(), &len, nullptr)) {
                loc.resize(len / sizeof(wchar_t));
                a.location = Utf8(loc);
            }
            if (to && a.status == 200) {
                std::ofstream f(*to, std::ios::binary);
                std::vector<char> buf(1 << 16);
                DWORD n = 0;
                bool read = true;
                while ((read = InternetReadFile(h, buf.data(), DWORD(buf.size()), &n)) && n) f.write(buf.data(), std::streamsize(n));
                f.close();
                if (!read || !f) a.status = 0;  // not whole: nothing of it read
            }
            close(h, false);
        }
    }
    close(net, true);
    if (cancel && cancel->stop) a = HttpAnswer{}, a.failed = {Failure::Stopped};
    return a;
}

// The port's own update (kUpdateRepo): Check looks up the newest release in the background and Apply brings it in,
// each a thread of its own; the Home page draws the state. Apply: the package downloaded into update\ (a .part until
// whole, then checked against the size and SHA-256 GitHub gives), unpacked there by Windows' tar, the exes and the
// launcher here moved aside into update\previous (a running exe may be renamed, not written: so the launcher updates
// itself), then the package's files copied over this folder but for the player's (UpdateKeeps) and the compiler's
// work folder (not in the package: the recompiled objects stay, and the game's next start builds again only what the
// new executable changes). Then the new launcher is started and this one closes
struct Updater {
    using State = UpdateState;
    std::atomic<State> state{State::Idle};
    std::atomic<float> progress{0};
    PortRelease latest;  // the newest release, from Check (read by the frame once state says so)
    std::string own;    // the release here
    std::string error;  // Failed's reason, a number
    Failed failed;      // and its step, when the download or the unpacking failed (the card then says which)
    bool game_open = false;  // Failed as the game was running
    std::thread worker;
    Cancel cancel;

    bool Busy() const {
        State s = state;
        return s == State::Checking || s == State::Downloading || s == State::Installing;
    }

    void Check(bool enabled) {
        if (Busy()) return;
        if (worker.joinable()) worker.join();
        own = OwnRelease();
        if (!enabled) {
            state = State::Off;
            return;
        }
        if (own.empty()) {
            state = State::Developer;
            return;
        }
        state = State::Checking;
        worker = std::thread([this] {
            PortRelease r;
            Failed why;
            State result = LookUpLatest(own, r, &cancel, why);
            if (result == State::Available || result == State::UpToDate) latest = r;
            if (result == State::NoLookup) failed = why;
            state = result;
        });
    }

    // the game is not running: its exe may be written (one that runs is held open, and opening it to write is a
    // sharing violation). 0: closed; ERROR_SHARING_VIOLATION (or a lock's): running; another error: the exe could not
    // be looked at so (a read-only one, access denied), which is not the game running and says its own error
    static DWORD GameProbe() {
        for (const wchar_t* exe : {L"Castlevania.exe", L"CastlevaniaEU.exe"}) {
            fs::path p = ExeDir() / exe;
            std::error_code ec;
            if (!fs::exists(p, ec)) continue;
            HANDLE h = CreateFileW(p.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h == INVALID_HANDLE_VALUE) return GetLastError() ? GetLastError() : ERROR_ACCESS_DENIED;
            CloseHandle(h);
        }
        return 0;
    }
    static bool Running(DWORD probe) { return probe == ERROR_SHARING_VIOLATION || probe == ERROR_LOCK_VIOLATION; }

    // the release offered is still one to install here: version.txt read again (another window may have updated this
    // install since the offer was looked up). False: up to date already, nothing to do (through 1.15.1's first build a
    // window left open across another's update installed its offer again, the backup of the release before lost, and
    // an older offer could put an older release in place)
    bool StillOffered() {
        std::string now = OwnRelease();
        if (now.empty() || (latest.tag != now && !LaterRelease(now, latest.tag))) return true;
        own = now;
        return false;
    }

    void Apply() {
        if (Busy() || (state != State::Available && state != State::Failed)) return;
        if (worker.joinable()) worker.join();
        progress = 0;
        error.clear();
        game_open = false;
        // one launcher at a time on this install (InstallLock), held until the files are placed: another window busy
        // with it is said, nothing done
        if (!InstallLock::Take()) {
            failed = {Failure::Busy};
            state = State::Failed;
            return;
        }
        if (!StillOffered()) {
            InstallLock::Give();
            failed = {};
            state = State::UpToDate;
            return;
        }
        state = State::Downloading;
        PortRelease r = latest;
        worker = std::thread([this, r] {
            std::error_code ec;
            fs::path game = ExeDir(), dir = game / L"update", unpacked = dir / L"unpacked";
            fs::create_directories(dir, ec);
            fs::path zip = dir / Wide(r.asset);
            HRESULT hr = S_OK;
            // checked against the size and SHA-256 GitHub gives while it is a .part: a package is never used, nor left
            // under its name, unchecked. A release list asked over https names a package on https, or nothing is asked
            Failed f;
            if (r.sha256.empty()) f = {Failure::Digest, uint32_t(TRUST_E_BAD_DIGEST)};
            if (!f && Secure(UpdateApi()) && !Secure(r.url)) f = {Failure::Refused, ERROR_INTERNET_HTTPS_TO_HTTP_ON_REDIR};
            if (!f) f = Download(Wide(r.url), zip, progress, 0, 0.9f, cancel, {r.sha256, r.size});
            if (!f) {
                state = State::Installing;
                // a fresh staging folder, or nothing: what an old one kept would be placed with the release
                if (!FreshFolder(unpacked, ec)) f = {Failure::Folder, uint64_t(ec.value())};
                else f = Extract(zip, unpacked, {}, &cancel);
            }
            fs::path from = !f ? PackageFolder(unpacked) : fs::path();
            if (!f && from.empty()) f = {Failure::Package, uint32_t(E_INVALIDARG)};
            if (!f && cancel.stop) f = {Failure::Stopped};  // the launcher closed: nothing put in place
            if (f) hr = HRESULT(f.code);
            bool ok = !f;
            // no game started by a launcher from here until the files are placed (PlaceLock: Play waits for it)
            std::unique_ptr<PlaceLock> placing;
            if (ok) placing = std::make_unique<PlaceLock>(5000);
            DWORD probe = ok && !placing->Busy() ? GameProbe() : 0;
            if (ok && placing->Busy()) {
                // another window's Play holds it still (or its update): that, not "Close the game", which only the
                // probe can say
                ok = false;
                f = {Failure::Busy};
                hr = HRESULT_FROM_WIN32(ERROR_LOCK_VIOLATION);
            } else if (ok && Running(probe)) {
                ok = false;
                game_open = true;
                hr = HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION);
            } else if (ok && probe) {
                ok = false;
                f = {Failure::Place, probe};
                hr = HRESULT_FROM_WIN32(probe);
            }
            if (ok && cancel.stop) {  // closed while the game was looked for: still nothing placed
                ok = false;
                f = {Failure::Stopped};
            }
            if (ok) {
                Placed placed = PutInPlace(from, game, dir / L"previous", r.tag);
                if (placed.error) {
                    ok = false;
                    f = {placed.undone ? Failure::Place : Failure::Rollback, uint64_t(placed.error)};
                    hr = HRESULT_FROM_WIN32(placed.error);
                } else {
                    progress = 0.98f;
                }
            }
            placing.reset();
            failed = f;
            fs::remove_all(unpacked, ec);
            if (ok) fs::remove(zip, ec);
            InstallLock::Give();
            progress = 1;
            if (!ok) error = std::to_string(uint32_t(hr));
            state = ok ? State::Restart : State::Failed;
        });
    }

    // the new launcher in this one's place, told what it was updated to; false when it could not be started
    bool Restart() const {
        fs::path exe = ExeDir() / L"CastlevaniaLauncher.exe";
        std::wstring cmd = L"\"" + exe.wstring() + L"\" --updated " + Wide(latest.tag);
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, ExeDir().c_str(), &si, &pi))
            return false;
        AllowSetForegroundWindow(pi.dwProcessId);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }

    ~Updater() {
        cancel.Stop();
        if (worker.joinable()) worker.join();
    }
};

#else
// SHA-256 (FIPS 180-4), for the downloads' pins
struct Sha256 {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t buf[64] = {};
    size_t n = 0;
    uint64_t bits = 0;

    static uint32_t R(uint32_t x, int k) { return x >> k | x << (32 - k); }
    void Block(const uint8_t* p) {
        static const uint32_t kK[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
        };
        uint32_t w[64];
        for (int i = 0; i < 16; i++)
            w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = R(w[i - 15], 7) ^ R(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = R(w[i - 2], 17) ^ R(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t t1 = k + (R(e, 6) ^ R(e, 11) ^ R(e, 25)) + ((e & f) ^ (~e & g)) + kK[i] + w[i];
            uint32_t t2 = (R(a, 2) ^ R(a, 13) ^ R(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            k = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += k;
    }
    void Update(const uint8_t* p, size_t len) {
        bits += uint64_t(len) * 8;
        while (len) {
            size_t k = std::min(len, sizeof(buf) - n);
            std::memcpy(buf + n, p, k);
            n += k;
            p += k;
            len -= k;
            if (n == sizeof(buf)) {
                Block(buf);
                n = 0;
            }
        }
    }
    std::string Hex() {
        uint64_t total = bits;
        buf[n++] = 0x80;
        if (n > 56) {
            while (n < 64) buf[n++] = 0;
            Block(buf);
            n = 0;
        }
        while (n < 56) buf[n++] = 0;
        for (int i = 7; i >= 0; i--) buf[n++] = uint8_t(total >> (8 * i));
        Block(buf);
        std::string hex;
        for (uint32_t v : h)
            for (int s = 28; s >= 0; s -= 4) hex += "0123456789abcdef"[(v >> s) & 15];
        return hex;
    }
};

// a file's SHA-256 in hex, read a megabyte at a time; empty when it cannot be read
std::string Sha256File(const fs::path& file) {
    std::ifstream f(file, std::ios::binary);
    if (!f) return {};
    Sha256 s;
    std::vector<char> buf(1 << 20);
    while (f) {
        f.read(buf.data(), std::streamsize(buf.size()));
        if (f.gcount() > 0) s.Update(reinterpret_cast<const uint8_t*>(buf.data()), size_t(f.gcount()));
    }
    if (!f.eof() || f.bad()) return {};  // stopped by an error midway: not read
    return s.Hex();
}

// a downloaded file as it must be (Expect): nothing, Digest when it is not, Folder with the system's error when it
// cannot be read
Failed CheckFile(const fs::path& file, const Expect& e) {
    std::error_code ec;
    uint64_t size = fs::file_size(file, ec);
    if (ec) return {Failure::Folder, uint64_t(ec.value())};  // not read: not "not the expected file"
    if (e.size && size != e.size) return {Failure::Digest, 200};
    if (e.sha256.empty()) return {};
    std::string got;
    if (FILE* f = std::fopen(file.c_str(), "rb")) {
        std::fclose(f);
        got = Sha256File(file);
        if (got.empty()) return {Failure::Folder, uint64_t(EIO)};
    } else {
        return {Failure::Folder, uint64_t(errno)};
    }
    return got == e.sha256 ? Failed{} : Failed{Failure::Digest, 200};
}

// a program started: its pid, 0 when it could not be (its error in error: ENOENT when it is not there). fd3, when given,
// is its file descriptor 3 (the tools' headers, HeaderFile). Given a Cancel, the pid is registered there (under its lock)
// for Stop to end it, and nothing starts once it was stopped (-1)
pid_t Spawn(std::vector<std::string>& args, Cancel* cancel, int* error = nullptr, int fd3 = -1) {
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    if (fd3 >= 0) posix_spawn_file_actions_adddup2(&fa, fd3, 3);
    pid_t pid = 0;
    std::unique_lock<std::mutex> l;
    if (cancel) {
        l = std::unique_lock<std::mutex>(cancel->m);
        if (cancel->stop) {
            posix_spawn_file_actions_destroy(&fa);
            return -1;
        }
    }
    if (int e = posix_spawnp(&pid, argv[0], &fa, nullptr, argv.data(), environ)) {
        pid = 0;
        if (error) *error = e;
    }
    if (cancel) cancel->pid = pid;
    posix_spawn_file_actions_destroy(&fa);
    return pid;
}

// a program started by Spawn, waited for: its exit status (-1, not an exit, when it could not be waited for). tick,
// when given, runs every 100 ms while it runs (and may end it). It is reaped only after its pid was taken from cancel
// under the lock (waitid's WNOWAIT): Stop can never signal a pid that was reaped and given to another program meanwhile
int Reap(pid_t pid, Cancel* cancel, const std::function<void()>& tick = {}) {
    for (;;) {
        siginfo_t si{};
        int r = waitid(P_PID, id_t(pid), &si, WEXITED | WNOWAIT | (tick ? WNOHANG : 0));
        if (r == 0 && si.si_pid == pid) break;
        if (r < 0 && errno != EINTR) break;
        if (tick && r == 0) {
            tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
    if (cancel) {
        std::lock_guard<std::mutex> l(cancel->m);
        cancel->pid = 0;
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return -1;  // not waited for: a failure, never a success (WIFEXITED(-1) is false)
    }
    return status;
}

// a program run to its end: its exit code, 127 when it is not there, 126 when it could not be started; given a Cancel,
// the launcher's close ends it (and its code is then of no matter)
int RunTool(std::vector<std::string> args, Cancel* cancel = nullptr) {
    int error = 0;
    pid_t pid = Spawn(args, cancel, &error);
    if (pid <= 0) return pid < 0 ? 1 : error == ENOENT ? 127 : 126;
    int status = Reap(pid, cancel);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

// A file without a name for a tool's headers (curl -D, wget -o: /dev/fd/3), made in a folder and unlinked at once, then
// read back from here: nothing of a server's answers is ever left on the disk, a kill included (through 1.15.1's
// first build <file>.headers and curl's -v trace were, and a trace copied header lines)
struct HeaderFile {
    int fd = -1;
    explicit HeaderFile(const fs::path& dir) {
        std::error_code ec;
        for (const fs::path& d : {dir, fs::temp_directory_path(ec)}) {
            if (d.empty()) continue;
            std::string t = (d / ".cv-headers-XXXXXX").string();
            int f = mkstemp(t.data());
            if (f < 0) continue;
            unlink(t.c_str());
            fd = fcntl(f, F_DUPFD_CLOEXEC, 10);  // above 3, so the tool's dup2 to 3 is a real one
            close(f);
            if (fd >= 0) break;
        }
    }
    ~HeaderFile() {
        if (fd >= 0) close(fd);
    }
    HeaderFile(const HeaderFile&) = delete;
    HeaderFile& operator=(const HeaderFile&) = delete;
    void Clear() {
        if (fd >= 0 && ftruncate(fd, 0) != 0) {
        }
    }
    std::string Text() const {
        std::string out;
        char buf[8192];
        off_t at = 0;
        for (ssize_t n; fd >= 0 && out.size() < (4u << 20) && (n = pread(fd, buf, sizeof(buf), at)) > 0; at += n)
            out.append(buf, size_t(n));
        return out;
    }
};

// the last answer's status, Location, length, Content-Range, ETag and Last-Modified in the headers curl (-D) or wget
// (-S, in its log) wrote: the answer after any redirect followed; every Location on the way in locations. Only the
// server's own lines are read: curl's -D file has nothing else, and wget's log has the server's lines two spaces in,
// among lines of its own ("Location: <url> [following]", "Length: ...") that are not the server's (through 1.15.1's
// first build both were read alike). A value is taken without the spaces and tabs around it
HttpAnswer ReadHeaders(const std::string& text, bool wget) {
    HttpAnswer a;
    std::istringstream f(text);
    std::string line;
    // the spaces and tabs around a value; wget writes a tab of the server's as the two characters \t
    auto trim = [wget](std::string s) {
        for (bool more = true; more;) {
            more = false;
            while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(0, 1), more = true;
            while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back(), more = true;
            if (wget && s.compare(0, 2, "\\t") == 0) s.erase(0, 2), more = true;
            if (wget && s.size() >= 2 && s.compare(s.size() - 2, 2, "\\t") == 0) s.resize(s.size() - 2), more = true;
        }
        return s;
    };
    while (std::getline(f, line)) {
        if (wget) {
            // the server's lines: two spaces, then the line (a third space or a tab: a progress line of wget's own)
            if (line.size() < 3 || line[0] != ' ' || line[1] != ' ' || line[2] == ' ' || line[2] == '\t') continue;
            line.erase(0, 2);
        } else if (line.empty() || line[0] == ' ' || line[0] == '\t') {
            continue;  // an empty line between answers, or a folded line's rest
        }
        std::string v = trim(line);
        if (v.compare(0, 5, "HTTP/") == 0) {
            size_t sp = v.find(' ');
            HttpAnswer next;  // a later answer's own fields
            next.status = sp == std::string::npos ? 0 : std::atoi(v.c_str() + sp + 1);
            next.locations = std::move(a.locations);
            a = std::move(next);
            continue;
        }
        size_t colon = v.find(':');
        if (colon == std::string::npos) continue;
        std::string name = v.substr(0, colon), value = trim(v.substr(colon + 1));
        for (char& c : name) c = char(std::tolower(uint8_t(c)));
        if (name == "location") {
            a.location = value;
            a.locations.push_back(a.location);
        } else if (name == "content-length") {
            a.length = std::strtoull(value.c_str(), nullptr, 10);
        } else if (name == "content-range") {
            ParseContentRange(value, a.first, a.last, a.whole);
        } else if (name == "etag") {
            a.etag = value;
        } else if (name == "last-modified") {
            a.modified = value;
        }
    }
    return a;
}

bool Redirect(int status) { return status == 301 || status == 302 || status == 303 || status == 307 || status == 308; }

// a Location taken against the address that answered it, as a URI reference (RFC 3986, 5.2): whole (with its own
// scheme), from the host on (//host...), from the host's root (/path), a query alone (?q: the same path, another
// query), a fragment alone (#f: the same address), or a path beside the last one's ("..", "." taken out). The fragment
// is left out (it is never sent). Through 1.15.1's first build a query alone lost the path's last part (the folder was
// asked, not the file), and an address without a path but with a query was split at the wrong place
std::string Resolve(const std::string& at, const std::string& location) {
    struct Uri {
        std::string scheme, authority, path, query;
        bool has_authority = false, has_query = false;
    };
    auto split = [](std::string s) {
        Uri u;
        if (size_t hash = s.find('#'); hash != std::string::npos) s.resize(hash);
        size_t colon = s.find(':');
        if (colon != std::string::npos && colon > 0 && std::isalpha(uint8_t(s[0])) &&
            s.find_first_of("/?") > colon &&
            std::all_of(s.begin(), s.begin() + long(colon),
                        [](char c) { return std::isalnum(uint8_t(c)) || c == '+' || c == '-' || c == '.'; })) {
            u.scheme = s.substr(0, colon);
            for (char& c : u.scheme) c = char(std::tolower(uint8_t(c)));
            s.erase(0, colon + 1);
        }
        if (s.compare(0, 2, "//") == 0) {
            size_t end = s.find_first_of("/?", 2);
            u.has_authority = true;
            u.authority = s.substr(2, end == std::string::npos ? std::string::npos : end - 2);
            s = end == std::string::npos ? std::string() : s.substr(end);
        }
        if (size_t q = s.find('?'); q != std::string::npos) {
            u.has_query = true;
            u.query = s.substr(q + 1);
            s.resize(q);
        }
        u.path = s;
        return u;
    };
    // RFC 3986's remove_dot_segments
    auto dots = [](std::string in) {
        std::string out;
        while (!in.empty()) {
            if (in.compare(0, 3, "../") == 0) in.erase(0, 3);
            else if (in.compare(0, 2, "./") == 0) in.erase(0, 2);
            else if (in.compare(0, 3, "/./") == 0) in.erase(0, 2);
            else if (in == "/.") in = "/";
            else if (in.compare(0, 4, "/../") == 0 || in == "/..") {
                in = in.size() == 3 ? std::string("/") : in.substr(3);
                size_t cut = out.rfind('/');
                out.resize(cut == std::string::npos ? 0 : cut);
            } else if (in == "." || in == "..") {
                in.clear();
            } else {
                size_t next = in.find('/', in[0] == '/' ? 1 : 0);
                out += in.substr(0, next);
                in = next == std::string::npos ? std::string() : in.substr(next);
            }
        }
        return out;
    };
    Uri b = split(at), r = split(location), t;
    if (b.scheme.empty()) return location;
    if (!r.scheme.empty()) {
        t = r;
        t.path = dots(r.path);
    } else {
        t.scheme = b.scheme;
        if (r.has_authority) {
            t.has_authority = true;
            t.authority = r.authority;
            t.path = dots(r.path);
            t.has_query = r.has_query;
            t.query = r.query;
        } else {
            t.has_authority = b.has_authority;
            t.authority = b.authority;
            if (r.path.empty()) {
                t.path = b.path;
                t.has_query = r.has_query || b.has_query;
                t.query = r.has_query ? r.query : b.query;
            } else {
                if (r.path[0] == '/') {
                    t.path = dots(r.path);
                } else if (b.has_authority && b.path.empty()) {
                    t.path = dots("/" + r.path);
                } else {
                    size_t slash = b.path.rfind('/');
                    t.path = dots((slash == std::string::npos ? std::string() : b.path.substr(0, slash + 1)) + r.path);
                }
                t.has_query = r.has_query;
                t.query = r.query;
            }
        }
    }
    return t.scheme + ":" + (t.has_authority ? "//" + t.authority : std::string()) + t.path +
           (t.has_query ? "?" + t.query : std::string());
}

// a write that failed: the disk full when it has no room left for the rest (curl and wget say only "write error")
Failed WriteFailed(const fs::path& part, uint64_t size, int code) {
    std::error_code ec;
    fs::space_info s = fs::space(part.parent_path(), ec);
    uint64_t have = fs::file_size(part, ec);
    uint64_t rest = size > have ? size - have : 0;
    if (!ec && s.available < std::max<uint64_t>(rest, 1 << 20)) return {Failure::DiskFull, uint64_t(ENOSPC)};
    return {Failure::Folder, uint64_t(code)};
}

// url into to by the system's curl, else its wget, through <to>.part, checked against expect there and only then given
// to's name (over the file there before, by one rename), so a file of that name is whole and checked or not there; its
// progress by the part's size (when size, the file's, is known). A cut connection, a timeout, a trickle or a server
// busy for a moment is tried again after a short wait, continued from where it stopped (curl -C -, wget -c, each with
// If-Range; from the start where the server takes no Range, or the first answer gave no size or validator to ask it
// with), as on Windows. Both keep the Range across a redirect (GitHub's to its asset host). What comes on is checked to
// be the rest of the same file (Begun: the range asked to the file's end, the size and validator of the answer that
// began it): one that is not is downloaded again from the start, never spliced.
// An https download is https on every hop, the first one included, and an http address on the way is never asked:
// curl is told so (--proto =https --proto-redir =https: it refuses before it connects), and wget, which has no such
// switch outside its recursive mode, is run one hop at a time (--max-redirect=0), each Location checked here before it
// is asked (through 1.15.1's first build wget followed it and the launcher looked after the fact). Through 1.15.0
// curl's own --retry 2 started a cut download over and gave up on a cut (curl's exit code 18), and the message said only
// the tool's exit code
Failed FetchUrl(const std::string& url, const fs::path& to, uint64_t size, std::atomic<float>& progress, float from,
                float span, Cancel& cancel, const Expect& expect = {}) {
    if (url.empty()) return {Failure::Refused, 3};  // DownloadFrom's refusal: nothing asked
    fs::path part = to;
    part += ".part";
    std::error_code ec;
    fs::remove(part, ec);
    // the part made here first: a folder that is not writable says so by its own error
    if (FILE* f = std::fopen(part.c_str(), "wb")) {
        std::fclose(f);
    } else {
        int e = errno;
        return {e == ENOSPC ? Failure::DiskFull : Failure::Folder, uint64_t(e)};
    }
    const bool secure = Secure(url);
    HeaderFile hdr(to.parent_path());
    int tool = 0;           // curl, else wget
    int not_started = 0;    // a tool there that could not be started: its error
    bool answered = false, done = false;
    int failures = 0;
    uint64_t best = 0;
    Begun begun;  // the whole file's size, ETag and date, as the answer that began the part said them
    Failed fail;
    // the part emptied, to start again from the file's first byte: false (fail says why) when it could not be (through
    // 1.15.1's first build that error was let by, and the tool then chose where to go on from)
    auto restart = [&]() {
        begun = {};
        std::error_code e;
        fs::resize_file(part, 0, e);
        if (!e) return true;
        fail = WriteFailed(part, size, e.value());
        return false;
    };
    Trace("download from " + TraceHost(url) + " into " + to.filename().string());
    for (int attempt = 0; attempt < kMaxTries && !done; attempt++) {
        if (attempt && !cancel.Wait(RetryWait(failures))) {
            fail = {Failure::Stopped};
            break;
        }
        uint64_t before = fs::file_size(part, ec);
        if (ec) before = 0;
        // a part without a size and a validator to ask If-Range with is not continued: what came on could not be told
        // to be the same file's rest
        if (before && !Continuable(begun)) {
            Trace("     no size or validator to continue by: from the start");
            if (!restart()) break;
            before = 0;
        }
        std::string if_range = before ? Validator(begun) : std::string();
        std::string at = url;
        int code = 0;
        HttpAnswer a;
        bool trickle = false, refused = false, stopped = false, missing = false;
        for (int hop = 0; hop <= (tool ? 10 : 0); hop++) {
            std::vector<std::string> args;
            if (tool == 0) {
                // -f: a status of 400 or more is an exit code (22), not its page written; a stall of 30 s a timeout (28)
                args = {"curl", "-fsSL", "--max-redirs", "10", "--connect-timeout", std::to_string(kConnectSeconds),
                        "-Y", "1", "-y", "30", "-D", "/dev/fd/3", "-o", part.string()};
                if (secure) args.insert(args.end(), {"--proto", "=https", "--proto-redir", "=https"});
                if (before) args.insert(args.end(), {"-C", "-", "-H", "If-Range: " + if_range});
            } else {
                // its connection given kConnectSeconds of its own (-T would give the connection 30 s too), a stall 30 s
                args = {"wget", "-S", "-t", "1", "--dns-timeout=" + std::to_string(kConnectSeconds),
                        "--connect-timeout=" + std::to_string(kConnectSeconds), "--read-timeout=30", "--max-redirect=0",
                        "-o", "/dev/fd/3", "-O", part.string()};
                if (before) args.insert(args.end(), {"-c", "--header=If-Range: " + if_range});
            }
            args.push_back(at);
            Trace(std::string("  ") + (tool ? "wget " : "curl ") + TraceHost(at) +
                  (before ? " from " + std::to_string(before) + ", If-Range" : ""));
            hdr.Clear();
            int error = 0;
            pid_t pid = Spawn(args, &cancel, &error, hdr.fd);
            if (pid < 0) {
                stopped = true;
                break;
            }
            if (!pid) {
                missing = true;
                if (error != ENOENT) not_started = error;
                break;
            }
            // what came watched: less than kTrickleBytes in kTrickleSeconds (a trickle, which neither tool's own
            // timeouts end) ends the tool, as a cut; CV_TEST_CUT_AT's cut too. What came is the part's growth, or the
            // bytes the tool read (its /proc/<pid>/io): a wget that rewrites the part from its first byte (a continue
            // answered with the whole file) leaves its size where it was for as long as that takes, and through 1.15.1's
            // first build that healthy restart was ended as a trickle after a minute. Where that count cannot be read
            // (counted false: a system that keeps it from its user), a continue that wget sees answered whole is ended
            // at once and started again from 0, explicitly, so that the part's growth shows what comes
            bool counted = true, rewrite = false, answer_seen = !(tool == 1 && before);
            auto received = [&]() -> uint64_t {
                std::ifstream io("/proc/" + std::to_string(pid) + "/io");
                std::string key;
                uint64_t v = 0;
                while (io >> key >> v)
                    if (key == "rchar:") return v;
                counted = false;
                return 0;
            };
            auto window = std::chrono::steady_clock::now();
            uint64_t window_from = fs::file_size(part, ec);
            if (ec) window_from = 0;
            uint64_t window_read = received();
            int status = Reap(pid, &cancel, [&] {
                uint64_t have = fs::file_size(part, ec);
                if (ec) return;
                uint64_t read = received();
                if (size) progress = from + span * float(std::min(1.0, double(have) / double(size)));
                auto now = std::chrono::steady_clock::now();
                if (have < window_from || have >= window_from + kTrickleBytes || read >= window_read + kTrickleBytes) {
                    window = now;
                    window_from = have;
                    window_read = read;
                } else if (!trickle && now - window >= std::chrono::seconds(kTrickleSeconds)) {
                    trickle = true;
                    Trace("     a trickle: " + std::to_string(have - window_from) + " bytes in " +
                          std::to_string(kTrickleSeconds) + " s");
                    kill(pid, SIGTERM);  // not reaped yet: still this pid
                }
                if (!trickle && TestCutNow(have)) {
                    trickle = true;
                    kill(pid, SIGTERM);
                }
                if (!counted && !answer_seen && !trickle) {
                    int got = ReadHeaders(hdr.Text(), true).status;
                    // the final answer's status line written whole: an interim 1xx (wget 1.25 does not write one; an
                    // older wget or a proxy's might) is not the answer, and the watch goes on to the one after it
                    answer_seen = got >= 200;
                    if (got == 200) {
                        rewrite = true;
                        trickle = true;  // ended here, as a trickle is (its exit code no matter)
                        Trace("     a continue answered whole, the read count not readable: from the start now");
                        kill(pid, SIGTERM);
                    }
                }
            });
            if (rewrite) trickle = false;  // not a stall: the 200's own branch below starts it again from 0
            code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
            if (cancel.stop) {
                stopped = true;
                break;
            }
            a = ReadHeaders(hdr.Text(), tool == 1);
            if (tool == 1 && code == 8 && Redirect(a.status) && !a.location.empty() && hop < 10) {
                // wget's hop: the next address checked before it is asked
                std::string next = Resolve(at, a.location);
                Trace("  -> " + std::to_string(a.status) + " to " + TraceHost(next));
                if (secure && !Secure(next)) {
                    refused = true;
                    break;
                }
                at = next;
                continue;
            }
            break;
        }
        if (stopped) {
            fail = {Failure::Stopped};
            break;
        }
        if (missing) {
            if (tool++ == 0) {  // not here (or not started): the other
                attempt--;
                continue;
            }
            fail = not_started ? Failed{Failure::NoStart, uint64_t(not_started)} : Failed{Failure::NoTool, 127};
            break;
        }
        // curl's refusal of an http hop (its exit code 1, the Location in its headers, never asked)
        for (const std::string& l : a.locations)
            if (secure && tool == 0 && code == 1 && !Secure(Resolve(at, l))) refused = true;
        if (refused) {
            Trace("  refused: from https to http");
            fail = {Failure::Refused, 1};
            break;
        }
        uint64_t now = fs::file_size(part, ec);
        if (ec) now = 0;
        Trace("  -> exit " + std::to_string(code) + ", " + std::to_string(a.status) +
              (a.whole ? ", range " + (a.first == UINT64_MAX ? std::string("*") : std::to_string(a.first)) + "/" +
                             std::to_string(a.whole) : std::string()) +
              (a.length ? ", length " + std::to_string(a.length) : std::string()) + Validators(a) + ", the part " +
              std::to_string(now) + " bytes");
        if (a.status) answered = true;
        bool retry = true;
        if ((tool == 0 && code == 23) || (tool == 1 && code == 3)) {
            // a write that failed (before any other reading of the answer: a 200's restart is no write error)
            fail = WriteFailed(part, size, code);
            break;
        }
        if (a.status == 416) {
            if (before && WholeAlready(begun, before, a)) {
                done = true;  // the part was whole already
                break;
            }
            Trace("     a range refused, not of the part's file: from the start");
            if (!restart()) break;
            fail = {Failure::Cut, uint64_t(code ? code : 33)};
            if (++failures >= kTries) break;
            continue;
        }
        if (a.status == 200 || (a.status == 206 && !before && WholeRange(a))) {
            // the answer that begins the part gives the file's size, ETag and date
            begun = {a.status == 206 ? a.whole : a.length, a.etag, a.modified};
            if (before && a.status == 200 && !(code == 0 && a.length && now == a.length)) {
                // the whole file again for a continue (a server without Range, or If-Range: the file changed): curl
                // refuses it (33, the part untouched), a wget that put it after the part's bytes is never kept
                Trace("     the whole file again: from the start");
                if (!restart()) break;
                fail = {Failure::Cut, uint64_t(code ? code : 33)};
                if (++failures >= kTries) break;
                continue;
            }
        } else if (a.status == 206) {
            if (!before || !RestOf(begun, before, a)) {
                Trace("     not the rest of the same file: from the start");
                if (!restart()) break;
                fail = {Failure::Cut, uint64_t(code ? code : 33)};
                if (++failures >= kTries) break;
                continue;
            }
        }
        bool body = a.status == 200 || a.status == 206;
        if (code == 0 && body && begun.total && now > begun.total) {
            Trace("     more than the size said: from the start");
            if (!restart()) break;
            fail = {Failure::Cut, 18};
            now = 0;
        } else if (code == 0 && body && now > 0 && (!begun.total || now == begun.total)) {
            done = true;
            break;
        } else if (code == 0 && now > 0) {
            fail = {Failure::Cut, 18};  // ended short of the size the answer said (curl's "partial file")
        } else if (code == 0) {
            fail = {Failure::Cut, 0};  // nothing came
        } else if ((tool == 0 && code == 22) || (tool == 1 && code == 8)) {
            fail = {Failure::Status, uint64_t(a.status)};
            // a server busy or failing for a moment is asked again; a file not there (404), not allowed, is not
            retry = PassingStatus(uint64_t(a.status));
        } else if (tool == 0 && code == 33) {
            // the server takes no Range (curl's 33): from the start
            if (!restart()) break;
            fail = {Failure::Cut, uint64_t(code)};
            now = 0;
        } else {
            // curl's 18 (cut short), 56 and 52 (cut), 28 (stalled), 92 (HTTP/2's stream), wget's 4 (network), a
            // trickle ended here: a cut once the server answered, else no connection (curl's 6 or 7, a name not
            // found or no answer)
            fail = {answered || now > before ? Failure::Cut : Failure::Connect, uint64_t(trickle ? 28 : code)};
        }
        if (!retry) break;
        if (now > best) {
            best = now;
            failures = 0;  // further than ever: the count starts again
        }
        if (++failures >= (answered || now ? kTries : kConnectTries)) break;
    }
    if (done) {
        fail = CheckFile(part, expect);  // checked before it takes the name the game, or the update, uses
        if (!fail) {
            fs::rename(part, to, ec);  // over the file there before, if any: one step
            if (ec) fail = {Failure::Folder, uint64_t(ec.value())};
        }
    }
    if (fail) fs::remove(part, ec);
    Trace(std::string("  outcome: ") + kFailureNames[int(fail.why)] + " " + std::to_string(fail.code));
    return fail;
}

// an HTTP request by the system's curl, else its wget (the release lookup): its status and Location, a redirect
// followed only when follow, the body into to (when given; removed again unless a 200 that came whole). As a download:
// an https address https on every hop (curl told so, wget one hop at a time, each Location checked before it is asked),
// and the answer read only once the tool ended well (curl's 0; wget's 0, or 8 with the server's own error status): a
// tool that failed midway gives status 0, never a half answer. Ended by cancel's Stop (the launcher's close; through
// 1.15.1's first build the close waited for it, up to curl's five minutes). failed: no curl or wget (NoTool), one not
// started (NoStart), an http address refused (Refused), the close (Stopped)
HttpAnswer HttpRequest(const std::string& url, const fs::path* to, bool follow, Cancel* cancel) {
    HttpAnswer a;
    if (url.empty()) {
        a.failed = {Failure::Refused, 3};
        return a;
    }
    const bool secure = Secure(url);
    std::error_code ec;
    fs::path dir = ExeDir() / "update";
    fs::create_directories(dir, ec);
    HeaderFile hdr(dir);
    std::string body = to ? to->string() : std::string("/dev/null");
    auto drop = [&] {
        if (to) fs::remove(*to, ec);
    };
    int not_started = 0;
    for (int tool = 0; tool < 2; tool++) {
        std::string at = url;
        for (int hop = 0; hop <= (tool && follow ? 10 : 0); hop++) {
            std::vector<std::string> args;
            if (tool == 0) {
                args = {"curl", "-sS", "--connect-timeout", std::to_string(kConnectSeconds), "--max-time", "120", "-D",
                        "/dev/fd/3", "-o", body};
                if (follow) args.insert(args.end(), {"-L", "--max-redirs", "10"});
                if (secure) args.insert(args.end(), {"--proto", "=https", "--proto-redir", "=https"});
            } else {
                args = {"wget", "-S", "-t", "1", "--dns-timeout=" + std::to_string(kConnectSeconds),
                        "--connect-timeout=" + std::to_string(kConnectSeconds), "--read-timeout=30", "--max-redirect=0",
                        "-o", "/dev/fd/3", "-O", body};
            }
            args.push_back(at);
            hdr.Clear();
            int error = 0;
            pid_t pid = Spawn(args, cancel, &error, hdr.fd);
            if (pid < 0) {
                drop();
                a = {};
                a.failed = {Failure::Stopped};
                return a;
            }
            if (!pid) {
                if (error != ENOENT) not_started = error;
                break;  // not here (or not started): the other
            }
            int status = Reap(pid, cancel);
            int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            if (cancel && cancel->stop) {
                drop();
                a = {};
                a.failed = {Failure::Stopped};
                return a;
            }
            HttpAnswer h = ReadHeaders(hdr.Text(), tool == 1);
            if (tool == 1 && follow && code == 8 && Redirect(h.status) && !h.location.empty() && hop < 10) {
                std::string next = Resolve(at, h.location);
                if (secure && !Secure(next)) {
                    drop();
                    a = {};
                    a.failed = {Failure::Refused, 1};
                    return a;
                }
                at = next;
                continue;
            }
            bool refused = false;
            for (const std::string& l : h.locations)
                if (secure && tool == 0 && code == 1 && !Secure(Resolve(at, l))) refused = true;
            if (refused) {
                drop();
                a = {};
                a.failed = {Failure::Refused, 1};
                return a;
            }
            bool whole = code == 0 || (tool == 1 && code == 8 && h.status >= 300);
            if (!whole) h = HttpAnswer{};  // the tool failed: no answer read from what it left
            if (h.status != 200 || code != 0) drop();
            return h;
        }
    }
    a.failed = not_started ? Failed{Failure::NoStart, uint64_t(not_started)} : Failed{Failure::NoTool, 127};
    return a;
}

// Linux: NVIDIA DLSS's files (kDlssSdkFiles) by the system's curl, else its wget
struct FrameGenDownload {
    std::atomic<bool> running{false};
    std::atomic<float> progress{0};
    std::atomic<uint32_t> kind{0};
    std::string result;
    Failed failed;  // the last download's, for the tests' --download-framegen
    std::thread worker;
    Cancel cancel;

    void Start(uint32_t k, fs::path game) {
        if (running || k != 2) return;
        if (worker.joinable()) worker.join();
        progress = 0;
        kind = k;
        result.clear();
        // one launcher at a time on this install (InstallLock): another window busy with it is said, nothing done
        if (!InstallLock::Take()) {
            failed = {Failure::Busy};
            result = Say(failed);
            return;
        }
        running = true;
        worker = std::thread([this, game] {
            uint64_t total = 0, done = 0;
            for (const DlssSdkFile& f : kDlssSdkFiles) total += f.size;
            Failed fail;
            std::error_code ec;
            for (const DlssSdkFile& f : kDlssSdkFiles) {
                fs::path to = game / f.to;
                fs::create_directories(to.parent_path(), ec);
                float from = float(double(done) / double(total)), span = float(double(f.size) / double(total));
                done += f.size;
                if (fs::is_regular_file(to, ec) && fs::file_size(to, ec) == f.size && Sha256File(to) == f.sha256) continue;
                // checked against the SHA-256 NVIDIA released it with while it is still a .part, then put over the one
                // there (if any) by a rename: the game never links to an unchecked file
                fail = FetchUrl(DownloadFrom(std::string(kDlssSdkRaw) + f.from), to, f.size, progress, from, span, cancel,
                                {f.sha256, f.size});
                if (fail) break;
            }
            progress = 1;
            failed = fail;
            result = !fail ? T("Downloaded. The game uses them from its next start.") : Say(fail);
            InstallLock::Give();
            running = false;
        });
    }
    ~FrameGenDownload() {
        cancel.Stop();
        if (worker.joinable()) worker.join();
    }
};

// Linux: the port's own update, as on Windows (kUpdateRepo): Check looks up the newest release by curl (else wget),
// Apply downloads its Linux archive into update/ (checked against the size and SHA-256 GitHub gives), unpacks it there
// by the system's tar, and puts its files in place by the same renames (PutInPlace: a running program's file may be
// renamed, and the launcher's own is). Then the new launcher is started and this one closes
struct Updater {
    using State = UpdateState;
    std::atomic<State> state{State::Idle};
    std::atomic<float> progress{0};
    PortRelease latest;  // the newest release, from Check (read by the frame once state says so)
    std::string own;    // the release here
    std::string error;  // Failed's reason, a number
    Failed failed;      // and its step, when the download or the unpacking failed (the card then says which)
    bool game_open = false;  // Failed as the game was running
    std::thread worker;
    Cancel cancel;

    bool Busy() const {
        State s = state;
        return s == State::Checking || s == State::Downloading || s == State::Installing;
    }

    void Check(bool enabled) {
        if (Busy()) return;
        if (worker.joinable()) worker.join();
        own = OwnRelease();
        if (!enabled) {
            state = State::Off;
            return;
        }
        if (own.empty()) {
            state = State::Developer;
            return;
        }
        state = State::Checking;
        worker = std::thread([this] {
            PortRelease r;
            Failed why;
            State result = LookUpLatest(own, r, &cancel, why);
            if (result == State::Available || result == State::UpToDate) latest = r;
            if (result == State::NoLookup) failed = why;
            state = result;
        });
    }

    // the game is not running from this folder: no process whose program is its Castlevania or CastlevaniaEU
    static bool GameClosed() {
        std::error_code ec;
        fs::path usa = fs::weakly_canonical(ExeDir() / "Castlevania", ec);
        fs::path eu = fs::weakly_canonical(ExeDir() / "CastlevaniaEU", ec);
        for (auto& e : fs::directory_iterator("/proc", ec)) {
            std::string pid = e.path().filename().string();
            if (pid.empty() || !std::isdigit(uint8_t(pid[0]))) continue;
            std::error_code rec;
            fs::path exe = fs::read_symlink(e.path() / "exe", rec);
            if (!rec && (exe == usa || exe == eu)) return false;
        }
        return true;
    }

    // the release offered is still one to install here: version.txt read again (another window may have updated this
    // install since the offer was looked up). False: up to date already, nothing to do (through 1.15.1's first build a
    // window left open across another's update installed its offer again, the backup of the release before lost, and
    // an older offer could put an older release in place)
    bool StillOffered() {
        std::string now = OwnRelease();
        if (now.empty() || (latest.tag != now && !LaterRelease(now, latest.tag))) return true;
        own = now;
        return false;
    }

    void Apply() {
        if (Busy() || (state != State::Available && state != State::Failed)) return;
        if (worker.joinable()) worker.join();
        progress = 0;
        error.clear();
        game_open = false;
        // one launcher at a time on this install (InstallLock), held until the files are placed: another window busy
        // with it is said, nothing done
        if (!InstallLock::Take()) {
            failed = {Failure::Busy};
            state = State::Failed;
            return;
        }
        if (!StillOffered()) {
            InstallLock::Give();
            failed = {};
            state = State::UpToDate;
            return;
        }
        state = State::Downloading;
        PortRelease r = latest;
        worker = std::thread([this, r] {
            std::error_code ec;
            fs::path game = ExeDir(), dir = game / "update", unpacked = dir / "unpacked";
            fs::create_directories(dir, ec);
            fs::path archive = dir / r.asset;
            // checked against the size and SHA-256 GitHub gives while it is a .part: a package is never used, nor left
            // under its name, unchecked. A release list asked over https names a package on https, or nothing is asked
            Failed f;
            if (r.sha256.empty()) f = {Failure::Digest, 200};
            if (!f && Secure(UpdateApi()) && !Secure(r.url)) f = {Failure::Refused, 1};
            if (!f) f = FetchUrl(r.url, archive, r.size, progress, 0, 0.9f, cancel, {r.sha256, r.size});
            if (!f) {
                state = State::Installing;
                // a fresh staging folder, or nothing: what an old one kept would be placed with the release
                if (!FreshFolder(unpacked, ec)) {
                    f = {Failure::Folder, uint64_t(ec.value())};
                } else {
                    // tar ended by the launcher's close, as a download is (through 1.15.1's first build the close
                    // waited for it, and the update was then put in place by a launcher already closed)
                    int code = RunTool({"tar", "-xJf", archive.string(), "-C", unpacked.string()}, &cancel);
                    if (cancel.stop) f = {Failure::Stopped};
                    else if (code == 127) f = {Failure::NoTar, 127};
                    else if (code) f = {Failure::Unpack, uint64_t(code)};
                }
            }
            fs::path from = !f ? PackageFolder(unpacked) : fs::path();
            if (!f && from.empty()) f = {Failure::Package, 201};
            if (!f && cancel.stop) f = {Failure::Stopped};  // the launcher closed: nothing put in place
            bool ok = !f;
            int code = int(f.code);
            // no game started by a launcher from here until the files are placed (PlaceLock: Play waits for it)
            std::unique_ptr<PlaceLock> placing;
            if (ok) placing = std::make_unique<PlaceLock>(5000);
            if (ok && placing->Busy()) {
                // another window's Play holds it still (or its update): that, not "Close the game", which only the
                // look for the game can say
                ok = false;
                f = {Failure::Busy};
                code = EWOULDBLOCK;
            } else if (ok && !GameClosed()) {
                ok = false;
                game_open = true;
                code = EBUSY;
            }
            if (ok && cancel.stop) {  // closed while the game was looked for: still nothing placed
                ok = false;
                f = {Failure::Stopped};
            }
            if (ok) {
                Placed placed = PutInPlace(from, game, dir / "previous", r.tag);
                if (placed.error) {
                    ok = false;
                    f = {placed.undone ? Failure::Place : Failure::Rollback, uint64_t(placed.error)};
                    code = placed.error;
                } else {
                    progress = 0.98f;
                }
            }
            placing.reset();
            failed = f;
            fs::remove_all(unpacked, ec);
            if (ok) fs::remove(archive, ec);
            InstallLock::Give();
            progress = 1;
            if (!ok) error = std::to_string(code);
            state = ok ? State::Restart : State::Failed;
        });
    }

    // the new launcher in this one's place, told what it was updated to; false when it could not be started
    bool Restart() const {
        std::vector<std::string> args{(ExeDir() / "CastlevaniaLauncher").string(), "--updated", latest.tag};
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        argv.push_back(nullptr);
        pid_t pid = 0;
        int e = posix_spawn(&pid, argv[0], nullptr, nullptr, argv.data(), environ);
        if (e) errno = e;  // the note's number (posix_spawn gives it back rather than in errno)
        return e == 0;
    }

    ~Updater() {
        cancel.Stop();
        if (worker.joinable()) worker.join();
    }
};
#endif

// settings: the keys the game reads, the rest of the file kept. The file is read and written as the game's runtime
// does (the SDK's app/settings_file.h): one write at a time between the two, the file put in place whole or not at
// all, one that does not parse never written over, and only what the launcher changed itself written over the file
// as it is now, so the game's settings menu's changes made while the launcher stays open are kept, and shown

using KeyMap = std::array<std::array<uint16_t, 2>, cv::kKeyInputCount>;

// widescreen_aspect's codes, as the SDK's app/app.h reads them (WideAspectSetting there): 169 16:9, 1610 16:10,
// 219 21:9, 329 32:9, kWideAuto the screen's own shape; anything else 16:9
constexpr uint32_t kWideAuto = 1;
uint32_t WideAspectSetting(int64_t v) {
    return v == 1610 || v == 219 || v == 329 || v == kWideAuto ? uint32_t(v) : 169u;
}
const char* WideAspectName(uint32_t code) {
    switch (code) {
        case 1610: return "16:10";
        case 219: return "21:9";
        case 329: return "32:9";
        case kWideAuto: return T("Auto");
        default: return "16:9";
    }
}

// the keyboard's keys at first (common/keys.h)
KeyMap DefaultKeys() {
    KeyMap k{};
    for (int i = 0; i < cv::kKeyInputCount; i++) k[i] = {cv::kKeyInputs[i].keys[0], cv::kKeyInputs[i].keys[1]};
    return k;
}

struct Settings {
    std::string display_mode = "borderless";
    uint32_t width = 0, height = 0;
    uint32_t render_percent = 100;
    uint32_t aniso = 0;
    bool vsync = true;
    bool frame_skip = false;
    bool hdr = false;                   // HDR output on a display in Windows HDR mode (the SDK's)
    uint32_t hdr_peak_nits = 0;         // 0 the display's own peak
    uint32_t hdr_scene_nits = 200;
    uint32_t frame_generation = 0;      // 0 off, 1 AMD FSR 3, 2 NVIDIA DLSS (the SDK's, from the next start)
    bool widescreen = true;
    uint32_t widescreen_aspect = 169;  // 169 (16:9), 1610 (16:10), 219 (21:9), 329 (32:9) or kWideAuto (the screen's)
    bool fps_counter = false;
    bool pause_on_focus_loss = true;
    bool discord_presence = true;  // the status on the player's Discord profile (presence.cpp)
    bool discord_available = false;  // the effective application ID is valid
    uint32_t menu_key = VK_F10;
    KeyMap keys = DefaultKeys();   // the keyboard's two keys of each input (common/keys.h: key_<name>), 0 none
    bool keep_open = false;        // the launcher's own
    std::string language = "en";   // the launcher's own too, a code of words.h
    uint32_t game_language = 1;    // the European release's, as the console's (XGetLanguage): kGameLanguages
    bool texture_pack = true;
    uint32_t texture_pack_size = 2048;  // 0 full size
    bool texture_pack_materials = true;  // the pack's normal and ORM maps (texpack.cpp)
    uint32_t button_layout = 0;         // 0 Xbox, 1 PS2
    bool lament_save = false;           // the Moai of a Lament of Innocence save (hooks.cpp)
    bool devil_chart_progress = false;
    uint32_t evo_crystals = 1;          // what an Evo Crystal counts as: 1 (the game's), 2, 4, 8 (hooks.cpp)
    bool skeleton_no_exp = false;       // level 1 Skeletons give no EXP (hooks.cpp)
    bool ps2_stick = true;              // the sticks as the PS2 read them (hooks.cpp)
    bool invert_camera_x = false, invert_camera_y = false;  // the camera stick the other way (keyboard.cpp)
    uint32_t camera_framing = 0;
    bool lock_tilt = false;
    bool new_camera = false;       // the experimental play camera (game/camera.cpp)
    uint32_t sprint = 0;                // Hector's sprint, percent of his walk: 0 off, 125, 150, 200 (keyboard.cpp)
    bool sprint_stays = false;          // the sprint on through his stops, until the next click (keyboard.cpp)
    uint32_t speed_up = 2;              // the speed-up R3 or Tab turns on: 0 off, 2, 4 times the game's (keyboard.cpp)
    bool title_combo = false;           // Back and Start held go back to the title (keyboard.cpp)
    bool mouse_camera = false;          // the mouse turns the camera, its buttons press (keyboard.cpp)
    uint32_t mouse_sensitivity = 100;   // percent of the mouse's turn at first, 10 to 500
    uint32_t mouse_smoothing = 0;       // the mouse's turn eased, 0 to 100 (game/camera.cpp)
    uint32_t fov = 100;                 // percent of the game's field of view in play (game/view.cpp)
    uint32_t draw_distance = 100;       // percent of the game's far plane (game/view.cpp)
    uint32_t fog_distance = 100;        // percent of the game's fog distance, 0 none (game/view.cpp)
    bool hud_edges = true;              // widescreen: the HUD at the screen's corners (widescreen.cpp)
    bool minimap = false;
    bool menu_spread = true;            // widescreen: the pause menu's columns toward the sides (widescreen.cpp)
    bool hd_movies = true;              // a movie pack's HD movies (movies.cpp)
    uint32_t movie_view = 1;            // 0 the game's 4:3 frame, 1 fit, 2 fill (movies.cpp)
    // the picture's enhancements are off until the player turns them on: the game as the Xbox showed it
    uint32_t antialiasing = 0;          // 0 off, 1 AMD FSR, 2 NVIDIA DLSS (menu.cpp, the SDK's renderer)
    uint32_t upscaling = 0;             // 0 native, 1 quality, 2 balanced, 3 performance
    uint32_t sharpening = 30;           // percent, AMD FSR's
    uint32_t ambient_occlusion = 0;     // 0 off, 1 low, 2 high
    uint32_t ray_tracing = 0;           // 0 off, 1 ambient occlusion, 5 lighting (menu.cpp); reflections are not offered
    uint32_t rt_lighting = 100;         // percent, how strongly its lighting shows (menu.cpp)
    bool dlss_rr = true;               // DLSS Ray Reconstruction when available
    bool dlss_k = true;                // DLSS Performance on GeForce RTX 20/30
    uint32_t volume = 100;              // percent of the game's own mix: master, music, movies and effects
    uint32_t music_volume = 100;        // (menu.cpp, the SDK's mixer)
    uint32_t movie_volume = 100;
    uint32_t effects_volume = 100;
    uint32_t rt_quality = 3;            // 0 low, 1 medium, 2 high, 3 path traced: how much ray tracing a frame does (menu.cpp;
                                        // castlevania.toml's alone, not a control: a handheld's 0)
    uint32_t surface_depth = 0;         // 0 off, 1 low, 2 high: a pack's material maps seen into (parallax)
    std::string gpu;                    // the graphics card by its name, empty the fastest (the SDK's)
    std::string release;                // the release played, by its executable's name, when there are more (the SDK's)
    bool update_check = true;           // the launcher's own: the port's newest release looked up on GitHub at its start
    std::string translation;            // a fan translation's folder in mods, empty none (common/translation.cpp)
    bool translation_dub = true;        // its voices with its texts
    uint32_t settings_version = 0;      // the file's, 0 none: saved by a release before 1.9.3 (settings_version.h)
    bool older = false;                 // the file there, saved by an older release: migrated, saved at the start (Launcher)
    app::settings_file::Sync sync;     // what the launcher knows of the file: its settings as last read or written
    app::settings_file::Status problem = app::settings_file::Status::Ok;  // the last save's: Broken or Failed, not saved
    uint32_t problem_line = 0;          // Broken: where the file's error is

    fs::path File() const { return ExeDir() / kSettings; }

    // the file as it is; one that is not there or does not parse gives the defaults (and is never written over)
    void Load() {
        app::settings_file::Read r = app::settings_file::Load(File());
        Settings d;
        d.Parse(r.table, r.status == app::settings_file::Status::Ok);
        Take(d);
        app::settings_file::Start(sync, r.table, Emit());
        if (r.status == app::settings_file::Status::Broken) {
            problem = r.status;
            problem_line = r.line;
        }
    }

    // a table's settings over this one's (a new Settings: the defaults where it has none); found: the file was there
    void Parse(const toml::table& rest, bool found) {
        display_mode = rest["display_mode"].value_or(display_mode);
        width = rest["width"].value_or(width);
        height = rest["height"].value_or(height);
        render_percent = rest["render_percent"].value_or(render_percent);
        aniso = rest["anisotropic_filtering"].value_or(aniso);
        vsync = rest["vsync"].value_or(vsync);
        frame_skip = rest["frame_skip"].value_or(frame_skip);
        hdr = rest["hdr"].value_or(hdr);
        hdr_peak_nits = rest["hdr_peak_nits"].value_or(hdr_peak_nits);
        hdr_scene_nits = rest["hdr_scene_nits"].value_or(hdr_scene_nits);
        frame_generation = std::min(rest["frame_generation"].value_or(frame_generation), 2u);
        widescreen = rest["widescreen"].value_or(widescreen);
        widescreen_aspect = WideAspectSetting(rest["widescreen_aspect"].value_or(int64_t(widescreen_aspect)));
        fps_counter = rest["fps_counter"].value_or(fps_counter);
        pause_on_focus_loss = rest["pause_on_focus_loss"].value_or(pause_on_focus_loss);
        discord_presence = rest["discord_presence"].value_or(discord_presence);
        discord_available = presence::ValidAppId(
            presence::AppId(rest["discord_application_id"].value_or(std::string()), CV_DISCORD_APP_ID));
        menu_key = rest["menu_key"].value_or(menu_key);
        for (int i = 0; i < cv::kKeyInputCount; i++)
            if (const toml::array* a = rest[std::string("key_") + cv::kKeyInputs[i].name].as_array())
                for (size_t j = 0; j < 2; j++) {
                    int64_t vk = j < a->size() ? (*a)[j].value_or(int64_t(0)) : 0;
                    keys[i][j] = uint16_t(vk > 0 && vk <= 255 ? vk : 0);
                }
        keep_open = rest["launcher_keep_open"].value_or(keep_open);
        language = rest["launcher_language"].value_or(language);
        game_language = rest["game_language"].value_or(GameLanguageFor(language));
        texture_pack = rest["texture_pack"].value_or(texture_pack);
        texture_pack_size = rest["texture_pack_size"].value_or(texture_pack_size);
        texture_pack_materials = rest["texture_pack_materials"].value_or(texture_pack_materials);
        button_layout = rest["button_layout"].value_or(button_layout);
        lament_save = rest["lament_save"].value_or(lament_save);
        devil_chart_progress = rest["devil_chart_progress"].value_or(devil_chart_progress);
        evo_crystals = rest["evo_crystals"].value_or(evo_crystals);
        if (evo_crystals != 2 && evo_crystals != 4 && evo_crystals != 8) evo_crystals = 1;
        skeleton_no_exp = rest["skeleton_no_exp"].value_or(skeleton_no_exp);
        ps2_stick = rest["ps2_stick"].value_or(ps2_stick);
        invert_camera_x = rest["invert_camera_x"].value_or(invert_camera_x);
        invert_camera_y = rest["invert_camera_y"].value_or(invert_camera_y);
        new_camera = rest["new_camera"].value_or(new_camera);
        lock_tilt = rest["lock_tilt"].value_or(lock_tilt);
        camera_framing = uint32_t(std::clamp<int64_t>(rest["camera_framing"].value_or(int64_t(camera_framing)), 0, 20));
        sprint = rest["sprint"].value_or(sprint);
        if (sprint != 125 && sprint != 150 && sprint != 200) sprint = 0;
        sprint_stays = rest["sprint_stays"].value_or(sprint_stays);
        speed_up = rest["speed_up"].value_or(speed_up);
        if (speed_up != 0 && speed_up != 4) speed_up = 2;
        title_combo = rest["title_combo"].value_or(title_combo);
        mouse_camera = rest["mouse_camera"].value_or(mouse_camera);
        mouse_sensitivity = std::clamp(rest["mouse_sensitivity"].value_or(mouse_sensitivity), 10u, 500u);
        mouse_smoothing = uint32_t(std::clamp<int64_t>(rest["mouse_smoothing"].value_or(int64_t(mouse_smoothing)), 0, 100));
        fov = rest["fov"].value_or(fov);
        draw_distance = rest["draw_distance"].value_or(draw_distance);
        fog_distance = rest["fog_distance"].value_or(fog_distance);
        hud_edges = rest["hud_edges"].value_or(hud_edges);
        minimap = rest["minimap"].value_or(minimap);
        menu_spread = rest["menu_spread"].value_or(menu_spread);
        hd_movies = rest["hd_movies"].value_or(hd_movies);
        movie_view = std::min(rest["movie_view"].value_or(movie_view), 2u);
        antialiasing = std::min(rest["antialiasing"].value_or(antialiasing), 2u);
        upscaling = std::min(rest["upscaling"].value_or(upscaling), 3u);
        sharpening = std::min(rest["sharpening"].value_or(sharpening), 100u);
        ambient_occlusion = std::min(rest["ambient_occlusion"].value_or(ambient_occlusion), 2u);
        // bits (1 ambient occlusion, 2 reflections, 4 lighting) as the choices offer them: off, ambient occlusion, lighting
        uint32_t rt = rest["ray_tracing"].value_or(ray_tracing);
        ray_tracing = (rt & 6) ? 5u : (rt & 1);  // an older build's lighting and reflections (7): lighting
        rt_lighting = std::min(rest["ray_tracing_lighting"].value_or(rt_lighting), 200u);
        dlss_rr = rest["dlss_ray_reconstruction"].value_or(dlss_rr);
        dlss_k = rest["dlss_performance_preset_k"].value_or(dlss_k);
        volume = std::min(rest["volume"].value_or(volume), 200u);
        music_volume = std::min(rest["music_volume"].value_or(music_volume), 200u);
        movie_volume = std::min(rest["movie_volume"].value_or(movie_volume), 200u);
        effects_volume = std::min(rest["effects_volume"].value_or(effects_volume), 200u);
        rt_quality = std::min(rest["ray_tracing_quality"].value_or(rt_quality), 3u);
        surface_depth = std::min(rest["surface_depth"].value_or(surface_depth), 2u);
        gpu = rest["gpu"].value_or(gpu);
        release = rest["release"].value_or(release);
        update_check = rest["update_check"].value_or(update_check);
        translation = rest["translation"].value_or(translation);
        translation_dub = rest["translation_dub"].value_or(translation_dub);
        settings_version = rest["settings_version"].value_or(0u);
        older = found && settings_version < cv::kSettingsVersion;
        if (older) cv::MigrateSettings(settings_version, rt_quality);
    }

    // d's settings, this one's knowledge of the file kept
    void Take(Settings& d) {
        app::settings_file::Sync s = std::move(sync);
        app::settings_file::Status p = problem;
        uint32_t line = problem_line;
        *this = std::move(d);
        sync = std::move(s);
        problem = p;
        problem_line = line;
    }

    // the settings as the file has them
    toml::table Emit() const {
        toml::table rest;
        rest.insert_or_assign("display_mode", display_mode);
        rest.insert_or_assign("width", int64_t(width));
        rest.insert_or_assign("height", int64_t(height));
        rest.insert_or_assign("render_percent", int64_t(render_percent));
        rest.insert_or_assign("anisotropic_filtering", int64_t(aniso));
        rest.insert_or_assign("vsync", vsync);
        rest.insert_or_assign("frame_skip", frame_skip);
        rest.insert_or_assign("hdr", hdr);
        rest.insert_or_assign("hdr_peak_nits", int64_t(hdr_peak_nits));
        rest.insert_or_assign("hdr_scene_nits", int64_t(hdr_scene_nits));
        rest.insert_or_assign("frame_generation", int64_t(frame_generation));
        rest.insert_or_assign("widescreen", widescreen);
        rest.insert_or_assign("widescreen_aspect", int64_t(widescreen_aspect));
        rest.insert_or_assign("fps_counter", fps_counter);
        rest.insert_or_assign("pause_on_focus_loss", pause_on_focus_loss);
        rest.insert_or_assign("discord_presence", discord_presence);
        rest.insert_or_assign("menu_key", int64_t(menu_key));
        // the keyboard's keys changed from their defaults; those at them not written, so a later release's reach them
        for (int i = 0; i < cv::kKeyInputCount; i++) {
            std::string key = std::string("key_") + cv::kKeyInputs[i].name;
            if (keys[i][0] == cv::kKeyInputs[i].keys[0] && keys[i][1] == cv::kKeyInputs[i].keys[1]) rest.erase(key);
            else rest.insert_or_assign(key, toml::array{int64_t(keys[i][0]), int64_t(keys[i][1])});
        }
        rest.insert_or_assign("launcher_keep_open", keep_open);
        rest.insert_or_assign("launcher_language", language);
        rest.insert_or_assign("game_language", int64_t(game_language));
        rest.insert_or_assign("texture_pack", texture_pack);
        rest.insert_or_assign("texture_pack_size", int64_t(texture_pack_size));
        rest.insert_or_assign("texture_pack_materials", texture_pack_materials);
        rest.insert_or_assign("button_layout", int64_t(button_layout));
        rest.insert_or_assign("lament_save", lament_save);
        rest.insert_or_assign("devil_chart_progress", devil_chart_progress);
        rest.insert_or_assign("evo_crystals", int64_t(evo_crystals));
        rest.insert_or_assign("skeleton_no_exp", skeleton_no_exp);
        rest.insert_or_assign("ps2_stick", ps2_stick);
        rest.insert_or_assign("invert_camera_x", invert_camera_x);
        rest.insert_or_assign("invert_camera_y", invert_camera_y);
        rest.insert_or_assign("new_camera", new_camera);
        rest.insert_or_assign("lock_tilt", lock_tilt);
        rest.insert_or_assign("camera_framing", int64_t(camera_framing));
        rest.insert_or_assign("sprint", int64_t(sprint));
        rest.insert_or_assign("sprint_stays", sprint_stays);
        rest.insert_or_assign("speed_up", int64_t(speed_up));
        rest.insert_or_assign("title_combo", title_combo);
        rest.insert_or_assign("mouse_camera", mouse_camera);
        rest.insert_or_assign("mouse_sensitivity", int64_t(mouse_sensitivity));
        rest.insert_or_assign("mouse_smoothing", int64_t(mouse_smoothing));
        rest.insert_or_assign("fov", int64_t(fov));
        rest.insert_or_assign("draw_distance", int64_t(draw_distance));
        rest.insert_or_assign("fog_distance", int64_t(fog_distance));
        rest.insert_or_assign("hud_edges", hud_edges);
        rest.insert_or_assign("minimap", minimap);
        rest.insert_or_assign("menu_spread", menu_spread);
        rest.insert_or_assign("hd_movies", hd_movies);
        rest.insert_or_assign("movie_view", int64_t(movie_view));
        rest.insert_or_assign("antialiasing", int64_t(antialiasing));
        rest.insert_or_assign("upscaling", int64_t(upscaling));
        rest.insert_or_assign("sharpening", int64_t(sharpening));
        rest.insert_or_assign("ambient_occlusion", int64_t(ambient_occlusion));
        rest.insert_or_assign("ray_tracing", int64_t(ray_tracing));
        rest.insert_or_assign("ray_tracing_lighting", int64_t(rt_lighting));
        rest.insert_or_assign("dlss_ray_reconstruction", dlss_rr);
        rest.insert_or_assign("dlss_performance_preset_k", dlss_k);
        rest.insert_or_assign("volume", int64_t(volume));
        rest.insert_or_assign("music_volume", int64_t(music_volume));
        rest.insert_or_assign("movie_volume", int64_t(movie_volume));
        rest.insert_or_assign("effects_volume", int64_t(effects_volume));
        rest.insert_or_assign("ray_tracing_quality", int64_t(rt_quality));
        rest.insert_or_assign("surface_depth", int64_t(surface_depth));
        rest.insert_or_assign("gpu", gpu);
        rest.insert_or_assign("release", release);
        rest.insert_or_assign("update_check", update_check);
        rest.insert_or_assign("translation", translation);
        rest.insert_or_assign("translation_dub", translation_dub);
        // a newer release's number kept, so going back to this one does not have it migrate the file again
        rest.insert_or_assign("settings_version", int64_t(std::max(settings_version, cv::kSettingsVersion)));
        return rest;
    }

    // what the launcher changed since it last read or wrote the file, put into the file as it is now (what the game's
    // settings menu changed meanwhile kept), then the file's settings taken, so the launcher shows what the file has.
    // false: not saved (problem says why), the file as it was
    bool Save() {
        app::settings_file::Saved s = app::settings_file::Save(File(), sync, Emit());
        problem = s.status;
        problem_line = s.line;
        if (s.status != app::settings_file::Status::Ok) return false;
        Settings d;
        d.Parse(s.now, true);
        Take(d);
        sync.base = Emit();
        return true;
    }

    // the file's settings taken as the window comes back to the front (the game's settings menu may have changed
    // them), when the launcher has nothing of its own still to write; true when one changed
    bool Refresh() {
        toml::table was = Emit();
        if (!(was == sync.base)) return false;
        app::settings_file::Read r = app::settings_file::Load(File());
        if (r.status != app::settings_file::Status::Ok) return false;
        Settings d;
        d.Parse(r.table, true);
        Take(d);
        sync.base = Emit();
        return !(sync.base == was);
    }

    void Defaults() {
        Settings d;
        d.sync = std::move(sync);
        d.problem = problem;
        d.problem_line = problem_line;
        d.keep_open = keep_open;
        d.discord_available = discord_available;
        d.language = language;
        d.game_language = game_language;
        d.release = release;  // which game, not how it plays
        d.update_check = update_check;
        d.translation = translation;  // a language, as the game's
        d.settings_version = settings_version;
        *this = std::move(d);
    }
};

// UI pieces

struct Res {
    uint32_t w, h;
};

#ifndef _WIN32
// Linux: the primary display's, from SDL
std::vector<Res> Resolutions() {
    std::vector<Res> list{{0, 0}};
    int n = 0;
    if (SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(SDL_GetPrimaryDisplay(), &n)) {
        for (int i = 0; i < n; i++) {
            uint32_t w = uint32_t(modes[i]->w), h = uint32_t(modes[i]->h);
            if (w < 640 || h < 480) continue;
            bool seen = false;
            for (const Res& r : list) seen |= r.w == w && r.h == h;
            if (!seen) list.push_back({w, h});
        }
        SDL_free(modes);
    }
    // 1920x1200 for a 16:10 window (or a 16:10 screen streamed to) where the display has no such mode
    bool seen = false;
    for (const Res& r : list) seen |= r.w == 1920 && r.h == 1200;
    if (!seen) list.push_back({1920, 1200});
    std::sort(list.begin() + 1, list.end(), [](Res a, Res b) { return a.w != b.w ? a.w > b.w : a.h > b.h; });
    return list;
}

std::string ResName(Res r) {
    if (!r.w) {
        const SDL_DisplayMode* d = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
        return F("Desktop ({})", {d ? std::to_string(d->w) + "x" + std::to_string(d->h) : std::string("?")});
    }
    return std::to_string(r.w) + "x" + std::to_string(r.h);
}
#else
// the monitor's modes, and 1920x1200 for a 16:10 window (or a 16:10 screen streamed to) where it has no such mode
std::vector<Res> Resolutions() {
    std::vector<Res> list{{0, 0}};
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    auto add = [&](uint32_t w, uint32_t h) {
        bool seen = false;
        for (const Res& r : list) seen |= r.w == w && r.h == h;
        if (!seen) list.push_back({w, h});
    };
    for (DWORD i = 0; EnumDisplaySettingsW(nullptr, i, &dm); i++)
        if (dm.dmPelsWidth >= 640 && dm.dmPelsHeight >= 480) add(dm.dmPelsWidth, dm.dmPelsHeight);
    add(1920, 1200);
    std::sort(list.begin() + 1, list.end(), [](Res a, Res b) { return a.w != b.w ? a.w > b.w : a.h > b.h; });
    return list;
}

std::string ResName(Res r) {
    if (!r.w) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        EnumDisplaySettingsW(nullptr, ENUM_REGISTRY_SETTINGS, &dm);
        return F("Desktop ({})", {std::to_string(dm.dmPelsWidth) + "x" + std::to_string(dm.dmPelsHeight)});
    }
    return std::to_string(r.w) + "x" + std::to_string(r.h);
}
#endif

std::string KeyName(uint32_t vk) {
    switch (vk) {  // the mouse's buttons (common/keys.h's MouseButtonName, in the language)
        case VK_LBUTTON: return T("Left click");
        case VK_RBUTTON: return T("Right click");
        case VK_MBUTTON: return T("Middle click");
        case VK_XBUTTON1: return T("Mouse 4");
        case VK_XBUTTON2: return T("Mouse 5");
        default: break;
    }
    wchar_t name[64] = {};
    LONG scan = LONG(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) << 16;
    if (cv::KeyExtended(vk)) scan |= 1 << 24;  // the arrows and the block above them, right Ctrl and Alt, numpad /
    if (!GetKeyNameTextW(scan, name, 64)) return F("Key {}", {std::to_string(vk)});
    return Utf8(name);
}

// an input's keys by their names, "K / Space"; "-" for none
std::string KeysName(const std::array<uint16_t, 2>& keys) {
    std::string out;
    for (uint16_t vk : keys)
        if (vk) out += (out.empty() ? "" : " / ") + KeyName(vk);
    return out.empty() ? "-" : out;
}

// the look: the game's own. Its menus are deep navy, a teal band along the top and steel-blue fog at the right; a
// page's name is on an orange banner, the choice on a slanted glossy green bar, a box framed in thin light blue; its
// title screen is the gold logo over a purple highlight, the menus' cursor a silver arrowhead. Palatino Linotype
// stands in for its serif. The logo and the crest are the player's own when there (Art). Settings save as they change.

float g_scale = 1;
ImFont* g_body = nullptr;     // Palatino 16.5, icons merged
ImFont* g_small = nullptr;    // Palatino 14.5, descriptions
ImFont* g_semi = nullptr;     // Palatino Bold 16.5, icons merged
ImFont* g_italic = nullptr;   // Palatino Bold Italic 18: the sidebar, buttons, chosen options
ImFont* g_head = nullptr;     // Palatino Bold Italic 30, a page's name on its banner
ImFont* g_hero = nullptr;     // Palatino Bold Italic 58, the title on the home page without the pack's logo
ImFont* g_heroSub = nullptr;  // Palatino Bold Italic 28
ImFont* g_button = nullptr;   // Palatino Bold Italic 26, Play

float S(float v) { return v * g_scale; }

ImU32 Rgb(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
// the menus' navy, their light blue frames, their white text
const ImU32 kBg = Rgb(0, 3, 18), kCard = Rgb(3, 12, 50, 232), kCardLo = Rgb(1, 6, 30, 232), kCardHi = Rgb(10, 26, 78);
const ImU32 kLine = Rgb(56, 130, 190), kLineHi = Rgb(132, 196, 236), kLineLo = Rgb(24, 52, 100);
const ImU32 kText = Rgb(242, 240, 232), kMuted = Rgb(142, 158, 186);
const ImU32 kTealHi = Rgb(92, 178, 172);
// the logo's gold and red, the banners' orange, the title screen's purple
const ImU32 kGoldHi = Rgb(255, 238, 176), kGoldLo = Rgb(150, 100, 34), kBlood = Rgb(184, 24, 28);
const ImU32 kOrange = Rgb(255, 166, 50), kOrangeLo = Rgb(238, 122, 20), kEmber = Rgb(230, 82, 74), kEmberLo = Rgb(204, 48, 72);
const ImU32 kPurple = Rgb(150, 50, 150);
// the menus' green, for what is chosen and the main action
const ImU32 kAccent = Rgb(34, 220, 64), kAccentHi = Rgb(120, 255, 140), kAccentLo = Rgb(8, 116, 30);
const ImU32 kGreen = Rgb(86, 234, 124), kRed = Rgb(242, 84, 72), kAmber = Rgb(252, 166, 66);
ImVec4 V(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }

ImVec2 operator+(ImVec2 a, ImVec2 b) { return {a.x + b.x, a.y + b.y}; }
ImVec2 operator-(ImVec2 a, ImVec2 b) { return {a.x - b.x, a.y - b.y}; }

#ifdef _WIN32
// Segoe Fluent / MDL2 icons, for status lines and the language
enum : uint32_t {
    kIconCheck = 0xE73E, kIconWindow = 0xE73F, kIconFullScreen = 0xE740, kIconGlobe = 0xE774, kIconWarn = 0xE7BA,
    kIconDisc = 0xE958,
};
const ImWchar kIconRanges[] = {0xE73E, 0xE740, 0xE774, 0xE774, 0xE7BA, 0xE7BA, 0xE958, 0xE958, 0};
#else
// Linux: the same icons from Material Icons (a release's fonts folder): check, window (fullscreen_exit), full screen,
// language, warning, album
enum : uint32_t {
    kIconCheck = 0xE5CA, kIconWindow = 0xE5D1, kIconFullScreen = 0xE5D0, kIconGlobe = 0xE894, kIconWarn = 0xE002,
    kIconDisc = 0xE019,
};
const ImWchar kIconRanges[] = {0xE002, 0xE002, 0xE019, 0xE019, 0xE5CA, 0xE5CA, 0xE5D0, 0xE5D1, 0xE894, 0xE894, 0};
#endif
// the letters of the launcher's languages: Latin with the accents of Portuguese, Spanish and Italian, Cyrillic, and
// dashes, quotes and the ellipsis
const ImWchar kTextRanges[] = {0x0020, 0x00FF, 0x0400, 0x045F, 0x2013, 0x2026, 0};

std::string Icon(uint32_t cp) {
    char s[5] = {};
    ImTextCharToUtf8(s, cp);
    return s;
}

void Text(ImFont* f, ImU32 col, const char* s) {
    ImGui::PushFont(f);
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextUnformatted(s);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

void Wrapped(ImFont* f, ImU32 col, const char* s) {
    ImGui::PushFont(f);
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextWrapped("%s", s);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

// an animated 0..1 per id, easing toward on
float Ease(ImGuiID id, bool on, float speed = 12) {
    ImGuiStorage* st = ImGui::GetStateStorage();
    float t = st->GetFloat(id, on ? 1.0f : 0.0f);
    float dt = ImGui::GetIO().DeltaTime;
    t += ((on ? 1.0f : 0.0f) - t) * std::min(1.0f, dt * speed);
    st->SetFloat(id, t);
    return t;
}

ImU32 Mix(ImU32 a, ImU32 b, float t) {
    ImVec4 x = V(a), y = V(b);
    return ImGui::ColorConvertFloat4ToU32({x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t, x.z + (y.z - x.z) * t, x.w + (y.w - x.w) * t});
}

// c with its alpha times a
ImU32 Fade(ImU32 c, float a) {
    float alpha = float((c >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(a, 0.0f, 1.0f);
    return (c & ~IM_COL32_A_MASK) | (ImU32(alpha + 0.5f) << IM_COL32_A_SHIFT);
}

// 0..1, the same for the same i: where a streak or a torn strip ends
float Hash01(int i) {
    float v = std::sin(float(i) * 12.9898f + 4.1414f) * 43758.5453f;
    return v - std::floor(v);
}

// text with a dark edge around it, as the game letters its menus
void Outlined(ImDrawList* dl, ImFont* f, ImVec2 p, ImU32 col, ImU32 edge, const char* s, float px = 1.5f,
              float size = 0) {
    size = size ? size : f->FontSize;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++)
            if (dx || dy) dl->AddText(f, size, p + ImVec2(S(px) * dx, S(px) * dy), edge, s);
    dl->AddText(f, size, p, col, s);
}

// text in the logo's gold, lit from above, its edge dark
void Gold(ImDrawList* dl, ImFont* f, ImVec2 p, const char* s) {
    Outlined(dl, f, p, Rgb(0, 0, 0, 0), Rgb(36, 18, 2, 230), s, 2);
    int v0 = dl->VtxBuffer.Size;
    dl->AddText(f, f->FontSize, p, IM_COL32_WHITE, s);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, p + ImVec2(0, f->FontSize * 0.25f),
                                                  p + ImVec2(0, f->FontSize * 0.95f), kGoldHi, kGoldLo);
}

// a quad shaded from its top edge to its bottom one: top left, top right, bottom right, bottom left
void Quad(ImDrawList* dl, ImVec2 tl, ImVec2 tr, ImVec2 br, ImVec2 bl, ImU32 top, ImU32 bottom) {
    ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(6, 4);
    ImDrawIdx i = ImDrawIdx(dl->_VtxCurrentIdx);
    for (int k : {0, 1, 2, 0, 2, 3}) dl->PrimWriteIdx(ImDrawIdx(i + k));
    dl->PrimWriteVtx(tl, uv, top);
    dl->PrimWriteVtx(tr, uv, top);
    dl->PrimWriteVtx(br, uv, bottom);
    dl->PrimWriteVtx(bl, uv, bottom);
}

// the menus' bar: its top edge leaning skew to the right, glossy, an edge drawn smooth
void Bar(ImDrawList* dl, ImVec2 a, ImVec2 b, float skew, ImU32 top, ImU32 bottom, ImU32 edge) {
    Quad(dl, {a.x + skew, a.y}, {b.x, a.y}, {b.x - skew, b.y}, {a.x, b.y}, top, bottom);
    float mid = a.y + (b.y - a.y) * 0.45f;
    Quad(dl, {a.x + skew, a.y}, {b.x, a.y}, {b.x - skew * 0.45f, mid}, {a.x + skew * 0.55f, mid}, Rgb(255, 255, 255, 64),
         Rgb(255, 255, 255, 8));
    dl->AddQuad({a.x + skew, a.y}, {b.x, a.y}, {b.x - skew, b.y}, {a.x, b.y}, edge, S(1));
}

// a soft light: col at c, nothing at r
void Glow(ImDrawList* dl, ImVec2 c, ImVec2 r, ImU32 col, int segments = 48) {
    ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    ImU32 edge = Fade(col, 0);
    dl->PrimReserve(segments * 3, segments + 1);
    ImDrawIdx base = ImDrawIdx(dl->_VtxCurrentIdx);
    dl->PrimWriteVtx(c, uv, col);
    for (int i = 0; i < segments; i++) {
        float t = 2 * IM_PI * float(i) / float(segments);
        dl->PrimWriteVtx({c.x + std::cos(t) * r.x, c.y + std::sin(t) * r.y}, uv, edge);
    }
    for (int i = 0; i < segments; i++) {
        dl->PrimWriteIdx(base);
        dl->PrimWriteIdx(ImDrawIdx(base + 1 + i));
        dl->PrimWriteIdx(ImDrawIdx(base + 1 + (i + 1) % segments));
    }
}

// a box as the game frames its messages: navy, a light blue line and a fainter one inside it, a point at each corner
void Box(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 top = kCard, ImU32 bottom = kCardLo, ImU32 line = kLine) {
    dl->AddRectFilledMultiColor(a, b, top, top, bottom, bottom);
    dl->AddRect(a, b, line);
    dl->AddRect(a + ImVec2(S(3), S(3)), b - ImVec2(S(3), S(3)), kLineLo);
    float d = S(3.5f);
    for (ImVec2 c : {a, ImVec2{b.x, a.y}, b, ImVec2{a.x, b.y}})
        dl->AddQuadFilled({c.x, c.y - d}, {c.x + d, c.y}, {c.x, c.y + d}, {c.x - d, c.y}, kLineHi);
}

// the menus' cursor: a silver arrowhead pointing right, its back at at
void Cursor(ImDrawList* dl, ImVec2 at, float len, float alpha = 1) {
    float hh = len * 0.3f;
    ImVec2 tip{at.x + len, at.y}, top{at.x, at.y - hh}, bottom{at.x, at.y + hh}, notch{at.x + len * 0.32f, at.y};
    dl->AddTriangleFilled(top, tip, notch, Fade(Rgb(238, 248, 248), alpha));
    dl->AddTriangleFilled(notch, tip, bottom, Fade(Rgb(112, 170, 178), alpha));
    dl->AddQuad(top, tip, bottom, notch, Fade(Rgb(10, 40, 52), alpha), S(1));
}

// a line fading out at both ends
void Rule(ImDrawList* dl, ImVec2 a, float w, ImU32 col) {
    float h = std::max(1.0f, S(1));
    dl->AddRectFilledMultiColor(a, {a.x + w * 0.5f, a.y + h}, Fade(col, 0), col, col, Fade(col, 0));
    dl->AddRectFilledMultiColor({a.x + w * 0.5f, a.y}, {a.x + w, a.y + h}, col, Fade(col, 0), Fade(col, 0), col);
}

// a page's banner, as the menus have theirs: orange burning out to ember red, drawn in strips that start and end
// unevenly as if torn, a white rule under it
void Banner(ImDrawList* dl, ImVec2 a, float w, float h) {
    float solid = w * 0.56f, warm = w * 0.78f;
    const int strips = 14;
    for (int i = 0; i < strips; i++) {
        float t0 = float(i) / strips, t1 = float(i + 1) / strips;
        float y0 = a.y + h * t0, y1 = a.y + h * t1;
        ImU32 o0 = Mix(kOrange, kOrangeLo, t0), o1 = Mix(kOrange, kOrangeLo, t1);
        ImU32 e0 = Mix(kEmber, kEmberLo, t0), e1 = Mix(kEmber, kEmberLo, t1);
        float x0 = a.x + S(5) * Hash01(i + 40), end = a.x + warm + (w - warm) * (0.3f + 0.7f * Hash01(i));
        dl->AddRectFilledMultiColor({x0, y0}, {a.x + solid, y1}, o0, o0, o1, o1);
        dl->AddRectFilledMultiColor({a.x + solid, y0}, {a.x + warm, y1}, o0, e0, e1, o1);
        dl->AddRectFilledMultiColor({a.x + warm, y0}, {end, y1}, e0, Fade(e0, 0), Fade(e1, 0), e1);
    }
    ImU32 white = Rgb(244, 244, 240, 230);
    float ry = a.y + h + S(3);
    dl->AddRectFilledMultiColor({a.x, ry}, {a.x + w * 0.92f, ry + S(2)}, white, Fade(white, 0), Fade(white, 0), white);
}

// controls that do nothing as the other settings stand (upscaling with anti-aliasing off): shown under a veil of the
// card's navy and not taken, a note under them saying what they need
bool g_off = false;
void BeginOff(bool off) {
    ImGui::BeginDisabled(off);
    g_off = off;
}
void EndOff() {
    ImGui::EndDisabled();
    g_off = false;
}
void Veil(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    if (g_off) dl->AddRectFilled(a - ImVec2(S(1), S(1)), b + ImVec2(S(1), S(1)), Rgb(2, 9, 38, 175));
}

// an on/off switch; true when flipped
// CV_LAUNCHER_STATE=<file>, for tests (tools/cvtest/launcher_test.py): where the controls are, a switch, list or
// slider by its id (a list's choices and a row of choices by their index after it: "mode.2"), a button by its words,
// a page of the sidebar as page.<n>, a status line as status:<its words>. A control named in <file>.click is clicked
// (activated, Marks::Click) at the next frame, and the file goes.
Marks g_marks("CV_LAUNCHER_STATE");

// <CV_LAUNCHER_STATE>.click's control clicked, once read
void TestClick() {
    static const std::string file = [] {
        const char* f = std::getenv("CV_LAUNCHER_STATE");
        return f ? std::string(f) + ".click" : std::string();
    }();
    std::error_code ec;
    if (file.empty() || !fs::exists(file, ec)) return;
    std::string name;
    std::getline(std::ifstream(file), name);
    if (g_marks.Click(name)) fs::remove(file, ec);
}

// <CV_LAUNCHER_STATE>.scroll there: the page shown scrolled to its end, once (in the page's window)
void TestScroll() {
    static const std::string file = [] {
        const char* f = std::getenv("CV_LAUNCHER_STATE");
        return f ? std::string(f) + ".scroll" : std::string();
    }();
    std::error_code ec;
    if (file.empty() || !fs::exists(file, ec)) return;
    ImGui::SetScrollY(ImGui::GetScrollMaxY());
    fs::remove(file, ec);
}

// Custom controls paint over the button. Keep ImGui's focus ring just outside their edges.
bool NavButton(const char* id, ImVec2 size, ImGuiButtonFlags flags = 0) {
    bool pressed = ImGui::InvisibleButton(id, size, flags);
    // A queued navigation activation can arrive after another setting disabled this row.
    if (g_off) return false;
    if (ImGui::IsItemFocused() && ImGui::IsItemVisible())
        ImGui::RenderNavHighlight(ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()), ImGui::GetItemID());
    return pressed;
}

bool Toggle(const char* id, bool& v) {
    ImVec2 size{S(46), S(22)};
    ImVec2 a = ImGui::GetCursorScreenPos();
    bool pressed = NavButton(id, size);
    g_marks.Mark(id);
    if (pressed) v = !v;
    float t = Ease(ImGui::GetItemID(), v);
    bool hover = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float r = size.y * 0.5f;
    dl->AddRectFilled(a, a + size, Rgb(2, 8, 32), r);
    if (t > 0.01f) {
        dl->AddRectFilled(a, a + size, Fade(Mix(kAccentLo, hover ? kAccentHi : kAccent, 0.55f), t), r);
        dl->AddRectFilled(a + ImVec2(S(4), S(2)), {a.x + size.x - S(4), a.y + size.y * 0.45f}, Rgb(255, 255, 255, int(60 * t)), r);
    }
    dl->AddRect(a, a + size, hover ? kLineHi : kLine, r);
    ImVec2 c{a.x + r + t * (size.x - 2 * r), a.y + r};
    dl->AddCircleFilled(c, r - S(4), Rgb(230, 236, 240), 24);
    dl->AddCircle(c, r - S(4), Rgb(16, 40, 60), 24);
    Veil(dl, a, a + size);
    return pressed;
}

// joined choices, the one taken on the menus' green bar
template <typename T>
bool Segmented(const char* id, T& value, const std::vector<T>& values, const std::vector<std::string>& names) {
    ImGui::PushID(id);
    float avail = ImGui::GetContentRegionAvail().x;
    float h = S(32), w = avail / float(values.size());
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, a + ImVec2(avail, h), Rgb(1, 5, 24));
    dl->AddRect(a, a + ImVec2(avail, h), kLineLo);
    bool changed = false;
    for (size_t i = 0; i < values.size(); i++) {
        ImVec2 p{a.x + w * float(i), a.y};
        ImGui::SetCursorScreenPos(p);
        ImGui::PushID(int(i));
        if (NavButton("seg", {w, h}) && !(values[i] == value)) {
            value = values[i];
            changed = true;
        }
        g_marks.Mark(std::string(id) + "." + std::to_string(i));
        bool on = values[i] == value, hover = ImGui::IsItemHovered();
        float t = Ease(ImGui::GetItemID(), on, 16);
        ImVec2 in{S(3), S(3)};
        if (t > 0.01f)
            Bar(dl, p + in, p + ImVec2(w, h) - in, S(7), Fade(hover ? kAccentHi : kAccent, t), Fade(kAccentLo, t),
                Fade(Rgb(0, 60, 14), t));
        else if (hover)
            dl->AddRectFilled(p + in, p + ImVec2(w, h) - in, Rgb(255, 255, 255, 14));
        // a name longer than its part, as some languages' are, a little smaller
        ImFont* f = on ? g_italic : g_semi;
        float size = f->FontSize, room = w - S(14);
        ImVec2 ts = f->CalcTextSizeA(size, FLT_MAX, 0, names[i].c_str());
        if (ts.x > room) {
            size *= std::max(0.72f, room / ts.x);
            ts = f->CalcTextSizeA(size, FLT_MAX, 0, names[i].c_str());
        }
        ImVec2 tp = p + ImVec2((w - ts.x) * 0.5f, (h - ts.y) * 0.5f);
        if (on) Outlined(dl, f, tp, kText, Rgb(0, 50, 12, 220), names[i].c_str(), 1, size);
        else dl->AddText(f, size, tp, hover ? kText : kMuted, names[i].c_str());
        ImGui::PopID();
    }
    Veil(dl, a, a + ImVec2(avail, h));
    ImGui::SetCursorScreenPos(a);
    ImGui::Dummy({avail, h});
    ImGui::PopID();
    return changed;
}

// a value along a track, the part up to it on the menus' green bar, the value's name on it; dragged, clicked, or
// stepped with the arrow keys while it has the focus
bool Slider(const char* id, uint32_t& value, uint32_t lo, uint32_t hi, const std::string& name) {
    ImGui::PushID(id);
    float avail = ImGui::GetContentRegionAvail().x, h = S(32);
    ImVec2 a = ImGui::GetCursorScreenPos();
    NavButton("track", {avail, h});
    g_marks.Mark(id);
    bool hover = ImGui::IsItemHovered(), changed = false;
    uint32_t v = std::clamp(value, lo, hi);
    if (!g_off && ImGui::IsItemActive() && ImGui::GetCurrentContext()->ActiveIdSource == ImGuiInputSource_Mouse) {
        float t = std::clamp((ImGui::GetIO().MousePos.x - a.x) / avail, 0.0f, 1.0f);
        v = lo + uint32_t(std::lround(t * float(hi - lo)));
    }
    if (!g_off && ImGui::IsItemFocused()) {
        // Keep horizontal navigation on the track, even at its ends. The keyboard can still fine-tune by one.
        bool left = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickLeft);
        bool right = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickRight);
        uint32_t step = left || right ? std::max(1u, (hi - lo) / 50) : 1;
        left |= ImGui::IsKeyPressed(ImGuiKey_LeftArrow);
        right |= ImGui::IsKeyPressed(ImGuiKey_RightArrow);
        if (left || right) {
            ImGui::NavMoveRequestCancel();
            if (left != right) v = left ? v - std::min(step, v - lo) : v + std::min(step, hi - v);
        }
    }
    if (v != value) {
        value = v;
        changed = true;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, a + ImVec2(avail, h), Rgb(1, 5, 24));
    dl->AddRect(a, a + ImVec2(avail, h), kLineLo);
    float t = hi > lo ? float(v - lo) / float(hi - lo) : 0.0f;
    ImVec2 in{S(3), S(3)};
    float right = std::max(avail * t, S(18));
    Bar(dl, a + in, a + ImVec2(right, h) - in, S(7), hover ? kAccentHi : kAccent, kAccentLo, Rgb(0, 60, 14));
    ImVec2 ts = g_italic->CalcTextSizeA(g_italic->FontSize, FLT_MAX, 0, name.c_str());
    Outlined(dl, g_italic, a + ImVec2((avail - ts.x) * 0.5f, (h - ts.y) * 0.5f), kText, Rgb(0, 50, 12, 220), name.c_str(), 1);
    Veil(dl, a, a + ImVec2(avail, h));
    ImGui::PopID();
    return changed;
}

template <typename T>
void Combo(const char* id, T& value, const std::vector<T>& values, const std::vector<std::string>& names) {
    size_t cur = 0;
    for (size_t i = 0; i < values.size(); i++)
        if (values[i] == value) cur = i;
    ImGui::SetNextItemWidth(-FLT_MIN);
    std::string name = id + (id[0] == '#' && id[1] == '#' ? 2 : 0);
    bool open = ImGui::BeginCombo(id, names[cur].c_str());
    g_marks.Mark(name);
    if (open) {
        for (size_t i = 0; i < values.size(); i++) {
            if (ImGui::Selectable(names[i].c_str(), i == cur) && !g_off) value = values[i];
            g_marks.Mark(name + "." + std::to_string(i));
            if (i == cur) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
}

// Primary: the menus' green bar; Secondary: their grey one; Ghost: words, lit purple under the pointer
enum class Kind { Primary, Secondary, Ghost };

bool Button(const char* label, ImVec2 size, Kind kind = Kind::Secondary, ImFont* font = nullptr) {
    font = font ? font : g_italic;
    ImVec2 ts = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0, label);
    if (size.y == 0) size.y = S(38);
    if (size.x == 0) size.x = ts.x + S(40) + size.y * 0.6f;
    if (size.x < 0) size.x = ImGui::GetContentRegionAvail().x;
    ImVec2 a = ImGui::GetCursorScreenPos();
    bool pressed = NavButton(label, size);
    g_marks.Mark(label);
    bool disabled = ImGui::GetItemFlags() & ImGuiItemFlags_Disabled;
    float hv = Ease(ImGui::GetItemID(), ImGui::IsItemHovered() && !disabled, 14);
    bool held = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float skew = size.y * 0.3f;
    ImU32 top = 0, bottom = 0, edge = Rgb(0, 0, 0, 170), text_col = kText;
    switch (kind) {
        case Kind::Primary:
            top = Mix(kAccent, kAccentHi, hv * 0.5f);
            bottom = Mix(kAccentLo, kAccent, hv * 0.35f);
            edge = Rgb(0, 54, 12, 230);
            break;
        case Kind::Secondary:
            top = Mix(Rgb(84, 92, 96), Rgb(110, 120, 126), hv);
            bottom = Mix(Rgb(38, 42, 48), Rgb(52, 58, 66), hv);
            break;
        default: text_col = Mix(kMuted, kText, hv); break;
    }
    if (held && kind != Kind::Ghost) {
        top = Mix(top, bottom, 0.5f);
        bottom = Mix(bottom, Rgb(0, 0, 0), 0.3f);
    }
    if (disabled) {
        top = Rgb(48, 52, 58);
        bottom = Rgb(30, 32, 38);
        text_col = Rgb(118, 122, 132);
    }
    if (kind == Kind::Primary && !disabled)  // a green light under the main action
        Glow(dl, a + ImVec2(size.x * 0.5f, size.y * 0.5f), {size.x * 0.62f, size.y * 1.1f}, Rgb(34, 220, 64, int(26 + 40 * hv)));
    if (kind != Kind::Ghost) {
        Bar(dl, a, a + size, skew, top, bottom, disabled ? Rgb(0, 0, 0, 120) : edge);
    } else if (hv > 0.01f) {
        ImU32 p = Fade(kPurple, 0.55f * hv);
        dl->AddRectFilledMultiColor(a, a + size, Fade(p, 0), p, p, Fade(p, 0));
    }
    ImVec2 tp = a + ImVec2((size.x - ts.x) * 0.5f, (size.y - ts.y) * 0.5f);
    if (kind == Kind::Ghost) dl->AddText(font, font->FontSize, tp, text_col, label);
    else Outlined(dl, font, tp, text_col, disabled ? Rgb(0, 0, 0, 90) : edge, label);
    return pressed && !disabled;
}

// a box framed as the game frames its messages; its contents laid out inside
void BeginCard(const char* id, float pad_y = 0) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {S(22), pad_y ? pad_y : S(18)});
    ImGui::BeginChild(id, {0, 0}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding |
                                    ImGuiChildFlags_NavFlattened);
}
void EndCard() {
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    // the frame on the page's draw list, which ImGui draws before the card's own
    Box(ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    ImGui::Dummy({0, S(6)});
}

// a setting: title and description at the left, its control in the column at the right
bool BeginSetting(const char* title, const char* desc, bool first = false) {
    if (!first) {
        Rule(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), ImGui::GetContentRegionAvail().x, kLine);
        ImGui::Dummy({0, S(7)});
    }
    float control = S(300);
    float w = ImGui::GetContentRegionAvail().x - control - S(24);
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    Text(g_semi, kText, title);
    if (desc) Wrapped(g_small, kMuted, desc);
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    float text_h = ImGui::GetItemRectSize().y;
    ImGui::SameLine(ImGui::GetContentRegionMax().x - control);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max(0.0f, (text_h - S(32)) * 0.5f));
    ImGui::BeginGroup();
    return true;
}
void EndSetting() {
    ImGui::EndGroup();
    ImGui::Dummy({0, S(4)});
}

// a setting with many choices: title and description across the card, its control under them across it too
void BeginWideSetting(const char* title, const char* desc, bool first = false) {
    if (!first) {
        Rule(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), ImGui::GetContentRegionAvail().x, kLine);
        ImGui::Dummy({0, S(7)});
    }
    Text(g_semi, kText, title);
    if (desc) Wrapped(g_small, kMuted, desc);
    ImGui::Dummy({0, S(4)});
    ImGui::BeginGroup();
}

// a switch at the right end of the control column
void ToggleRight(const char* id, bool& v) {
    ImGui::SetCursorPosX(ImGui::GetContentRegionMax().x - S(46));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + S(5));
    Toggle(id, v);
}

// a line under a setting's control, in its column: what the choice does, or what it needs (amber)
void ControlNote(ImU32 col, const std::string& s) {
    ImGui::Dummy({0, S(1)});
    Wrapped(g_small, col, s.c_str());
}

// the name of the cards under it, in the band's teal
void Section(const char* s) {
    ImGui::Dummy({0, S(4)});
    Text(g_small, kTealHi, s);
    ImGui::Dummy({0, S(1)});
}

// a page's name on its banner, what it is for under it
void PageTitle(const char* title, const char* desc) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a = ImGui::GetCursorScreenPos();
    float w = std::min(ImGui::GetContentRegionAvail().x, S(620)), h = S(42);
    Banner(dl, a, w, h);
    Outlined(dl, g_head, {a.x + S(18), a.y + (h - g_head->FontSize) * 0.5f}, kText, Rgb(80, 26, 4, 235), title);
    ImGui::Dummy({w, h + S(12)});
    if (desc) Wrapped(g_body, kMuted, desc);
    ImGui::Dummy({0, S(10)});
}

// a small heading in the band's teal
void Label(const char* s) {
    Text(g_small, kTealHi, s);
}

// a sidebar entry: the chosen one on the title screen's purple highlight, the menus' cursor at it
bool NavItem(const char* label, bool selected) {
    ImVec2 size{ImGui::GetContentRegionAvail().x, S(38)};
    ImVec2 a = ImGui::GetCursorScreenPos();
    bool pressed = NavButton(label, size);
    float hv = Ease(ImGui::GetItemID(), ImGui::IsItemHovered(), 14);
    float on = Ease(ImGui::GetItemID() + 1, selected, 14);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float y0 = a.y + S(5), y1 = a.y + size.y - S(5);
    float lit = std::max(0.85f * on, 0.35f * hv);
    if (lit > 0.01f) {
        ImU32 p = Fade(kPurple, lit);
        dl->AddRectFilledMultiColor({a.x + S(20), y0}, {a.x + size.x, y1}, p, Fade(p, 0), Fade(p, 0), p);
    }
    if (on > 0.01f) Cursor(dl, {a.x + S(2) - S(8) * (1 - on), (y0 + y1) * 0.5f}, S(20), on);
    ImVec2 p{a.x + S(30), a.y + (size.y - g_italic->FontSize) * 0.5f};
    if (selected) Outlined(dl, g_italic, p, kText, Rgb(40, 0, 40, 200), label, 1);
    else dl->AddText(g_italic, g_italic->FontSize, p, Mix(kMuted, kText, hv), label);
    return pressed;
}

// a status line: coloured icon and text
// wrap: where its words end, across the card (0 its right edge), for a row with buttons at its right
void Status(uint32_t icon, ImU32 col, const std::string& text, float wrap = 0.0f) {
    ImGui::PushFont(g_semi);
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextUnformatted(Icon(icon).c_str());
    ImGui::PopStyleColor();
    ImGui::SameLine(0, S(10));
    ImGui::PushTextWrapPos(wrap);  // a long line (some languages') wraps under itself, not out of its card
    ImGui::TextUnformatted(text.c_str());
    g_marks.Mark("status:" + text);
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
}

// A row's words (Status) with a button or a switch at the row's right: they end before it (end, across the card) and
// go on under themselves, their lines' middle at the row's (y its top, row its height). The row's end across the
// card's height: lower than y + row for more lines than fit it. Before, a long line (in most languages) went on under
// the button
float RowStatus(uint32_t icon, ImU32 col, const std::string& text, float y, float row, float end) {
    float x = ImGui::GetCursorPosX() + g_semi->CalcTextSizeA(g_semi->FontSize, FLT_MAX, 0, Icon(icon).c_str()).x + S(10);
    end = (std::max)(end, x + S(60));
    float h = g_semi->CalcTextSizeA(g_semi->FontSize, FLT_MAX, end - x, text.c_str()).y;
    ImGui::SetCursorPosY(y + (std::max)(0.0f, (row - h) * 0.5f));
    Status(icon, col, text, end);
    return (std::max)(y + row, ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y + ImGui::GetScrollY());
}

// a keyboard key drawn as a keycap
void Keycap(const char* key) {
    ImGui::PushFont(g_semi);
    ImVec2 ts = ImGui::CalcTextSize(key);
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImVec2 size{ts.x + S(18), ts.y + S(6)};
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a + ImVec2(0, S(2)), a + size + ImVec2(0, S(2)), Rgb(0, 2, 12));
    dl->AddRectFilledMultiColor(a, a + size, kCardHi, kCardHi, Rgb(4, 14, 50), Rgb(4, 14, 50));
    dl->AddRect(a, a + size, kLine);
    dl->AddText(a + ImVec2(S(9), S(3)), kText, key);
    ImGui::Dummy(size + ImVec2(0, S(2)));
    ImGui::PopFont();
}

// the menus' backdrop under everything: navy darkening upward, steel-blue fog and its streaks at the right, a teal
// band along the top of the pages from left on
void Backdrop(ImDrawList* dl, ImVec2 size, float left) {
    dl->AddRectFilledMultiColor({0, 0}, size, Rgb(0, 1, 10), Rgb(0, 1, 10), Rgb(0, 8, 38), Rgb(0, 8, 38));
    Glow(dl, {size.x * 1.02f, size.y * 0.58f}, {size.x * 0.46f, size.y * 0.52f}, Rgb(72, 88, 112, 84));
    Glow(dl, {size.x * 0.9f, size.y * 0.22f}, {size.x * 0.3f, size.y * 0.2f}, Rgb(90, 104, 126, 40));
    for (int i = 0; i < 30; i++) {
        float y = size.y * (0.1f + 0.85f * Hash01(i * 3 + 1));
        float x0 = size.x * (0.42f + 0.4f * Hash01(i * 3 + 2));
        float th = S(1 + 3 * Hash01(i * 3 + 3));
        ImU32 c = Rgb(124, 140, 162, int(8 + 30 * Hash01(i * 7 + 5)));
        dl->AddRectFilledMultiColor({x0, y}, {size.x, y + th}, Fade(c, 0), c, c, Fade(c, 0));
    }
    float bh = S(16);
    dl->AddRectFilledMultiColor({left, 0}, {size.x, bh}, Rgb(14, 54, 56), Rgb(32, 98, 96), Rgb(18, 64, 64), Rgb(8, 34, 36));
    // its ornament: a point every so often, scrolls either side of it
    ImU32 orn = Rgb(84, 164, 158, 120);
    for (float x = left + S(24); x < size.x; x += S(48)) {
        float c = bh * 0.5f, d = S(3.5f);
        dl->AddQuadFilled({x, c - d}, {x + d, c}, {x, c + d}, {x - d, c}, orn);
        dl->AddBezierCubic({x + S(6), c}, {x + S(12), c - S(6)}, {x + S(18), c + S(6)}, {x + S(24), c}, orn, S(1));
        dl->AddBezierCubic({x - S(6), c}, {x - S(12), c - S(6)}, {x - S(18), c + S(6)}, {x - S(24), c}, orn, S(1));
    }
    dl->AddRectFilled({left, bh}, {size.x, bh + S(1)}, Rgb(104, 192, 186, 150));
}

void Style() {
    ImGuiStyle& st = ImGui::GetStyle();
    ImGui::StyleColorsDark(&st);
    st.WindowRounding = 0;
    st.ChildRounding = 0;
    st.FrameRounding = 2;
    st.PopupRounding = 2;
    st.GrabRounding = 2;
    st.ScrollbarRounding = 2;
    st.WindowBorderSize = 0;
    st.ChildBorderSize = 1;
    st.FrameBorderSize = 1;
    st.PopupBorderSize = 1;
    st.WindowPadding = {0, 0};
    st.FramePadding = {12, 7};
    st.ItemSpacing = {10, 8};
    st.ScrollbarSize = 10;
    ImVec4* c = st.Colors;
    c[ImGuiCol_WindowBg] = {0, 0, 0, 0};
    c[ImGuiCol_Text] = V(kText);
    c[ImGuiCol_TextDisabled] = V(kMuted);
    c[ImGuiCol_PopupBg] = V(Rgb(2, 10, 42, 250));
    c[ImGuiCol_Border] = V(kLine);
    c[ImGuiCol_FrameBg] = V(Rgb(1, 5, 24));
    c[ImGuiCol_FrameBgHovered] = V(kCardHi);
    c[ImGuiCol_FrameBgActive] = V(kCardHi);
    c[ImGuiCol_Button] = V(kCardHi);
    c[ImGuiCol_ButtonHovered] = V(Rgb(20, 44, 110));
    c[ImGuiCol_ButtonActive] = V(kCard);
    c[ImGuiCol_Header] = V(Fade(kPurple, 0.6f));
    c[ImGuiCol_HeaderHovered] = V(Fade(kPurple, 0.35f));
    c[ImGuiCol_HeaderActive] = V(Fade(kPurple, 0.8f));
    c[ImGuiCol_CheckMark] = V(kAccent);
    c[ImGuiCol_PlotHistogram] = V(kAccent);
    c[ImGuiCol_NavHighlight] = V(kLineHi);
    c[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0};
    c[ImGuiCol_ScrollbarGrab] = V(Rgb(30, 62, 110));
    c[ImGuiCol_ScrollbarGrabHovered] = V(kLine);
    c[ImGuiCol_TableRowBg] = {0, 0, 0, 0};
    c[ImGuiCol_TableRowBgAlt] = {0, 0, 0, 0};
    st.ScaleAllSizes(g_scale);
}

void Fonts() {
    ImGuiIO& io = ImGui::GetIO();
    std::error_code ec;
#ifdef _WIN32
    auto path = [&](std::initializer_list<const char*> names) -> std::string {
        for (const char* n : names) {
            std::string p = std::string("C:\\Windows\\Fonts\\") + n;
            if (fs::exists(p, ec)) return p;
        }
        return {};
    };
    // Palatino Linotype, else Georgia: Windows has both
    std::string regular = path({"pala.ttf", "georgia.ttf", "segoeui.ttf"});
    std::string bold = path({"palab.ttf", "georgiab.ttf", "seguisb.ttf"});
    std::string italic = path({"palabi.ttf", "georgiaz.ttf", "seguisb.ttf"});
    std::string icons = path({"SegoeIcons.ttf", "segmdl2.ttf"});
#else
    // Linux: the fonts folder beside the launcher (a release's: URW's P052, a Palatino with the Cyrillic letters, and
    // Material Icons), else the system's P052, else its serif (TeX Gyre Pagella has no Cyrillic: Russian showed ?)
    auto path = [&](std::initializer_list<const char*> names) -> std::string {
        for (const char* n : names) {
            for (fs::path dir : {ExeDir() / "fonts", fs::path("/usr/share/fonts/opentype/urw-base35"),
                                 fs::path("/usr/share/fonts/urw-base35"),
                                 fs::path("/usr/share/fonts/truetype/dejavu"), fs::path("/usr/share/fonts/TTF"),
                                 fs::path("/usr/share/fonts/dejavu-serif-fonts"), fs::path("/usr/share/fonts/truetype/noto")})
                if (fs::exists(dir / n, ec)) return (dir / n).string();
        }
        return {};
    };
    std::string regular = path({"P052-Roman.otf", "DejaVuSerif.ttf", "NotoSerif-Regular.ttf"});
    std::string bold = path({"P052-Bold.otf", "DejaVuSerif-Bold.ttf", "NotoSerif-Bold.ttf"});
    std::string italic = path({"P052-BoldItalic.otf", "DejaVuSerif-BoldItalic.ttf", "NotoSerif-BoldItalic.ttf"});
    std::string icons = path({"MaterialIcons-Regular.ttf"});
#endif
    // the title's fonts write only its own words, in Latin letters: the rest every language's
    auto load = [&](const std::string& file, float size, bool with_icons, const ImWchar* ranges = kTextRanges) -> ImFont* {
        if (file.empty()) return io.Fonts->AddFontDefault();
        ImFont* f = io.Fonts->AddFontFromFileTTF(file.c_str(), size * g_scale, nullptr, ranges);
        if (with_icons && !icons.empty()) {
            ImFontConfig cfg;
            cfg.MergeMode = true;
            cfg.GlyphOffset = {0, S(2)};
            io.Fonts->AddFontFromFileTTF(icons.c_str(), size * g_scale, &cfg, kIconRanges);
        }
        return f;
    };
    g_body = load(regular, 16.5f, true);
    g_small = load(regular, 14.5f, false);
    g_semi = load(bold, 16.5f, true);
    g_italic = load(italic, 18, false);
    g_head = load(italic, 30, false);
    g_hero = load(italic, 58, false, nullptr);
    g_heroSub = load(italic, 28, false, nullptr);
    g_button = load(italic, 26, false);
}

#ifdef _WIN32
float g_font_scale = 0;  // the scale the fonts were last made at

// the scale the window gives: the layout at 100% fitted into the window's size, at its monitor's DPI
float FitScale() {
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    float dpi = WindowDpi(g_hwnd);
    float zoom = std::min(float(rc.right - rc.left) / (kBaseW * dpi), float(rc.bottom - rc.top) / (kBaseH * dpi));
    return dpi * std::clamp(zoom, kMinZoom, 4.0f);
}

// before a frame: the style and the fonts at the scale the window's size gives. While an edge is being dragged the
// fonts are only stretched to it; they are made anew at that size once the window stops (sharp at every size)
void Rescale() {
    float want = FitScale();
    bool fonts = std::fabs(want - g_font_scale) > 0.001f && !g_sizing;
    if (std::fabs(want - g_scale) < 0.001f && !fonts) return;
    g_scale = want;
    ImGui::GetStyle() = ImGuiStyle();
    Style();
    ImGuiIO& io = ImGui::GetIO();
    if (fonts) {
        io.Fonts->Clear();
        Fonts();
        ImGui_ImplDX11_InvalidateDeviceObjects();  // the font texture made again at the next frame
        g_font_scale = want;
    }
    io.FontGlobalScale = g_scale / g_font_scale;
}
#endif

// --list-gpus: the graphics cards the launcher offers, a line each: d3d12 (Vulkan on Linux) or none, then the name,
// as the game takes it in its gpu setting
int ListGpus() {
    for (const Gpu& g : Gpus())
        std::printf("%s %s%s\n", g.d3d12 ? "d3d12" : "none", g.name.c_str(), g.software ? " (software)" : "");
    std::fflush(stdout);
    return 0;
}

// --check-fonts: every letter of every phrase in every language, as each font that writes them has it (a font without
// a language's letters, or kTextRanges without them, shows ? for them); the title's fonts write only Latin words.
// Prints what is missing, and is 0 with nothing missing.
int CheckFonts() {
    ImGui::CreateContext();
    g_scale = 1;
    Fonts();
    ImGui::GetIO().Fonts->Build();
    std::vector<std::pair<std::string, int>> texts;  // a phrase, its language
    for (const words::Row& r : words::kRows)
        for (int l = 0; l < words::kLangs; l++) texts.push_back({r.text[l], l});
    for (int l = 0; l < words::kLangs; l++) {
        texts.push_back({words::kLanguages[l].name, l});
        words::g_lang = l;
        for (size_t n : {1, 2, 5}) texts.push_back({words::Pictures(n), l});
    }
    const std::pair<const char*, ImFont*> fonts[] = {{"body", g_body},     {"small", g_small}, {"semi", g_semi},
                                                     {"italic", g_italic}, {"head", g_head},   {"button", g_button}};
    int missing = 0;
    for (const auto& [role, f] : fonts) {
        std::vector<ImWchar> seen;  // a letter reported once per font
        for (const auto& [text, lang] : texts) {
            for (const char* s = text.c_str(); *s;) {
                unsigned c = 0;
                s += ImTextCharFromUtf8(&c, s, nullptr);
                if (c < 0x20 || f->FindGlyphNoFallback(ImWchar(c)) ||
                    std::find(seen.begin(), seen.end(), ImWchar(c)) != seen.end())
                    continue;
                seen.push_back(ImWchar(c));
                char ch[5] = {};
                ImTextCharToUtf8(ch, c);
                std::printf("missing U+%04X %s in the %s font (%s), as in %s \"%s\"\n", c, ch, role, f->GetDebugName(),
                            words::kLanguages[lang].code, text.c_str());
                missing++;
            }
        }
    }
    std::printf("%d letters missing\n", missing);
    std::fflush(stdout);
    ImGui::DestroyContext();
    return missing ? 1 : 0;
}

// a picture the launcher shows: a texture of its own
struct Picture {
#ifdef _WIN32
    ID3D11ShaderResourceView* view = nullptr;
#else
    void* view = nullptr;  // Linux: an OpenGL texture's name, as ImGui takes it
#endif
    float w = 0, h = 0;
    void Release() {
#ifdef _WIN32
        if (view) view->Release();
#else
        if (view) {
            GLuint tex = GLuint(reinterpret_cast<uintptr_t>(view));
            glDeleteTextures(1, &tex);
        }
#endif
        *this = {};
    }
};

// px: BGRA with straight alpha, as ImGui blends, the top row first
Picture Upload(const std::vector<uint8_t>& px, uint32_t w, uint32_t h) {
    Picture p;
#ifndef _WIN32
    std::vector<uint8_t> rgba = px;
    for (size_t i = 0; i + 3 < rgba.size(); i += 4) std::swap(rgba[i], rgba[i + 2]);
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, GLsizei(w), GLsizei(h), 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    p.view = reinterpret_cast<void*>(uintptr_t(tex));
    p.w = float(w);
    p.h = float(h);
    return p;
#else
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w;
    d.Height = h;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_IMMUTABLE;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{px.data(), w * 4, 0};
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(g_dev->CreateTexture2D(&d, &init, &tex))) return p;
    if (SUCCEEDED(g_dev->CreateShaderResourceView(tex, nullptr, &p.view))) {
        p.w = float(w);
        p.h = float(h);
    }
    tex->Release();
    return p;
#endif
}

#ifndef _WIN32
// Linux: premultiplied BGRA w x h to tw x th, each pixel the mean of the source area it covers (WIC's Fant scaler)
std::vector<uint8_t> Shrink(const uint8_t* px, uint32_t pitch, uint32_t w, uint32_t h, uint32_t tw, uint32_t th) {
    std::vector<uint8_t> out(size_t(tw) * th * 4);
    for (uint32_t y = 0; y < th; y++) {
        uint32_t y0 = uint32_t(uint64_t(y) * h / th), y1 = std::max(y0 + 1, uint32_t(uint64_t(y + 1) * h / th));
        for (uint32_t x = 0; x < tw; x++) {
            uint32_t x0 = uint32_t(uint64_t(x) * w / tw), x1 = std::max(x0 + 1, uint32_t(uint64_t(x + 1) * w / tw));
            uint64_t sum[4] = {};
            for (uint32_t sy = y0; sy < y1; sy++)
                for (uint32_t sx = x0; sx < x1; sx++)
                    for (int k = 0; k < 4; k++) sum[k] += px[size_t(sy) * pitch + sx * 4 + k];
            uint64_t n = uint64_t(y1 - y0) * (x1 - x0);
            for (int k = 0; k < 4; k++) out[(size_t(y) * tw + x) * 4 + k] = uint8_t((sum[k] + n / 2) / n);
        }
    }
    return out;
}
#endif

// a picture's pixels, 8 bit BGRA: PNG, or DDS with BC1 to BC3 blocks, as a texture pack has them; through WIC on
// Windows, on Linux stb's PNG and the SDK's DDS reader (linux/image.h)
bool ReadPicture(const fs::path& file, std::vector<uint8_t>& px, uint32_t& w, uint32_t& h) {
#ifndef _WIN32
    std::wstring ext = file.extension().wstring();
    std::transform(ext.begin(), ext.end(), ext.begin(), towlower);
    if (ext == L".dds") {
        std::ifstream in(file, std::ios::binary);
        if (!in) return false;
        std::vector<uint8_t> data{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        return linuximage::ReadDds(data, px, w, h);
    }
    return linuximage::ReadFile(file, px, w, h);
#else
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmapDecoder> dec;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> conv;
    UINT cw = 0, ch = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) ||
        FAILED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) ||
        FAILED(dec->GetFrame(0, &frame)) || FAILED(wic->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                WICBitmapPaletteTypeCustom)) ||
        FAILED(conv->GetSize(&cw, &ch)))
        return false;
    px.assign(size_t(cw) * ch * 4, 0);
    if (FAILED(conv->CopyPixels(nullptr, cw * 4, UINT(px.size()), px.data()))) return false;
    w = cw;
    h = ch;
    return true;
#endif
}

// the HD texture pack's title logo: cut to its letters (its alpha the PS2's, 128 opaque) and shrunk to at most max_w
// wide, premultiplied while it is scaled so that its edges keep their colour
Picture LoadLogo(const fs::path& file, uint32_t max_w) {
#ifndef _WIN32
    std::vector<uint8_t> px;
    uint32_t w = 0, h = 0;
    if (!ReadPicture(file, px, w, h)) return {};  // a .dds pack's logo too
#else
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmapDecoder> dec;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> conv;
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) ||
        FAILED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) ||
        FAILED(dec->GetFrame(0, &frame)) || FAILED(wic->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                WICBitmapPaletteTypeCustom)) ||
        FAILED(conv->GetSize(&w, &h)))
        return {};
    std::vector<uint8_t> px(size_t(w) * h * 4);
    if (FAILED(conv->CopyPixels(nullptr, w * 4, UINT(px.size()), px.data()))) return {};
#endif
    UINT x0 = w, y0 = h, x1 = 0, y1 = 0;
    for (UINT y = 0; y < h; y++)
        for (UINT x = 0; x < w; x++) {
            uint8_t* p = &px[(size_t(y) * w + x) * 4];
            unsigned a = std::min(255u, p[3] * 2u);
            for (int k = 0; k < 3; k++) p[k] = uint8_t(p[k] * a / 255);
            p[3] = uint8_t(a);
            if (a > 24) {
                x0 = std::min(x0, x);
                y0 = std::min(y0, y);
                x1 = std::max(x1, x);
                y1 = std::max(y1, y);
            }
        }
    if (x1 <= x0 || y1 <= y0) return {};
    UINT cw = x1 - x0 + 1, ch = y1 - y0 + 1, tw = std::min(cw, max_w), th = UINT(uint64_t(ch) * tw / cw);
    size_t at = (size_t(y0) * w + x0) * 4;
#ifndef _WIN32
    std::vector<uint8_t> out = Shrink(&px[at], w * 4, cw, ch, tw, th);
#else
    ComPtr<IWICBitmap> cut;
    ComPtr<IWICBitmapScaler> sc;
    std::vector<uint8_t> out(size_t(tw) * th * 4);
    if (FAILED(wic->CreateBitmapFromMemory(cw, ch, GUID_WICPixelFormat32bppPBGRA, w * 4, UINT(px.size() - at), &px[at], &cut)) ||
        FAILED(wic->CreateBitmapScaler(&sc)) || FAILED(sc->Initialize(cut.Get(), tw, th, WICBitmapInterpolationModeFant)) ||
        FAILED(sc->CopyPixels(nullptr, tw * 4, UINT(out.size()), out.data())))
        return {};
#endif
    for (size_t i = 0; i < out.size(); i += 4)
        if (out[i + 3])
            for (int k = 0; k < 3; k++) out[i + k] = uint8_t(std::min(255u, out[i + k] * 255u / out[i + 3]));
    return Upload(out, tw, th);
}

// the crest the build put in the launcher's icon (resource 1), at its largest; none in a release (MakeCrest then)
Picture LoadCrest() {
#ifndef _WIN32
    return {};  // Linux: an executable has no icon resource
#else
    HICON icon = HICON(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 256, 256, 0));
    if (!icon) return {};
    Picture p;
    ICONINFO ii{};
    if (GetIconInfo(icon, &ii)) {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = 256;
        bi.bmiHeader.biHeight = -256;  // the top row first
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        std::vector<uint8_t> px(256 * 256 * 4);
        HDC dc = GetDC(nullptr);
        if (ii.hbmColor && GetDIBits(dc, ii.hbmColor, 0, 256, px.data(), &bi, DIB_RGB_COLORS) == 256) p = Upload(px, 256, 256);
        ReleaseDC(nullptr, dc);
        if (ii.hbmColor) DeleteObject(ii.hbmColor);
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
    }
    DestroyIcon(icon);
    return p;
#endif
}

// the launcher window's icon (the taskbar's, the title bar's) from the crest made from the player's files, for a
// launcher without one of its own (a release, Linux)
void SetWindowIcon(const std::vector<uint8_t>& px, int size) {
#ifdef _WIN32
    static HICON big = nullptr, little = nullptr;
    HICON old_big = big, old_little = little;
    app::icon::Set(g_hwnd, px, size, &big, &little);
    if (old_big) DestroyIcon(old_big);
    if (old_little) DestroyIcon(old_little);
#else
    std::vector<uint8_t> copy = px;
    SDL_Surface* s = SDL_CreateSurfaceFrom(size, size, SDL_PIXELFORMAT_BGRA32, copy.data(), size * 4);
    if (!s) return;
    SDL_SetWindowIcon(g_window, s);
    SDL_DestroySurface(s);
#endif
}

// a progress bar with its text still, in its middle: ImGui's own moves the text along with the fill
void Progress(float fraction, ImVec2 size, const char* text) {
    ImGui::ProgressBar(fraction, size, "");
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax(), t = ImGui::CalcTextSize(text);
    ImGui::GetWindowDrawList()->AddText({a.x + (b.x - a.x - t.x) * 0.5f, a.y + (b.y - a.y - t.y) * 0.5f},
                                        ImGui::GetColorU32(ImGuiCol_Text), text);
}

// the crest made from the player's own files, for a launcher without the icon (Linux, a release): as the build makes
// the icon (src/common/crest.h), the HD pack's picture of it in its ring of runes, else the xbe's title image (assets'
// default.xbe, or a disc image's); at the icon's largest size, 256. None without either. bgra: its pixels too, for the
// window's icon
Picture MakeCrest(const Files& f, std::vector<uint8_t>* bgra = nullptr) {
    try {
        crest::Image art;
        std::vector<uint8_t> px;
        uint32_t w = 0, h = 0;
        if (!f.crest.empty() && ReadPicture(f.crest, px, w, h)) {
            crest::Image c = crest::FromPicture(px, w, h, f.crest.string());
            crest::Image r;
            bool runes = !f.runes.empty() && ReadPicture(f.runes, px, w, h);
            if (runes) {
                r = crest::FromPicture(px, w, h, f.runes.string());
                if (r.w != c.w) r = crest::Resize(r, c.w);
            }
            art = crest::FromPack(c, runes ? &r : nullptr);
        } else if (!f.title.empty()) {
            std::vector<uint8_t> xbe;
            if (f.title.filename() == kXbe) {
                std::ifstream in(f.title, std::ios::binary);
                xbe.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            } else {
                kernel::Disc disc;
                std::string error;
                if (!disc.Open(f.title, error) || !disc.Load(kXbe, xbe)) return {};
            }
            crest::Image t = crest::Decode(crest::TitleImage(xbe));
            art = crest::FromTitle(t);
        } else {
            return {};
        }
        if (art.w != 256) art = crest::Resize(art, 256);
        std::vector<uint8_t> out = crest::Bgra(art);
        if (bgra) *bgra = out;
        return Upload(out, 256, 256);
    } catch (const std::string&) {
        return {};
    }
}

// the pages, in the sidebar's order
enum Page : int { kHome, kDisplay, kGraphics, kView, kTextures, kGame, kControls, kFiles, kPageCount };

// the Graphics page's quality presets: anti-aliasing (on keeps the kind chosen), upscaling and ambient occlusion
// together. Original is the Xbox's picture; anti-aliasing off, the others do nothing, so off is Original whatever
// they are
struct Preset {
    uint32_t aa, upscaling, ao;
};
constexpr Preset kPresets[] = {{0, 0, 0}, {1, 3, 0}, {1, 2, 1}, {1, 0, 1}, {1, 0, 2}};
enum : int { kOriginal, kLow, kMedium, kHigh, kUltra, kCustom = -1 };

int PresetOf(const Settings& s) {
    if (!s.antialiasing) return kOriginal;
    for (int i = kLow; i <= kUltra; i++)
        if (s.upscaling == kPresets[i].upscaling && s.ambient_occlusion == kPresets[i].ao) return i;
    return kCustom;
}

void SetPreset(Settings& s, int p) {
    s.antialiasing = kPresets[p].aa ? std::max(s.antialiasing, 1u) : 0;
    s.upscaling = kPresets[p].upscaling;
    s.ambient_occlusion = kPresets[p].ao;
}

const char* PresetName(int p) {
    switch (p) {
        case kOriginal: return T("Original");
        case kLow: return T("Low");
        case kMedium: return T("Medium");
        case kHigh: return T("High");
        case kUltra: return T("Ultra");
        default: return T("Custom");
    }
}

#ifdef _WIN32
const char* AntiAliasName(uint32_t aa) { return aa == 2 ? "NVIDIA DLSS" : aa == 1 ? "AMD FSR" : T("Off"); }
#else
// Linux: the port's own TAA, whatever was chosen on Windows
#ifdef CV_FSR_VK
const char* AntiAliasName(uint32_t aa) { return aa ? "AMD FSR" : T("Off"); }  // AMD FSR 3 on Vulkan
#else
const char* AntiAliasName(uint32_t aa) { return aa ? "TAA" : T("Off"); }
#endif
#endif

// the launcher's state and its one screen
class Launcher {
public:
    Launcher() {
        settings_.Load();
        if (settings_.older) settings_.Save();  // an older release's file migrated: kept so, whatever is chosen next
        saved_ = Snapshot();
        files_.Scan();
        packs_ = cv::TranslationPacks(cv::ModsFolder(ExeDir()));
        g_activated = false;  // the window's first time in front, just looked at
        gpus_ = Gpus();
        auto_gpu_ = Automatic();
        modes_ = Resolutions();
        LoadArt();
        // CV_UPDATE_SHOW=<release>[,failed[:<failure>,<number>]]: the update card as with that release on offer, or as
        // after its update failed (by default as if GitHub was not reached: connect,12007), for a test of the row's
        // words and buttons in each language (launcher_test.py, download_test.py). Chosen before any lookup starts: with
        // it none does (through 1.15.1's first build the lookup started anyway and raced the card's own words), and no
        // package is named, so its Update button can download nothing
        const char* show_update = std::getenv("CV_UPDATE_SHOW");
        // CV_NO_UPDATE_CHECK: tests that open the launcher again and again leave GitHub alone (its API answers 60
        // requests an hour from an address without an account)
        if (!show_update || !*show_update) updater_.Check(settings_.update_check && !std::getenv("CV_NO_UPDATE_CHECK"));
        // CV_NOTE_SHOW=<failure>,<number> (kFailureNames: folder,5): the sidebar's note as after a download that failed
        // so (lasting, as a failure's note is), for a test of where each sentence is drawn in each language
        // (download_test.py)
        if (const char* show = std::getenv("CV_NOTE_SHOW"); show && *show) {
            Failed f = ParseFailed(show);
            if (f) Note(Say(f), true);
        }
        if (const char* show = show_update; show && *show) {
            std::string v = show;
            size_t at = v.find(",failed");
            Failed f{Failure::Connect, 12007};
            if (at != std::string::npos && at + 7 < v.size() && v[at + 7] == ':') f = ParseFailed(v.c_str() + at + 8);
            if (at != std::string::npos) v.resize(at);
            updater_.own = "1.0.0";
            updater_.latest = {};
            updater_.latest.tag = v;
            updater_.latest.date = "2026-01-01";
            updater_.error = std::to_string(f.code);
            updater_.failed = f;
            updater_.state = at != std::string::npos ? Updater::State::Failed : Updater::State::Available;
        }
    }

    // a failure as the tests' switches give it: <name>,<number> (kFailureNames)
    static Failed ParseFailed(const std::string& v) {
        size_t comma = v.find(',');
        for (size_t i = 0; i < std::size(kFailureNames); i++)
            if (v.compare(0, comma, kFailureNames[i]) == 0)
                return {Failure(i), comma == std::string::npos ? 0 : std::strtoull(v.c_str() + comma + 1, nullptr, 10)};
        return {};
    }

    // the page shown, by the sidebar's order: --page on the command line, for screenshots of a page
    void ShowPage(int page) { page_ = page; }
    // --updated <release>: this launcher was just put in place by the one before it
    void Updated(const std::string& tag) {
        Note(F("Updated to {}. The game builds its code again on its next start.", {tag}));
    }

    // false: the launcher closes
    bool Frame() {
#ifndef _WIN32
        Picked();  // a disc image the file dialog chose since the frame before
#endif
        ShowLanguage();
        if (g_activated) {
            g_activated = false;
            rescan_ = true;
            // the game's settings menu may have changed the file meanwhile: shown as it has them, not saved again
            if (settings_.Refresh()) saved_ = Snapshot();
        }
        if (rescan_ && !import_.running) {
            rescan_ = false;
            files_.Scan();
            packs_ = cv::TranslationPacks(cv::ModsFolder(ExeDir()));
            LoadArt();
            if (!import_.result.empty()) Note(import_.result);
        }
        ImGuiIO& io = ImGui::GetIO();
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        Backdrop(bg, io.DisplaySize, S(232));
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize(io.DisplaySize);
        TestClick();
        ImGui::Begin("launcher", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground);
        bool keep = true;
        // Home links change page after the sidebar has drawn. Move focus off the old link next frame.
        bool from_home = page_scrolled_ == kHome && page_ != kHome && io.NavVisible;
        bool enter = Sidebar() || from_home;
        ImGui::SameLine(0, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {S(36), S(28)});
        // another page opens at its top, not as far down as the page before was scrolled
        if (enter || page_ != page_scrolled_) ImGui::SetNextWindowScroll({0, 0});
        page_scrolled_ = page_;
        ImGui::BeginChild("page", {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding);
        if (enter) {
            ImGuiWindow* page = ImGui::GetCurrentWindow();
            ImGui::FocusWindow(page);
            ImGui::NavInitWindow(page, true);  // first enabled control, including those inside cards
            ImGui::NavRestoreHighlightAfterMove();
        }
        TestScroll();
        ImGui::PushFont(g_body);
        switch (page_) {
            case kHome: keep = HomePage(); break;
            case kDisplay: DisplayPage(); break;
            case kGraphics: GraphicsPage(); break;
            case kView: ViewPage(); break;
            case kTextures: TexturesPage(); break;
            case kGame: GamePage(); break;
            case kControls: ControlsPage(); break;
            default: FilesPage(); break;
        }
        ImGui::PopFont();
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::End();
        KeyNavigation();
        AutoSave();
        g_marks.Write(page_);
        // the update is in place: the new launcher takes over and this one closes
        if (updater_.state == Updater::State::Restart) {
            updater_.state = Updater::State::Idle;
            if (updater_.Restart()) keep = false;
#ifdef _WIN32
            else Note(Say({Failure::Restart, GetLastError()}), true);
#else
            else Note(Say({Failure::Restart, uint64_t(errno)}), true);
#endif
        }
        return keep;
    }

private:
    // every setting the launcher shows, to see when one changed
    std::string Snapshot() const {
        const Settings& s = settings_;
        return s.display_mode + "|" + std::to_string(s.width) + "x" + std::to_string(s.height) + "|" +
               std::to_string(s.render_percent) + "|" + std::to_string(s.aniso) + "|" + std::to_string(s.vsync) + std::to_string(s.frame_skip) +
               std::to_string(s.widescreen) + std::to_string(s.widescreen_aspect) + std::to_string(s.fps_counter) + std::to_string(s.pause_on_focus_loss) +
               std::to_string(s.discord_presence) +
               std::to_string(s.keep_open) + "|" + std::to_string(s.menu_key) + "|" + std::to_string(s.texture_pack) +
               std::to_string(s.texture_pack_size) + std::to_string(s.texture_pack_materials) + "|" +
               std::to_string(s.button_layout) +
               std::to_string(s.lament_save) + std::to_string(s.devil_chart_progress) + std::to_string(s.evo_crystals) + std::to_string(s.skeleton_no_exp) + "|" + s.gpu + "|" + s.language + "|" + std::to_string(s.game_language) +
               "|" + s.translation + std::to_string(s.translation_dub) +
               "|" + std::to_string(s.ps2_stick) + std::to_string(s.invert_camera_x) + std::to_string(s.invert_camera_y) +
               std::to_string(s.camera_framing) + "," + std::to_string(s.lock_tilt) + "," +
               std::to_string(s.new_camera) + "|" + std::to_string(s.sprint) + std::to_string(s.sprint_stays) +
               std::to_string(s.speed_up) + std::to_string(s.title_combo) + "|" +
               std::to_string(s.hud_edges) + "|" + std::to_string(s.minimap) + "|" +
               std::to_string(s.fov) + "|" + std::to_string(s.draw_distance) + "|" +
               std::to_string(s.fog_distance) + "|" + s.release + "|" +
               std::to_string(s.hdr) + std::to_string(s.hdr_peak_nits) + "|" + std::to_string(s.hdr_scene_nits) + "|" +
               std::to_string(s.frame_generation) + "|" + std::to_string(s.menu_spread) + std::to_string(s.antialiasing) +
               std::to_string(s.upscaling) + std::to_string(s.ambient_occlusion) + std::to_string(s.surface_depth) +
               std::to_string(s.ray_tracing) + "|" + std::to_string(s.dlss_rr) + std::to_string(s.dlss_k) + "|" +
               std::to_string(s.rt_lighting) + std::to_string(s.rt_quality) + "|" +
               std::to_string(s.sharpening) + "|" + std::to_string(s.hd_movies) + std::to_string(s.movie_view) + "|" +
               std::to_string(s.update_check) + "|" + std::to_string(s.volume) + "," + std::to_string(s.music_volume) +
               "," + std::to_string(s.movie_volume) + "," + std::to_string(s.effects_volume) + "|" +
               std::to_string(s.mouse_camera) + "," +
               std::to_string(s.mouse_sensitivity) + "," + std::to_string(s.mouse_smoothing) + "|" + KeysSnapshot();
    }

    std::string KeysSnapshot() const {
        std::string out;
        for (const auto& k : settings_.keys) out += std::to_string(k[0]) + "," + std::to_string(k[1]) + ";";
        return out;
    }

    void AutoSave() {
        std::string now = Snapshot();
        if (now == saved_) return;
        ShowLanguage();  // a language just chosen: the note saying so in it
        bool ok = settings_.Save();
        saved_ = Snapshot();  // as the file has them now: the game's changes taken with the launcher's
        Note(ok ? T("Settings saved") : SaveProblem(), !ok);
    }

    // why a save failed: a file that does not parse (left as it is), else one that could not be written
    std::string SaveProblem() const {
        if (settings_.problem == app::settings_file::Status::Broken)
            return F("Not saved: the settings file has an error on line {}. It is left as it is: correct it or delete it.",
                     {std::to_string(settings_.problem_line)});
        return T("Could not write the settings file");
    }

    // the words and the window's title in the language set
    void ShowLanguage() {
        if (settings_.language == shown_language_) return;
        shown_language_ = settings_.language;
        words::Set(shown_language_);
#ifdef _WIN32
        SetWindowTextW(g_hwnd, Wide(T("Castlevania: Curse of Darkness - Launcher")).c_str());
#else
        SDL_SetWindowTitle(g_window, T("Castlevania: Curse of Darkness - Launcher"));
#endif
    }

    // the sidebar's note: it fades after 4 s, but a failure's (lasting) stays until the player's next action (a click,
    // a key, another page), so that one looking elsewhere when a long download failed still reads why. A later note
    // takes its place as ever
    void Note(const std::string& s, bool lasting = false) {
        status_ = s;
        status_time_ = ImGui::GetTime();
        status_lasting_ = lasting;
        status_page_ = page_;
    }

    // a lasting note's end: the player's next action since it came, from which it fades as any other
    void EndLastingNote() {
        if (!status_lasting_) return;
        bool acted = page_ != status_page_ || ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
                     ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
        for (int k = ImGuiKey_NamedKey_BEGIN; !acted && k < ImGuiKey_NamedKey_END; k++)
            acted = ImGui::IsKeyPressed(ImGuiKey(k), false);
        if (!acted) return;
        status_lasting_ = false;
        status_time_ = ImGui::GetTime() - 3;  // a second's fade
    }

    // ImGui navigates within each pane. Right enters the highlighted page. B or Escape leaves a child
    // window in NewFrame, so when focus lands on the parent, put it on the corresponding sidebar item.
    bool Sidebar() {
        ImGuiContext& g = *ImGui::GetCurrentContext();
        bool navigate = !g_key_waiting && !key_held_ && !g.NavWindowingTarget &&
                        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
        bool focus_side = false, enter = false;
        if (g_key_waiting && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            key_input_ = -1;
            focus_side = true;
        } else if (navigate) {
            int turn = int(ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) -
                       int(ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false));
            if (turn) {
                page_ = (page_ + kPageCount + turn) % kPageCount;
                focus_side = true;
            } else if (g.NavWindow == ImGui::GetCurrentWindow()) {
                focus_side = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) ||
                             ImGui::IsKeyPressed(ImGuiKey_Escape, false) || g.NavMoveDir != ImGuiDir_None;
                enter = g.NavMoveDir == ImGuiDir_Right;
            }
        }
        if (focus_side) ImGui::NavMoveRequestCancel();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 a = ImGui::GetCursorScreenPos();
        float w = S(232), h = ImGui::GetIO().DisplaySize.y;
        dl->AddRectFilledMultiColor(a, a + ImVec2(w, h), Rgb(1, 6, 28, 244), Rgb(1, 6, 28, 244), Rgb(0, 2, 14, 248),
                                    Rgb(0, 2, 14, 248));
        // its edge framed as the game frames a box
        dl->AddRectFilled(a + ImVec2(w - S(1), 0), a + ImVec2(w, h), kLine);
        dl->AddRectFilled(a + ImVec2(w - S(4), 0), a + ImVec2(w - S(3), h), kLineLo);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {S(14), S(20)});
        ImGui::BeginChild("side", {w, h}, ImGuiChildFlags_AlwaysUseWindowPadding);
        // the crest of the icon and the name in the logo's gold
        dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos() + ImVec2(S(2), 0);
        float cs = S(44), tx = p.x;
        if (crest_.view) {
            dl->AddImage(crest_.view, p, p + ImVec2(cs, cs));
            tx += cs + S(9);
        }
        Gold(dl, g_heroSub, {tx, p.y - S(3)}, "Castlevania");
        dl->AddText(g_small, g_small->FontSize, {tx + S(2), p.y + S(27)}, Rgb(226, 78, 70), "Curse of Darkness");
        ImGui::Dummy({0, cs + S(22)});

        static const words::Key kPages[kPageCount] = {"Home", "Display", "Graphics", "View", "Textures",
                                                      "Game", "Controls", "Game files"};
        for (int i = 0; i < kPageCount; i++) {
            if (i == kDisplay) {
                ImGui::Dummy({0, S(4)});
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + S(30));
                Label(T("SETTINGS"));
            }
            if (i == kFiles) ImGui::Dummy({0, S(6)});
            if (NavItem(T(kPages[i]), page_ == i)) page_ = i;
            if (focus_side && page_ == i) {
                ImGui::FocusWindow(ImGui::GetCurrentWindow());
                ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
                ImGui::NavRestoreHighlightAfterMove();
            } else if (navigate && ImGui::IsItemFocused() && g.NavMoveDir == ImGuiDir_Right) {
                ImGui::NavMoveRequestCancel();
                page_ = i;
                enter = true;
            }
            g_marks.Mark("page." + std::to_string(i));
        }

        // at the bottom: the language, the save note (two lines at most, a language's can be long) and a reset
        float x = ImGui::GetCursorPosX(), line = g_small->FontSize;
        float reset = ImGui::GetWindowHeight() - S(20) - S(36);
        float language = reset - S(4) - 2 * line - S(14) - ImGui::GetFrameHeight();
        if (ImGui::GetCursorPosY() < language) ImGui::SetCursorPosY(language);
        LanguageChoice();
        EndLastingNote();
        float age = status_lasting_ ? 0.0f : float(ImGui::GetTime() - status_time_);
        if (!status_.empty() && age < 4) {
            float alpha = std::clamp(4 - age, 0.0f, 1.0f), wrap = ImGui::GetContentRegionAvail().x - S(16);
            float h = g_small->CalcTextSizeA(line, FLT_MAX, wrap, status_.c_str()).y;
            ImGui::SetCursorPos({x + S(16), reset - S(4) - h});
            ImGui::PushTextWrapPos(x + S(16) + wrap);
            Text(g_small, Fade(kMuted, alpha), status_.c_str());
            g_marks.Mark("note");
            g_marks.Text(status_);  // its words, for the tests
            ImGui::PopTextWrapPos();
        }
        ImGui::SetCursorPos({x, reset});
        if (Button(T("Reset to defaults"), {-1, S(36)}, Kind::Ghost)) {
            settings_.Defaults();
            Note(T("Defaults restored"));
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        return enter;
    }

    // the launcher's language, each by its name in itself (ShowLanguage puts it on)
    void LanguageChoice() {
        int cur = words::Current();
        std::string preview = Icon(kIconGlobe) + "  " + words::kLanguages[cur].name;
        // the language's name whole in its box: without the globe where it does not fit beside it, and in the small
        // font where it still does not ("Português (Brasil)" ended at "Português (Bra" under the box's arrow)
        ImFont* font = g_body;
        {
            ImGui::PushFont(g_body);
            float side = ImGui::GetFrameHeight();
            float room = ImGui::GetContentRegionAvail().x - side - S(6) - side - ImGui::GetStyle().FramePadding.x * 2;
            ImGui::PopFont();
            auto fits = [&](ImFont* f, const std::string& text) {
                return f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, text.c_str()).x <= room;
            };
            if (!fits(g_body, preview)) {
                preview = words::kLanguages[cur].name;
                if (!fits(g_body, preview)) font = g_small;
            }
        }
        ImGui::PushFont(font);
        float side = ImGui::GetFrameHeight();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - side - S(6));
        bool open = ImGui::BeginCombo("##language", preview.c_str());
        g_marks.Mark("language");
        if (open) {
            for (int i : words::kMenu) {
                if (ImGui::Selectable(words::kLanguages[i].name, i == cur)) settings_.language = words::kLanguages[i].code;
                g_marks.Mark(std::string("language.") + words::kLanguages[i].code);
                if (i == cur) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T("Language"));
        // beside it, full screen and back (also F11 or Alt+Enter)
        ImGui::SameLine(0, S(6));
        ImGui::PushID("fullscreen");
        if (Button(Icon(g_full ? kIconWindow : kIconFullScreen).c_str(), {side, side}, Kind::Ghost, g_body))
            g_toggle_full = true;
        ImGui::PopID();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", g_full ? T("Leave full screen (F11)") : T("Full screen (F11)"));
        ImGui::PopFont();
    }

    // which release Play starts, when the game files have more than one: a list beside Play, its middle at left_mid
    void ReleaseChoice(ImVec2 left_mid) {
        auto name = [](int which) { return which == 0 ? T("USA release") : T("European release"); };
        int cur = files_.Played(settings_.release);
        ImGui::PushFont(g_body);
        ImGui::SetCursorScreenPos({left_mid.x, left_mid.y - ImGui::GetFrameHeight() * 0.5f});
        ImGui::SetNextItemWidth(S(200));
        bool open = ImGui::BeginCombo("##release", name(cur));
        g_marks.Mark("release");
        if (open) {
            for (int which : files_.Releases()) {
                if (ImGui::Selectable(name(which), which == cur)) settings_.release = kReleases[which].exe;
                g_marks.Mark(std::string("release.") + kReleases[which].exe);
                if (which == cur) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::PopFont();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T("The release Play starts, of those in your game files"));
    }

    // the port's own update (Updater): where it stands, and the buttons that bring it in. One row, as the pack's, while
    // its words fit before the buttons at its right; words too long for that (a release on offer, in every language at
    // the window's first size) have the row to themselves, and the buttons the next one, the note beside them. Before
    // 1.14.0 the buttons were drawn over such a line (the user's "Atualização disponível: 1.13.0, 2026-11-16 (você tem
    // 1.14.0)")
    void UpdateCard() {
        using State = Updater::State;
        State st = updater_.state;
        BeginCard("update", S(12));
        float row = S(38), y = ImGui::GetCursorPosY(), mid = y + (row - g_semi->FontSize) * 0.5f;
        float card_left = ImGui::GetCursorPosX();
        ImGui::SetCursorPosY(mid);
        Text(g_semi, kText, T("Updates"));
        ImGui::SameLine(0, S(26));
        const PortRelease& r = updater_.latest;
        bool buttons = st == State::Available || st == State::Failed;
        const char* update = T("Update");
        const char* notes = T("Release notes");
        float bw = g_italic->CalcTextSizeA(g_italic->FontSize, FLT_MAX, 0, update).x + S(40) + row * 0.6f;
        float nw = g_italic->CalcTextSizeA(g_italic->FontSize, FLT_MAX, 0, notes).x + S(40) + row * 0.6f;
        float right = ImGui::GetContentRegionMax().x, left = right - bw - nw - S(10);  // the buttons' two edges
        float bottom = y + row;  // the words' row's end
        bool beside = true;      // the buttons on the words' row
        auto status = [&](uint32_t icon, ImU32 col, const std::string& text) {
            float x = ImGui::GetCursorPosX() + g_semi->CalcTextSizeA(g_semi->FontSize, FLT_MAX, 0, Icon(icon).c_str()).x + S(10);
            float one = g_semi->CalcTextSizeA(g_semi->FontSize, FLT_MAX, 0, text.c_str()).x;
            beside = !buttons || x + one <= left - S(18);
            bottom = RowStatus(icon, col, text, y, row, buttons && beside ? left - S(18) : right);
        };
        ImGui::SetCursorPosY(mid);
        switch (st) {
            case State::Off: status(kIconCheck, kMuted, T("Update checks are off.")); break;
            case State::Developer: status(kIconCheck, kMuted, T("Development build: no update checks.")); break;
            case State::Checking: status(kIconGlobe, kMuted, T("Checking for updates...")); break;
            case State::Unreachable: status(kIconWarn, kAmber, T("Could not reach GitHub to check for updates.")); break;
            // the release list not asked for: no curl or wget on this PC, or its address refused (Say)
            case State::NoLookup: status(kIconWarn, kAmber, Say(updater_.failed)); break;
            case State::Busy: status(kIconWarn, kAmber, T("GitHub is busy right now: wait a few minutes and try again.")); break;
            case State::UpToDate: status(kIconCheck, kGreen, F("Up to date ({})", {updater_.own})); break;
            case State::Available:
                status(kIconWarn, kAmber, F("Update available: {} (you have {})", {r.tag + (r.date.empty() ? "" : ", " + r.date), updater_.own}));
                break;
            case State::Downloading:
                Progress(updater_.progress, {S(420), S(30)}, F("Downloading {}...", {r.asset}).c_str());
                break;
            case State::Installing: Progress(updater_.progress, {S(420), S(30)}, T("Unpacking and installing...")); break;
            case State::Restart: status(kIconCheck, kGreen, T("Restarting the launcher...")); break;
            case State::Failed:
                // every step's failure its own sentence (Say): the download's, the unpacking's, the package's, putting
                // the files in place (through 1.15.1's first build the last two said "check the connection")
                status(kIconWarn, kRed, updater_.game_open ? std::string(T("Close the game before updating."))
                                                           : Say(updater_.failed));
                break;
            default: break;
        }
        // the buttons at the card's right: the update, and its notes on GitHub
        if (buttons) {
            float by = beside ? y : bottom + S(4);  // their row's top
            ImGui::SameLine();
            ImGui::SetCursorPos({left, by});
            if (Button(notes, {nw, row}, Kind::Secondary) && !r.page.empty()) Open(Wide(r.page));
            g_marks.Mark("update.notes");
            ImGui::SameLine(0, S(10));
            ImGui::SetCursorPosY(by);
            ImGui::BeginDisabled(import_.running || prepare_.running);
            if (Button(update, {bw, row}, Kind::Primary)) {
                if (st == State::Failed) updater_.state = State::Available;
                updater_.Apply();
            }
            g_marks.Mark("update.apply");
            ImGui::EndDisabled();
            const char* note = T("Your saves, settings and textures stay as they are. The game builds its code again on its next start.");
            if (beside) {
                ImGui::SetCursorPosY(bottom);
                ControlNote(kMuted, note);
                g_marks.Mark("update.note");
            } else {
                // the note at the buttons' left, ended before them, its lines' middle at theirs
                float end = left - S(18);
                float h = g_small->CalcTextSizeA(g_small->FontSize, FLT_MAX, end - card_left, note).y;
                ImGui::SetCursorPos({card_left, by + (std::max)(0.0f, (row - h) * 0.5f)});
                ImGui::PushFont(g_small);
                ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
                ImGui::PushTextWrapPos(end);
                ImGui::TextUnformatted(note);
                g_marks.Mark("update.note");
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
                ImGui::PopFont();
                float note_end = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y + ImGui::GetScrollY();
                ImGui::SetCursorPosY((std::max)(by + row, note_end));
            }
        } else {
            ImGui::SetCursorPosY(bottom);
        }
        ImGui::Dummy({0, 0});
        EndCard();
    }

    bool HomePage() {
        // the title screen: night and fog, the crest faint behind, the logo
        float w = ImGui::GetContentRegionAvail().x, h = S(322);
        ImVec2 a = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        Box(dl, a, a + ImVec2(w, h), Rgb(1, 4, 22, 238), Rgb(0, 1, 8, 242));
        dl->PushClipRect(a + ImVec2(S(4), S(4)), a + ImVec2(w - S(4), h - S(4)), true);
        Glow(dl, a + ImVec2(w * 0.82f, h * 0.55f), {w * 0.5f, h * 0.95f}, Rgb(72, 88, 116, 84));
        Glow(dl, a + ImVec2(w * 0.32f, h * 0.36f), {w * 0.42f, h * 0.5f}, Rgb(130, 76, 22, 34));
        if (crest_.view) {
            float cs = h * 1.2f, cx = a.x + w - cs * 0.34f, cy = a.y + h * 0.5f;
            dl->AddImage(crest_.view, {cx - cs * 0.5f, cy - cs * 0.5f}, {cx + cs * 0.5f, cy + cs * 0.5f}, {0, 0}, {1, 1},
                         Rgb(206, 220, 240, 44));
        }
        dl->PopClipRect();
        ImVec2 at = a + ImVec2(S(30), S(24));
        float below;
        if (logo_.view) {
            float lw = std::min(w * 0.6f, S(470)), lh = lw * logo_.h / logo_.w;
            dl->AddImage(logo_.view, at, at + ImVec2(lw, lh));
            below = at.y + lh;
        } else {  // its words, without the pack
            Gold(dl, g_hero, at, "Castlevania");
            float tw = g_hero->CalcTextSizeA(g_hero->FontSize, FLT_MAX, 0, "Castlevania").x;
            float sw = g_heroSub->CalcTextSizeA(g_heroSub->FontSize, FLT_MAX, 0, "Curse of Darkness").x;
            ImVec2 sp{at.x + std::max(0.0f, tw - sw), at.y + g_hero->FontSize * 0.95f};
            Outlined(dl, g_heroSub, sp, kBlood, Rgb(24, 0, 0, 235), "Curse of Darkness");
            below = sp.y + g_heroSub->FontSize;
        }
        ImGui::SetCursorScreenPos({at.x + S(2), below + S(10)});
        Label(T("ORIGINAL XBOX  |  NATIVE PC PORT"));

        ImGui::SetCursorScreenPos(a + ImVec2(S(30), h - S(26) - S(54)));
        bool keep = true, ready = files_.Playable();
        if (prepare_.running) {
            // the shaders being prepared, then the game: the bar where Play was, and a way past it
            uint32_t done = prepare_.done, total = prepare_.total;
            std::string bar = total ? F("Preparing shaders for your graphics card...  {} / {}",
                                        {std::to_string(done), std::to_string(total)})
                                    : T("Preparing shaders for your graphics card...");
            ImGui::ProgressBar(prepare_.Fraction(), {S(460), S(54)}, bar.c_str());
            ImGui::SameLine(0, S(14));
            if (Button(T("Skip"), {0, S(54)}, Kind::Secondary)) prepare_.skip = true;
        } else {
            if (play_after_prepare_) {
                play_after_prepare_ = false;
                // not prepared, an update being put in place: said as Play's own refusal, nothing left to start later
                if (prepare_.busy) Note(Say({Failure::Busy}), true);
                else keep = Launch();
            }
            ImGui::BeginDisabled(!ready || import_.running || updater_.state == Updater::State::Installing);
            if (Button(T("Play"), {S(230), S(54)}, Kind::Primary, g_button)) keep = Play();
            g_marks.Mark("play");
            ImGui::EndDisabled();
        }
        float buttons_mid = ImGui::GetItemRectMax().y - S(54) * 0.5f;  // for what is beside them
        if (!ready) {
            ImGui::SameLine(0, S(22));
            if (Button(T("Set up game files"), {0, S(54)}, Kind::Secondary)) page_ = kFiles;
        } else if (files_.Releases().size() > 1) {
            ReleaseChoice({ImGui::GetItemRectMax().x + S(22), buttons_mid});
        }
        // beside the buttons, mid way down them (a line of its own: SameLine would put it at their top)
        ImVec2 end = ImGui::GetItemRectMax();
        ImGui::SetCursorScreenPos({end.x + S(20), buttons_mid - g_semi->FontSize * 0.5f});
        if (!UsedGpu().d3d12) Status(kIconWarn, kRed, T(CV_WIN_LINUX("No Direct3D 12", "No Vulkan")));
        else if (prepare_.running) Status(kIconCheck, kGreen, T("Once, for this card and driver"));
        else if (ready) Status(kIconCheck, kGreen, T("Ready to play"));
        else if (!files_.exe) Status(kIconWarn, kRed, T(CV_WIN_LINUX("Castlevania.exe is missing", "Castlevania is missing")));
        else Status(kIconWarn, kAmber, T("Game files needed"));
        ImGui::SetCursorScreenPos(a + ImVec2(0, h + S(20)));
        if (!UsedGpu().d3d12) {
            BeginCard("gpu");
            GpuStatus();
            EndCard();
        }

        // the HD texture pack: whether there is one, and its switch, a click before Play (its size is on Graphics); one
        // row, the button's height
        BeginCard("pack", S(12));
        float row = S(38), y = ImGui::GetCursorPosY(), mid = y + (row - g_semi->FontSize) * 0.5f;
        ImGui::SetCursorPosY(mid);
        Text(g_semi, kText, T("HD texture pack"));
        ImGui::SameLine(0, S(26));
        ImGui::SetCursorPosY(mid);
        std::string pictures = words::Pictures(files_.pictures);
        const char* open = T("Open textures folder");
        float bw = g_italic->CalcTextSizeA(g_italic->FontSize, FLT_MAX, 0, open).x + S(40) + row * 0.6f;
        // the words end before the switch or the button at the row's right
        float pack_end = ImGui::GetContentRegionMax().x - (files_.pictures ? S(46) : bw) - S(18), pack_bottom;
        if (!files_.pictures) pack_bottom = RowStatus(kIconWarn, kMuted, T("None in the textures folder (optional)"), y, row, pack_end);
        else if (settings_.texture_pack) pack_bottom = RowStatus(kIconCheck, kGreen, F("{} found, in use", {pictures}), y, row, pack_end);
        else pack_bottom = RowStatus(kIconCheck, kMuted, F("{} found, off: the game's own textures", {pictures}), y, row, pack_end);
        ImGui::SameLine();
        if (files_.pictures) {
            ImGui::SetCursorPos({ImGui::GetContentRegionMax().x - S(46), y + (row - S(22)) * 0.5f});
            Toggle("homepack", settings_.texture_pack);
        } else {
            ImGui::SetCursorPos({ImGui::GetContentRegionMax().x - bw, y});
            if (Button(open, {bw, row}, Kind::Secondary)) OpenTextures();
            g_marks.Mark("pack.open");
        }
        ImGui::SetCursorPosY(pack_bottom);
        ImGui::Dummy({0, 0});
        EndCard();

        UpdateCard();

        // what is set, at a glance; each opens its page
        Label(T("CURRENT SETUP"));
        ImGui::Dummy({0, S(2)});
        Res r{settings_.width, settings_.height};
        std::string res = r.w ? std::to_string(r.w) + " x " + std::to_string(r.h) : T("Desktop");
        std::string mode = settings_.display_mode == "fullscreen" ? T("Fullscreen")
                           : settings_.display_mode == "windowed" ? T("Windowed")
                                                                  : T("Borderless");
        std::string quality = PresetName(PresetOf(settings_));
        if (settings_.antialiasing) quality += "  |  " + std::string(AntiAliasName(settings_.antialiasing));
        struct Tile {
            const char* label;
            std::string value;
            int page;
        } tiles[] = {{T("Display"), mode + "  |  " + res, kDisplay},
                     {T("Graphics quality"), quality, kGraphics},
                     {T("Widescreen"),
                      settings_.widescreen ? F("On ({}, Hor+)", {WideAspectName(settings_.widescreen_aspect)})
                                           : T("Off (4:3)"),
                      kView},
                     {T("Menu key"), KeyName(settings_.menu_key) + "  |  L3 + R3", kGame}};
        float gap = S(12), tw = (ImGui::GetContentRegionAvail().x - gap) / 2, th = S(68);
        for (int i = 0; i < 4; i++) {
            if (i % 2) ImGui::SameLine(0, gap);
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::PushID(i);
            if (NavButton("tile", {tw, th})) page_ = tiles[i].page;
            float hv = Ease(ImGui::GetItemID(), ImGui::IsItemHovered(), 14);
            ImGui::PopID();
            Box(dl, p, p + ImVec2(tw, th), Mix(kCard, kCardHi, hv), kCardLo, Mix(kLine, kLineHi, hv));
            dl->AddText(g_small, g_small->FontSize, p + ImVec2(S(18), S(13)), kMuted, tiles[i].label);
            dl->AddText(g_semi, g_semi->FontSize, p + ImVec2(S(18), S(34)), kText, tiles[i].value.c_str());
            Cursor(dl, {p.x + tw - S(38) + S(6) * hv, p.y + th * 0.5f}, S(18), 0.3f + 0.7f * hv);
        }
        ImGui::Dummy({0, S(8)});
        // anti-aliasing turned on, but its vendor's files are not in the download: without them it and upscaling do
        // nothing, so say so where everyone looks
        if (settings_.antialiasing && NeedsFiles(AntiAliasVendor()) && !HaveFrameGen(ExeDir(), AntiAliasVendor())) {
            Status(kIconWarn, kAmber, F("Anti-aliasing ({}) needs its files: download them on the Graphics page.",
                                        {AntiAliasName(AntiAliasVendor())}));
            ImGui::Dummy({0, S(4)});
        }
        std::string tip = F("In game, press {} or click both sticks (L3 + R3) for these settings.", {KeyName(settings_.menu_key)});
        Wrapped(g_small, kMuted, tip.c_str());
        return keep;
    }

    // the card the game will draw with: the one chosen, when it is here with Direct3D 12, else the automatic one
    const Gpu& UsedGpu() const {
        if (!settings_.gpu.empty())
            for (const Gpu& g : gpus_)
                if (g.name == settings_.gpu && g.d3d12) return g;
        return auto_gpu_;
    }

    // the graphics the game will use, and what to do when they cannot run it
    void GpuStatus() {
        const Gpu& gpu = UsedGpu();
        if (!settings_.gpu.empty() && &gpu == &auto_gpu_)
            Status(kIconWarn, kAmber, F(CV_WIN_LINUX("{}  -  not here with Direct3D 12, the game takes the fastest",
                                                     "{}  -  not here with Vulkan, the game takes the fastest"),
                                        {settings_.gpu}));
        std::string name = gpu.name.empty() ? T("This PC's graphics") : gpu.name;
        if (gpu.d3d12 && gpu.software) {
            Status(kIconWarn, kAmber, F(CV_WIN_LINUX("{}  -  Direct3D 12 on the processor only",
                                                     "{}  -  Vulkan on the processor only"), {name}));
            Wrapped(g_small, kMuted,
                    T(CV_WIN_LINUX("No graphics driver is installed, so Windows draws on the processor, far too slowly "
                                   "for the game. Install the driver from NVIDIA, AMD or Intel.",
                                   "No Vulkan driver for the graphics is installed, so the processor draws, far too "
                                   "slowly for the game. Install your distribution's Mesa Vulkan drivers, or NVIDIA's "
                                   "driver.")));
        } else if (gpu.d3d12) {
            Status(kIconCheck, kGreen, F(CV_WIN_LINUX("{}  -  Direct3D 12, ready", "{}  -  Vulkan, ready"), {name}));
        } else {
            Status(kIconWarn, kRed, F(CV_WIN_LINUX("{}  -  no Direct3D 12", "{}  -  no Vulkan"), {name}));
            Wrapped(g_small, kMuted,
                    T(CV_WIN_LINUX("The game draws with Direct3D 12, which every Windows 10 and 11 has, but only "
                                   "graphics with a driver for it can run. Install the newest driver from NVIDIA, AMD "
                                   "or Intel. Graphics older than NVIDIA's GeForce 600 series, AMD's Radeon HD 7700 or "
                                   "Intel's HD 4200 (2012 and 2013) have none, and the game cannot start on them.",
                                   "The game draws with Direct3D 12 on Vulkan (vkd3d), so the graphics need a Vulkan "
                                   "driver: your distribution's Mesa drivers for AMD and Intel, or NVIDIA's own. "
                                   "Graphics older than NVIDIA's GeForce 600 series, AMD's Radeon HD 7700 or Intel's "
                                   "HD 4200 (2012 and 2013) have none, and the game cannot start on them.")));
        }
    }

    // a vendor's files (1 AMD FSR, 2 NVIDIA DLSS), for anti-aliasing and frame generation: here, or a download from
    // the vendor's own release, with its licence a click away
    void VendorFiles(uint32_t k) {
        bool fsr = k == 1;
        if (fg_download_.running && fg_download_.kind == k) {
            Progress(fg_download_.progress, {-FLT_MIN, S(30)},
                     fsr ? T("Downloading from AMD...") : T("Downloading from NVIDIA..."));
            return;
        }
        if (HaveFrameGen(ExeDir(), k)) {
            Status(kIconCheck, kGreen, fsr ? T("AMD FSR's files are here") : T("NVIDIA DLSS's files are here"));
        } else {
            Status(kIconWarn, kAmber, fsr ? T("AMD FSR's files are not here yet") : T("NVIDIA DLSS's files are not here yet"));
            Wrapped(g_small, kMuted, fsr ? T("From AMD's own release on GitHub. The files are AMD's, under AMD's licence, "
                                             "which is saved with them; they are not part of this game's download.")
                                         : T(CV_WIN_LINUX("From NVIDIA's own Streamline release on GitHub (about 280 MB, "
                                                          "of which the game keeps 70). The files are NVIDIA's, under "
                                                          "NVIDIA's licences, which are saved with them; they are not "
                                                          "part of this game's download.",
                                                          "From NVIDIA's own DLSS SDK on GitHub (about 60 MB). The files "
                                                          "are NVIDIA's, under NVIDIA's licence, which is saved with them; "
                                                          "they are not part of this game's download. The game links "
                                                          "itself to them on this PC.")));
            ImGui::Dummy({0, S(4)});
            ImGui::BeginDisabled(fg_download_.running);
            if (Button(fsr ? T("Download from AMD") : T("Download from NVIDIA"), {0, 0}, Kind::Primary))
                fg_download_.Start(k, ExeDir());
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (Button(T("Read the licence"), {0, 0}, Kind::Secondary))
                ShellExecuteW(nullptr, L"open", Wide(fsr ? kFsrLicence : CV_WIN_LINUX(kDlssLicence, kDlssSdkLicence)).c_str(),
                              nullptr, nullptr, SW_SHOWNORMAL);
        }
        if (!fg_download_.running && !fg_download_.result.empty() && fg_download_.kind == k) {
            Note(fg_download_.result, bool(fg_download_.failed));  // a failure's stays until the next action
            fg_download_.result.clear();
        }
    }

    // the vendor anti-aliasing takes its files from: DLSS chosen on a card without it runs AMD FSR
    uint32_t AntiAliasVendor() const {
        uint32_t aa = settings_.antialiasing;
        return aa == 2 && !RtxCard(UsedGpu().name) ? 1 : aa;
    }

    // frame generation's warnings, and its files when anti-aliasing's card above does not show them already
    void FrameGenStatus() {
        uint32_t k = settings_.frame_generation;
        if (!k) return;
        if (k == 2 && !DlssCard(UsedGpu().name)) {
            Status(kIconWarn, kAmber, T("Needs a GeForce RTX 40 or 50: this graphics card has no DLSS frame generation. "
                                        "AMD FSR 3 works on it."));
        }
        if (k == 2 && settings_.hdr) {
            Wrapped(g_small, kMuted, T("With HDR on, the game sends HDR10 for DLSS frame generation, the HDR format it "
                                       "takes."));
        }
        if (k != AntiAliasVendor()) VendorFiles(k);
    }

    void DisplayPage() {
        PageTitle(T("Display"), T("How the game window fills your screen, and the picture's shape on it."));
        Section(T("SCREEN"));
        BeginCard("display");
        BeginSetting(T("Display mode"), T("Borderless fills the monitor without changing its mode and switches away instantly."), true);
        Segmented<std::string>("mode", settings_.display_mode, {"fullscreen", "borderless", "windowed"},
                               {T("Fullscreen"), T("Borderless"), T("Windowed")});
        EndSetting();
        BeginSetting(T("Resolution"), T("The output size. Fullscreen switches the monitor to it; borderless always fills the monitor."));
        {
            size_t cur = 0;
            for (size_t i = 0; i < modes_.size(); i++)
                if (modes_[i].w == settings_.width && modes_[i].h == settings_.height) cur = i;
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##res", ResName(modes_[cur]).c_str())) {
                for (size_t i = 0; i < modes_.size(); i++)
                    if (ImGui::Selectable(ResName(modes_[i]).c_str(), i == cur)) {
                        settings_.width = modes_[i].w;
                        settings_.height = modes_[i].h;
                    }
                ImGui::EndCombo();
            }
        }
        EndSetting();
        BeginSetting("V-Sync", T("Off can tear and lowers input latency a little. The game runs at 60 FPS either way."));
        ToggleRight("vsync", settings_.vsync);
        EndSetting();
        BeginSetting(T("Frame skip"), T("Tries to keep gameplay at normal speed by drawing fewer frames when rendering is slow, for example with ray tracing. "
                                       "On Windows, frame generation can smooth the motion between them."));
        ToggleRight("frameskip", settings_.frame_skip);
        EndSetting();
        EndCard();

        Section(T("WIDESCREEN"));
        BeginCard("wide");
        BeginSetting(T("Widescreen"), T("More of the world at the sides, nothing stretched: 16:9 for most screens, 16:10 "
                                        "for 16:10 ones such as 1920x1200, 21:9 and 32:9 for ultrawide ones; Auto takes "
                                        "the screen's own shape. Off shows the game in 4:3, as on an old TV."),
                     true);
        {
            // the new shapes after the old, so a choice keeps its place (launcher_test.py clicks wide.2 for 16:10)
            uint32_t wide = settings_.widescreen ? settings_.widescreen_aspect : 0;
            if (Segmented<uint32_t>("wide", wide, {0, 169, 1610, 219, 329, kWideAuto},
                                    {T("Off"), "16:9", "16:10", "21:9", "32:9", T("Auto")})) {
                settings_.widescreen = wide != 0;
                if (wide) settings_.widescreen_aspect = wide;
            }
        }
        EndSetting();
        bool narrow = !settings_.widescreen;
        BeginOff(narrow);
        BeginSetting(T("HUD at the screen edges"), T("The health bar and the rest of the HUD in the screen's corners, "
                                                    "rather than around the 4:3 middle."));
        ToggleRight("hudedges", settings_.hud_edges);
        EndOff();
        if (narrow) ControlNote(kAmber, T("Needs widescreen on."));
        EndSetting();
        BeginOff(narrow);
        BeginSetting(T("Pause menu across the screen"), T("The pause menu's columns spread toward the screen's sides, its "
                                                         "page buttons in the middle, rather than all of it in the 4:3 "
                                                         "middle."));
        ToggleRight("menuspread", settings_.menu_spread);
        EndOff();
        if (narrow) ControlNote(kAmber, T("Needs widescreen on."));
        EndSetting();
        BeginSetting(T("Minimap"), T("Show the current floor in the upper right during play. Area maps reveal "
                                     "additional rooms in gray."));
        ToggleRight("minimap", settings_.minimap);
        EndSetting();
        EndCard();

        Section("HDR");
        BeginCard("hdr");
#ifdef _WIN32
        BeginSetting("HDR", T("On a display with HDR on in Windows: fire, magic, light and the other brightest parts of "
                              "the picture shine brighter than the rest. Off sends the usual picture."), true);
#else
        BeginSetting("HDR", T("On a display with HDR on in the desktop: fire, magic, light and the other brightest parts "
                              "of the picture shine brighter than the rest. Off sends the usual picture."), true);
#endif
        ToggleRight("hdr", settings_.hdr);
        EndSetting();
        DisplayHdr shown = PrimaryHdr();
#ifdef _WIN32
        if (shown.hdr) {
            Status(kIconCheck, kGreen, F("This display: HDR on in Windows, peak {} nits", {std::to_string(shown.peak)}));
        } else {
            Status(kIconWarn, kAmber, T("This display: HDR off in Windows"));
            Wrapped(g_small, kMuted, T("For HDR in the game, turn on Use HDR in Windows' display settings."));
        }
#else
        if (shown.hdr) {
            Status(kIconCheck, kGreen, F("This display: HDR on in the desktop, peak {} nits", {std::to_string(shown.peak)}));
        } else {
            Status(kIconWarn, kAmber, T("This display: HDR off in the desktop"));
            Wrapped(g_small, kMuted, T("For HDR in the game, turn on HDR in the desktop's display settings: KDE Plasma 6, "
                                       "GNOME 48 or later, or a Steam Deck's game mode, on Wayland."));
        }
#endif
        if (settings_.hdr) {
            BeginSetting(T("Peak brightness"), T("The brightest highlights. The display's own peak suits most; lower it if "
                                                 "highlights glare."));
            {
                uint32_t own = shown.peak >= 400 ? shown.peak : 1000;
                uint32_t v = settings_.hdr_peak_nits ? settings_.hdr_peak_nits : own;
                std::string name = F("{} nits", {std::to_string(v)});
                if (!settings_.hdr_peak_nits) name += "  -  " + std::string(T("the display's"));
                if (Slider("peak", v, 400, 4000, name)) settings_.hdr_peak_nits = (v + 5) / 10 * 10;
            }
            EndSetting();
            BeginSetting(T("Scene brightness"), T("How bright the picture is apart from its highlights. 200 nits suits most "
                                                  "rooms; more for a bright room, less for a dark one."));
            Slider("scene", settings_.hdr_scene_nits, 80, 500, F("{} nits", {std::to_string(settings_.hdr_scene_nits)}));
            EndSetting();
        }
        EndCard();
    }

    void GraphicsPage() {
        PageTitle(T("Graphics"), T("Picture quality and speed. A running game takes the changes at once, unless a setting "
                                   "says otherwise."));
        uint32_t& aa = settings_.antialiasing;

        Section(T("QUALITY"));
        BeginCard("presets");
        BeginWideSetting(T("Quality preset"), T("Sets anti-aliasing, upscaling and ambient occlusion together. Pick the "
                                                "closest, then change any of them below."), true);
        {
            int preset = PresetOf(settings_);
            if (Segmented<int>("preset", preset, {kOriginal, kLow, kMedium, kHigh, kUltra},
                               {PresetName(kOriginal), PresetName(kLow), PresetName(kMedium), PresetName(kHigh),
                                PresetName(kUltra)}))
                SetPreset(settings_, preset);
            const char* note = preset == kOriginal ? T("The game as the Xbox showed it: no smoothing, no added shadow. The default.")
                               : preset == kLow    ? T("For handhelds and older graphics: the 3D at half resolution, "
                                                       "smoothed and rebuilt to full size.")
                               : preset == kMedium ? T("For handhelds and laptops: balanced upscaling and soft shadow. It "
                                                       "held 60 FPS on a Legion Go 2 in testing.")
                               : preset == kHigh   ? T("Full resolution, smooth edges and soft shadow.")
                               : preset == kUltra  ? T("As High, with deeper shadow in corners and crevices.")
                                                   : T("Your own mix of the settings below.");
            ControlNote(kMuted, note);
        }
        EndSetting();
        EndCard();

        Section(T("ANTI-ALIASING AND UPSCALING"));
        BeginCard("aa");
#ifdef _WIN32
        BeginSetting(T("Anti-aliasing"), T("Smooths the jagged, shimmering edges of the 3D world. AMD FSR works on any "
                                           "graphics card; NVIDIA DLSS needs a GeForce RTX. The HUD and menus stay sharp."),
                     true);
        Segmented<uint32_t>("aa", aa, {0, 1, 2}, {T("Off"), "AMD FSR", "NVIDIA DLSS"});
        if (aa == 2 && AntiAliasVendor() != 2) ControlNote(kAmber, T("This graphics card has no DLSS: the game uses AMD FSR."));
        else if (aa == 2) ControlNote(kMuted, T("From the game's next start."));
        EndSetting();
        if (aa) VendorFiles(AntiAliasVendor());
#elif defined(CV_FSR_VK)
        // Linux: AMD FSR built into the game; NVIDIA DLSS from NVIDIA's DLSS SDK, which the game links itself to
        BeginSetting(T("Anti-aliasing"), T("Smooths the jagged, shimmering edges of the 3D world. AMD FSR works on any "
                                           "graphics card; NVIDIA DLSS needs a GeForce RTX. The HUD and menus stay sharp."),
                     true);
        Segmented<uint32_t>("aa", aa, {0, 1, 2}, {T("Off"), "AMD FSR", "NVIDIA DLSS"});
        if (aa == 2 && AntiAliasVendor() != 2) ControlNote(kAmber, T("This graphics card has no DLSS: the game uses AMD FSR."));
        EndSetting();
        if (aa == 2 && AntiAliasVendor() == 2) VendorFiles(2);
#else
        BeginSetting(T("Anti-aliasing"), T("Smooths the jagged, shimmering edges of the 3D world, gathered over the frames by "
                                           "the port's own TAA (AMD FSR and NVIDIA DLSS are Windows only). The HUD and "
                                           "menus stay sharp."),
                     true);
        if (aa > 1) aa = 1;  // DLSS chosen on Windows: the TAA here
        Segmented<uint32_t>("aa", aa, {0, 1}, {T("Off"), "TAA"});
        EndSetting();
#endif
        if (aa) ImGui::Dummy({0, S(6)});
        BeginOff(!aa);
        BeginWideSetting(T("Upscaling"), T("Draws the 3D world at a lower resolution and rebuilds it to full size, for a "
                                           "higher frame rate on slower graphics or a handheld. The HUD and menus stay at "
                                           "full resolution."));
        Segmented<uint32_t>("up", settings_.upscaling, {0, 1, 2, 3},
                            {T("Native"), T("Quality"), T("Balanced"), T("Performance")});
        EndOff();
        if (!aa) {
            ControlNote(kAmber, T("Needs anti-aliasing on."));
        } else {
            static const words::Key kUpNotes[] = {
                "The 3D at the screen's full resolution.",
                "The 3D at two thirds of the resolution, its textures as sharp as at full size.",
                "The 3D at 59% of the resolution: a good trade on a handheld.",
                "The 3D at half the resolution: the fastest, a little softer.",
            };
            ControlNote(kMuted, T(kUpNotes[std::min(settings_.upscaling, 3u)]));
        }
        EndSetting();
#ifdef _WIN32
        if (aa == 2 && settings_.upscaling == 3 && gpu::framegen::PreferDlssPresetK(Wide(UsedGpu().name))) {
            BeginOff(!HaveDlssUpscaler());
            BeginSetting(T("DLSS preset K"),
                         T("Speeds up DLSS Performance on GeForce RTX 20 and 30 cards. Fine detail in motion can change. "
                           "Turn off for NVIDIA's automatic selection. Ray Reconstruction uses its own model."));
            ToggleRight("dlssk", settings_.dlss_k);
            EndOff();
            EndSetting();
        }
#endif
        BeginOff(AntiAliasVendor() != 1);
#if defined(_WIN32) || defined(CV_FSR_VK)
        BeginSetting(T("Sharpening"), T("Brings back fine texture detail after AMD FSR smooths the picture; too much "
                                        "outlines the edges. 30% suits most."));
#else
        BeginSetting(T("Sharpening"), T("Brings back fine texture detail after the TAA smooths the picture; too much "
                                        "outlines the edges. 30% suits most."));
#endif
        Slider("sharp", settings_.sharpening, 0, 100,
               settings_.sharpening ? std::to_string(settings_.sharpening) + "%" : std::string(T("Off")));
        EndOff();
        if (!aa) ControlNote(kAmber, T("Needs anti-aliasing on."));
        else if (AntiAliasVendor() == 2) ControlNote(kMuted, T("NVIDIA DLSS has no sharpening of its own."));
        EndSetting();
        EndCard();

        Section(T("LIGHTING AND DETAIL"));
        BeginCard("detail");
        // with anti-aliasing or without (the SDK's OcclusionAlone)
        const std::string ao_label = std::string(T("Ambient occlusion")) + " (AO)";
        BeginSetting(ao_label.c_str(), T("Soft shadow where surfaces meet: in corners, between stones, under ledges "
                                         "and where feet touch the floor. Low is lighter on the graphics card."),
                     true);
        Segmented<uint32_t>("ao", settings_.ambient_occlusion, {0, 1, 2}, {T("Off"), T("Low"), T("High")});
        EndSetting();
        {
            bool rays = TracesRays(settings_.gpu);
            BeginOff(!aa || !rays);
            BeginSetting(T("Ray tracing"), T("Rays through the room itself. Ambient occlusion: found from the room "
                                             "rather than from what the screen shows, so it holds at the screen's "
                                             "edges and behind things. Ray tracing lights the room as a path tracer "
                                             "would: each pixel's light followed through the room, lit by the "
                                             "torches, the braziers and the sky, water's glow on the stone beside it, "
                                             "a torchlit wall's on the floor. Needs a graphics card with DirectX ray "
                                             "tracing, and a fast one."),
                         true);
            Segmented<uint32_t>("rt", settings_.ray_tracing, {0, 1, 5}, {T("Off"), T("AO only"), T("Full")});
            EndOff();
            if (!rays) ControlNote(kAmber, T("This graphics card has no DirectX ray tracing."));
            else if (!aa) ControlNote(kAmber, T("Needs anti-aliasing on."));
            else if (settings_.ray_tracing == 1 && !settings_.ambient_occlusion)
                ControlNote(kAmber, T("Set ambient occlusion to Low or High."));
            else if ((settings_.ray_tracing & 1) && !settings_.ambient_occlusion)
                ControlNote(kAmber, T("Ambient occlusion is off: only the lighting is traced."));
            EndSetting();
            BeginOff(!aa || !rays || !(settings_.ray_tracing & 4));
            BeginSetting(T("Lighting strength"),
                         T("How strongly ray tracing's lighting shows: the light the room's surfaces throw onto each "
                           "other, in place of the flat fill the game lit each room with. 100% keeps each room as "
                           "bright as the game made it; more brings out the glow and the shade."));
            Slider("rtlight", settings_.rt_lighting, 0, 200,
                   settings_.rt_lighting ? std::to_string(settings_.rt_lighting) + "%" : std::string(T("Off")));
            EndOff();
            if (rays && aa && !(settings_.ray_tracing & 4)) ControlNote(kMuted, T("Needs Ray tracing."));
            EndSetting();
#ifdef _WIN32
            const bool tracing = (settings_.ray_tracing & 4) || ((settings_.ray_tracing & 1) && settings_.ambient_occlusion);
            const bool wants_rr = rays && tracing && AntiAliasVendor() == 2;
            const bool available = wants_rr && HaveRayReconstruction();
            BeginOff(!available);
            BeginSetting(T("DLSS Ray Reconstruction"),
                         T("Uses NVIDIA's AI to reduce noise in ray-traced effects. Turn it off to use the built-in filters instead. "
                           "This can improve performance without turning off ray tracing or DLSS."));
            ToggleRight("dlssrr", settings_.dlss_rr);
            EndOff();
            if (!wants_rr) ControlNote(kMuted, T("Requires DLSS and ray tracing."));
            else if (!available) ControlNote(kAmber, T("Ray Reconstruction unavailable."));
            EndSetting();
#endif
            // (ray_tracing_quality, 0 low, 1 medium, 2 high, 3 path traced, is castlevania.toml's alone: Ray tracing
            // is the path traced lighting, and a handheld sets the key to 0 by hand; the launcher keeps what it read,
            // an older release's set to 3 once, settings_version.h)
        }
        BeginSetting(T("Anisotropic filtering"), T("Keeps floors and walls sharp where they are seen at an angle. It costs "
                                                   "little."));
        Segmented<uint32_t>("aniso", settings_.aniso, {0, 2, 4, 8, 16}, {T("Off"), "2x", "4x", "8x", "16x"});
        EndSetting();
        BeginSetting(T("Render scale"), T("The whole picture drawn at more or less than the screen's resolution. Above "
                                          "100% is sharper and far slower; for speed, upscaling is the better way."));
        Segmented<uint32_t>("scale", settings_.render_percent, {50, 75, 100, 150, 200}, {"50%", "75%", "100%", "150%", "200%"});
        EndSetting();
        EndCard();

#ifdef _WIN32  // Linux has none: AMD's and NVIDIA's libraries are Windows ones
        Section(T("FRAME GENERATION"));
        BeginCard("framegen");
        BeginSetting(T("Frame generation"), T("A frame made between each two the game draws, for twice the frame rate on a "
                                              "screen that shows it (120 Hz or more). AMD FSR 3 works on any graphics card; "
                                              "NVIDIA DLSS needs a GeForce RTX 40 or 50. From the next start."), true);
        Segmented<uint32_t>("fg", settings_.frame_generation, {0, 1, 2}, {T("Off"), "AMD FSR 3", "NVIDIA DLSS"});
        EndSetting();
        FrameGenStatus();
        EndCard();
#endif

        Section(T("GRAPHICS CARD"));
        BeginCard("gpu");
        BeginSetting(T("Graphics card"), T("The one the game draws with, from its next start. Automatic takes the fastest: on "
                                           "a laptop the dedicated GPU, not the one in the processor."), true);
        {
            std::vector<std::string> values{""};
            std::vector<std::string> names{T("Automatic")};  // which one, the line below says
            for (const Gpu& g : gpus_)
                if (g.d3d12 && std::find(values.begin(), values.end(), g.name) == values.end()) {
                    values.push_back(g.name);
                    names.push_back(g.name);
                }
            if (std::find(values.begin(), values.end(), settings_.gpu) == values.end()) {  // chosen, gone since
                values.push_back(settings_.gpu);
                names.push_back(F("{}  (not found)", {settings_.gpu}));
            }
            Combo<std::string>("##gpu", settings_.gpu, values, names);
        }
        EndSetting();
        GpuStatus();
        EndCard();
    }

    void ViewPage() {
        PageTitle(T("View"), T("How far and wide you see, how the camera turns, and the movies."));
        Section(T("CAMERA AND DISTANCE"));
        BeginCard("view");
        BeginSetting(T("Field of view"), T("How much of the world the camera takes in: 100% is the game's own, which each "
                                           "room's camera sets; more is wider. Story scenes keep the game's."), true);
        {
            std::string name = std::to_string(settings_.fov) + "%";
            if (settings_.fov == 100) name += "  -  " + std::string(T("the game's"));
            Slider("fov", settings_.fov, 100, 200, name);
        }
        EndSetting();
        BeginSetting(T("Far view"), T("The fog and the draw distance both 4x as far out. Off puts both back to the "
                                      "game's."));
        {
            bool was = settings_.draw_distance == 400 && settings_.fog_distance == 400, on = was;
            ToggleRight("farview", on);
            if (on != was) settings_.draw_distance = settings_.fog_distance = on ? 400 : 100;
        }
        EndSetting();
        BeginSetting(T("Draw distance"), T("How far the world is drawn. Farther shows more once there is less fog, and may "
                                           "show where a room's scenery ends."));
        Segmented<uint32_t>("far", settings_.draw_distance, {100, 150, 200, 400}, {T("Original"), "1.5x", "2x", "4x"});
        EndSetting();
        BeginSetting(T("Fog"), T("The fog and darkness that hide the distance in most rooms: as far out as the game puts "
                                 "it, farther, or none."));
        Segmented<uint32_t>("fog", settings_.fog_distance, {100, 150, 200, 400, 0},
                            {T("Original"), "1.5x", "2x", "4x", T("None")});
        EndSetting();
        EndCard();

        Section(T("CAMERA"));
        BeginCard("camera");
        BeginSetting(T("Invert camera left / right"), T("The right stick and the camera's keys turn the camera the other way."),
                     true);
        ToggleRight("invx", settings_.invert_camera_x);
        EndSetting();
        BeginSetting(T("Invert camera up / down"), T("The right stick and the camera's keys move the camera the other way up "
                                                     "and down."));
        ToggleRight("invy", settings_.invert_camera_y);
        EndSetting();
        BeginSetting(T("Lower Hector in frame"), T("Show more of the room above Hector. At 0% the framing stays unchanged. Try 10% with a wider field of view."));
        Slider("framing", settings_.camera_framing, 0, 20, std::to_string(settings_.camera_framing) + "%");
        EndSetting();
        BeginSetting(T("New camera (experimental)"), T("Near walls, the camera moves closer and Hector fades if he blocks the view. This also works during lock-on. Turn it off to restore the original camera."));
        ToggleRight("newcam", settings_.new_camera);
        ControlNote(kAmber, T("Experimental"));
        EndSetting();
        BeginOff(!settings_.new_camera);
        BeginSetting(T("Lock-on tilt"), T("Use the right stick or mouse to look higher or lower while locked on. Unlock to reset the angle. Requires New camera."));
        ToggleRight("locktilt", settings_.lock_tilt);
        EndSetting();
        EndOff();
        EndCard();

        Section(T("MOUSE"));
        BeginCard("mouse");
        BeginSetting(T("Mouse camera"), T("The mouse turns the camera, held in the game's window and hidden while you play, "
                                          "and its buttons press what the keyboard's list on the Controls page gives "
                                          "them: at first the left attacks, the right guards and the middle locks on; the "
                                          "wheel changes the enemy locked on. The settings menu has the pointer back."),
                     true);
        ToggleRight("mousecam", settings_.mouse_camera);
        EndSetting();
        BeginSetting(T("Mouse sensitivity"), T("How far the camera turns for a move of the mouse, from 10% to 500% of its "
                                               "turn at first."));
        Slider("mousesens", settings_.mouse_sensitivity, 10, 500, std::to_string(settings_.mouse_sensitivity) + "%");
        EndSetting();
        BeginSetting(T("Mouse smoothing"), T("At 0%, mouse turns apply immediately to the play camera. Higher values "
                                              "make the view catch up more gradually. This setting applies when "
                                              "New camera is on."));
        Slider("mousesmooth", settings_.mouse_smoothing, 0, 100, std::to_string(settings_.mouse_smoothing) + "%");
        EndSetting();
        EndCard();

        Section(T("MOVIES"));
        BeginCard("movies");
        BeginSetting(T("HD movies"), T("The story's movies from an HD movie pack in the movies folder. Off plays the "
                                       "game's own."),
                     true);
        ToggleRight("hdmovies", settings_.hd_movies);
        ControlNote(files_.movies ? kMuted : kAmber,
                    files_.movies ? T("Movie pack found in the movies folder.") : T("No movie pack in the movies folder."));
        EndSetting();
        BeginSetting(T("Movie size"), T("Fit: the picture as large as the screen shows it whole, without the black bars. "
                                        "Fill: the whole screen, a little of the picture's top and bottom cut off. "
                                        "Original: the game's own 4:3 frame."));
        Segmented<uint32_t>("movieview", settings_.movie_view, {1, 2, 0}, {T("Fit"), T("Fill"), T("Original")});
        EndSetting();
        EndCard();
    }

    void TexturesPage() {
        PageTitle(T("Textures"), T("An HD texture pack replaces the game's textures with sharper ones. Packs made for "
                                   "PCSX2 work: put the pack's pictures in the textures folder."));
        BeginCard("texpack");
        BeginSetting(T("HD texture pack"), T("Uses the pack in the textures folder. Off shows the game's own textures."),
                     true);
        ToggleRight("texpack", settings_.texture_pack);
        ControlNote(kMuted, T("From the game's next start."));
        EndSetting();
        ImGui::Dummy({0, S(2)});
        if (files_.pictures) Status(kIconCheck, kGreen, F("{} in the textures folder", {words::Pictures(files_.pictures)}));
        else Status(kIconWarn, kMuted, T("No pack in the textures folder"));
        ImGui::Dummy({0, S(4)});
        if (Button(T("Open textures folder"), {0, 0}, Kind::Secondary)) OpenTextures();
        ImGui::SameLine();
        if (Button(T("Check again"), {0, 0}, Kind::Secondary)) rescan_ = true;
        EndCard();

        Section(T("PACK OPTIONS"));
        BeginCard("texdetail");
        bool pack = settings_.texture_pack, maps = pack && settings_.texture_pack_materials;
        BeginOff(!pack);
        BeginSetting(T("Texture size"), T("The largest side a picture is loaded at. Larger is sharper and needs more video "
                                          "memory and loading time."), true);
        Segmented<uint32_t>("texsize", settings_.texture_pack_size, {1024, 2048, 0}, {"1024", "2048", T("Full")});
        EndOff();
        ControlNote(pack ? kMuted : kAmber, pack ? T("From the game's next start.") : T("Needs the HD texture pack on."));
        EndSetting();
        BeginOff(!pack);
        BeginSetting(T("Material maps"), T("A pack's normal and ORM maps (its materials folder) shade its pictures: relief "
                                           "that catches the light, darker crevices, shine on metal."));
        ToggleRight("texmat", settings_.texture_pack_materials);
        EndOff();
        if (!pack) ControlNote(kAmber, T("Needs the HD texture pack on."));
        EndSetting();
        BeginOff(!maps);
        BeginSetting(T("Surface depth"), T("With material maps, bricks, mortar, cracks and carvings get real depth that "
                                           "shifts as the camera moves (parallax), not only shading. Low is shallower and "
                                           "lighter on the graphics card."));
        Segmented<uint32_t>("depth", settings_.surface_depth, {0, 1, 2}, {T("Off"), T("Low"), T("High")});
        EndOff();
        if (!maps) ControlNote(kAmber, pack ? T("Needs material maps on.") : T("Needs the HD texture pack on."));
        EndSetting();
        EndCard();
    }

    // made where the game looks for it when there is none
    void OpenTextures() {
        fs::path t = files_.textures.empty() ? ExeDir() / "textures" : files_.textures;
        std::error_code ec;
        fs::create_directories(t, ec);
        Open(t);
        rescan_ = true;
    }

    void GamePage() {
        PageTitle(T("Game"), T("In-game overlay and behaviour."));
        // one card: three would not fit the window
        BeginCard("game");
        BeginSetting(T("Game language"), T("The European release's text, from its next start. The USA release has English only."), true);
        {
            std::vector<uint32_t> values;
            std::vector<std::string> names;
            for (const GameLanguage& g : kGameLanguages) {
                values.push_back(g.console);
                names.push_back(g.name);
            }
            Combo<uint32_t>("##gamelanguage", settings_.game_language, values, names);
        }
        EndSetting();
        // a fan translation in mods, of the USA release's texts, pictures and voices (common/translation.cpp)
        BeginSetting(T("Translation"), T("A fan translation from the mods folder beside the game, for the USA release, "
                                         "from its next start. The README says where to get one."), true);
        {
            std::vector<std::string> values{""}, names{T("Off")};
            bool listed = settings_.translation.empty();
            for (const cv::TranslationPack& p : packs_) {
                values.push_back(p.folder);
                names.push_back(p.name);
                listed |= p.folder == settings_.translation;
            }
            if (!listed) {  // chosen, then taken out of mods
                values.push_back(settings_.translation);
                names.push_back(F("{} (not in the mods folder)", {settings_.translation}));
            }
            Combo<std::string>("##translation", settings_.translation, values, names);
        }
        EndSetting();
        if (!settings_.translation.empty()) {
            BeginSetting(T("Dubbed voices"), T("The translation's voices in the movies and story scenes. Off keeps the "
                                               "game's own voices, with the translated text."));
            ToggleRight("dub", settings_.translation_dub);
            EndSetting();
        }
        // the volumes (the SDK's mixer, menu.cpp), percent of the game's own mix
        auto percent = [](uint32_t v) { return v ? std::to_string(v) + "%" : std::string(T("Off")); };
        BeginSetting(T("Volume"), T("All of the game's sound. 100% is the game's own mix; up to 200% louder."));
        Slider("volume", settings_.volume, 0, 200, percent(settings_.volume));
        EndSetting();
        BeginSetting(T("Music"), T("Background music during gameplay and in menus."));
        Slider("music", settings_.music_volume, 0, 200, percent(settings_.music_volume));
        EndSetting();
        BeginSetting(T("Movie volume"), T("All sound in pre-rendered movies, including dialogue and music."));
        Slider("movievolume", settings_.movie_volume, 0, 200, percent(settings_.movie_volume));
        EndSetting();
        BeginSetting(T("Sound effects"), T("Everything else: the sounds and the voices of the story scenes."));
        Slider("effects", settings_.effects_volume, 0, 200, percent(settings_.effects_volume));
        EndSetting();
        BeginSetting(T("FPS counter"), T("Shows the frame rate in the corner."));
        ToggleRight("fps", settings_.fps_counter);
        EndSetting();
        BeginSetting(T("Pause on focus loss"), T("Stops the game while another window is in front."));
        ToggleRight("pause", settings_.pause_on_focus_loss);
        EndSetting();
        // only with a Discord application to show it as: the build's, or the settings file's
        if (settings_.discord_available) {
            BeginSetting(T("Discord status"), T("Shows the area you are in, your level and your time played on your "
                                                "Discord profile, while the Discord app runs on this PC."));
            ToggleRight("discord", settings_.discord_presence);
            EndSetting();
        }
        BeginSetting(T("Lament of Innocence save"), T("As the PS2 game with a Lament of Innocence save on the memory "
                                                      "card: a Moai at the far end of the room behind the first "
                                                      "courtyard, beside the potion, for the item list."));
        ToggleRight("lament", settings_.lament_save);
        EndSetting();
        BeginSetting(T("Devil chart progress"), T("Reveals the summoned Devil's hidden counts, with stronger enemies giving more points toward ordinary skills."));
        ToggleRight("devil_chart_progress", settings_.devil_chart_progress);
        EndSetting();
        BeginSetting(T("Evo Crystal Multiplier"), T("Each Evo Crystal an Innocent Devil takes counts this many times "
                                                    "toward its evolution, for the late forms that want 70 to 100 "
                                                    "crystals of a kind. 1x: one, as in the game."));
        Segmented<uint32_t>("evo", settings_.evo_crystals, {1, 2, 4, 8}, {"1x", "2x", "4x", "8x"});
        EndSetting();
        BeginSetting(T("Level 1 Skeletons give no EXP"), T("As in the first PS2 release: Evo Crystals and "
                                                           "Devil ability progress can be gathered from them "
                                                           "without Hector or the Devil levelling up."));
        ToggleRight("skeleton_no_exp", settings_.skeleton_no_exp);
        EndSetting();
        BeginSetting(T("Settings menu key"), T("Opens the in-game settings. Pick another if F10 does nothing on your keyboard "
                                               "(laptops often need Fn for it). L3 + R3 on a controller always works."));
        static const std::vector<uint32_t> keys = {VK_F10, VK_F1, VK_F2, VK_F4, VK_F5, VK_F6, VK_F7, VK_F8, VK_F9,
                                                   VK_F11, VK_F12, VK_INSERT, VK_HOME, VK_END, VK_PRIOR, VK_NEXT,
                                                   VK_PAUSE, VK_SCROLL, VK_OEM_3};
        // a key Windows does not name gets one of the language's
        std::vector<std::string> names;
        for (uint32_t k : keys) names.push_back(KeyName(k));
        Combo<uint32_t>("##key", settings_.menu_key, keys, names);
        EndSetting();
        BeginSetting(T("Keep launcher open"), T("Leave this window open while the game runs."));
        ToggleRight("keep", settings_.keep_open);
        EndSetting();
        BeginSetting(T("Desktop shortcut"),
                     T(CV_WIN_LINUX("Puts a shortcut to this launcher on your desktop, with the game's crest as its icon. The icon is made from your own game files.",
                                    "Adds this launcher to your applications menu, and to your desktop if it has a Desktop folder, with the game's crest as its icon. The icon is made from your own game files.")));
        {
            const char* create = T("Create");
            float bw = g_italic->CalcTextSizeA(g_italic->FontSize, FLT_MAX, 0, create).x + S(48);
            ImGui::SetCursorPosX(ImGui::GetContentRegionMax().x - bw);
            if (Button(create, {bw, S(34)}, Kind::Secondary)) {
                // the crest as the window's icon has it: a dev build's own icon needs no file
                std::vector<uint8_t> px;
                if (!icon_) MakeCrest(files_, &px).Release();
                shortcut_ = MakeShortcut(px) ? 1 : 2;
            }
            g_marks.Mark("shortcut");
            if (shortcut_ == 1) ControlNote(kGreen, T("Shortcut created"));
            else if (shortcut_ == 2) ControlNote(kRed, T("The shortcut could not be created"));
        }
        EndSetting();
#ifdef _WIN32
        BeginSetting(T("Check for updates on start"),
                     T("Looks up the newest release on GitHub each time the launcher opens and offers it on the Home page. An update replaces only the program files: saves, settings and textures are never touched."));
        ToggleRight("updates", settings_.update_check);
        EndSetting();
#endif
        EndCard();
    }

    void ControlsPage() {
        PageTitle(T("Controls"), T("Xbox, PlayStation and Switch controllers play as player 1, with rumble. The keyboard "
                                   "plays alongside."));
        BeginCard("layout");
        BeginSetting(T("Button layout"), T("PS2 shows the PS2's button icons and gives a controller the PS2's shoulders: L1 "
                                           "resets the camera, R1 guards, L2 and R2 lock on. The keyboard keeps its keys."), true);
        Segmented<uint32_t>("layout", settings_.button_layout, {0, 1}, {"Xbox", "PS2"});
        EndSetting();
        EndCard();
        BeginCard("sticks");
        BeginSetting(T("Stick response"), T("PS2: Hector walks any way the stick points, from a slow walk up, as on the PS2. "
                                            "Xbox: the Xbox release's, where a stick near up, down, left or right walks "
                                            "straight along it."), true);
        Segmented<bool>("stick", settings_.ps2_stick, {true, false}, {"PS2", "Xbox"});
        EndSetting();
        std::string sprint = F("Click the left stick in (L3), or press {}, while Hector walks: he sprints at this speed "
                               "until you let go of the stick. Only his walk is faster: enemies, his dodge, jumps and "
                               "attacks keep their speed.", {KeysName(settings_.keys[cv::kKeySprint])});
        BeginSetting(T("Sprint"), sprint.c_str());
        Segmented<uint32_t>("sprint", settings_.sprint, {0, 125, 150, 200}, {T("Off"), "1.25x", "1.5x", "2x"});
        EndSetting();
        std::string stays = F("On: click the left stick in (L3), or press {}, once to sprint and again to walk: Hector "
                              "sprints each time he walks, even after he stops. Off: the sprint ends once you let go of "
                              "the stick.", {KeysName(settings_.keys[cv::kKeySprint])});
        BeginSetting(T("Sprint stays on"), stays.c_str());
        ToggleRight("sprintstays", settings_.sprint_stays);
        EndSetting();
        std::string speed = F("Click the right stick in (R3), or press {}: the whole game runs at this speed until you "
                              "click it again. A sign at the screen's top right shows it is on.",
                              {KeysName(settings_.keys[cv::kKeySpeedUp])});
        BeginSetting(T("Speed-up"), speed.c_str());
        Segmented<uint32_t>("speedup", settings_.speed_up, {0, 2, 4}, {T("Off"), "2x", "4x"});
        EndSetting();
        std::string title = F("Hold both for a second ({} and {} on the keyboard) to return to the title screen. "
                              "Unsaved progress is lost.",
                              {KeysName(settings_.keys[cv::kKeyStart]), KeysName(settings_.keys[cv::kKeyBack])});
        BeginSetting(settings_.button_layout == 1 ? T("Select + Start: back to the title") : T("Back + Start: back to the title"),
                     title.c_str());
        ToggleRight("title", settings_.title_combo);
        EndSetting();
        EndCard();
        BeginCard("keys");
        KeysCard();
        EndCard();
    }

    // the keyboard's keys (common/keys.h): each input's two as keycaps; one clicked waits for the key to put there
    // (TakeKey), one right-clicked is cleared
    void KeysCard() {
        Text(g_semi, kText, T("Keyboard"));
        Wrapped(g_small, kMuted, T("Click a key, then press the one to use instead. Escape cancels, a right-click clears "
                                   "it, and a key given to one action leaves the one that had it. The buttons are named by "
                                   "what the game's own controller settings (in its Options) have them do at first: "
                                   "change those there, and each key keeps its button."));
        Wrapped(g_small, kMuted, T("For a mouse button, click it on the key that waits. The mouse's buttons press only "
                                   "with Mouse camera on."));
        ImGui::Dummy({0, S(6)});
        if (key_input_ >= 0) TakeKey();
        // the labels of the inputs, as words.h has them (a label without a row there does not compile)
        static constexpr words::Key kLabels[cv::kKeyInputCount] = {
            "Move up", "Move down", "Move left", "Move right", "Camera up", "Camera down", "Camera left", "Camera right",
            "Jump (A)", "Attack (X)", "Ability (Y)", "Final attack / Confirm (B)", "Guard (RT)", "Camera reset (LT)",
            "Change lock-on (LB)", "Lock-on on / off (RB)", "Start", "Back", "D-pad up", "D-pad down", "D-pad left",
            "D-pad right", "Sprint (L3)", "Speed-up (R3)"};
        bool over_key = false;  // the pointer over a keycap: a click elsewhere stops the wait
        float slot = S(150), gap = S(8);
        for (const auto& column : cv::kKeyColumns) {
            for (cv::KeyInput in : column) {
                const char* label = in == cv::kKeyBack && settings_.button_layout == 1 ? "Select" : T(kLabels[in]);
                float y = ImGui::GetCursorPosY();
                ImGui::SetCursorPosY(y + S(5));
                ImGui::TextUnformatted(label);
                ImGui::SameLine(ImGui::GetContentRegionMax().x - 2 * slot - gap);
                ImGui::SetCursorPosY(y);
                over_key |= KeySlot(in, 0, slot);
                ImGui::SameLine(0, gap);
                ImGui::SetCursorPosY(y);
                over_key |= KeySlot(in, 1, slot);
            }
            ImGui::Dummy({0, S(8)});
        }
        if (key_input_ >= 0 && !over_key && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)))
            key_input_ = -1;
        // the settings menu's own key, the Game page's
        float y = ImGui::GetCursorPosY();
        ImGui::SetCursorPosY(y + S(3));
        ImGui::TextUnformatted(T("Settings menu"));
        ImGui::SameLine(ImGui::GetContentRegionMax().x - 2 * slot - gap);
        ImGui::SetCursorPosY(y);
        Keycap((KeyName(settings_.menu_key) + "  |  L3 + R3").c_str());
        ImGui::Dummy({0, S(4)});
        if (Button(T("Default keys"), {0, 0}, Kind::Secondary)) {
            settings_.keys = DefaultKeys();
            key_input_ = -1;
        }
    }

    // one of an input's keys as a keycap: its name, "-" for none, and the green bar while it waits for a key; true
    // when the pointer is over it
    bool KeySlot(cv::KeyInput in, int which, float width) {
        ImVec2 size{width, S(30)};
        ImVec2 a = ImGui::GetCursorScreenPos();
        // a mouse button pressed on the key that waits is the one to take (the press that started the wait came first)
        bool took = false;
        if (key_input_ == in && key_slot_ == which && ImGui::IsMouseHoveringRect(a, a + size)) {
            static constexpr uint32_t kButtons[] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
            for (int b = 0; b < 5 && !took; b++)
                if (ImGui::IsMouseClicked(b)) {
                    TakeButton(kButtons[b]);
                    took = true;
                }
        }
        uint16_t vk = settings_.keys[in][which];
        bool waiting = key_input_ == in && key_slot_ == which;
        std::string id = std::string("key.") + cv::kKeyInputs[in].name + "." + std::to_string(which);
        std::string text = waiting ? T("Press a key") : vk ? KeyName(vk) : "-";
        // on its press, not its release: the next press on it is a mouse button's to take
        bool clicked = NavButton(id.c_str(), size, ImGuiButtonFlags_PressedOnClick) && !took;
        g_marks.Mark(id);
        bool hover = ImGui::IsItemHovered();
        float t = Ease(ImGui::GetItemID(), waiting, 16);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(a + ImVec2(0, S(2)), a + size + ImVec2(0, S(2)), Rgb(0, 2, 12));
        dl->AddRectFilledMultiColor(a, a + size, hover ? kCardHi : Rgb(8, 22, 66), hover ? kCardHi : Rgb(8, 22, 66),
                                    Rgb(4, 14, 50), Rgb(4, 14, 50));
        if (t > 0.01f) dl->AddRectFilled(a, a + size, Fade(Mix(kAccentLo, kAccent, 0.5f), 0.85f * t));
        dl->AddRect(a, a + size, waiting ? kAccentHi : hover ? kLineHi : kLine);
        ImGui::PushFont(g_semi);
        ImVec2 ts = ImGui::CalcTextSize(text.c_str());
        ImVec2 tp = a + ImVec2(std::max(S(6), (size.x - ts.x) * 0.5f), (size.y - ts.y) * 0.5f);
        dl->PushClipRect(a, a + size, true);
        dl->AddText(tp, vk || waiting ? kText : kMuted, text.c_str());
        dl->PopClipRect();
        ImGui::PopFont();
        if (clicked) {
            key_input_ = in;
            key_slot_ = which;
            g_key_pressed = 0;  // a key from before the click is not the one
        }
        if (hover && !took && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            settings_.keys[in][which] = 0;
            if (waiting) key_input_ = -1;
        }
        return hover;
    }

    // a mouse button clicked on the key that waits, which another input that has it leaves
    void TakeButton(uint32_t vk) {
        for (auto& keys : settings_.keys)
            for (uint16_t& k : keys)
                if (k == vk) k = 0;
        settings_.keys[key_input_][key_slot_] = uint16_t(vk);
        key_input_ = -1;
        key_held_ = vk;
    }

    // the key pressed for the one waiting: Escape stops the wait, the settings menu's key is not taken, a key another
    // input has leaves it
    void TakeKey() {
        uint32_t vk = g_key_pressed.exchange(0);
        if (!vk) return;
        if (vk == VK_ESCAPE) {
            key_input_ = -1;
            return;
        }
        if (!cv::KeyBindable(vk)) return;
        if (vk == settings_.menu_key) {
            Note(F("{} opens the settings menu: choose another key.", {KeyName(vk)}));
            return;
        }
        for (auto& keys : settings_.keys)
            for (uint16_t& k : keys)
                if (k == vk) k = 0;
        settings_.keys[key_input_][key_slot_] = uint16_t(vk);
        key_input_ = -1;
        key_held_ = vk;
    }

    // the keyboard is the page's to move through and press with, but while a key is waited for and while the one
    // just taken is still held (Space and Enter would press the keycap again, the arrows move off it)
    void KeyNavigation() {
        if (page_ != kControls) key_input_ = -1;  // another page: the wait is over
        if (key_held_ && !(GetAsyncKeyState(int(key_held_)) & 0x8000)) key_held_ = 0;
        g_key_waiting = key_input_ >= 0;
        ImGuiIO& io = ImGui::GetIO();
        if (g_key_waiting || key_held_) io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
        else io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    }

    void FilesPage() {
        PageTitle(T("Game files"), T("Your own copy of the game: the USA (NTSC-U) or European (PAL) release, as a disc image or extracted."));
        BeginCard("status");
        if (files_.assets.empty()) {
            Status(kIconWarn, kRed, T("No assets folder found"));
        } else {
            if (files_.xbe.release != Release::Missing) CopyStatus(kIconCheck, kXbe, files_.xbe);
            else if (files_.isos.empty()) Status(kIconWarn, kMuted, F("{}  -  not extracted", {kXbe}));  // none beside an image
            for (const Files::Image& iso : files_.isos) {
                std::string name = Utf8(iso.path.filename().wstring());
                if (iso.copy.release == Release::Missing) Status(kIconWarn, kRed, F("{}  -  not an Xbox disc image", {name}));
                else CopyStatus(kIconDisc, name, iso.copy);
            }
        }
        if (!files_.exe)
            Status(kIconWarn, kRed, T(CV_WIN_LINUX("Castlevania.exe is not beside the launcher",
                                                   "Castlevania is not beside the launcher")));
        if (!files_.assets.empty() && files_.xbe.release == Release::Missing && files_.isos.empty())
            Wrapped(g_small, kMuted, T("Add your disc image (.iso), or extract the disc into the assets folder: default.xbe "
                                       "with its data, movie and sound folders."));
        if (!files_.assets.empty()) Wrapped(g_small, kMuted, Utf8(files_.assets.wstring()).c_str());
        ImGui::Dummy({0, S(6)});
        if (import_.running) {
            Progress(import_.progress, {-FLT_MIN, S(36)}, T("Copying disc image..."));
        } else {
            if (Button(T("Add disc image"), {0, 0}, Kind::Primary)) AddImage();
            ImGui::SameLine();
            if (Button(T("Open folder"), {0, 0}, Kind::Secondary)) {
                fs::path a = files_.assets.empty() ? ExeDir() / "assets" : files_.assets;
                std::error_code ec;
                fs::create_directories(a, ec);
                Open(a);
                rescan_ = true;
            }
            ImGui::SameLine();
            if (Button(T("Check again"), {0, 0}, Kind::Secondary)) rescan_ = true;
        }
        EndCard();
        BeginCard("folders");
        Text(g_semi, kText, T("Saves and logs"));
        Wrapped(g_small, kMuted, T(CV_WIN_LINUX("Saves are kept beside the game in hdd\\E\\UDATA\\4b4e002d.",
                                                "Saves are kept beside the game in hdd/E/UDATA/4b4e002d.")));
        ImGui::Dummy({0, S(4)});
        if (Button(T("Open saves"), {0, 0}, Kind::Secondary)) {
            fs::path s = ExeDir() / kSaves;
            std::error_code ec;
            Open(fs::exists(s, ec) ? s : ExeDir());
        }
        ImGui::SameLine();
        if (Button(T("Open logs"), {0, 0}, Kind::Secondary)) {
            std::error_code ec;
            Open(fs::exists(ExeDir() / "logs", ec) ? ExeDir() / "logs" : ExeDir());
        }
        EndCard();
    }

    // a copy of the game: which release it is, and that it plays
    void CopyStatus(uint32_t icon, const std::string& name, const Copy& copy) {
        if (copy.release == Release::Other)
            Status(kIconWarn, kRed, F("{}  -  another release, only the USA and European ones work", {name}));
        else if (copy.europe())
            Status(icon, kGreen, copy.release == Release::Match ? F("{}  -  European release, ready", {name})
                                                                : F("{}  -  European release (patched header), ready", {name}));
        else
            Status(icon, kGreen, copy.release == Release::Match ? F("{}  -  USA release, ready", {name})
                                                                : F("{}  -  USA release (patched header), ready", {name}));
    }

    bool Play() {
        bool ok = settings_.Save();
        saved_ = Snapshot();
        if (!ok) {
            Note(SaveProblem(), true);
            return true;
        }
        // a first run, another card or a new driver: the shaders prepared first, then the game (HomePage)
        if (Prepare::Needed(UsedGpu())) {
            prepare_.Start(files_.Player(settings_.release));
            play_after_prepare_ = true;
            return true;
        }
        return Launch();
    }

    // the game started; false: the launcher closes (unless kept open). Not while an update is being put in place on
    // this install (PlaceLock, held until the game has started): this window's, whose Play is off meanwhile, or
    // another window's, which says another window is busy with it
    bool Launch() {
        PlaceLock placing;
        if (placing.Busy()) {
            Note(Say({Failure::Busy}), true);
            return true;
        }
        fs::path exe = files_.Player(settings_.release);
#ifndef _WIN32
        std::string path = exe.string(), dir = ExeDir().string();
        char* argv[] = {path.data(), nullptr};
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addchdir_np(&actions, dir.c_str());
        pid_t pid = 0;
        int e = posix_spawn(&pid, path.c_str(), &actions, nullptr, argv, environ);
        posix_spawn_file_actions_destroy(&actions);
        if (e) {
            Note(F("Could not start the game (error {})", {std::to_string(e)}), true);
            return true;
        }
        std::thread([pid] { waitpid(pid, nullptr, 0); }).detach();  // reaped when it ends
#else
        std::wstring cmd = L"\"" + exe.wstring() + L"\"";
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, ExeDir().c_str(), &si, &pi)) {
            Note(F("Could not start the game (error {})", {std::to_string(GetLastError())}), true);
            return true;
        }
        // the game may bring its window to the front
        AllowSetForegroundWindow(pi.dwProcessId);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
#endif
        Note(T("Game started"));
        return settings_.keep_open;
    }

#ifndef _WIN32
    // Linux: SDL's file dialog (the desktop's portal, else zenity) answers later, from another thread perhaps;
    // the frame after takes the file (Picked)
    void AddImage() {
        static std::string iso, all;  // the dialog keeps the filters' names while it is up
        iso = T("Xbox disc image (*.iso)");
        all = T("All files");
        static SDL_DialogFileFilter filters[2];
        filters[0] = {iso.c_str(), "iso"};
        filters[1] = {all.c_str(), "*"};
        SDL_ShowOpenFileDialog(
            [](void* self, const char* const* files, int) {
                auto* l = static_cast<Launcher*>(self);
                std::lock_guard lock(l->picked_lock_);
                if (files && files[0]) l->picked_ = files[0];
            },
            this, g_window, filters, 2, nullptr, false);
    }

    void Picked() {
        fs::path from;
        {
            std::lock_guard lock(picked_lock_);
            if (picked_.empty()) return;
            from = std::exchange(picked_, {});
        }
        ImportFrom(from);
    }
#else
    void AddImage() {
        wchar_t file[MAX_PATH] = {};
        // pairs of a name and its pattern, each ended by a NUL, the list by another (c_str's)
        std::wstring filter = Wide(T("Xbox disc image (*.iso)")) + L'\0' + L"*.iso" + L'\0' + Wide(T("All files")) + L'\0' +
                              L"*.*" + L'\0';
        std::wstring title = Wide(T("Your Castlevania: Curse of Darkness disc image"));
        OPENFILENAMEW ofn{sizeof(ofn)};
        ofn.hwndOwner = g_hwnd;
        ofn.lpstrFilter = filter.c_str();
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrTitle = title.c_str();
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&ofn)) return;
        ImportFrom(file);
    }
#endif

    void ImportFrom(const fs::path& from) {
        fs::path assets = files_.assets.empty() ? ExeDir() / "assets" : files_.assets;
        fs::path to = assets / from.filename();
        std::error_code ec;
        if (fs::equivalent(from.parent_path(), assets, ec)) {
            Note(T("That image is already in the assets folder"));
            rescan_ = true;
            return;
        }
        import_.Start(from, to);
        rescan_ = true;
    }

    // the player's own pictures: the pack's logo; the crest of the icon a Windows dev build has, else the one made
    // from the player's files (MakeCrest), made again when what it is made from changes
    void LoadArt() {
        if (!icon_tried_) {
            icon_tried_ = true;
            crest_ = LoadCrest();
            icon_ = crest_.view != nullptr;
        }
        fs::path from = files_.crest.empty() ? files_.title : files_.crest;
        if (!icon_ && from != crest_from_) {
            crest_.Release();
            crest_from_ = from;
            std::vector<uint8_t> px;
            crest_ = MakeCrest(files_, &px);
            if (!px.empty()) SetWindowIcon(px, 256);  // the taskbar's too
        }
        if (files_.logo == logo_file_) return;
        logo_.Release();
        logo_file_ = files_.logo;
        if (!logo_file_.empty()) logo_ = LoadLogo(logo_file_, uint32_t(S(1100)));
    }

    Settings settings_;
    Files files_;
    std::vector<Gpu> gpus_;
    Gpu auto_gpu_;
    Picture logo_, crest_;
    fs::path logo_file_;
    fs::path crest_from_;                    // what crest_ was made from (MakeCrest)
    bool icon_tried_ = false, icon_ = false;  // the icon looked for; crest_ is the icon's
    Import import_;
#ifndef _WIN32
    std::mutex picked_lock_;
    fs::path picked_;  // the dialog's file, for the next frame (Picked)
#endif
    Prepare prepare_;
    bool play_after_prepare_ = false;
    std::vector<Res> modes_;
    FrameGenDownload fg_download_;
    Updater updater_;
    std::string status_, saved_, shown_language_;
    double status_time_ = -100;
    bool status_lasting_ = false;  // a failure's note, kept until the next action (Note)
    int status_page_ = 0;          // the page it came on
    bool rescan_ = false;
    int shortcut_ = 0;  // the Desktop shortcut row's last try: 1 made, 2 not
    std::vector<cv::TranslationPack> packs_;  // the fan translations in mods (common/translation_packs.h)
    int page_ = 0;
    int page_scrolled_ = 0;  // the page the page area's scroll belongs to
    int key_input_ = -1, key_slot_ = 0;  // the key the Controls page waits for: its input (common/keys.h), which of its two
    uint32_t key_held_ = 0;              // the key just taken, while it is held (KeyNavigation)
};

Launcher* g_launcher = nullptr;
bool g_running = true;

void LauncherNewFrame(bool focused) {
#ifdef _WIN32
    LauncherPadsFrame(focused);
#else
    ImGuiIO& io = ImGui::GetIO();
    if (!focused) io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
#ifdef CV_LAUNCHER_TEST
    // A single button down and up through the normal ImGui input queue, without touching the desktop.
    static const char* state = std::getenv("CV_LAUNCHER_STATE");
    if (state && std::getenv("CV_TEST_PAD")) {
        static const std::string file = std::string(state) + ".pad";
        static ImGuiKey held = ImGuiKey_None;
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        std::error_code ec;
        if (held != ImGuiKey_None) {
            io.AddKeyEvent(held, false);
            held = ImGuiKey_None;
            fs::remove(file, ec);
        } else if (fs::exists(file, ec)) {
            std::string name;
            std::getline(std::ifstream(file), name);
            for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k)
                if (name == ImGui::GetKeyName(ImGuiKey(k))) {
                    held = ImGuiKey(k);
                    io.AddKeyEvent(held, true);
                    break;
                }
        }
    }
#endif
#endif
    ImGui::NewFrame();
}

#ifdef _WIN32
// one frame: the scale the window's size gives, the launcher, shown
void PaintFrame() {
    if (IsIconic(g_hwnd) || !g_launcher) return;
    if (g_toggle_full) {
        g_toggle_full = false;
        ToggleFullScreen();
    }
    Rescale();
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    LauncherNewFrame(GetForegroundWindow() == g_hwnd);
    if (!g_launcher->Frame()) g_running = false;
    ImGui::Render();
    ImVec4 bg = V(kBg);
    const float clear[4] = {bg.x, bg.y, bg.z, 1};
    g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
    g_ctx->ClearRenderTargetView(g_rtv, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    g_swap->Present(1, 0);
}
#endif

// a download's outcome without the window, for tests (tools/cvtest/download_test.py): update/fetch.txt beside the
// launcher, the failure's name (none), its number, then the sentence the player would read, in the launcher's language
void WriteFetchReport(const Failed& f) {
    std::error_code ec;
    fs::create_directories(ExeDir() / "update", ec);
    std::ofstream out(ExeDir() / "update" / "fetch.txt", std::ios::binary);
    out << kFailureNames[int(f.why)] << " " << f.code << "\n" << Say(f) << "\n";
}

// --update-check's and --update-apply's report (update/check.txt): the state, the release here, the newest, its
// package, the error (each "-" when empty), the failure's name (game-open: the game was running), then the sentence the
// Home page's update row would say
void WriteCheckReport(std::ofstream& out, int state, const std::string& own, const std::string& tag,
                      const std::string& asset, const std::string& error, bool game_open, const Failed& failed) {
    auto field = [](const std::string& v) { return v.empty() ? std::string("-") : v; };
    out << state << " " << field(own) << " " << field(tag) << " " << field(asset) << " " << field(error) << " "
        << (game_open ? "game-open" : kFailureNames[int(failed.why)]) << "\n"
        << (game_open ? std::string(T("Close the game before updating.")) : Say(failed)) << "\n";
}

// --fetch <url> <to>, for tests: the launcher's own download of url into the file to (retries, continuing where it
// stopped, through <to>.part), as the vendors' files and an update's package are downloaded; and, on Windows,
// --unpack <zip> <into> [--tar <tar.exe>] [<name>...]: their unpacking by tar (System32's, unless given), and by the
// launcher itself when that tar is missing or fails (Extract). The
// outcome in update/fetch.txt (WriteFetchReport); exit code 0 when it went through, 1 when not, 2 a wrong command
int TestFetch(const std::vector<std::string>& args) {
    Settings settings;  // the language the sentence is in
    settings.Load();
    words::Set(settings.language);
    if (args.size() < 3) return 2;
    std::atomic<float> progress{0};
    Cancel cancel;
    Failed f;
#ifdef _WIN32
    if (args[0] == "--fetch") {
        f = Download(Wide(args[1]), fs::path(Wide(args[2])), progress, 0, 1, cancel);
    } else {
        fs::path tar;
        std::vector<std::wstring> names;
        for (size_t i = 3; i < args.size(); i++) {
            if (args[i] == "--tar" && i + 1 < args.size()) tar = fs::path(Wide(args[++i]));
            else names.push_back(Wide(args[i]));
        }
        // CV_TEST_STOP_FILE=<file>: the player's close as a test makes it, once that file is there (looked for every
        // 50 ms): the unpacking is stopped as the launcher's close stops it
        std::atomic<bool> done{false};
        std::thread watch;
        if (const char* stop = std::getenv("CV_TEST_STOP_FILE"); stop && *stop) {
            watch = std::thread([&cancel, &done, file = fs::path(Wide(stop))] {
                for (std::error_code e; !done; Sleep(50))
                    if (fs::exists(file, e)) return cancel.Stop();
            });
        }
        f = Extract(fs::path(Wide(args[1])), fs::path(Wide(args[2])), names, &cancel, tar);
        done = true;
        if (watch.joinable()) watch.join();
    }
#else
    if (args[0] != "--fetch") return 2;
    f = FetchUrl(args[1], fs::path(args[2]), 0, progress, 0, 1, cancel);
#endif
    WriteFetchReport(f);
    return f ? 1 : 0;
}

}  // namespace

#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    // the command line's arguments, each matched whole as on Linux (through 1.15.1's first build a switch was looked for
    // anywhere in the command line, the program's own path included: a folder named with --update-apply in it turned a
    // player's start into an unattended update)
    std::vector<std::string> args;
    {
        int argc = 0;
        wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        for (int a = 1; a < argc; a++) args.push_back(Utf8(argv[a]));
        LocalFree(argv);
    }
    auto has = [&](const char* flag) { return std::find(args.begin(), args.end(), flag) != args.end(); };
    // the argument after a switch, empty when there is none
    auto after = [&](const char* flag) {
        auto it = std::find(args.begin(), args.end(), flag);
        return it == args.end() || it + 1 == args.end() ? std::string() : *(it + 1);
    };
    if (has("--check-fonts")) return CheckFonts();
    if (has("--list-gpus")) return ListGpus();
#ifdef CV_LAUNCHER_TEST
    if (has("--list-gamepads")) return ListLauncherPads();
#endif
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // WIC, for the pack's logo
    if (!args.empty() && (args[0] == "--fetch" || args[0] == "--unpack")) return TestFetch(args);
    // --download-framegen 1 (AMD FSR 3) or 2 (NVIDIA DLSS): the Graphics page's download, without the window; exit
    // code 0 once the files are there and this download went through (a failed replacement of files already there: 1)
    if (has("--download-framegen")) {
        uint32_t kind = uint32_t(std::strtoul(after("--download-framegen").c_str(), nullptr, 10));
        if (kind != 1 && kind != 2) return 2;
        FrameGenDownload d;
        d.Start(kind, ExeDir());
        if (d.worker.joinable()) d.worker.join();
        WriteFetchReport(d.failed);
        return !d.failed && HaveFrameGen(ExeDir(), kind) ? 0 : 1;
    }
    // --update-check: the newest release looked up without the window, the answer in update\check.txt (the state and
    // the release); exit code 0 up to date, 3 an update available, 2 a developer build, 4 GitHub busy, 1 GitHub not
    // reached.
    // --update-apply: the update brought in too (the launcher is not restarted); exit code 0 once it is in place
    if (has("--update-check") || has("--update-apply")) {
        bool apply = has("--update-apply");
        Updater u;
        u.Check(true);
        if (u.worker.joinable()) u.worker.join();
        Updater::State s = u.state;
        if (apply && s == Updater::State::Available) {
            u.Apply();
            if (u.worker.joinable()) u.worker.join();
            s = u.state;
        }
        std::error_code ec;
        fs::create_directories(ExeDir() / L"update", ec);
        std::ofstream out(ExeDir() / L"update" / L"check.txt");
        WriteCheckReport(out, int(s), u.own, u.latest.tag, u.latest.asset, u.error, u.game_open, u.failed);
        return s == Updater::State::UpToDate || s == Updater::State::Restart ? 0
               : s == Updater::State::Available ? 3
               : s == Updater::State::Developer ? 2
               : s == Updater::State::Busy ? 4 : 1;
    }
    float scale = float(GetDpiForSystem()) / 96.0f;
    {
        Settings settings;  // the language, for the window's title and an error before the launcher is up
        settings.Load();
        words::Set(settings.language);
    }

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"CastlevaniaLauncher";
    RegisterClassExW(&wc);
    // a window of its own size that can be resized, maximized or made full screen (F11): the layout scales to it.
    // At 100%, unless the screen's work area is smaller: then as large as fits nine tenths of it
    DWORD style = WS_OVERLAPPEDWINDOW;
    RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    float zoom = std::min({1.0f, 0.9f * float(work.right - work.left) / (kBaseW * scale),
                           0.9f * float(work.bottom - work.top) / (kBaseH * scale)});
    zoom = std::max(zoom, kMinZoom);
    RECT r{0, 0, LONG(kBaseW * scale * zoom), LONG(kBaseH * scale * zoom)};
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, GetDpiForSystem());
    int w = r.right - r.left, h = r.bottom - r.top;
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, Wide(T("Castlevania: Curse of Darkness - Launcher")).c_str(), style,
                             work.left + (work.right - work.left - w) / 2, work.top + (work.bottom - work.top - h) / 2,
                             w, h, nullptr, nullptr, inst, nullptr);
    scale *= zoom;
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    // Windows 11: the title bar in the menus' navy, its words in the logo's gold, its edge light blue
    COLORREF caption = RGB(1, 6, 28), words = RGB(236, 206, 140), edge = RGB(56, 130, 190);
    DwmSetWindowAttribute(g_hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
    DwmSetWindowAttribute(g_hwnd, 36 /* DWMWA_TEXT_COLOR */, &words, sizeof(words));
    DwmSetWindowAttribute(g_hwnd, 34 /* DWMWA_BORDER_COLOR */, &edge, sizeof(edge));
    if (!CreateDevice(g_hwnd)) {
        MessageBoxW(nullptr, Wide(T("Direct3D 11 is not available.")).c_str(), L"Castlevania Launcher", MB_ICONERROR);
        return 1;
    }
    if (std::getenv("XBE_BACKGROUND")) {
        // tests: behind the other windows, without the focus (its clicks are its own, its pictures read from it)
        ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
        SetWindowPos(g_hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else {
        ShowWindow(g_hwnd, show);
    }
    UpdateWindow(g_hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    g_scale = scale;
    Style();
    Fonts();
    g_font_scale = scale;
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);
    LauncherPadsInit();

    Launcher launcher;
    // --page home|display|graphics|view|textures|game|controls|files opens on that page
    static const wchar_t* kPageNames[kPageCount] = {L"home", L"display", L"graphics", L"view",
                                                    L"textures", L"game", L"controls", L"files"};
    for (int i = 0; i < kPageCount; i++)
        if (has("--page") && Wide(after("--page")) == kPageNames[i]) launcher.ShowPage(i);
    // --updated <release>: started by the launcher before, which put this one in place (Updater)
    if (has("--updated") && !after("--updated").empty()) launcher.Updated(after("--updated"));
    g_launcher = &launcher;
    g_paint = PaintFrame;
    while (g_running) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) g_running = false;
        }
        if (!g_running) break;
        if (IsIconic(g_hwnd)) {
            Sleep(50);
            continue;
        }
        PaintFrame();
    }
    g_paint = nullptr;
    g_launcher = nullptr;

    LauncherPadsShutdown();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    if (g_rtv) g_rtv->Release();
    g_swap->Release();
    g_ctx->Release();
    g_dev->Release();
    DestroyWindow(g_hwnd);
    return 0;
}
#else
// Linux: SDL's window at the display's scale, drawn with OpenGL 3; ImGui's input from the SDK's SDL layer
int main(int argc, char** argv) {
    if (argc > 1 && !std::strcmp(argv[1], "--fetch")) return TestFetch(std::vector<std::string>(argv + 1, argv + argc));
    for (int a = 1; a < argc; a++)
        if (!std::strcmp(argv[a], "--check-fonts")) return CheckFonts();
        else if (!std::strcmp(argv[a], "--list-gpus")) return ListGpus();
        else if (!std::strcmp(argv[a], "--download-framegen") && a + 1 < argc) {
            // --download-framegen 2: the Graphics page's download of NVIDIA DLSS's files, without the window; exit code
            // 0 once they are there
            uint32_t kind = uint32_t(std::strtoul(argv[a + 1], nullptr, 10));
            if (kind != 2) return 2;
            FrameGenDownload d;
            d.Start(kind, ExeDir());
            if (d.worker.joinable()) d.worker.join();
            if (!d.result.empty()) std::printf("%s\n", d.result.c_str());
            WriteFetchReport(d.failed);
            return !d.failed && HaveFrameGen(ExeDir(), kind) ? 0 : 1;  // a failed replacement of files there: 1
        } else if (!std::strcmp(argv[a], "--update-check") || !std::strcmp(argv[a], "--update-apply")) {
            // as on Windows: the newest release looked up without the window, the answer in update/check.txt; exit
            // code 0 up to date (or, --update-apply, the update in place), 3 an update available, 2 a developer build,
            // 1 GitHub not reached or the update failed
            bool apply = !std::strcmp(argv[a], "--update-apply");
            Updater u;
            u.Check(true);
            if (u.worker.joinable()) u.worker.join();
            Updater::State s = u.state;
            if (apply && s == Updater::State::Available) {
                u.Apply();
                if (u.worker.joinable()) u.worker.join();
                s = u.state;
            }
            std::error_code ec;
            fs::create_directories(ExeDir() / "update", ec);
            std::ofstream out(ExeDir() / "update" / "check.txt");
            WriteCheckReport(out, int(s), u.own, u.latest.tag, u.latest.asset, u.error, u.game_open, u.failed);
            return s == Updater::State::UpToDate || s == Updater::State::Restart ? 0
                   : s == Updater::State::Available ? 3
                   : s == Updater::State::Developer ? 2
               : s == Updater::State::Busy ? 4 : 1;
        }
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        std::fprintf(stderr, "SDL failed to start: %s\n", SDL_GetError());
        return 1;
    }
    {
        Settings settings;  // the language, for the window's title and an error before the launcher is up
        settings.Load();
        words::Set(settings.language);
    }
    float scale = std::max(1.0f, SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay()));
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    g_window = SDL_CreateWindow(T("Castlevania: Curse of Darkness - Launcher"), int(1060 * scale), int(690 * scale),
                                SDL_WINDOW_OPENGL | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    SDL_GLContext gl = g_window ? SDL_GL_CreateContext(g_window) : nullptr;
    if (!gl) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Castlevania Launcher", T("OpenGL is not available."), nullptr);
        return 1;
    }
    SDL_GL_MakeCurrent(g_window, gl);
    SDL_GL_SetSwapInterval(1);
    SDL_ShowWindow(g_window);
    linuxapp::g_window = g_window;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    // the layout's sizes in the window's pixels: the display's scale, and its pixel density on a HiDPI screen
    g_scale = scale * SDL_GetWindowPixelDensity(g_window);
    Style();
    Fonts();
    ImGui_ImplOpenGL3_Init("#version 130");
    linuxapp::ImGuiInit(g_window);
    // ImGui's controller navigation: the first controller plugged in
    static SDL_Gamepad* pad = nullptr;
    linuxapp::g_nav_pad = [] { return pad; };

    Launcher launcher;
    // --page home|display|graphics|view|textures|game|controls|files opens on that page
    static const char* kPageNames[kPageCount] = {"home", "display", "graphics", "view",
                                                 "textures", "game", "controls", "files"};
    for (int a = 1; a + 1 < argc; a++)
        for (int i = 0; i < kPageCount; i++)
            if (!std::strcmp(argv[a], "--page") && !std::strcmp(argv[a + 1], kPageNames[i])) launcher.ShowPage(i);
    // --updated <release>: started by the launcher before, which put this one in place (Updater)
    for (int a = 1; a + 1 < argc; a++)
        if (!std::strcmp(argv[a], "--updated")) launcher.Updated(argv[a + 1]);
    bool running = true;
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            linuxapp::ImGuiEvent(e);
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) running = false;
            if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED) g_activated = true;
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) g_key_pressed = uint32_t(linuxapp::VirtualKey(e.key.scancode));
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && !g_key_waiting &&
                (e.key.key == SDLK_F11 || (e.key.key == SDLK_RETURN && (e.key.mod & SDL_KMOD_ALT))))
                g_toggle_full = true;
            if (e.type == SDL_EVENT_GAMEPAD_ADDED && !pad) pad = SDL_OpenGamepad(e.gdevice.which);
            if (e.type == SDL_EVENT_GAMEPAD_REMOVED && pad && SDL_GetGamepadID(pad) == e.gdevice.which) {
                SDL_CloseGamepad(pad);
                pad = nullptr;
            }
        }
        if (!running) break;
        if (g_toggle_full) {
            g_toggle_full = false;
            ToggleFullScreen();
        }
        if (SDL_GetWindowFlags(g_window) & SDL_WINDOW_MINIMIZED) {
            SDL_Delay(50);
            continue;
        }
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(g_window, &w, &h);
        linuxapp::g_pixel_w = uint32_t(w);
        linuxapp::g_pixel_h = uint32_t(h);
        ImGui_ImplOpenGL3_NewFrame();
        linuxapp::ImGuiNewFrame();
        LauncherNewFrame(SDL_GetKeyboardFocus() == g_window);
        if (!launcher.Frame()) running = false;
        ImGui::Render();
        ImVec4 bg = V(kBg);
        glViewport(0, 0, w, h);
        glClearColor(bg.x, bg.y, bg.z, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SDL_GL_SwapWindow(g_window);
        linuxapp::ApplyCursor();
        // text typed into an ImGui field
        bool text = io.WantTextInput;
        if (text != SDL_TextInputActive(g_window)) text ? SDL_StartTextInput(g_window) : SDL_StopTextInput(g_window);
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DestroyContext(gl);
    SDL_DestroyWindow(g_window);
    SDL_Quit();
    return 0;
}
#endif
