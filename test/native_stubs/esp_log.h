// Native-host stand-in: ESP-IDF logging compiled out, unless a test defined its own.
#pragma once
#ifndef ESP_LOGE
#define ESP_LOGE(...) ((void)0)
#endif
#ifndef ESP_LOGW
#define ESP_LOGW(...) ((void)0)
#endif
#ifndef ESP_LOGI
#define ESP_LOGI(...) ((void)0)
#endif
#ifndef ESP_LOGD
#define ESP_LOGD(...) ((void)0)
#endif
#ifndef ESP_LOGV
#define ESP_LOGV(...) ((void)0)
#endif
