# Прошивка GemilaiMate и GaggiMate v1.10.0

Базовая прошивка контроллера и экрана — [официальный релиз GaggiMate v1.10.0](https://github.com/jniebuhr/gaggimate/releases/tag/v1.10.0). Для чистой установки используют [прошивальщик GaggiMate](https://ota.gaggimate.eu/). Сверить версию и выбрать отдельно контроллер или круглый дисплей LilyGo T-RGB 2,1″.

| Плата | Ожидаемый профиль контроллера |
|---|---|
| Carrier v0.1 | Pro LEGO, ID=3 |
| Shield v0.2.4 | Pro LEGO, ID=3 |
| Compact 0.3.1 | Pro PCB Rev 1.1, ID=4 |

## Дисплей GemilaiMate

1. Первая установка выполняется по USB-порту самого экрана, в том числе при переходе с официального дисплея GaggiMate ([пошагово, с резервной копией](vanilla-to-gemilaimate.md)). Из [релиза GemilaiMate](https://github.com/rico-x/GemilaiMate-Firmware/releases) скачать набор для своего варианта: `gemilaimate-display-usb.zip` — LilyGo T-RGB 2,1″ с экраном, `gemilaimate-headless-usb.zip` — тот же модуль без экрана (16 МБ), `gemilaimate-headless-8m-usb.zip` — Seeed XIAO ESP32S3 (8 МБ), `gemilaimate-guition-jc3636w518c-usb.zip` — круглый GUITION JC3636W518C 1,8″ ([подробная инструкция](displays/guition-jc3636w518c.md)). Распаковать и в папке набора выполнить `python3 -m esptool --chip esp32s3 write_flash @flash_args` (esptool 4.x: `pip install esptool`). Если порт не находится, удерживать BOOT, кратко нажать RESET и отпустить BOOT. Файл `flash_args` перечисляет загрузчик, таблицу разделов, `otadata` и приложение с их адресами; записываются только они, поэтому настройки (NVS), профили и история сохраняются. Собрать то же из исходников: `bash scripts/build_webui.sh`, затем `pio run -e display -t upload --upload-port <порт>` (для Headless цели `display-headless` и `display-headless-8m`, для GUITION — `display-guition-jc3636w518c`).
2. Дальше дисплей обновляется из веб-интерфейса на вкладке «Система и обновления». Канал Stable — последний стабильный релиз `gemilaimate-v*`, Nightly — пре-релиз `gemilaimate-nightly`. Новый релиз сначала публикуется как пре-релиз и в Stable не попадает, пока его не переведут в стабильные. В том же блоке контроллер получает сборки GaggiMate, чей BLE-протокол проверен для этого дисплея; другие версии показаны с причиной блокировки. Каждый скачанный образ дисплей сверяет по SHA-256 до установки. Обновление из канала Stable до v1.10.2 проверено 08.12.2026 на LilyGo T-RGB с контроллером v1.10.0. [Проверка](https://github.com/rico-x/GemilaiMate/blob/main/docs/validation.md#обновление-дисплея-по-ota-08122026)
3. На той же вкладке есть откат на официальный дисплей GaggiMate — новейший стабильный релиз серии 1.10.x. Вернуться на GemilaiMate после отката можно только снова по USB. Для Headless 8 МБ и GUITION JC3636W518C официального образа нет, отката нет.

Контроллер остаётся на официальной v1.10.0. Совпадение BLE UUID, протокол 16 и сопряжение с дисплеем из форка подтверждены 06.12.2026 на Compact. [Проверка](https://github.com/rico-x/GemilaiMate/blob/main/docs/validation.md#дисплей-gemilaimate-06122026)

## Контроллер

Перед записью на контроллер убрать с платы питание машины и снять силовые подключения. Подключить по USB только нужное устройство. У Compact физическая память 16 MB, оригинальная карта разделов контроллера рассчитана на 8 MB. Перед экспериментами сохранить полный дамп 16 MB. При ручном входе в загрузчик удерживать BOOT, кратко нажать RESET и отпустить BOOT.

Проверки на реальном железе: [протокол Shield](https://github.com/rico-x/GemilaiMate/blob/main/docs/shield-bench-2026-12-01.md), [измерительная часть Compact](https://github.com/rico-x/GemilaiMate/blob/main/docs/compact-bench-2026-12-04.md), [стенд Compact 07.12.2026](https://github.com/rico-x/GemilaiMate/blob/main/docs/compact-bench-2026-12-07.md). Платы и их подготовка к прошивке описаны в репозитории [GemilaiMate](https://github.com/rico-x/GemilaiMate). [Прошивка плат](https://github.com/rico-x/GemilaiMate/blob/main/docs/flashing.md)
