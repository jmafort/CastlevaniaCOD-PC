// Discord Rich Presence: the area, Hector's level, Crazy or Trevor mode, whether the game is paused and since when it
// has been played, on the player's Discord profile. Sent to the Discord app on this PC alone, over its own local pipe
// (Windows) or socket (Linux); no library of Discord's, nothing over the network, no name, save or path.
//
// discord_presence (on by default; the launcher's Game page, the settings menu) turns it off, at once: closing the
// connection is what clears a profile. It needs a Discord application's ID: the build's (CMake's CV_DISCORD_APP_ID,
// empty here) or the settings file's discord_application_id. Without one, nothing connects. The picture is that
// application's art asset "icon", or discord_image, another's name or an https address.
//
// The UI reads the state (MenuUi, once a second); a thread of its own talks to Discord, so a Discord
// that hangs never holds the game. A game a test drives connects nowhere but to CV_PRESENCE_PIPE, the test's own
// (tools/cvtest/presence_test.py).
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#endif

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>

#include "common/presence_rules.h"
#include "core/log.h"

#ifndef CV_DISCORD_APP_ID
#define CV_DISCORD_APP_ID ""
#endif

bool g_discord_presence = true;
std::string g_discord_application_id;  // the settings file's, in place of the build's
std::string g_discord_image;

bool Testing();                             // keyboard.cpp
std::string TestSwitch(const char* name);   // keyboard.cpp
presence::State PresenceState();            // telemetry.cpp

namespace {

using Clock = std::chrono::steady_clock;

int64_t Now() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

// Settings are loaded before GameInit. Only the UI owns the SDK's plain bool
// after that. The pipe thread sees an atomic copy, never the ImGui binding.
bool available = false;
std::atomic<bool> enabled{false};

// Discord's end: a named pipe on Windows, a socket on Linux. Reads never wait
class Pipe {
public:
    bool Open(const std::string& test) {
#ifdef _WIN32
        for (int i = 0; i < 10 && h_ == INVALID_HANDLE_VALUE; i++) {
            std::string name = "\\\\.\\pipe\\" + (test.empty() ? "discord-ipc-" + std::to_string(i) : test);
            h_ = CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        }
        return h_ != INVALID_HANDLE_VALUE;
#else
        std::vector<std::string> paths = presence::SocketPaths([](const char* n) -> const char* { return std::getenv(n); });
        if (!test.empty()) paths = {test};
        for (const std::string& path : paths) {
            sockaddr_un at{};
            at.sun_family = AF_UNIX;
            if (path.size() >= sizeof(at.sun_path)) continue;
            path.copy(at.sun_path, path.size());
            fd_ = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
            if (fd_ < 0) return false;
            timeval wait{2, 0};
            setsockopt(fd_, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof(wait));
            if (connect(fd_, reinterpret_cast<const sockaddr*>(&at), sizeof(at)) == 0) return true;
            Close();
        }
        return false;
#endif
    }
    void Close() {
#ifdef _WIN32
        if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
        h_ = INVALID_HANDLE_VALUE;
#else
        if (fd_ >= 0) close(fd_);
        fd_ = -1;
#endif
    }
    bool Write(const std::string& m) {
#ifdef _WIN32
        DWORD n = 0;
        return WriteFile(h_, m.data(), DWORD(m.size()), &n, nullptr) && n == m.size();
#else
        for (size_t at = 0; at < m.size();) {
            ssize_t n = send(fd_, m.data() + at, m.size() - at, MSG_NOSIGNAL);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            at += size_t(n);
        }
        return true;
#endif
    }
    // what has arrived, added to in; false once the other end is gone
    bool Read(std::string& in) {
        char b[4096];
#ifdef _WIN32
        for (;;) {
            DWORD there = 0, n = 0;
            if (!PeekNamedPipe(h_, nullptr, 0, nullptr, &there, nullptr)) return false;
            if (!there) return true;
            if (!ReadFile(h_, b, there < sizeof(b) ? there : DWORD(sizeof(b)), &n, nullptr) || !n) return false;
            in.append(b, n);
            if (in.size() >= size_t(presence::kMaxBody) + 8) return true;
        }
#else
        for (;;) {
            ssize_t n = recv(fd_, b, sizeof(b), MSG_DONTWAIT);
            if (n > 0) {
                in.append(b, size_t(n));
                if (in.size() >= size_t(presence::kMaxBody) + 8) return true;
            } else if (n < 0 && errno == EINTR) continue;
            else return n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
        }
#endif
    }

private:
#ifdef _WIN32
    HANDLE h_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
};

// never freed: the thread runs until the process ends
struct Shared {
    std::mutex m;
    presence::Activity now;   // the game's, by PresenceFrame
    presence::Activity sent;  // what Discord was last given, empty while there is no connection
};
Shared& Common() {
    static Shared* s = new Shared;
    return *s;
}

long Pid() {
#ifdef _WIN32
    return long(GetCurrentProcessId());
#else
    return long(getpid());
#endif
}

void Run(const std::string app_id, const std::string image, const std::string test) {
    constexpr int64_t kRetry = 15000;
    const long long since = std::time(nullptr);
    Pipe pipe;
    presence::Schedule schedule;
    std::string in;
    bool open = false, ready = false;
    int nonce = 0;
    int64_t tried = Now() - kRetry;
    auto drop = [&](const char* why) {
        if (why) LOGR("discord: %s", why);
        pipe.Close();
        open = ready = false;
        in.clear();
        schedule.Reset();
        std::lock_guard lock(Common().m);
        Common().sent = {};
    };
    for (;; std::this_thread::sleep_for(std::chrono::milliseconds(500))) {
        if (!enabled) {
            if (open) drop("turned off");
            tried = Now() - kRetry;  // on again: at once
            continue;
        }
        if (!open) {
            if (Now() - tried < kRetry) continue;  // Discord is not running, or was closed: it may come later
            tried = Now();
            if (!pipe.Open(test)) continue;
            open = true;
            if (!pipe.Write(presence::Hello(app_id))) {
                drop(nullptr);
                continue;
            }
        }
        const bool there = pipe.Read(in);
        int32_t op = 0;
        std::string body;
        presence::Took took;
        while ((took = presence::Take(in, op, body)) == presence::Took::kOne) {
            if (op == presence::kPing) {
                pipe.Write(presence::Message(presence::kPong, body));
            } else if (op == presence::kClose) {
                LOGR("discord: refused: %s", body.c_str());
                if (body.find("4000") != std::string::npos) {  // an application ID it does not know: asking again is no use
                    drop(nullptr);
                    return;
                }
            } else if (op == presence::kFrame && presence::HasEvent(body, "READY")) {
                ready = true;
                LOGR("discord: connected");
            } else if (op == presence::kFrame && presence::HasEvent(body, "ERROR")) {
                LOGR("discord: %s", body.c_str());
            }
        }
        if (!there || took == presence::Took::kBad) {
            drop("disconnected");
            continue;
        }
        presence::Activity now;
        {
            std::lock_guard lock(Common().m);
            now = Common().now;
        }
        if (!enabled || !ready || !schedule.Due(now, Now())) continue;
        if (!pipe.Write(presence::Set(now, image, since, Pid(), ++nonce))) {
            drop("disconnected");
            continue;
        }
        schedule.Sent(now, Now());
        std::lock_guard lock(Common().m);
        Common().sent = now;
    }
}

}  // namespace

