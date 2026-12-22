#include <esp_wifi.h>

// Arduino allows 32 dynamic buffers of 1.6 KB in each direction, all from the internal heap: a browser loading the WebUI,
// a weak signal or a few uploads could take all of the roughly 60 KB left next to BLE and the controller. Out of buffers
// TCP only waits or sends again, out of internal memory Wi-Fi itself fails.
extern "C" esp_err_t __real_esp_wifi_init(const wifi_init_config_t *config);

extern "C" esp_err_t __wrap_esp_wifi_init(const wifi_init_config_t *config) {
    constexpr int MAX_TX_BUFFERS = 8;
    constexpr int MAX_RX_BUFFERS = 16;
    wifi_init_config_t limited = *config;
    if (limited.dynamic_tx_buf_num > MAX_TX_BUFFERS)
        limited.dynamic_tx_buf_num = MAX_TX_BUFFERS;
    if (limited.dynamic_rx_buf_num > MAX_RX_BUFFERS)
        limited.dynamic_rx_buf_num = MAX_RX_BUFFERS;
    return __real_esp_wifi_init(&limited);
}
