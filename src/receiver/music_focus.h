#pragma once

#include "audio_output.h"
#include "media_route.h"
#include "steering_controls.h"

namespace allplay {

// Owned by the receiver pump. A continuous phone stream gets one chance to
// take focus. PCM still arriving after a pause must not win it straight back.
class MusicFocus {
    using Clock = std::chrono::steady_clock;
    enum class Phase { Idle, Checking, Playing, Blocked };
    Phase phase = Phase::Idle;
    Clock::time_point deadline{};
    NativePlayback native = NativePlayback::Unknown;
    bool checked = false, pausePending = false;
public:
    void detachControls() {
        // Projection and the audio stream can outlive the control channel.
        // Never reissue a toggle or a pending HID press to its replacement.
        if (phase == Phase::Checking)
            phase = native == NativePlayback::Playing ? Phase::Blocked : Phase::Playing;
        native = NativePlayback::Unknown;
        pausePending = false;
    }

    void sample(NativePlayback value, bool checkedStart) {
        if (phase == Phase::Checking && !checkedStart) return;
        if (phase == Phase::Checking && native == NativePlayback::Playing &&
            value == NativePlayback::Unknown) return;
        native = value;
        checked = checkedStart;
    }

    MediaSource update(AudioActivity& audio, NativeMusicMonitor::Observation route,
                       bool demand, bool linked, Clock::time_point now = Clock::now()) {
        if (!linked) detachControls();
        if (!demand) {
            phase = Phase::Idle;
            pausePending = false;
            audio.gate = MusicGate::Waiting;
            return native == NativePlayback::Playing ||
                   (native == NativePlayback::Unknown && route.selected)
                   ? MediaSource::QtCar : MediaSource::Idle;
        }
        if (phase == Phase::Idle) {
            audio.gate = MusicGate::Waiting;
            phase = linked ? Phase::Checking : Phase::Playing;
            checked = false;
            native = NativePlayback::Unknown;
            deadline = now + std::chrono::milliseconds(600);
        }
        const bool occupied = native == NativePlayback::Playing ||
            (native == NativePlayback::Unknown && route.known && route.selected);
        const bool known = native != NativePlayback::Unknown || route.known;
        if (phase == Phase::Checking) {
            // Ignore pre-claim snapshots. When a real pause was requested,
            // wait for it to take effect before letting any music through.
            if (linked && (!checked || native == NativePlayback::Playing) && now < deadline)
                return MediaSource::Starting;
            phase = Phase::Playing;
        }
        if (phase == Phase::Playing && occupied) {
            phase = Phase::Blocked;
            pausePending = true;
        }
        if (phase == Phase::Blocked) {
            audio.gate = MusicGate::Blocked;
            audio.media.clear();
            return MediaSource::QtCar;
        }
        // A lost observation must not authorize indefinite mixing. Do not
        // send a pause merely because the audio service is unavailable.
        audio.gate = known ? MusicGate::Open : MusicGate::Waiting;
        return known && audio.media.active(now) ? MediaSource::CarPlay : MediaSource::Idle;
    }

    bool takePause() {
        if (!pausePending) return false;
        pausePending = false;
        return true;
    }
};
} // namespace allplay
