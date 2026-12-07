# Разработка и сборка

Ветка `gemilaimate` начата от официального GaggiMate v1.10.0 (`34bf9fc`). Директории прошивки и веб-интерфейса используют структуру оригинала. Для первой версии дисплея с изменениями GemilaiMate сохраняется совместимость с ванильным контроллером версии 1.10.0, включая BLE UUID и протокол 16.

После свежего клонирования подтянуть исходный тег командой `git fetch https://github.com/jniebuhr/gaggimate.git tag v1.10.0`. Контроллер использует исходные теги `v*`. Версия дисплея берётся из ближайшего тега `gemilaimate-v*` с запасным вариантом `v*` до первого релиза форка.

Для разработки веб-интерфейса из каталога `web/` выполнить `npm ci` и `npm run dev`. В `web/vite.config.js` прокси `/api` и `/ws` можно направить на адрес дисплея. Для встраивания веб-интерфейса выполнить из корня `bash scripts/build_webui.sh`, затем `pio run -e display`. Контроллер обозначен целью `controller`; его прошивку можно оставить официальной. Схема записи и рабочие профили описаны в [инструкции по прошивке](flashing.md).

Следующий этап: [собственные плагины и поддержка кофеварок Gemilai](plans/plugins-and-gemilai.md).

## Русский язык

- **Веб** — «Настройки → Общие → Язык → Русский». В режиме «Автоматически» используется язык браузера. Выбор сохраняется в браузере.
- **Дисплей** — кнопка «Русский» на экране приветствия и на странице информации о кофеварке. Кнопка «English» возвращает английский. Выбор хранится на дисплее. Названия пользовательских профилей и сети выводятся как введены.
- Веб-интерфейс встроен в прошивку дисплея. Для этой локализации достаточно обновить дисплей. Контроллер с официальной v1.10.0 использует прежние BLE UUID и протокол 16. Для проверки на устройстве используйте образ дисплея из этой ветки.

### После обновления от GaggiMate

1. Сохраните изменения локализации отдельными коммитами поверх актуальной версии upstream.
2. Обновите только русский каталог. Дополните новые строки и проверьте параметры сообщений, форматирование и формы числительных.

   ```sh
   cd web
   npm ci
   npm run i18n:extract -- --locale ru
   npm exec lingui check -- sync --locale ru
   npm exec lingui check -- missing --locale ru --mode catalog
   npm run build
   ```

3. После экспорта EEZ выполните `python3 scripts/localize_display.py` из корня. Скрипт восстанавливает локализацию в `screens.c` по виджетам и повторно запускается без изменений. Сборка `display` и `display-sim` также применяет его и проверяет кириллические глифы. Если редактор изменил ожидаемый виджет, обновите его привязку в скрипте и прогоните проверку экранов.
4. На дисплее единицы и формы «фаза» и «шаг» форматирует [DisplayLocale.cpp](../src/display/ui/default/i18n/DisplayLocale.cpp). В вебе используйте [formatUnit и unitLabel](../web/src/utils/units.js), а для числительных — формы Lingui. Данные профилей и протокола сохраняют исходные значения. При добавлении кириллических глифов обновите [генератор шрифтов](../scripts/build_ru_fonts.sh).
5. Соберите веб-пакет и запустите [симулятор](../sim/README.md).

   ```sh
   bash scripts/build_webui.sh
   pio run -e display-sim
   bash scripts/test_display_ui.sh
   ```

[Проверка Display UI QA](../.github/workflows/display-qa.yml) сохраняет артефакт `display-screens-en-ru` с десятью экранами на язык. Дополнительные кадры показывают три одновременных предупреждения, потерю и восстановление связи с контроллером, а также запуск нового процесса с сохранённым языком. Тест проверяет длинное имя профиля, глифы, единицы, формы числительных и нажатие кнопки языка через SDL. На Linux без графической сессии используйте `xvfb-run -a bash scripts/test_display_ui.sh`. Для проверки сенсора на физическом дисплее переключите язык через экран информации и убедитесь, что после сброса он сохранился, а дисплей снова подключился к контроллеру.

