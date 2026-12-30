"""Drive the production window handler with a delayed message queue and independent physical keys."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
source = (Path(sys.argv[1]) if len(sys.argv) > 1 else here.parents[1] / "src/common/menu.cpp").read_text(encoding="utf8")
start = source.index("bool menu_", source.index("bool Down(uint32_t vk)"))
common = source[start:source.index("// an input's keys set", start)]
start = source.index("bool MenuMessage(")
handler = source[start:source.index("void SettingsWatch();", start)]
shim = r'''
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <mutex>
using UINT_PTR = uintptr_t;
using HWND = void*;
struct MSG {};
enum { VK_ESCAPE=27, VK_MENU=18, VK_F10=121, VK_LMENU=164, VK_RMENU=165, WM_CLOSE=16,
       WM_KEYDOWN=256, WM_KEYUP=257, WM_SYSKEYDOWN=260, WM_SYSKEYUP=261, WM_TIMER=275,
       WM_KEYFIRST=256, WM_KEYLAST=265, PM_NOREMOVE=0, WM_ACTIVATE=6, WA_INACTIVE=0 };
bool physical[256]{}, focused=true, pending=false, edit=false;
bool PeekMessageW(MSG*, HWND, int, int, int) { return pending; }
bool Foreground() { return focused; }
bool Down(uint32_t vk) { return physical[vk]; }
bool KeyBound(uint32_t) { return false; }
namespace native_quit {
bool active = false;
bool Active() { return active; }
void Cancel() { active = false; }
}
namespace ImGui {
bool GetCurrentContext() {return true;}
int GetActiveID() {return 1;}
bool GetInputTextState(int) {return edit;}
}
namespace app { std::recursive_mutex& UiLock() { static std::recursive_mutex m; return m; } }
std::atomic<bool> g_open{}, g_quit_asking{}, g_title_asking{}, g_closing{};
uint32_t g_menu_key=VK_F10;
struct { int input=-1; unsigned held=0, refused=0; } g_wait;
'''
checks = r'''
int errors = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++errors;
}
void message(int msg, int key, intptr_t flags=0) {
    intptr_t result=0;
    MenuMessage(nullptr, msg, key, flags, &result);
}
void press(int key) { message(WM_KEYDOWN,key); message(WM_KEYUP,key); }
void delayed(int key) {
    pending = true;
    physical[key] = true; poll();
    physical[key] = false; poll();
    press(key);
    pending = false;
    poll();
}
int main() {
    native_quit::active = true;
    delayed(VK_F10);
    check(!g_open && native_quit::active, "native Quit owns the dialog");
    delayed(VK_ESCAPE);
    check(!g_open && !native_quit::active, "Escape cancels native Quit");
    delayed(VK_F10);
    check(g_open, "one tap after two physical snapshots");
    g_open=true; g_quit_asking=true;
    delayed(VK_ESCAPE);
    check(g_open && !g_quit_asking, "Escape dismisses one confirmation");
    g_open=false;
    physical[VK_ESCAPE]=true; message(WM_KEYDOWN,VK_ESCAPE);
    press(VK_F10); poll();
    check(g_open, "Escape held across opening");
    physical[VK_ESCAPE]=false; message(WM_KEYUP,VK_ESCAPE); poll();
    g_open=false;
    physical[VK_F10]=true; message(WM_KEYDOWN,VK_F10); poll();
    message(WM_KEYDOWN,VK_F10,1u<<30); poll();
    physical[VK_F10]=false; message(WM_KEYUP,VK_F10); poll();
    check(g_open, "message before poll and repeat");
    g_open=true; edit=true; press(VK_ESCAPE); edit=false; poll();
    check(g_open, "Escape goes to the active text or numeric edit");
    g_open=true; g_wait.input=2; press(VK_ESCAPE); poll();
    check(g_open && g_wait.input==-1, "tap cancels Controls capture");
    g_wait.input=-1; g_wait.held=0; g_open=false; g_menu_key=37;
    press(VK_F10); check(!g_open, "old binding");
    press(37); check(g_open, "new binding");
    g_open=false; physical[37]=true; message(WM_KEYDOWN,37);
    focused=false; message(WM_ACTIVATE,WA_INACTIVE); physical[37]=false;
    focused=true; message(WM_ACTIVATE,1); g_open=false; press(37);
    check(g_open, "focus loss discards incomplete press");
    g_open=false; physical[37]=true; focused=false; message(WM_ACTIVATE,WA_INACTIVE);
    focused=true; message(WM_ACTIVATE,1); poll();
    check(!g_open, "held key on return to foreground waits for release");
    physical[37]=false; message(WM_KEYUP,37); poll();
    g_open=false;
    physical[37]=true; poll(); physical[37]=false; poll();
    check(g_open, "intercepted foreground shortcut without a window key message");
    g_open=false; physical[37]=physical[VK_ESCAPE]=true; poll();
    physical[37]=physical[VK_ESCAPE]=false; poll();
    check(g_open, "opening with an intercepted Escape already held");
    return errors != 0;
}
'''
# Exercise Win32's intercepted-hotkey fallback on either host. SDL uses the same
# window handler and reads its physical keyboard state from that very event queue.
poll = "PollMenuShortcuts(nullptr);" if "PollMenuShortcuts" in common else "PollKeys();"
compiler = os.environ.get("CXX") or shutil.which("clang++") or shutil.which("g++")
if not compiler and os.name == "nt":
    compiler = Path(os.environ["ProgramFiles"]) / "LLVM/bin/clang++.exe"
with tempfile.TemporaryDirectory() as tmp:
    cpp = Path(tmp) / "keys.cpp"
    exe = Path(tmp) / ("keys.exe" if os.name == "nt" else "keys")
    cpp.write_text(shim + "\n#ifndef _WIN32\n#define _WIN32 1\n#endif\n" + common + handler
                   + "\nvoid poll() {" + poll + "}\n" + checks, encoding="utf8")
    subprocess.run([compiler, "-std=c++17", cpp, "-o", exe], check=True)
    sys.exit(subprocess.call([exe]))
