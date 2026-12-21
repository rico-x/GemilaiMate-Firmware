#pragma once

#include "Endpoint.h"
#include "LinkSelector.h"
#include "LocalHeartbeat.h"

class GaggiMateClient;

// Server setup finishes on the hardware task before the headless task starts.
// The client starts delivery only after both sets of application handlers are registered.
namespace local_session {
void bindServer(LinkSelector &link, Endpoint &endpoint);
void bindClient(LinkSelector &link, Endpoint &endpoint);
void start(GaggiMateClient &client);
} // namespace local_session
