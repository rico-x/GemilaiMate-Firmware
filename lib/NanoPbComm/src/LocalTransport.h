#pragma once

#include "Transport.h"
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>

// Two bounded, RAM-only datagram queues. Endpoint can call send() with its own mutex held,
// including to ACK received frames. Never call into the peer from send() or under a queue lock.
class LocalLink {
  public:
    static constexpr size_t MTU = 256;
    static constexpr size_t DEPTH = 8;

  private:
    enum class State { Idle, Up, Closing, Closed };
    std::atomic<State> state{State::Idle};
    struct Frame {
        uint8_t bytes[MTU];
        size_t length;
    };

    class Port final : public Transport {
      public:
        explicit Port(LocalLink &pair) : pair(pair) {}
        bool isConnected() const override { return pair.state.load() == State::Up; }
        uint32_t linkId() const override { return isConnected() ? 1 : 0; }
        size_t maxDatagram() const override { return MTU; }
        void drop(uint32_t id) override {
            State expected = State::Up;
            if (id == 1 && pair.state.compare_exchange_strong(expected, State::Closing))
                pair.wakePump();
        }
        bool send(const uint8_t *bytes, size_t len) override {
            if (!bytes || !len || len > MTU)
                return false;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (!isConnected() || count == DEPTH)
                    return false;
                Frame &frame = queue[(head + count) % DEPTH];
                memcpy(frame.bytes, bytes, len);
                frame.length = len;
                ++count;
            }
            pair.wakePump();
            return true;
        }

        // Only the pump invokes the receive and session callbacks.
        void notify(bool up) { emitConnection(up); }
        bool deliverTo(Port &peer) {
            Frame copy;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (!count || !isConnected())
                    return false;
                const Frame &front = queue[head];
                copy.length = front.length;
                memcpy(copy.bytes, front.bytes, copy.length);
                head = (head + 1) % DEPTH;
                --count;
            }
            peer.emitData(copy.bytes, copy.length);
            return true;
        }

      private:
        LocalLink &pair;
        std::mutex mutex;
        std::array<Frame, DEPTH> queue{};
        size_t head = 0;
        size_t count = 0;
    };

    Port clientPort{*this};
    Port serverPort{*this};
    void (*wake)(void *) = nullptr;
    void *wakeArg = nullptr;

    void wakePump() {
        if (wake)
            wake(wakeArg);
    }

  public:
    // Called after a frame was queued or the link dropped, on the sender's task and possibly with the Endpoint mutex
    // held: it may only signal the pump. Set before start().
    void setWake(void (*callback)(void *), void *arg) {
        wake = callback;
        wakeArg = arg;
    }

    Transport &client() { return clientPort; }
    Transport &server() { return serverPort; }

    // A local link has exactly one session per boot. A watchdog drop must never replay a command.
    void start() {
        State expected = State::Idle;
        if (!state.compare_exchange_strong(expected, State::Up))
            return;
        clientPort.notify(true);
        serverPort.notify(true);
    }

    void pump() {
        for (size_t i = 0; i < DEPTH; ++i) {
            const bool sent = clientPort.deliverTo(serverPort);
            if (!serverPort.deliverTo(clientPort) && !sent)
                break;
        }
        State closing = State::Closing;
        if (state.compare_exchange_strong(closing, State::Closed)) {
            serverPort.notify(false);
            clientPort.notify(false);
        }
    }
};
