#include "PdmMicrophone.h"
#include "GuitionPins.h"
#include <display/util/VoiceProtocol.h>

namespace {
constexpr i2s_port_t PORT = I2S_NUM_0; // the only port with a PDM receiver
constexpr int DMA_BUFFERS = 6;         // 120 ms
constexpr int EVENTS = 32;             // one per buffer and one per overflow
} // namespace

esp_err_t PdmMicrophone::begin() {
    if (open)
        return ESP_OK;
    i2s_config_t config = {};
    config.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_RX | I2S_MODE_PDM);
    config.sample_rate = 16000;
    config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
    config.channel_format = I2S_CHANNEL_FMT_ONLY_RIGHT;
    config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
    config.dma_buf_count = DMA_BUFFERS;
    config.dma_buf_len = gm_voice::BLOCK_SAMPLES;
    esp_err_t error = i2s_driver_install(PORT, &config, EVENTS, &events);
    if (error != ESP_OK)
        return error;
    i2s_pin_config_t pins = {};
    pins.mck_io_num = I2S_PIN_NO_CHANGE;
    pins.bck_io_num = I2S_PIN_NO_CHANGE;
    pins.ws_io_num = guition::MIC_WS;
    pins.data_out_num = I2S_PIN_NO_CHANGE;
    pins.data_in_num = guition::MIC_SD;
    error = i2s_set_pin(PORT, &pins);
    open = true;
    if (error != ESP_OK)
        end();
    return error;
}

void PdmMicrophone::end() {
    if (!open)
        return;
    i2s_driver_uninstall(PORT);
    events = nullptr;
    open = false;
}

bool PdmMicrophone::read(int16_t *block, size_t samples) {
    size_t got = 0;
    const size_t wanted = samples * sizeof(int16_t);
    return i2s_read(PORT, block, wanted, &got, pdMS_TO_TICKS(200)) == ESP_OK && got == wanted;
}

uint32_t PdmMicrophone::takeLost() {
    uint32_t lost = 0;
    i2s_event_t event;
    while (xQueueReceive(events, &event, 0) == pdTRUE) {
        lost += event.type == I2S_EVENT_RX_Q_OVF;
        dmaErrors += event.type == I2S_EVENT_DMA_ERROR;
    }
    return lost;
}
