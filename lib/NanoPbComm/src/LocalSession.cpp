#ifdef GM_COMPACT_STANDALONE
#include "LocalSession.h"
#include "GaggiMateClient.h"
#include "LocalTransport.h"

namespace local_session {
LocalHeartbeat heartbeat;
namespace {
LocalLink pair;
Endpoint *hardware = nullptr;
Endpoint *headless = nullptr;

void pump(void *arg) {
    auto &client = *static_cast<GaggiMateClient *>(arg);
    heartbeat.begin(millis());
    pair.start();
    for (;;) {
        if (client.isConnected() && heartbeat.takePing(millis()))
            client.sendPing();
        headless->loop();
        hardware->loop();
        pair.pump();
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}
} // namespace

void bindServer(LinkSelector &link, Endpoint &endpoint) {
    link.add(LinkType::Local, pair.server());
    endpoint.begin();
    hardware = &endpoint;
}

void bindClient(LinkSelector &link, Endpoint &endpoint) {
    link.add(LinkType::Local, pair.client());
    endpoint.begin();
    headless = &endpoint;
}

void start(GaggiMateClient &client) {
    if (!hardware || !headless || !hardware->dispatchReady() || !headless->dispatchReady() ||
        xTaskCreatePinnedToCore(pump, "CompactLink", 6144, &client, 4, nullptr, 1) != pdPASS) {
        ESP_LOGE("CompactLink", "Local endpoints unavailable, cannot start");
        abort();
    }
}
} // namespace local_session
#endif
