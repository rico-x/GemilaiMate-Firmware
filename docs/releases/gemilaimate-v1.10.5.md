Сборка дисплея и контроллера GemilaiMate на основе GaggiMate `f2cf708e` с изменениями из master GaggiMate до `37ae7f67`. Дисплеи с GemilaiMate обновляются из «Настройки → Система и обновления», канал Stable. Первая установка — по USB.

## Совместимость

- Контроллер — официальный GaggiMate **v1.10.0** или сборка GemilaiMate из этого релиза (BLE-протокол 16). Перепрошивать контроллер не обязательно.
- Проверено на стендах без силовых нагрузок: LilyGo T-RGB и GUITION JC3636W518C с контроллером Compact 0.3.1, Standalone на Compact 0.3.1 и Shield v0.2.4.
- Только собрано, на устройствах не проверялось: Waveshare и AMOLED (образ тот же, что у LilyGo), Headless 16 и 8 МБ.
- Испытания в кофемашине, пролив с нагрузками, отвод штатного NTC и реле «штатная плата / GemilaiMate» ещё не проведены ([план испытаний](https://github.com/rico-x/GemilaiMate/blob/main/docs/bench.md)).

## Что нового относительно v1.10.3

v1.10.4 выходила только пре-релизом, поэтому её изменения перечислены здесь же.

- **Голосовой помощник на GUITION:** плагин передаёт звук со встроенного микрофона экрана помощнику в домашней сети. По умолчанию выключен. Микрофон включается и выключается кнопкой на экране, его состояние видно по значку. Звук не шифруется, адрес помощника задаёте вы. Паузы на пролив, помол и обновление есть, но на собранной кофеварке ещё не проверены. [Настройка](https://github.com/rico-x/GemilaiMate-Firmware/blob/gemilaimate/docs/displays/guition-jc3636w518c.md#голосовой-помощник), [протокол](https://github.com/rico-x/GemilaiMate-Firmware/blob/gemilaimate/docs/voice-satellite-protocol.md).
- **Контроллер обновляется сборкой GemilaiMate из веб-интерфейса**, по Bluetooth через дисплей, без USB. Там же возврат на официальную GaggiMate. Сборка, которая не запустилась или не нашла дисплей, после выключения и включения питания уступает место прежней. Она нужна для отвода штатного NTC и реле, остальным достаточно официальной.
- **Standalone, экспериментально:** контроллер и веб-интерфейс на одном ESP32-S3, без дисплея. Работает на Compact 0.3.1 (16 МБ) и на Pro Lego — Shield и Carrier с ESP32-S3 N8R8 (8 МБ). [Описание, установка и ограничения](https://github.com/rico-x/GemilaiMate-Firmware/blob/gemilaimate/docs/compact-standalone.md), [пошаговая прошивка Shield и Carrier](https://github.com/rico-x/GemilaiMate-Firmware/blob/gemilaimate/docs/flash-shield-carrier.md) для macOS, Windows и Linux.
- **Веб-интерфейс под нагрузкой:** несколько открытых вкладок больше не перезапускают LilyGo и не обрывают Wi-Fi на GUITION. Список профилей на LilyGo открывается за 0,12 с вместо 0,54.
- **Проверка обновлений** больше не перезапускает LilyGo при открытых страницах.
- **Домашний Wi-Fi находится сам.** Если при старте сеть недоступна, например роутер ещё загружается после отключения света, устройство включает точку доступа и раз в 30 с ищет домашнюю сеть. Раньше оно ждало в точке доступа до перезапуска. [Подробнее](https://github.com/rico-x/GemilaiMate-Firmware/blob/gemilaimate/docs/flashing.md#если-домашняя-сеть-недоступна).
- **Смена контроллера:** кнопка «Новый контроллер» на экране ожидания и «Забыть контроллер» в «Настройки → Bluetooth».
- **GUITION:** короткие касания больше не теряются, в «Диагностике» есть счётчики сенсора. На всех дисплеях кнопки срабатывают по всей своей зоне, в том числе шестерёнка настроек.
- **Из GaggiMate:** новые карточки профилей, корректное завершение истёкшего процесса перед новым запуском (GM-5), кнопка сопряжения на экране ожидания (GM-334), защита контроллера от сбоя при запуске прерываний (GM-324, только в сборке GemilaiMate).
- **Мастер первой настройки:** исправлен русский текст, в том числе описания тестов нагрева и давления.
- Исправлены редкая ошибка «Save failed» при сохранении профиля и десятки ложных ошибок NVS в журнале при старте.

## Установка

| Вариант | Первая установка по USB | Образ OTA |
|---|---|---|
| LilyGo T-RGB 2,1″ с экраном | `gemilaimate-display-usb.zip` | `gemilaimate-display-firmware.bin` |
| GUITION JC3636W518C 1,8″ | `gemilaimate-guition-jc3636w518c-usb.zip` | `gemilaimate-guition-jc3636w518c-firmware.bin` |
| Модуль LilyGo без экрана (Headless, 16 МБ) | `gemilaimate-headless-usb.zip` | `gemilaimate-headless-firmware.bin` |
| Seeed XIAO ESP32S3 (Headless, 8 МБ) | `gemilaimate-headless-8m-usb.zip` | `gemilaimate-headless-8m-firmware.bin` |
| Standalone на Compact 0.3.1 (16 МБ) | `gemilaimate-compact-standalone-usb.zip` | `gemilaimate-compact-standalone-firmware.bin` |
| Standalone на Shield и Carrier (N8R8, 8 МБ) | `gemilaimate-compact-standalone-8m-usb.zip` | тот же |
| Контроллер GemilaiMate | через дисплей, «Перевести контроллер на GemilaiMate…» | `gemilaimate-controller-firmware.bin` |

1. С GemilaiMate — «Настройки → Система и обновления», кнопка «Обновить дисплей». Если LilyGo с v1.10.3 перезапускается во время проверки обновлений, закройте остальные вкладки и повторите.
2. С официального дисплея GaggiMate: распаковать набор `*-usb.zip`, подключить дисплей по USB и в папке набора выполнить `python3 -m esptool --chip esp32s3 write_flash @flash_args`. Настройки, профили и история сохраняются.
3. GUITION с заводской прошивкой и Standalone ставятся по своим инструкциям: [GUITION](https://github.com/rico-x/GemilaiMate-Firmware/blob/gemilaimate/docs/displays/guition-jc3636w518c.md), [Standalone](https://github.com/rico-x/GemilaiMate-Firmware/blob/gemilaimate/docs/compact-standalone.md#первая-установка).
4. Возвращая всё на официальную GaggiMate, начинайте с контроллера: официальный дисплей переключить его не может. Для GUITION, Headless 8 МБ и Standalone официального образа нет.

Контрольные суммы — в `SHA256SUMS`. Подробнее: [прошивка](https://github.com/rico-x/GemilaiMate-Firmware/blob/gemilaimate/docs/flashing.md).

---

**English.** GemilaiMate display and controller build on GaggiMate `f2cf708e` with changes from GaggiMate master up to `37ae7f67` (BLE protocol 16). Works with the official GaggiMate v1.10.0 controller. The display can now install GemilaiMate's own controller build over Bluetooth and return the controller to GaggiMate, without USB. New experimental Standalone build: controller and web UI on one ESP32-S3, for Compact 0.3.1 (16 MB) and Pro Lego boards with an N8R8 module (8 MB). The web UI no longer restarts the LilyGo or drops Wi-Fi on the GUITION under load, a device that started before the router now returns to the home network by itself, a new controller can be paired from the waiting screen or after «Forget controller», and short touches on the GUITION are no longer lost. On the GUITION an optional plugin, off by default, streams the on-board microphone unencrypted to a voice assistant in the home network. Bench-tested without power loads; Waveshare, AMOLED and Headless were only built. Update from GemilaiMate in «System & updates»; for a first install, unzip the matching `*-usb.zip` and run `python3 -m esptool --chip esp32s3 write_flash @flash_args`.
