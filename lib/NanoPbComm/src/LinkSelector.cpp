#include "LinkSelector.h"
#include <esp_log.h>

static constexpr const char *LOG_TAG = "LinkSelector";

static const char *linkName(LinkType type) {
    switch (type) {
    case LinkType::Local:
        return "local";
    case LinkType::Ble:
        return "BLE";
    case LinkType::Uart:
        return "UART";
    default:
        return "none";
    }
}

void LinkSelector::add(LinkType type, Transport &transport) {
    if (_count >= MAX_LINKS || type == LinkType::None)
        return;
    _links[_count++] = {type, &transport};
    transport.onData([this, type](const uint8_t *data, size_t length) {
        std::lock_guard<std::mutex> lock(_delivery); // see the class comment
        if (_active.load() == type)
            emitData(data, length);
    });
    transport.onConnectionChange([this, type](bool connected) { handleConnection(type, connected); });
}

Transport *LinkSelector::transportFor(LinkType type) const {
    for (size_t i = 0; i < _count; i++) {
        if (_links[i].type == type)
            return _links[i].transport;
    }
    return nullptr;
}

void LinkSelector::handleConnection(LinkType type, bool connected) {
    // The active link and the session events change with the delivery lock held (see the class comment); the callbacks
    // into the owner run after it is released.
    enum class Then { Nothing, Select, Reject };
    Then then = Then::Nothing;
    LinkType selected = LinkType::None;
    {
        std::lock_guard<std::mutex> lock(_delivery);
        const LinkType active = _active.load();
        if (connected) {
            if (active == LinkType::None) {
                _active = type;
                ESP_LOGI(LOG_TAG, "Controller link established over %s", linkName(type));
                emitConnection(true);
                then = Then::Select;
                selected = type;
            } else if (active == type) {
                emitConnection(true); // BLE reports a link twice (connect + subscribe); keep that visible to the session
            } else if (type == _preferred) {
                // The session restarts on the preferred link; the owner drops the old one from the select callback.
                ESP_LOGI(LOG_TAG, "%s is up, taking the session over from %s", linkName(type), linkName(active));
                _active = type;
                emitConnection(false);
                emitConnection(true);
                then = Then::Select;
                selected = type;
            } else {
                ESP_LOGW(LOG_TAG, "%s connected while %s carries the session, dropping it", linkName(type),
                         linkName(active));
                then = Then::Reject;
            }
        } else if (active == type) {
            ESP_LOGI(LOG_TAG, "%s link lost, searching on all links", linkName(type));
            _active = LinkType::None;
            emitConnection(false);
            then = Then::Select;
            selected = LinkType::None;
        } // else a link that never carried the session went away
    }
    if (then == Then::Select && _selectCb)
        _selectCb(selected);
    else if (then == Then::Reject && _rejectCb)
        _rejectCb(type);
}

bool LinkSelector::dropActive(const std::function<bool()> &current) {
    Transport *transport = nullptr;
    uint32_t link = 0;
    {
        std::lock_guard<std::mutex> lock(_delivery);
        const LinkType active = _active.load();
        if (active == LinkType::None || !current())
            return false;
        transport = transportFor(active);
        if (transport == nullptr)
            return false;
        link = transport->linkId();
    }
    transport->drop(link); // outside the lock: the BLE host task may be waiting for it to hand on a frame
    return true;
}

bool LinkSelector::send(const uint8_t *data, size_t length) {
    Transport *transport = transportFor(_active.load());
    return transport != nullptr && transport->send(data, length);
}

bool LinkSelector::isConnected() const {
    const Transport *transport = transportFor(_active.load());
    return transport != nullptr && transport->isConnected();
}

size_t LinkSelector::maxDatagram() const {
    const Transport *transport = transportFor(_active.load());
    if (transport != nullptr)
        return transport->maxDatagram();
    size_t limit = SIZE_MAX;
    for (size_t i = 0; i < _count; i++)
        limit = std::min(limit, _links[i].transport->maxDatagram());
    return _count > 0 ? limit : 0;
}
