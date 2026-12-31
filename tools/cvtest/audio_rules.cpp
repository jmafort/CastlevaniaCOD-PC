// With the patched SDK, no game files needed.
// clang++ -std=c++20 -I../XboxXBE-Recomp/runtime tools/cvtest/audio_rules.cpp -o audio_rules
#include <cassert>

#include "audio/audio.h"

int main() {
    using namespace audio;
    assert(MovieStream(true, 6));
    assert(!MovieStream(false, 6) && !MovieStream(true, 2) && !MovieStream(true, 1));
    assert(VoiceVolume(true, 6) == 1.0f);
    g_stream_volume = 0.0f;
    g_movie_volume = 0.5f;
    g_buffer_volume = 1.5f;
    assert(VoiceVolume(true, 1) == 0.0f);
    assert(VoiceVolume(true, 2) == 0.0f);
    assert(VoiceVolume(true, 6) == 0.5f);
    assert(VoiceVolume(false, 6) == 1.5f);
    assert(VoiceVolume(false, 1) == 1.5f);

    // A movie and a new area's music can overlap when skipping. Changes apply to both immediately.
    g_stream_volume = 1.0f;
    g_movie_volume = 0.0f;
    assert(VoiceVolume(true, 6) == 0.0f);
    assert(VoiceVolume(true, 2) == 1.0f);
    g_movie_volume = 2.0f;
    assert(VoiceVolume(true, 6) == 2.0f);
    assert(VoiceVolume(false, 2) == 1.5f);
}
