#pragma once

#include <algorithm>
#include <cstdint>

namespace cv {

// The XMV decoder subtracts its first field from each subsequent one. The real
// display keeps ticking while the game waits for focus. The movie's separate
// sound stream also runs on a different device clock.
class MovieClock {
public:
    void Pause() { paused_ = true; }

    uint32_t Field(uint32_t raw, uint64_t mixed, bool paused) {
        if (!started_) {
            started_ = true;
            first_ = raw;
            last_ = raw;
            samples_ = mixed;
        }
        const uint32_t ticks = raw - last_;  // wraps like the guest counter
        last_ = raw;
        const bool resume = paused_ || paused;
        paused_ = paused;
        const uint64_t advanced = mixed - samples_;
        samples_ = mixed;

        // Keep native cadence through small differences in mixer block timing.
        // When focus returns, count only sound mixed either side of the wait.
        uint64_t next = elapsed_ + (resume ? 0 : ticks);
        if (advanced) {
            if (!tracking_) {
                audio_ = elapsed_ * kSamplesPerField;
                tracking_ = true;
            }
            audio_ += advanced;
            idle_ = 0;
        } else if (!resume && tracking_) {
            // A silent tail or a stopped output device must never hang a film.
            if (idle_ >= 15) tracking_ = false;
            else idle_ += ticks;
        }
        if (tracking_) {
            const uint64_t target = (audio_ + kSamplesPerField / 2) / kSamplesPerField;
            if (resume) next = target;
            else if (next > target + 2) next = target + 2;
            else if (next + 2 < target) next = target - 2;
        }
        elapsed_ = std::max(elapsed_, next);
        return first_ + uint32_t(elapsed_);
    }

private:
    static constexpr uint32_t kSamplesPerField = 48000 / 60;
    bool started_ = false, paused_ = false, tracking_ = false;
    uint32_t first_ = 0, last_ = 0, idle_ = 0;
    uint64_t elapsed_ = 0, samples_ = 0, audio_ = 0;
};

}  // namespace cv
