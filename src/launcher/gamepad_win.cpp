// ImGui's Win32 backend polls XInput slot zero. Use SDL for the launcher as
// well as the game so a native DualSense and pads on other ports work too.
#include <SDL3/SDL.h>
#include <imgui.h>

#include <array>
#include <cstdlib>
#include <vector>
#ifdef CV_LAUNCHER_TEST
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#endif

namespace {
bool ready = false;
std::vector<SDL_Gamepad*> pads;

struct Button {
    SDL_GamepadButton button;
    ImGuiKey key;
};
constexpr Button buttons[] = {
    {SDL_GAMEPAD_BUTTON_SOUTH, ImGuiKey_GamepadFaceDown}, {SDL_GAMEPAD_BUTTON_EAST, ImGuiKey_GamepadFaceRight},
    {SDL_GAMEPAD_BUTTON_WEST, ImGuiKey_GamepadFaceLeft}, {SDL_GAMEPAD_BUTTON_NORTH, ImGuiKey_GamepadFaceUp},
    {SDL_GAMEPAD_BUTTON_BACK, ImGuiKey_GamepadBack}, {SDL_GAMEPAD_BUTTON_START, ImGuiKey_GamepadStart},
    {SDL_GAMEPAD_BUTTON_DPAD_UP, ImGuiKey_GamepadDpadUp}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, ImGuiKey_GamepadDpadDown},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, ImGuiKey_GamepadDpadLeft}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, ImGuiKey_GamepadDpadRight},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, ImGuiKey_GamepadL1}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, ImGuiKey_GamepadR1},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, ImGuiKey_GamepadL3}, {SDL_GAMEPAD_BUTTON_RIGHT_STICK, ImGuiKey_GamepadR3},
};

void Devices() {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
            if (SDL_Gamepad* pad = SDL_OpenGamepad(event.gdevice.which)) pads.push_back(pad);
        } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            std::erase_if(pads, [&](SDL_Gamepad* pad) {
                if (SDL_GetGamepadID(pad) != event.gdevice.which) return false;
                SDL_CloseGamepad(pad);
                return true;
            });
        }
    }
}

#ifdef CV_LAUNCHER_TEST
SDL_JoystickID testID = 0;
SDL_Joystick* testStick = nullptr;
void AttachTestPad() {
    SDL_VirtualJoystickDesc desc{};
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
    desc.button_mask = (1u << desc.nbuttons) - 1;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.axis_mask = (1u << desc.naxes) - 1;
    desc.name = "Launcher navigation test";
    testID = SDL_AttachVirtualJoystick(&desc);
    if (testID) testStick = SDL_OpenJoystick(testID);
}

// Only keyboard presses go straight to ImGui. The test pad must be
// discovered and polled by the launcher's normal controller path.
void DriveTestPad(ImGuiIO& io) {
    static const std::string file = std::string(std::getenv("CV_LAUNCHER_STATE")) + ".pad";
    static std::string held;
    std::error_code ec;
    bool press = held.empty();
    if (press && (!std::filesystem::exists(file, ec) || !std::getline(std::ifstream(file), held))) return;
    if (held == "Escape" || held == "RightArrow") {
        io.AddKeyEvent(held == "Escape" ? ImGuiKey_Escape : ImGuiKey_RightArrow, press);
    } else if (held == "GamepadLStickRight") {
        SDL_SetJoystickVirtualAxis(testStick, SDL_GAMEPAD_AXIS_LEFTX, press ? 32767 : 0);
    } else {
        for (auto [button, key] : buttons)
            if (ImGui::GetKeyName(key) == held) SDL_SetJoystickVirtualButton(testStick, button, press);
    }
    if (!press) {
        held.clear();
        std::filesystem::remove(file, ec);
    }
}
#endif
}  // namespace

void LauncherPadsInit() {
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
    // The Win32 launcher has no SDL window. Gate input on its real focus in LauncherPadsFrame.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    ready = SDL_Init(SDL_INIT_GAMEPAD);
#ifdef CV_LAUNCHER_TEST
    if (ready && std::getenv("CV_TEST_PAD") && std::getenv("CV_LAUNCHER_STATE")) AttachTestPad();
#endif
}

void LauncherPadsFrame(bool focused) {
    if (!ready) return;
    ImGuiIO& io = ImGui::GetIO();
#ifdef CV_LAUNCHER_TEST
    if (testStick) {
        DriveTestPad(io);
        focused = true;
    }
#endif
    Devices();
    // Merge before submitting. A remapper and the physical pad can be present
    // together. Reporting each separately would release and press every frame.
    std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> down{};
    bool active = false;
    for (SDL_Gamepad* pad : pads) {
        if (!focused) break;
#ifdef CV_LAUNCHER_TEST
        if (testStick && SDL_GetGamepadID(pad) != testID) continue;
#endif
        active = true;
        for (auto [button, key] : buttons) down[button] |= SDL_GetGamepadButton(pad, button);
        int x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
        int y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
        // ImGui scrolls with the analog stick. Map its dominant direction to
        // navigation instead so the stick can select a page and enter it too.
        constexpr int threshold = 16000;
        if (std::abs(x) > std::abs(y)) {
            if (x < -threshold) down[SDL_GAMEPAD_BUTTON_DPAD_LEFT] = true;
            if (x > threshold) down[SDL_GAMEPAD_BUTTON_DPAD_RIGHT] = true;
        } else {
            if (y < -threshold) down[SDL_GAMEPAD_BUTTON_DPAD_UP] = true;
            if (y > threshold) down[SDL_GAMEPAD_BUTTON_DPAD_DOWN] = true;
        }
    }
    if (active) io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    else io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
    for (auto [button, key] : buttons) io.AddKeyEvent(key, down[button]);
}

void LauncherPadsShutdown() {
    if (!ready) return;
    for (auto pad : pads) SDL_CloseGamepad(pad);
    pads.clear();
#ifdef CV_LAUNCHER_TEST
    if (testStick) SDL_CloseJoystick(testStick);
    if (testID) SDL_DetachVirtualJoystick(testID);
#endif
    SDL_Quit();
    ready = false;
}

#ifdef CV_LAUNCHER_TEST
// Hardware smoke test without opening a window or touching the player's settings.
int ListLauncherPads() {
    LauncherPadsInit();
    if (!ready) return 1;
    for (int i = 0; i < 100 && pads.empty(); ++i) {
        SDL_Delay(20);
        Devices();
    }
    for (auto pad : pads) std::printf("%s\n", SDL_GetGamepadName(pad));
    int result = pads.empty() ? 2 : 0;
    LauncherPadsShutdown();
    return result;
}
#endif
