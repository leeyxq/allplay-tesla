#pragma once

#include "airplay/server.h"
#include "music_focus.h"
#include "vehicle_link.h"
#include <atomic>
#include <chrono>
#include <mutex>

namespace allplay {

// Pump owns the transport. The /info and location workers only read snapshots.
// Construct before Receiver so its callbacks remain valid through stop().
class VehicleInputs {
    using Clock = std::chrono::steady_clock;
    VehicleLink link;
    NativeMusicMonitor nativeMusic;
    MusicFocus focus;
    std::atomic<bool> rhd{false};
    std::mutex mutex;
    Clock::time_point requested{}, sampled{};
    Clock::time_point statusRequested{};
    uint32_t fields = 0;
    Clock::time_point motionRequested{};
    MotionBatch samples;
    std::atomic<PhoneState> phone{PhoneState::None};
    bool phoneDown = false;
    core::MediaKey phoneKey = core::MediaKey::PhoneEnd;
    LocationFix latest;
    // Count only snapshots received while GPS was requested. Keep throttles
    // across link resets so a missing GUI cannot flood the receiver log.
    enum class GpsRead { Waiting, Missing, Stale, Ready, Count };
    Clock::time_point nextGpsLog[static_cast<unsigned>(GpsRead::Count)]{};
    unsigned gpsSnapshots = 0, fixSnapshots = 0;
    VehicleStatus status;
    uint64_t generation = 0;
    int night = -1;
    bool mediaDown = false, voiceDown = false;
    bool panelQuiet = false, panelKnown = false;

    void clear();
public:
    AudioActivity audio;
    VehicleInputs() { audio.gate = MusicGate::Waiting; }
    void configure(core::airplay::ReceiverConfig &config);
    void poll(core::airplay::Receiver &receiver);
    bool ready() const { return link.ready(); }
    bool displayKnown() const { return panelKnown && !generation && ready(); }
    bool quietDisplay() const { return panelQuiet && !generation && ready(); }
};
} // namespace allplay
