#ifndef VOICESATELLITEPLUGIN_H
#define VOICESATELLITEPLUGIN_H
#ifdef GM_VOICE_SATELLITE

#include <ArduinoJson.h>
#include <atomic>
#include <display/core/Plugin.h>
#include <display/util/VoiceProtocol.h>

// Streams the display's microphone to the GigaEdge voice assistant over UDP. It only listens: nothing comes back and nothing
// here can start a brew, a pump or a heater. docs/voice-satellite-protocol.md
class VoiceSatellitePlugin : public Plugin {
  public:
    void setup(Controller *controller, PluginManager *pluginManager) override;
    void loop() override;

    gm_voice::State getState() const { return state; }
    // The plugin is switched on in the web settings; the display shows its microphone button only then.
    bool isEnabled() const;
    bool isMicrophoneOn() const;
    // Off closes the microphone and ends the task. From any task.
    void setMicrophoneOn(bool on);
    void writeStatus(JsonObject out) const;

  private:
    enum class Fault : uint8_t { None, LowMemory, Driver, NoData, Silent, Socket };
    struct Config {
        bool enabled = false;
        uint32_t address = 0;
        uint16_t port = 0;
        uint32_t device = 0;
        float gain = 1;
        bool pauseBrew = true;
        bool pauseGrind = true;
        bool operator==(const Config &other) const {
            return enabled == other.enabled && address == other.address && port == other.port && device == other.device &&
                   gain == other.gain && pauseBrew == other.pauseBrew && pauseGrind == other.pauseGrind;
        }
    };

    Config readConfig() const;
    void run();
    static void taskEntry(void *self);
    static const char *faultKey(Fault fault);

    Controller *controller = nullptr;
    Config config; // written only while the task is not running
    unsigned long launchAfter = 0;

    std::atomic<bool> settingsChanged{true};
    std::atomic<bool> running{false};
    std::atomic<bool> stopRequested{false};
    std::atomic<bool> updating{false};
    std::atomic<bool> brewing{false};
    std::atomic<bool> grinding{false};

    // Read by the web server and the display
    std::atomic<gm_voice::State> state{gm_voice::State::Off};
    std::atomic<Fault> fault{Fault::None};
    std::atomic<bool> capturing{false};
    std::atomic<uint16_t> rms{0};
    std::atomic<uint16_t> peak{0};
    std::atomic<uint32_t> sent{0};
    std::atomic<uint32_t> dropped{0}; // blocks lost on this side since the start, all streams
    std::atomic<uint32_t> overflows{0};
    std::atomic<uint32_t> micErrors{0};
    std::atomic<uint32_t> udpErrors{0};
    std::atomic<uint32_t> streams{0};
    std::atomic<uint32_t> stackLeft{0};
    std::atomic<uint32_t> busyPermille{0};
};

extern VoiceSatellitePlugin VoiceSatellite;

#endif // GM_VOICE_SATELLITE
#endif // VOICESATELLITEPLUGIN_H