## Релизы дисплея и контроллера

- Дисплей с экраном и обе версии Headless обновляются из [релизов GemilaiMate Firmware](https://github.com/rico-x/GemilaiMate-Firmware/releases). Каждая версия загружает свой образ. Релиз содержит образы приложений и сохраняет пользовательские разделы при OTA. После первого перехода с официального дисплея по USB последующие релизы GemilaiMate доступны из его веб-интерфейса.
- Контроллер получает `board-firmware.bin` из [официальных релизов GaggiMate](https://github.com/jniebuhr/gaggimate/releases). Канал Stable/Nightly один на оба компонента: Stable — релиз `gemilaimate-v*` для дисплея и релиз GaggiMate для контроллера, Nightly — пре-релиз `gemilaimate-nightly` для дисплея и `nightly` GaggiMate для контроллера. Версии, кнопки обновления и примечания к выпуску показаны по компонентам в одном блоке. Кнопка установки передаёт в `req:ota-start` версию и SHA-256 показанного предложения (для отката — версию). Если к моменту установки дисплей нашёл другую сборку, он ничего не записывает, отвечает фазой `PHASE_STALE` и показывает новое предложение для отдельного подтверждения. Установка работает с зафиксированной копией выбранного релиза. Upstream не публикует BLE-протокол образа, поэтому дисплей устанавливает только контроллеры из списка `verifiedControllers` в [ReleaseChannel.h](../lib/OTA/src/ReleaseChannel.h): версия, протокол и SHA-256 `board-firmware.bin`. Версия вне серии `controllerSeries` (сейчас 1.10.x), с протоколом, отличным от `controllerProtocol` (16), или без записи в списке не устанавливается, а веб-интерфейс называет причину. Скачанный образ сверяется с SHA-256 из списка до передачи на контроллер.
- Запись для новой версии выдаёт `python3 scripts/controller_protocols.py --add v1.10.1` или `--add nightly`: скрипт скачивает `board-firmware.bin`, находит в его байтах версию сборки GaggiMate, считает SHA-256 по тем же байтам и читает `PROTOCOL_VERSION` из исходников на этом теге или коммите. Если версия в образе не совпадает с `version.txt` или тегом (nightly ещё перезаливается или уже заменён), скрипт завершается с ошибкой и запись не печатает. Без аргументов скрипт сверяет весь список; эта проверка и [тесты скрипта](../scripts/test_controller_protocols.py) входят в ночную сборку и выпуск. Nightly GaggiMate пересобирается после каждого push upstream, и прежняя запись перестаёт совпадать: установка nightly контроллера блокируется до новой записи. При переходе на новую серию обновите `controllerSeries` и `controllerProtocol`; пока протокол не совпадает с исходниками, сборка дисплея останавливается.
- Тег вида `gemilaimate-v1.10.1` запускает [выпуск дисплея](../.github/workflows/gemilaimate-release.yml) после проверок интерфейса и механизма OTA. Перед тегом добавьте заметки `docs/releases/<тег>.md`: без них выпуск останавливается. Номер выбирайте выше версии GemilaiMate, установленной на тестовом дисплее. Суффиксы `-rc`/`-beta` не используются: дисплей считает `v1.10.1-<что угодно>` новее `v1.10.1`, как сборки `git describe` после тега, и устройство с такой версией не получило бы финальную. Поэтому выпуск публикуется как пре-релиз GitHub: Stable следует за последним стабильным релизом и пре-релизы пропускает. После проверки сенсора и переподключения на физическом устройстве и стендовых проверок релиз переводят в стабильные: `gh release edit <тег> --prerelease=false --latest`. Кроме образов OTA и `manifest.txt` релиз несёт наборы `*-usb.zip` для первой установки ([package_usb_install.py](../scripts/package_usb_install.py)) и `SHA256SUMS`.
- Откат на официальный GaggiMate: вкладка «Система и обновления» прошивает дисплей образом `display-firmware.bin` или `display-headless-firmware.bin` из новейшего стабильного релиза `vX.Y.Z` поддерживаемой серии, в котором есть образ для этого варианта дисплея. Список релизов запрашивается через GitHub API не чаще раза в 6 часов, постранично по ссылке `rel="next"` (до 5 страниц по 30 релизов). Если хоть одна страница недоступна, остаётся прежняя цель отката. Пока список недоступен или подходящего релиза нет, используется `vanillaBaseVersion` (1.10.0, база форка). Настройки и профили сохраняются. Для Headless 8 МБ официального образа нет, откат не предлагается. Вернуться на GemilaiMate после отката можно только прошивкой по USB.
- Каждый push в ветку `gemilaimate` запускает [ночную сборку дисплея](../.github/workflows/gemilaimate-nightly.yml): после тех же проверок она перезаливает образы, `manifest.txt` и `version.txt` в пре-релиз `gemilaimate-nightly`. [write_release_manifest.sh](../scripts/write_release_manifest.sh) пишет в манифест версию сборки, размер и SHA-256 каждого образа; релизы `gemilaimate-v*` несут такой же манифест. Пока манифест не загружен и не проверен, дисплей не предлагает обновление ни в Stable, ни в Nightly; у Stable версия в манифесте должна совпадать с тегом. При установке дисплей считает SHA-256 записанного образа и сверяет его до переключения загрузочного раздела. Если после проверки обновлений опубликована новая сборка, хэш не совпадёт: установка отменяется, загрузочный раздел не меняется, дисплей заново проверяет обновления и предлагает новую сборку. Версия берётся от ближайшего тега `gemilaimate-v*`, а до первого релиза форка — от тега GaggiMate `v*`. Этот тег workflow подтягивает из upstream, поскольку в самом форке тегов `v*` нет.
- Логотип на экранах ожидания и приветствия рисует `python3 scripts/build_display_logo.py` (нужен Pillow; шрифт Montserrat скачивается с проверкой хэша, как в `build_ru_fonts.sh`). Скрипт обновляет картинку в проекте EEZ, `eez-ui/icons/logo.png` и `ui_image_logo.c`. Подпись «форк GaggiMate» под логотипом добавляет `DefaultUI`, а не экспорт EEZ.

## Аппаратная часть

```sh
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements-dev.txt
.venv/bin/python tools/check_project.py
```

KiCad 10.0.7 использован для текущих производственных файлов. Открыть `hardware/carrier/gemilaimate-carrier.kicad_pro`; локальные библиотеки находятся рядом. После правки схемы/PCB обязательно повторить ERC, заполнить зоны, DRC с `--schematic-parity` и все уровни важности, сверку GPIO и экспорт производства. Команды экспорта реализованы в `tools/export_hardware.py`. Для скриптов pcbnew нужен Python, поставляемый с KiCad; для PDF и проверки netlist - Python из venv.

3D-модели назначены в посадочных местах PCB и локальной библиотеки: стандартные берутся из `${KICAD10_3DMODEL_DIR}`, собственные - из `hardware/carrier/GemilaiMate.3dshapes/` через `${KIPRJMOD}`. Упрощённый DevKit и колпачки перемычек генерирует `hardware/carrier/scripts/make_3d_models.py`; модуль ESP32-S3-WROOM-1 взят из библиотеки KiCad. Модели влияют только на 3D-вид, не на Gerber. `export_hardware.py` пересоздаёт три рендера `previews/assembled-3d-*.png`.

Страницы подключения [docs/wiring.html](wiring.html) (carrier) и [docs/shield-wiring.html](shield-wiring.html) (shield) генерирует `tools/build_wiring_page.py` из `connections.csv` своего варианта, для shield также из `design.json` (контуры модулей в гнёздах, ответные колодки, крепёж, зона USB). Описания модулей и жгутов — в самом скрипте, шаблон общий: `tools/wiring_template.html`; текстура платы встраивается из `previews/board-top.png`. После изменения разъёмов, модулей или превью перезапустить скрипт. `tools/check_project.py` вызывает его с `--check` и падает, если какая-либо страница устарела. `--fragment PATH` дополнительно пишет страницу carrier без обёртки документа для публикации отдельно.

## Второй аппаратный вариант shield

Carrier v0.1 сохраняется в hardware/carrier. Shield v0.2.4 — в hardware/shield; файл gemilaimate-shield.kicad_pro открывается отдельно, со своими локальными библиотеками. Запуск Shield на GaggiMate v1.10.0 зафиксирован в [протоколе стенда](shield-bench-2026-12-01.md).

Проверка: `.venv/bin/python tools/check_project.py` проверяет все три варианта. Для восстановления shield из актуального carrier: KiCad Python запускает `hardware/shield/scripts/make_shield.py`, затем `route_shield.py`; обычный Python запускает `make_schematic.py`. Полный электрический/CAM экспорт: `.venv/bin/python tools/export_shield.py --kicad-cli /path/to/kicad-cli --kicad-python /path/to/kicad-python`. Скрипт останавливается при любом ERC/DRC/unconnected/parity и формирует отдельный prototype ZIP.

Для PNG из SVG требуется CairoSVG из requirements-dev.txt и системный Cairo (на macOS Homebrew: cairo). Если динамический загрузчик не находит библиотеку, запускать экспорт с `DYLD_FALLBACK_LIBRARY_PATH=/opt/homebrew/lib:/usr/lib`. Рабочая установленная копия KiCad в текущей сессии находится на смонтированном томе `/Volumes/KiCad/KiCad/KiCad.app`; пути не зашиты в исходники.

`tools/build_shield_page.py` создаёт docs/shield.html и шаблон SVG 1:1 из design.json и текущих рендеров; `--check` выявляет устаревшие файлы. Страница carrier и её 3D сохраняются, shield имеет свою страницу рендеров и отдельную страницу подключения с 3D. Pages публикует все три. Сохранённая нулевая DRC не означает измеренную геометрию модулей: допущения перечислены в module-profiles.json и docs/shield.md.

### Headless Linux rebuild

KiCad 10.0.7 supplies system pcbnew/wx. Create an environment with access to those system modules, then regenerate without DISPLAY:

```sh
python3 -m venv --system-site-packages .venv
.venv/bin/python -m pip install sexpdata==1.0.2 CairoSVG==2.9.1
env -u DISPLAY .venv/bin/python tools/rebuild_shield.py --kicad-python /usr/bin/python3 --kicad-cli /usr/bin/kicad-cli
```

`kicad_runtime.py` imports wx but does not create wx.App on Linux without DISPLAY: wxGTK may abort before a Python exception can be caught. Graphical macOS initialization is preserved. The rebuild checks pad-1 shape, silk outlines/labels, nominal module/plug/cable/M3 envelopes, ERC/DRC/parity, CAM outputs and both pages. Real parts, external power-module placement, retention and machine fit remain unverified.

### Ревизия и воспроизводимость shield

Номер ревизии и дата проекта shield задаются только в [hardware/shield/revision.json](../hardware/shield/revision.json). Скрипты берут их для штампа PCB и схемы, надписи на плате, имени архива, manifest и страниц. `check_shield.py` падает, если в README, docs или `hardware/shield/manufacturing/*.md` упоминается другая версия shield или рядом лежит архив прежней ревизии. Повышение ревизии: правка revision.json, полная пересборка, затем исправление текстов, на которые укажет проверка.

Пересборка из неизменённых исходников на той же сборке KiCad даёт побайтно те же файлы:
- UUID новых объектов KiCad задаются от имени скрипта через `KIID.SeedGenerator`, в схеме — от позиционного обозначения и контакта;
- метки времени в Gerber, Excellon, отчётах ERC/DRC, netlist и SVG приводятся к дате из revision.json;
- ZIP собирается с фиксированными датами записей;
- 3D-рендеры перерисовываются только при изменении PCB (`previews/renders.json`), так как трассировщик лучей не повторяем.

Поэтому дифф ревизии показывает только реальные изменения.

Проверки:
- `tools/verify_cam.py` (нужен только kicad-cli): свежие ERC/DRC сохранённых carrier и shield без нарушений, Gerber/Excellon, выгруженные сейчас из сохранённых PCB, совпадают с закоммиченными, архив и manifest shield согласованы.
- `tools/compare_shield_rebuild.py` после `rebuild_shield.py`: рабочее дерево совпадает с HEAD с точностью до сборки KiCad и меток времени. Если отличается сам файл платы, он сравнивается через pcbnew: дорожки, переходы, площадки и тексты точно, площадь заливок до 0,01 мм².

CI-задача «KiCad 10 reproduction» в контейнере `kicad/kicad:10.0.7` выполняет обе проверки, пересобирая shield с `--no-previews`.

`silk_clearance.py` enumerates every visible front/back silk text and footprint field, requiring its native bounding box to clear every via by 0.15 mm. `check_shield.py` independently compares the report inventory with PCB text objects, so adding a label requires no whitelist update. Track clearance remains mandatory for DC+, MAX31855 and ROBOTDYN CABLE only; other track overlap counts are informational. This cosmetic check supplements the unchanged electrical DRC.

Run `python tools/test_silk_clearance.py` in a Python environment with KiCad's `pcbnew` and `sexpdata`. The four regressions restore the old J2/CH1 positions, add an unlisted back-side label over a via and remove a report entry. All must be rejected; the working PCB is never saved or modified by these tests.

## Compact

В официальной сборке `controller` Compact использует профиль Pro PCB Rev 1.1 (ID=4) и линии Alba GPIO43/44. Carrier и Shield используют профиль Pro LEGO (ID=3). Аппаратная сборка и воспроизведение описаны в [Compact Shield](compact-shield.md).

### Профиль Gemilai 3007Z и диагностика

- Профиль `web/src/data/machineProfiles/gemilai-3007z-compact.json` требует плату `GaggiMate Pro Rev 1.1`, датчик давления и один бойлер. Он задаёт только `altRelayFunction: 0` и `steamPumpPercentage: 0`: пар остаётся под штатным управлением Gemilai. На Pro LEGO и Max применение блокируют мастер и прошивка дисплея. `POST /api/settings` проверяет и ссылку `{"id","hash"}` (в том числе из импорта `settings.json`): профиль ищется во встроенном и импортированном каталоге, затем проверяются его требования. WebUI выполняет ту же проверку до отправки и называет причину отказа. Неизменённая сохранённая ссылка не перепроверяется, чтобы остальные настройки можно было сохранить.
- Профиль блокирует в WebUI только заданные им поля. Номинал и смещение давления, смещение температуры, коэффициенты помпы и режим кнопок остаются сохранёнными и редактируемыми; мастер и вкладка «Кофеварка» об этом сообщают.
- «Настройки → Диагностика» читает `evt:status`, новое событие `evt:button` (сырые нажатия BREW, STEAM и третьего входа) и запрос `req:diagnostics` (версии, протоколы, имя платы). Числовой ID контроллер не передаёт, он есть только в USB-логе. Линия уровня воды в паровом контуре приходит отдельно, как `hsl`/`sbl` в `evt:status`. Запись хранится в браузере и экспортируется в JSON без настроек и сетевых данных. Запись останавливается по таймеру через 10 минут или на 2000 событиях, даже если события перестали приходить. Логика записи покрыта `web/test/diagnostics.test.js`.
- В симуляторе `GAGGIMATE_SIM_BOARD` подменяет имя платы, клавиша `b` обрывает и восстанавливает связь с контроллером, `--diag-demo` повторяет нажатия кнопок и обрыв связи. Результаты и план стенда — в [плане испытаний](bench.md).
