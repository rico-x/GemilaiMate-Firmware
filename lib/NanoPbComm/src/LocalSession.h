#pragma once

#include "Endpoint.h"
#include "LinkSelector.h"
#include "LocalHeartbeat.h"
#include "LocalStatus.h"
#include <functional>

class GaggiMateClient;

// Server setup finishes on the hardware task before the headless task starts.
// The client starts delivery only after both sets of application handlers are registered.
namespace local_session {
void bindServer(LinkSelector &link, Endpoint &endpoint);
void bindClient(LinkSelector &link, Endpoint &endpoint);
// Does nothing when the hardware half refused the board: the WebUI then runs alone, with every output unconfigured.
void start(GaggiMateClient &client);

// Firmware update of the shared chip. begin: commands are refused from here on, then onStart (GaggiMateController)
// stops every output. end: only after a failed update, a successful one restarts.
void onUpdateStart(std::function<void()> handler);
void beginUpdate();
void endUpdate();
bool isUpdating();
} // namespace local_session
