# GemilaiMate

Форк GaggiMate для Gemilai 3007Z. Программная база — [GaggiMate v1.10.0](https://github.com/jniebuhr/gaggimate/releases/tag/v1.10.0). Ветка `gemilaimate` предназначена для дальнейшей разработки веб-интерфейса и дисплея с сохранением совместимости с ванильным контроллером.

Платы Carrier, Shield и Compact — KiCad, Gerber, BOM, жгуты, сборка, закупка и стендовые протоколы — находятся в репозитории [GemilaiMate](https://github.com/rico-x/GemilaiMate) и на [сайте проекта](https://rico-x.github.io/GemilaiMate/). Здесь только прошивка.

- [Как прошить экран с ванильного GaggiMate с сохранением настроек](docs/vanilla-to-gemilaimate.md) · [релизы дисплея](https://github.com/rico-x/GemilaiMate-Firmware/releases)
- [Разработка и сборка](docs/development.md) · [Прошивка и проверенные конфигурации](docs/flashing.md)
- [Экран и веб-интерфейс](docs/screens.md)
- [Compact Standalone на одном ESP32-S3 для Compact и Shield, экспериментальная сборка](docs/compact-standalone.md)
- [Как прошить Shield или Carrier самостоятельно: macOS, Windows, Linux](docs/flash-shield-carrier.md)
- [Круглый экран GUITION JC3636W518C 1,8″: прошивка и настройка](docs/displays/guition-jc3636w518c.md)
- [Штатная плата Gemilai 3007](https://github.com/rico-x/GemilaiMate/blob/main/docs/gemilai-3007-stock-board.md) и [схема подключения Compact](https://rico-x.github.io/GemilaiMate/compact-wiring.html)

<p>
<img src="docs/assets/screens/display-brew-running.png" width="240" alt="Экран дисплея: идёт пролив">
<img src="docs/assets/screens/web-dashboard.png" width="360" alt="Веб-интерфейс во время пролива">
</p>

> **На стенде Compact проверены RobotDyn и SSR на лампе, отключение по таймауту BLE и холодный старт. При сбросе Compact во время пролива оба выхода повторно включились после восстановления связи. До исправления прошивки дисплея и повторной приёмки подключать помпу и клапан рано.**

[Стенд Compact от 07.12.2026](https://github.com/rico-x/GemilaiMate/blob/main/docs/compact-bench-2026-12-07.md) · [Измерительная часть Compact и замена R43](https://github.com/rico-x/GemilaiMate/blob/main/docs/compact-bench-2026-12-04.md) · [Стенд Shield](https://github.com/rico-x/GemilaiMate/blob/main/docs/shield-bench-2026-12-01.md).

## Прошивка

Дисплей LilyGo T-RGB, круглый GUITION JC3636W518C и обе версии Headless собираются из этого форка. Контроллер работает на официальной GaggiMate той же серии (сейчас v1.10.0, BLE-протокол 16) или на сборке GemilaiMate; переход в обе стороны — из веб-интерфейса дисплея.

- **Русский язык** на экране и в веб-интерфейсе, кириллические шрифты дисплея.
- **GemilaiMate вместо GaggiMate.** На экранах ожидания и приветствия логотип с подписью «форк GaggiMate». В веб-интерфейсе логотип-самовар и ссылки на репозиторий и Telegram-канал [@SPROmod](https://t.me/SPROmod).
- **Обновления.** Канал Stable/Nightly один на оба компонента. Дисплей и контроллер со сборкой GemilaiMate обновляются из [релизов форка](https://github.com/rico-x/GemilaiMate-Firmware/releases), официальный контроллер — из сборок GaggiMate, чей BLE-протокол и хэш образа проверены для этого дисплея. Перед установкой образ сверяется по SHA-256. Ночная сборка публикуется после каждого push в `gemilaimate`.
- **Откат на официальный GaggiMate** — на вкладке «Система и обновления», на новейший стабильный релиз серии 1.10.x. После отката дисплея вернуться на GemilaiMate можно только по USB, поэтому контроллер возвращают первым.
- **Проверено 06–07.12.2026.** Сборки записаны по USB на LilyGo T‑RGB. Подтверждены BLE, веб-диагностика, сохранение настроек и команды пролива на лампе. При USB-сбросе Compact во время пролива выходы J8/J9 повторно включились после восстановления связи. [Протокол стенда](https://github.com/rico-x/GemilaiMate/blob/main/docs/compact-bench-2026-12-07.md).
- **Дальше:** [собственные плагины и поддержка кофеварок Gemilai](docs/plans/plugins-and-gemilai.md).

Контроллер на стенде — [официальный релиз GaggiMate v1.10.0](https://github.com/jniebuhr/gaggimate/releases/tag/v1.10.0). Дисплей может быть официальным или собранным из этого форка: оба используют протокол 16. Порядок установки описан в [инструкции](docs/flashing.md).

## Исходный проект GaggiMate

<p align="center">
<img src="docs/assets/logo.png" alt="Logo" width="250px" />
<br />
  
[![](https://dcbadge.vercel.app/api/server/APw7rgPGPf)](https://discord.gg/APw7rgPGPf)
[![CC BY-NC-SA 4.0][cc-by-nc-sa-shield]][cc-by-nc-sa]
[![Sonar QG][sonar-shield]][sonar-url]
[![Sonar Violations][sonar-violations]][sonar-url]
[![Sonar Tech Debt][sonar-tech-debt]][sonar-url]


</p>

This project upgrades a Gaggia espresso machine with smart controls to improve your coffee-making experience. By adding a display and custom electronics, you can monitor and control the machine more easily.

<img src="docs/assets/gaggimate_poster.jpg" alt="Gaggia Classic Installation" width="500" />

## Features

- **Temperature Control**: Monitor the boiler temperature to ensure optimal brewing conditions.
- **Brew timer**: Set a target duration and run the brewing for the specific time.
- **Steam and Hot Water mode**: Control the pump and valve to run the respective task.
- **Safety Features**: Automatic shutoff if the system becomes unresponsive or overheats.
- **User Interface**: Simple, intuitive display to control and monitor the machine.

## Screenshots and Images

<img src="docs/assets/standby-screen.png" alt="Standby Screen" width="300px" />
<img src="docs/assets/brew-screen.png" alt="Brew Screen" width="300px" />
<img src="docs/assets/pcb_render.png" alt="PCB Render" width="300px" />

### How to buy

You can buy your kit on https://shop.gaggimate.eu/

## How It Works

The display allows you to control the espresso machine and see live temperature updates. If the machine becomes unresponsive or the temperature goes too high, it will automatically turn off for safety.

## Docs

The docs were moved to [https://gaggimate.eu/](https://gaggimate.eu/). You can find all sourcing and assembly information there.
Additional documentation for the WebSocket API can be found in [docs/websocket-api.yaml](docs/websocket-api.yaml).

## Hardware Files

The hardware files were moved to [gaggimate/parts](https://github.com/gaggimate/parts).

## License

This work is licensed under CC BY-NC-SA 4.0. To view a copy of this license, visit https://creativecommons.org/licenses/by-nc-sa/4.0/

[sonar-violations]: https://img.shields.io/sonar/blocker_violations/jniebuhr_gaggimate?server=https%3A%2F%2Fsonarcloud.io&style=for-the-badge
[sonar-shield]: https://img.shields.io/sonar/quality_gate/jniebuhr_gaggimate?server=https%3A%2F%2Fsonarcloud.io&style=for-the-badge
[sonar-tech-debt]: https://img.shields.io/sonar/tech_debt/jniebuhr_gaggimate?server=https%3A%2F%2Fsonarcloud.io&style=for-the-badge
[sonar-url]: https://sonarcloud.io/project/overview?id=jniebuhr_gaggimate
[cc-by-nc-sa]: http://creativecommons.org/licenses/by-nc-sa/4.0/
[cc-by-nc-sa-image]: https://licensebuttons.net/l/by-nc-sa/4.0/88x31.png
[cc-by-nc-sa-shield]: https://img.shields.io/badge/License-CC%20BY--NC--SA%204.0-lightgrey.svg?style=for-the-badge
