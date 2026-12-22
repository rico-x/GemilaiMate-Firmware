#ifdef GM_COMPACT_STANDALONE
#include "LocalSession.h"
#include "GaggiMateClient.h"
#include "LocalTransport.h"

namespace local_session {
LocalHeartbeat heartbeat;
LocalStatus status;
namespace {
LocalLink pair;
std::atomic<bool> updating{false};
std::function<void()> stopForUpdate;
Endpoint *hardware = nullptr;
Endpoint *headless = nullptr;

constexpr uint32_t IDLE_INTERVAL_MS = 10;

void pump(void *arg) {
    auto &client = *static_cast<GaggiMateClient *>(arg);
    // Every send and every queued frame wakes this task, so a command crosses the link without waiting for a tick.
    const TaskHandle_t self = xTaskGetCurrentTaskHandle();
    pair.setWake([](void *task) { xTaskNotifyGive(static_cast<TaskHandle_t>(task)); }, self);
    headless->setPumpTask(self);
    hardware->setPumpTask(self);
    heartbeat.begin(millis());
    pair.start();
    for (;;) {
        if (client.isConnected() && heartbeat.takePing(millis()))
            client.sendPing();
        headless->loop();
        hardware->loop();
        pair.pump();
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(IDLE_INTERVAL_MS)); // paces pings and the retransmit check
    }
}
} // namespace

void bindServer(LinkSelector &link, Endpoint &endpoint) {
    link.add(LinkType::Local, pair.server());
    // Output commands run on CPU1 ahead of the hardware loop (1), below the control tasks (3); CPU0 has the web server.
    endpoint.begin(2, 1);
    hardware = &endpoint;
}

void bindClient(LinkSelector &link, Endpoint &endpoint) {
    link.add(LinkType::Local, pair.client());
    endpoint.begin();
    headless = &endpoint;
}

void onUpdateStart(std::function<void()> handler) { stopForUpdate = std::move(handler); }

void beginUpdate() {
    updating = true; // first: a command either ran before the stop below or sees this and is refused
    if (stopForUpdate)
        stopForUpdate();
}

void endUpdate() { updating = false; }
bool isUpdating() { return updating.load(); }

void start(GaggiMateClient &client) {
    if (status.boardRejected())
        return;
    if (!hardware || !headless || !hardware->dispatchReady() || !headless->dispatchReady() ||
        xTaskCreatePinnedToCore(pump, "CompactLink", 6144, &client, 4, nullptr, 1) != pdPASS) {
        ESP_LOGE("CompactLink", "Local endpoints unavailable, cannot start");
        abort();
    }
}
} // namespace local_session
#endif
