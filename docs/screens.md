# Экран и веб-интерфейс

Снимки сделаны 07.12.2026 в симуляторе `display-sim` на сборке `v1.10.0-10-gad6b843d` из ветки `gemilaimate`. Экран и веб-интерфейс собраны из того же кода, что прошивка дисплея. Контроллер и бойлер в симуляторе — модель, поэтому температура, давление и расход условные. Профиль — стандартный Default.

## Экран дисплея

LilyGo T-RGB 2,1″, 480×480, русский язык.

| | | |
|:-:|:-:|:-:|
| <img src="assets/screens/display-standby.png" width="240" alt="Экран ожидания"><br>Ожидание: часы, Wi-Fi, Bluetooth | <img src="assets/screens/display-menu.png" width="240" alt="Меню режимов"><br>Меню: пролив, пар, вода, помол | <img src="assets/screens/display-brew.png" width="240" alt="Пролив перед стартом"><br>Пролив: профиль, температура, давление |
| <img src="assets/screens/display-profiles.png" width="240" alt="Выбор профиля"><br>Выбор профиля | <img src="assets/screens/display-brew-running.png" width="240" alt="Идёт пролив"><br>Идёт пролив: фаза, время, прогресс | <img src="assets/screens/display-brew-done.png" width="240" alt="Пролив завершён"><br>Пролив завершён |
| <img src="assets/screens/display-steam.png" width="240" alt="Пар"><br>Пар: заданная температура | <img src="assets/screens/display-water.png" width="240" alt="Горячая вода"><br>Горячая вода | <img src="assets/screens/display-grind.png" width="240" alt="Помол"><br>Помол по времени |

## Круглый экран GUITION JC3636W518C

1,8″, 360×360, тот же интерфейс в масштабе 3:4. Сняты 20.12.2026 в симуляторе с `GM_SIM_PANEL=360`. Подробнее об экране и прошивке — [GUITION JC3636W518C](displays/guition-jc3636w518c.md).

| | | |
|:-:|:-:|:-:|
| <img src="assets/screens/guition-standby.png" width="200" alt="Экран ожидания GUITION"><br>Ожидание и кнопка «180» | <img src="assets/screens/guition-brew-running.png" width="200" alt="Идёт пролив на GUITION"><br>Идёт пролив | <img src="assets/screens/guition-welcome.png" width="200" alt="Экран приветствия GUITION"><br>Первый запуск |

## Веб-интерфейс

Открывается по адресу дисплея в локальной сети. Снимки сделаны в окне 1280×860 и на телефоне 390×844.

**Панель управления во время пролива** — режимы, фаза и время, давление, температура, расход, уровень бака, график в реальном времени.

![Панель управления во время пролива](assets/screens/web-dashboard.png)

<img src="assets/screens/web-dashboard-mobile.png" width="300" alt="Панель управления на телефоне">

**Профили** — список профилей с фазами и условиями остановки.

![Профили](assets/screens/web-profiles.png)

**История проливов** — график пролива: температура, давление, расход; с весами — массовый расход в г/с.

![История проливов](assets/screens/web-history.png)

**Анализатор проливов** — график пролива по фазам, показатели и заметки, сравнение нескольких проливов.

![Анализатор проливов](assets/screens/web-analyzer.png)

**Статистика** — средние показатели, тенденции и графики по выбранным проливам.

![Статистика](assets/screens/web-statistics.png)

**Система и обновления** — канал Stable/Nightly, версии дисплея и контроллера, кнопки обновления. Если новый контроллер GaggiMate не подходит дисплею, причина показана под версией контроллера. На устройстве здесь же есть откат на официальный GaggiMate; в симуляторе OTA отключено.

![Система и обновления](assets/screens/web-settings-system.png)

## Как обновить снимки

- Экран: `./.pio/build/display-sim/program --docs-screens <каталог> ru`, затем перевести BMP в PNG с круглой маской. Режим описан в [README симулятора](../sim/README.md). Для GUITION то же с `GM_SIM_PANEL=360`; запускать из пустого каталога, чтобы `sim_data/` от прошлых прогонов не подменил профили. Экран приветствия и перевёрнутый экран ожидания снимает `--qa-screens`.
- Веб-интерфейс: запустить симулятор без аргументов, открыть <http://localhost:8080/> и снять страницы с масштабом 2.
