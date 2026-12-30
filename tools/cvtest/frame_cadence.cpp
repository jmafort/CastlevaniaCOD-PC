// Simulate the guest pacer, including the threaded renderer's two-step measurement delay.
#include "app/app.h"
#include "gpu/frame_cadence.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

app::Settings& app::Get() {
    static Settings settings;
    return settings;
}

struct Load {
    double draw, hidden = 0.8;
    bool recovery = false, stalls = false, reader = false, generation = false, hitch = false;
    unsigned speed = 1;
    int boundary = 0, cpu_phase = -1, spike_period = 0, hold_period = 30;
    bool movie = false;
    double render_floor = 0;
};

int failures;
void Check(const char* name, Load load, double min_steps, double max_steps, double min_draws, double max_draws) {
    gpu::FrameCadence cadence;
    const double period = 1000.0 / (60 * load.speed);
    double now = 0, due = 0, start = 0;
    int pictures = 0, last = 0, gaps[17]{}, switches = 0, wide = 0;
    bool half = false, aligned = true;
    app::StepDebt debt;
    bool draw = true;
    app::StepTiming ring[3]{};
    const int warm = load.cpu_phase >= 0 ? 1200 : 600;
    const int measured = 6 * warm;
    for (int step = 1; step <= warm + measured; ++step) {
        double cost = load.recovery && step < 300 ? 25 : load.draw;
        if (load.stalls && step % 4 == 0) cost = 48;
        if (load.hitch && step == 1750) cost = 400;
        if (load.boundary) cost += ((step - 1) / 60 % 2) ? 0.1 : -0.1;
        if (load.spike_period && step % load.spike_period == 0) cost = 60;
        double work = draw ? cost : load.hidden;
        if (!draw && load.boundary && load.speed > 1) work += ((step / 53) % 2) ? 0.12 : -0.12;
        if (load.cpu_phase >= 0) work = step % 2 == load.cpu_phase ? 30 : 10;
        now += work;
        due += period;
        ring[step % 3] = {uint64_t(step), work, now - due};
        if (load.cpu_phase >= 0) ring[step % 3].step = step - 1;
        ring[step % 3].present_ms = load.cpu_phase >= 0 ? 0.0 : work;
        bool protect = load.movie || (load.reader && step % load.hold_period < 8);
        double render = load.cpu_phase >= 0 ? 0.2 : std::max(load.render_floor, work);
        bool omit = cadence.SkipNext(step, draw, ring[(step + (load.cpu_phase >= 0 ? 2 : 1)) % 3], render, load.speed, load.generation, protect);
        if (protect && load.speed == 1 && omit) ++failures;
        if (draw) {
            // Four consecutive wide gaps distinguish an even cadence from isolated debt payments.
            wide = step - last >= 2 ? wide + 1 : 0;
            if ((wide >= 4 || !wide) && half != (wide >= 4)) {
                half = !half;
                if (step > warm) ++switches;
            }
            if (step > warm) {
                ++pictures;
                ++gaps[std::min(16, step - last)];
                if (step - last > 4 * int(load.speed) || (step - last) % load.speed) aligned = false;
            }
            last = step;
        }
        if (now > due) due = now - debt.Keep(now - due, period, step, load.speed);
        now = std::max(now, due);
        draw = !omit;
        if (step == warm) start = now;
    }
    double steps = measured * 1000.0 / (now - start), fps = pictures * 1000 / (now - start);
    bool ok = aligned && steps >= min_steps && steps <= max_steps && fps >= min_draws && fps <= max_draws;
    if (load.boundary && switches > 1) ok = false;
    std::printf("%-22s %6.2f steps/s %6.2f originals/s  gaps (1-4 groups) %4d %4d %4d %4d  %s\n",
                name, steps, fps, gaps[load.speed], gaps[2 * load.speed], gaps[3 * load.speed], gaps[4 * load.speed], ok ? "PASS" : "FAIL");
    if (load.boundary) std::printf("  %d cadence switches after warm-up\n", switches);
    if (!ok) ++failures;
}

