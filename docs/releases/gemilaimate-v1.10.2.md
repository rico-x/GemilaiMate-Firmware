Сборка дисплея GemilaiMate на основе GaggiMate `f2cf708e`. Дисплеи с GemilaiMate v1.10.1 или ночной сборкой обновляются из «Настройки → Система и обновления» (канал Stable), официальный дисплей — по USB.

## Совместимость

- Контроллер — официальный GaggiMate **v1.10.0** (BLE-протокол 16), его не нужно перепрошивать.
- «Минимальная мощность насоса» применяется только контроллером новее v1.10.0 (GM-307). С контроллером v1.10.0 поле недоступно и помечено предупреждением.
- Расписание автопробуждения хранится в формате v1.10.0: после отката на официальный дисплей дни недели сохраняются, время выключения не переносится.
- Обновление дисплея из канала Stable до v1.10.2 проверено на LilyGo T-RGB с контроллером v1.10.0: связь восстановилась, настройки и профили сохранились ([проверка](https://github.com/rico-x/GemilaiMate/blob/main/docs/validation.md#обновление-дисплея-по-ota-08122026)).
- Shield и Compact проверены на низковольтном стенде. Испытания в кофемашине, холодные пуски Compact, давление по эталону и нагрузки J8/J9 ещё не проведены ([план испытаний](https://github.com/rico-x/GemilaiMate/blob/main/docs/bench.md)).

## Что нового относительно v1.10.1

- Из GaggiMate: необязательное время выключения в расписании автопробуждения; минимальная мощность шестерёнчатого насоса; сохранение профиля через временный файл; время окончания у прерванного процесса; страница 404 в веб-интерфейсе; часовой пояс Ванкувера; связь по UART с запасом времени при загрузке.
- После сброса связи с контроллером насос и клапан пролива остаются выключенными, удержанные кнопки и автозапуск пара сбрасываются.
- Профиль заменяется только после проверки размера записанного файла. На FAT прежний профиль хранится в `.bak` до успешной замены и восстанавливается при сбое.
- Новые строки интерфейса переведены на русский.

## Установка

| Вариант | Первая установка по USB | Образ OTA |
|---|---|---|
| LilyGo T-RGB 2,1″ с экраном | `gemilaimate-display-usb.zip` | `gemilaimate-display-firmware.bin` |
| Тот же модуль без экрана (Headless, 16 МБ) | `gemilaimate-headless-usb.zip` | `gemilaimate-headless-firmware.bin` |
| Seeed XIAO ESP32S3 (Headless, 8 МБ) | `gemilaimate-headless-8m-usb.zip` | `gemilaimate-headless-8m-firmware.bin` |

1. С GemilaiMate — «Настройки → Система и обновления», кнопка «Обновить дисплей».
2. С официального дисплея GaggiMate: распаковать набор `*-usb.zip`, подключить дисплей по USB и в папке набора выполнить `python3 -m esptool --chip esp32s3 write_flash @flash_args`. Настройки, профили и история сохраняются.
3. Вернуться на официальный дисплей можно там же; обратно на GemilaiMate — снова по USB. Для Headless 8 МБ официального образа нет.

Контрольные суммы — в `SHA256SUMS`. Подробнее: [прошивка](https://github.com/rico-x/GemilaiMate-Firmware/blob/gemilaimate/docs/flashing.md).

---

**English.** GemilaiMate display build on GaggiMate `f2cf708e`, for the official GaggiMate v1.10.0 controller (BLE protocol 16). Adds the optional wake-up switch-off time and the minimum gear pump power from upstream (the latter needs a controller newer than v1.10.0), keeps the pump and brew valve off after a controller link reset, and verifies profile writes before replacing the old file. The wake-up schedule stays in the v1.10.0 format, so a rollback keeps the weekdays. The over-the-air update to v1.10.2 from the Stable channel was checked on a LilyGo T-RGB with the v1.10.0 controller. Update from GemilaiMate in «System & updates»; from the official display, unzip the `*-usb.zip` and run `python3 -m esptool --chip esp32s3 write_flash @flash_args`.
