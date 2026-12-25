#pragma once
#include <windows.h>
#include <winrt/base.h>
#include <optional>

struct StreamStart {
    int silentSamples = 0;
    int attempts = 0;
    bool heardAudio = false;

    // One sample per second. Once audio arrives, quiet passages belong to the content.
    constexpr bool needsRecovery(std::optional<bool> streaming, float peak) {
        if (streaming == false) {
            *this = {};
            return false;
        }
        if (peak > 0) heardAudio = true;
        if (!streaming.has_value()) {
            silentSamples = 0;
            return false;
        }
        if (heardAudio || attempts == 2) return false;
        if (++silentSamples < 4) return false;
        silentSamples = 0;
        ++attempts;
        return true;
    }
};

class AudioRecovery {
  public:
    void start(const winrt::hstring& id);
    void stop();

  private:
    winrt::hstring source;
    winrt::handle cancel;
    winrt::handle worker;
};
