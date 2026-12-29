// Discord Rich Presence's rules, apart from the game and from Discord's connection so they are tested without either
// (tools/cvtest/feature_rules.cpp): what a state of the game reads as, the messages, when one may be sent.
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace presence {

// what telemetry.cpp reads for it. kKeep: nothing to say now (a story scene, a room loading), so what was said stays
struct State {
    enum Kind { kKeep, kTitle, kPlay } kind = kKeep;
    int map = -1;
    int level = 0;
    uint32_t mode = 0;  // 0 Hector, 1 Crazy, 2 Trevor
    bool paused = false;
};

// The maps' names by number, which both releases share: the game's own teleporter table (0x4E91F0 in the USA xbe, a
// map and a text ID an entry) with the texts it names, as Neguchads read them. That table gives map 5 as the Boss
// Rush, which is played there; the story's own area of that map is the Abandoned Castle. Maps with no teleporter (0,
// 1, 7, 12) have no name there: null.
inline const char* AreaName(int map) {
    switch (map) {
        case 2: return "Garibaldi Temple";
        case 3: return "Eneomaos Machine Tower";
        case 4: return "Aiolon Ruins";
        case 5: return "Abandoned Castle";
        case 6: return "Dracula's Castle";
        case 8: return "Forest of Jigramunt";
        case 9: return "Infinite Corridor";
        case 10: return "Mortvia Aqueduct";
        case 11: return "Cordova Town";
        case 13: return "Baljhet Mountains";
        default: return nullptr;
    }
}

// the two lines under the application's name
struct Activity {
    std::string details, state;
    bool operator==(const Activity&) const = default;
};

inline Activity Describe(const State& s) {
    Activity a;
    if (s.kind == State::kTitle) a.details = "Title screen";
    if (s.kind != State::kPlay) return a;
    const char* area = AreaName(s.map);
    a.details = area ? area : "Exploring";
    if (s.mode == 1) a.details += " (Crazy)";
    if (s.mode == 2) a.details += " (Trevor)";
    // Trevor has no levels
    if (s.mode != 2 && s.level > 0 && s.level < 100) a.state = "Lv " + std::to_string(s.level);
    if (s.paused) a.state += a.state.empty() ? "Paused" : " | Paused";
    return a;
}

// an application ID is a snowflake: digits alone
inline bool ValidAppId(const std::string& id) {
    return id.size() >= 17 && id.size() <= 20 && id.find_first_not_of("0123456789") == std::string::npos;
}

// A file override takes precedence even if invalid. Both UIs must agree
// on whether a switch can actually start a connection.
inline std::string AppId(const std::string& configured, const std::string& built) {
    return configured.empty() ? built : configured;
}

// Discord's event names are simple strings. Allow JSON whitespace around
// the colon, e.g. a READY dispatch formatted by a compatible client.
inline bool HasEvent(std::string_view body, std::string_view name) {
    constexpr std::string_view space = " \t\r\n";
    auto pos = body.find("\"evt\"");
    if (pos == body.npos) return false;
    pos = body.find_first_not_of(space, pos + 5);
    if (pos == body.npos || body[pos] != ':') return false;
    pos = body.find_first_not_of(space, pos + 1);
    return pos != body.npos && body[pos] == '"' && body.substr(pos + 1).starts_with(name) &&
           pos + 1 + name.size() < body.size() && body[pos + 1 + name.size()] == '"';
}

inline std::string Quote(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') (out += '\\') += char(c);
        else if (c < 0x20) out += ' ';
        else out += char(c);
    }
    return out + '"';
}

// Discord's local messages: int32 opcode, int32 length, that many bytes of JSON, little endian
enum Op : int32_t { kHandshake = 0, kFrame = 1, kClose = 2, kPing = 3, kPong = 4 };
inline constexpr int32_t kMaxBody = 1 << 16;

inline std::string Message(int32_t op, const std::string& body) {
    std::string m(8, '\0');
    const int32_t size = int32_t(body.size());
    std::memcpy(&m[0], &op, 4);
    std::memcpy(&m[4], &size, 4);
    return m + body;
}

// the first whole message taken off what has arrived; kBad: not one of Discord's, the connection is no use
enum class Took { kNone, kOne, kBad };
inline Took Take(std::string& in, int32_t& op, std::string& body) {
    if (in.size() < 8) return Took::kNone;
    int32_t size = 0;
    std::memcpy(&op, &in[0], 4);
    std::memcpy(&size, &in[4], 4);
    if (size < 0 || size > kMaxBody) return Took::kBad;
    if (in.size() < 8 + size_t(size)) return Took::kNone;
    body = in.substr(8, size_t(size));
    in.erase(0, 8 + size_t(size));
    return Took::kOne;
}

inline std::string Hello(const std::string& app_id) {
    return Message(kHandshake, "{\"v\":1,\"client_id\":" + Quote(app_id) + "}");
}

inline std::string Set(const Activity& a, const std::string& image, long long since, long pid, int nonce) {
    std::string j = "{\"cmd\":\"SET_ACTIVITY\",\"nonce\":\"" + std::to_string(nonce) + "\",\"args\":{\"pid\":" +
                    std::to_string(pid) + ",\"activity\":{\"details\":" + Quote(a.details);
    if (!a.state.empty()) j += ",\"state\":" + Quote(a.state);
    j += ",\"timestamps\":{\"start\":" + std::to_string(since) + "},\"assets\":{\"large_image\":" + Quote(image) +
         ",\"large_text\":\"Unofficial fan-made PC port\"}}}}";
    return Message(kFrame, j);
}

// Discord takes an update every 15 seconds or so: one is sent when it differs from the last and that long has passed,
// so of quick changes the last always gets through
struct Schedule {
    static constexpr int64_t kEvery = 15000;  // ms
    Activity sent;
    int64_t at = -kEvery;

    bool Due(const Activity& now, int64_t ms) const {
        return !now.details.empty() && !(now == sent) && ms - at >= kEvery;
    }
    void Sent(const Activity& now, int64_t ms) { sent = now, at = ms; }
    // a new connection knows nothing of the last one's
    void Reset() { *this = {}; }
};

// where Discord's socket is on Linux: discord-ipc-0 to 9 in the first of these folders set, or in the one there that
// its Flatpak or Snap keeps
inline std::vector<std::string> SocketPaths(const char* (*env)(const char*)) {
    std::string base = "/tmp";
    for (const char* name : {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"})
        if (const char* v = env(name); v && *v) {
            base = v;
            break;
        }
    while (base.size() > 1 && base.back() == '/') base.pop_back();
    std::vector<std::string> out;
    for (const char* in : {"/", "/app/com.discordapp.Discord/", "/snap.discord/"})
        for (int i = 0; i < 10; i++) out.push_back(base + in + "discord-ipc-" + std::to_string(i));
    return out;
}

}  // namespace presence
