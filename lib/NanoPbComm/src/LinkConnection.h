#ifndef NANOPBCOMM_LINK_CONNECTION_H
#define NANOPBCOMM_LINK_CONNECTION_H

#include <cstdint>

// Id of the connection a link carries. It changes only when the link really goes down or comes up: a link reported up
// again while it is up (BLE reports a connect, then every subscribe) keeps it. So a message tagged with the id of an
// ended connection can be told apart from one of any later connection, also after such a repeated report.
class LinkConnection {
  public:
    // A connection event; returns the id it belongs to.
    uint32_t update(bool connected) {
        if (connected != up) {
            up = connected;
            id++;
        }
        return id;
    }
    uint32_t current() const { return id; }

  private:
    bool up = false;
    uint32_t id = 0;
};

#endif // NANOPBCOMM_LINK_CONNECTION_H