// a Discord application to show it as: without one the settings menu has no switch for it
bool PresenceAvailable() { return available; }

// the game's start (setup.cpp GameInit), the settings read
void PresenceInit() {
    const auto id = presence::AppId(g_discord_application_id, CV_DISCORD_APP_ID);
    if (id.empty()) return;
    if (!presence::ValidAppId(id)) {
        LOGR("discord: discord_application_id is not an application's ID (17 to 20 digits): not used");
        return;
    }
    available = true;
    const std::string test = TestSwitch("CV_PRESENCE_PIPE");
    if (Testing() && test.empty()) return;
    std::thread(Run, id, g_discord_image.empty() ? std::string("icon") : g_discord_image, test).detach();
}

// Called under the UI lock, after live settings from the launcher are applied.
// No timer, guest reads or locks for a build without an application ID.
void PresenceFrame() {
    if (!available) return;
    static int64_t next = 0;
    if (enabled != g_discord_presence) {
        enabled = g_discord_presence;
        if (!enabled) {
            std::lock_guard lock(Common().m);
            Common().now = {};
        }
        next = 0;
    }
    if (!enabled) return;
    const int64_t now = Now();
    if (now < next) return;
    next = now + 1000;
    const presence::State state = PresenceState();
    if (state.kind == presence::State::kKeep) return;
    std::lock_guard lock(Common().m);
    Common().now = presence::Describe(state);
}

// tests: "presence" in the state
std::string PresenceJson() {
    std::lock_guard lock(Common().m);
    const Shared& s = Common();
    return "{\"on\":" + std::string(enabled ? "true" : "false") + ",\"details\":" + presence::Quote(s.now.details) +
           ",\"state\":" + presence::Quote(s.now.state) + ",\"sent\":[" + presence::Quote(s.sent.details) + "," +
           presence::Quote(s.sent.state) + "]}";
}
