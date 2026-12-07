Первая публичная сборка дисплея GemilaiMate — форка дисплея [GaggiMate v1.10.0](https://github.com/jniebuhr/gaggimate/releases/tag/v1.10.0) для Gemilai 3007Z. **Пре-релиз:** канал Stable его не предлагает, пока он не переведён в стабильные.

## Совместимость

- Контроллер — официальный GaggiMate **v1.10.0** (BLE-протокол 16), его не нужно перепрошивать. Carrier v0.1 и Shield v0.2.4 определяются как Pro LEGO (ID=3), Compact 0.3.1 — как Pro PCB Rev 1.1 (ID=4).
- Shield и Compact проверены на низковольтном стенде с этим контроллером. Испытания в кофемашине, холодные пуски Compact, давление по эталону и нагрузки J8/J9 ещё не проведены ([план испытаний](https://github.com/rico-x/GemilaiMate-Firmware/blob/gemilaimate/docs/bench.md)).

## Что нового относительно GaggiMate v1.10.0

- Русский язык на дисплее (кириллические шрифты) и в веб-интерфейсе, единицы и формы числительных.
- Профиль кофеварки «Gemilai 3007Z · Compact 0.3.1»: задаёт только `altRelayFunction` и `steamPumpPercentage`, калибровка остаётся сохранённой. Мастер и прошивка не дают применить профиль к несовместимой плате, в том числе через импорт `settings.json`.
- «Настройки → Диагностика»: текущие показания, версии и протоколы, нажатия BREW/STEAM, уровень воды пара, запись до 10 минут с экспортом в JSON. Потеря связи браузер ↔ дисплей и дисплей ↔ контроллер различаются.
- Обновления: дисплей — из релизов этого форка (Stable/Nightly) с проверкой SHA-256 по `manifest.txt`; контроллер — только проверенные сборки GaggiMate (версия, протокол и SHA-256). Установка привязана к показанной сборке. Есть откат на официальный дисплей GaggiMate 1.10.x.

## Установка

| Вариант | Первая установка по USB | Образ OTA |
|---|---|---|
| LilyGo T-RGB 2,1″ с экраном | `gemilaimate-display-usb.zip` | `gemilaimate-display-firmware.bin` |
| Тот же модуль без экрана (Headless, 16 МБ) | `gemilaimate-headless-usb.zip` | `gemilaimate-headless-firmware.bin` |
| Seeed XIAO ESP32S3 (Headless, 8 МБ) | `gemilaimate-headless-8m-usb.zip` | `gemilaimate-headless-8m-firmware.bin` |

1. Первый раз, в том числе с официального дисплея GaggiMate: распаковать набор `*-usb.zip`, подключить дисплей по USB и в папке набора выполнить `python3 -m esptool --chip esp32s3 write_flash @flash_args`. Настройки, профили и история сохраняются.
2. Дальше — «Настройки → Система и обновления». Канал Nightly получает сборки после каждого изменения, Stable — релизы после перевода в стабильные.
3. Вернуться на официальный дисплей можно там же; обратно на GemilaiMate — снова по USB. Для Headless 8 МБ официального образа нет.

Контрольные суммы — в `SHA256SUMS`. Подробнее: [прошивка](https://github.com/rico-x/GemilaiMate-Firmware/blob/gemilaimate/docs/flashing.md).

---

**English.** First public pre-release of the GemilaiMate display, a fork of the GaggiMate v1.10.0 display for the Gemilai 3007Z. It works with the official GaggiMate v1.10.0 controller (BLE protocol 16). Adds Russian, a Gemilai 3007Z profile for the Compact 0.3.1 board, a diagnostics tab and SHA-256 checked updates. First install: unzip the `*-usb.zip` for your display and run `python3 -m esptool --chip esp32s3 write_flash @flash_args`; settings are kept. Bench-tested at low voltage only; in-machine tests are pending.