// A slow first omitted step (e.g. during a quality change) is not reliable
// evidence that this scene is CPU limited. It must not cost two seconds of play.
void FirstOmission() {
    gpu::FrameCadence cadence;
    app::StepTiming ring[3]{};
    bool draw = true;
    unsigned hidden = 0;
    double debt = 0;
    for (int step = 1; step <= 90; ++step) {
        double work = draw ? 22 : (++hidden == 1 ? 40 : 3);
        debt = std::clamp(debt + work - 1000.0 / 60, 0.0, 50.0);
        ring[step % 3] = {uint64_t(step), work, debt, work};
        draw = !cadence.SkipNext(step, draw, ring[(step + 1) % 3], work, 1, false, false);
    }
    bool ok = hidden >= 20 && hidden <= 30;
    std::printf("Costly first omission: %u of 90 skipped %s\n", hidden, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}

void ClockTransitions() {
    using namespace std::chrono;
    app::StepClock clock;
    app::StepTiming timing{};
    auto now = clock.next;
    for (unsigned speed : {1u, 2u, 4u, 1u}) {
        auto period = nanoseconds(1000000000ull / (60 * speed));
        auto next = clock.Deadline(now, 60, speed, true, timing);
        if (next != now + period || timing.step) ++failures;
        clock.wake = now = next;
        timing.step = 10;
        now += milliseconds(80);
        next = clock.Deadline(now, 60, speed, true, timing);
        if (std::abs(timing.work_ms - 80) > 0.001 ||
            std::abs(duration<double, std::nano>(now - next - period * (4 * speed - 1)).count()) > 100) ++failures;
        clock.wake = now;
        timing.step++;
        now += milliseconds(400);
        if (clock.Deadline(now, 60, speed, true, timing) != now) ++failures;
    }
    if (clock.Deadline(now, 0, 1, false, timing) != now || timing.step || timing.debt_ms) ++failures;
    if (clock.Deadline(now, 30, 1, false, timing) != now + nanoseconds(33333333)) ++failures;
    std::printf("Clock transitions %s\n", failures ? "FAIL" : "PASS");
}

int main() {
    ClockTransitions();
    FirstOmission();
    for (unsigned cap : {0u, app::kFpsCapRefresh, 30u, 60u, 120u}) {
        app::Get().fps_cap = cap;
        if (app::GameFpsCap(true) != 60 || app::GameFpsCap(false) != cap) ++failures;
    }
    Check("16.2", {16.2}, 59.99, 60.01, 59.99, 60.01);
    Check("25 then 16.2", {16.2, 0.8, true}, 59.99, 60.01, 59.99, 60.01);
    Check("25 then 18.8", {18.8, 0.8, true}, 59.9, 60.1, 52, 54);
    Check("16.8", {16.8}, 59.5, 59.6, 59.5, 59.6);
    Check("17.1", {17.1}, 59.98, 60.02, 58.2, 58.6);
    Check("17.6", {17.6}, 59.98, 60.02, 56.5, 56.9);
    Check("17.6 with FG", {17.6, 0.8, false, false, false, true}, 59.98, 60.02, 56.5, 56.9);
    for (bool generation : {false, true}) {
        Load near{18.2, 2.5};
        near.generation = generation;
        Check(generation ? "near 55 with FG" : "near 55", near, 59.9, 60.1, 53.9, 54.5);
        near.draw = 20;
        Check(generation ? "50 fps with FG" : "50 fps", near, 59.9, 60.1, 48.3, 48.9);
        near.recovery = true;
        Check(generation ? "recover to 50 with FG" : "recover to 50", near, 59.9, 60.1, 48.3, 48.9);
    }
    Load overlap{17.6};
    overlap.render_floor = 25;
    overlap.generation = true;
    Check("overlapping GPU work", overlap, 59.9, 60.1, 56.5, 56.9);
    Check("25", {25}, 59.98, 60.02, 29.95, 30.05);
    Check("35", {35}, 59.98, 60.02, 19.95, 20.05);
    Check("50", {50}, 59.98, 60.02, 14.95, 15.05);
    Check("20 CPU", {20, 20}, 49.99, 50.01, 49.5, 50.01);
    Check("13/13/13/48", {13, 0.8, false, true}, 58.5, 60.1, 28, 60);
    Check("225", {225}, 17.5, 17.7, 4.35, 4.45);
    Check("reader 8/30", {25, 0.8, false, false, true}, 54, 60.01, 34, 39);
    Check("single hitch", {13, 0.8, false, false, false, false, true}, 59.5, 60.01, 59.5, 60.01);
    Check("17.6 at 2x", {17.6, 0.8, false, false, false, false, false, 2}, 119.9, 120.1, 53, 55);
    Check("25 at 2x", {25, 0.8, false, false, false, false, false, 2}, 119.9, 120.1, 29.9, 30.1);
    for (unsigned speed : {2u, 4u}) {
        Load fast{25};
        fast.speed = speed;
        Check(speed == 2 ? "2x under load" : "4x under load", fast, 59.9 * speed, 60.1 * speed, 29.9, 30.1);
        fast.draw = 35;
        Check(speed == 2 ? "2x very heavy" : "4x very heavy", fast, 59.9 * speed, 60.1 * speed, 19.9, 20.1);
    }
    // Crossing between two and three groups must never split a fast-forward group.
    Load changing{27.73};
    changing.speed = 4;
    changing.boundary = 1;
    Check("4x changing workload", changing, 238, 241, 19.9, 30.1);
    Load fast_forward{17.6};
    fast_forward.speed = 2;
    fast_forward.generation = gpu::FrameCadence::Interpolating(130, 100, 30);
    Check("2x FG originals only", fast_forward, 119.9, 120.1, 53, 55);
    fast_forward.generation = gpu::FrameCadence::Interpolating(160, 100, 30);
    Check("2x FG interpolated", fast_forward, 119.9, 120.1, 29.95, 30.05);
    Load boundary{19.84};
    boundary.boundary = 1;
    Check("plain boundary", boundary, 59.9, 60.1, 49.5, 50.5);
    boundary.draw = 17.33;
    boundary.generation = true;
    Check("generation boundary", boundary, 59.9, 60.1, 57, 59);
    boundary.draw = 21.95;
    Check("return to native", boundary, 59.8, 60.2, 44.5, 45.5);
    for (bool generation : {false, true}) {
        Load native{22, 3};
        native.generation = generation;
        Check(generation ? "native with FG" : "native", native, 59.8, 60.2, 42.8, 43.5);
        native.recovery = true;
        Check(generation ? "return with FG" : "return without FG", native, 59.8, 60.2, 42.8, 43.5);
    }
    boundary.draw = 24.6;  // two draws and one 0.8 ms hidden step in 50 ms
    Check("sustained threshold", boundary, 59.8, 60.2, 29.9, 40.3);
    for (int phase : {0, 1}) {
        Load cpu{0.2};
        cpu.cpu_phase = phase;
        Check("10/30 CPU", cpu, 49.99, 50.01, 49, 50.01);
    }
    Load recurring{16};
    recurring.spike_period = 13;
    Check("16/60 every 13", recurring, 58.5, 60.1, 28, 57);
    Load holds{25};
    holds.reader = true;
    holds.hold_period = 11;
    Check("reader 8/11", holds, 45, 49, 38, 41);
    Load movie{25};
    movie.speed = 2;
    movie.movie = true;
    Check("2x protected movie", movie, 77.4, 77.7, 38.6, 38.9);
    return failures ? 1 : 0;
}
