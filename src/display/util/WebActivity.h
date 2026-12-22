#ifndef WEBACTIVITY_H
#define WEBACTIVITY_H

#include <atomic>
#include <cstdint>

// millis() of the last HTTP request, 0 before the first. A request proves that packets leave the device too: the client had
// to receive the handshake or the previous answer first. Written by AsyncTCP, read by NetworkWatchdogPlugin.
inline std::atomic<uint32_t> lastWebRequestMs{0};

#endif // WEBACTIVITY_H
