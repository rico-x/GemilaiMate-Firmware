Сборка дисплея GemilaiMate на основе GaggiMate `f2cf708e` с исправлениями из master GaggiMate до `d52b55e1`. Дисплеи с GemilaiMate v1.10.2 или ночной сборкой обновляются из «Настройки → Система и обновления» (канал Stable). Первая установка на GUITION и на официальный дисплей — по USB.

## Совместимость

- Контроллер — официальный GaggiMate **v1.10.0** (BLE-протокол 16), его не нужно перепрошивать.
- GUITION JC3636W518C проверен на стенде с Compact 0.3.1 и контроллером v1.10.0: связь по BLE, переподключение примерно за 5 с после перезапуска контроллера, датчик бака VL53L0X. Касание на тёмном экране и обновление GUITION по сети на устройстве ещё не проверялись.
- Shield и Compact проверены на низковольтном стенде. Испытания в кофемашине, холодные пуски Compact, давление по эталону и нагрузки J8/J9 ещё не проведены ([план испытаний](https://github.com/rico-x/GemilaiMate/blob/main/docs/bench.md)).

## Что нового относительно v1.10.2

- Круглый сенсорный экран **GUITION JC3636W518C** 1,8″ (ESP32-S3, 360×360): тот же интерфейс, уменьшенный с 480×480, кнопка «180» для установки экрана вверх ногами, защита от ложных касаний после сбоев и на тёмном экране. Образ GUITION не устанавливается на другие экраны, и наоборот. [Инструкция по прошивке и настройке](https://github.com/rico-x/GemilaiMate-Firmware/blob/gemilaimate/docs/displays/guition-jc3636w518c.md).
- Устройство называется GemilaiMate: точка доступа `GemilaiMate`, адрес `gemilaimate.local` (прежнее имя `gaggimate` меняется автоматически, заданное вручную остаётся), HomeKit, MQTT и Improv.
- «Настройки → Диагностика»: расстояние до воды в баке по VL53L0X, уровень и давность замера.
- «Система и обновления»: время работы дисплея, причина последнего перезапуска, IP-адрес и адрес точки доступа.
- Из GaggiMate: переподключение по слабому BLE без ложного определения старой прошивки контроллера (GM-326), тарирование весов без взаимоблокировки (GM-325), проводная связь UART не прерывается медленным веб-запросом.
- Новые строки интерфейса переведены на русский.

## Установка

| Вариант | Первая установка по USB | Образ OTA |
|---|---|---|
| LilyGo T-RGB 2,1″ с экраном | `gemilaimate-display-usb.zip` | `gemilaimate-display-firmware.bin` |
| GUITION JC3636W518C 1,8″ | `gemilaimate-guition-jc3636w518c-usb.zip` | `gemilaimate-guition-jc3636w518c-firmware.bin` |
| Модуль LilyGo без экрана (Headless, 16 МБ) | `gemilaimate-headless-usb.zip` | `gemilaimate-headless-firmware.bin` |
| Seeed XIAO ESP32S3 (Headless, 8 МБ) | `gemilaimate-headless-8m-usb.zip` | `gemilaimate-headless-8m-firmware.bin` |

1. С GemilaiMate — «Настройки → Система и обновления», кнопка «Обновить дисплей».
2. С официального дисплея GaggiMate: распаковать набор `*-usb.zip`, подключить дисплей по USB и в папке набора выполнить `python3 -m esptool --chip esp32s3 write_flash @flash_args`. Настройки, профили и история сохраняются.
3. GUITION с заводской прошивкой: сначала сохранить её (`read_flash`), затем установить набор так же, как в п. 2. Подробно — в инструкции по GUITION.
4. Вернуться на официальный дисплей можно из «Системы и обновлений», обратно на GemilaiMate — снова по USB. Для GUITION и Headless 8 МБ официального образа нет, откат не предлагается.

Контрольные суммы — в `SHA256SUMS`. Подробнее: [прошивка](https://github.com/rico-x/GemilaiMate-Firmware/blob/gemilaimate/docs/flashing.md).

---

**English.** GemilaiMate display build on GaggiMate `f2cf708e` with fixes from GaggiMate master up to `d52b55e1`, for the official GaggiMate v1.10.0 controller (BLE protocol 16). Adds the round GUITION JC3636W518C 1.8″ touch display (the same 480×480 interface scaled to 360×360, a 180° flip button, its own OTA image and USB bundle), renames the device's access point and mDNS host to GemilaiMate, shows the VL53L0X tank reading in Diagnostics and the display uptime, last reset reason and IP addresses in «System & updates». From upstream: BLE reconnect over a weak link (GM-326), scale tare without a deadlock (GM-325) and the UART link above AsyncTCP. Update from GemilaiMate in «System & updates»; for a first install, unzip the matching `*-usb.zip` and run `python3 -m esptool --chip esp32s3 write_flash @flash_args`.
