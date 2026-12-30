<div align="center">
  <img src="assets/logo.webp" alt="MAX Flatpak logo" width="128">
  <h1>MAX Flatpak (неофициальная сборка)</h1>

  [![Build Status](https://github.com/yrmuq/max-flatpak/actions/workflows/build.yml/badge.svg)](https://github.com/yrmuq/max-flatpak/actions/workflows/build.yml)
  [![Latest Release](https://img.shields.io/github/v/release/yrmuq/max-flatpak)](https://github.com/yrmuq/max-flatpak/releases/latest)
  [![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](https://www.gnu.org/licenses/gpl-3.0)
</div>

---

> [!WARNING]
> **Неофициальная сборка:** Это **неофициальный** пакет мессенджера `MAX`, не связанный с разработчиками `VK` или создателями оригинального приложения. По вопросам работы самого мессенджера обращайтесь в официальную поддержку `VK` — данный репозиторий отвечает исключительно за упаковку.
>
> **Автономная упаковка:** Официальный клиент с `download.max.ru` уже входит в пакет. Для первой установки может потребоваться загрузка `org.freedesktop.Platform` и расширений с Flathub.

---

Неофициальная самодостаточная сборка мессенджера `MAX` в формате `Flatpak` на базе среды выполнения `org.freedesktop.Platform`, обеспечивающая изолированный запуск в песочнице без модификации хост-системы.

<p align="center">
  <img src="assets/screenshot.webp" alt="screenshot" width="59%">
</p>

---

## Особенности

* **Файлы.** У пакета нет общего доступа к домашней папке. Для выбора файлов предусмотрен системный диалог.
* **Окно.** MAX использует X11. В сеансе Wayland потребуется XWayland.
* **Звонки и уведомления.** Для звонков разрешён доступ к устройствам, звуковому серверу и PipeWire. Уведомления и значок в трее зависят от рабочего окружения.
* **Обновления.** Сборка включает клиент, проверяет подпись поставщика и публикует подписанный источник Flatpak.

---

<details>
<summary><h2>Разрешения и настройки</h2></summary>

| Разрешение | Что оно даёт |
| --- | --- |
| `--device=all` | Доступ ко всем доступным устройствам, включая камеру. Это шире, чем доступ только к камере. |
| X11 и общая память | Вывод окна и взаимодействие с общим сервером дисплея. |
| Аудиосервер и PipeWire | Воспроизведение и запись звука, подключение к мультимедийным службам. |
| Secret Service и KWallet | Доступ к службе паролей для сохранения сеанса. |
| Сеть | Обмен сообщениями и звонки. |

Перед публикацией сборка проверяет появление окна на виртуальном экране X11 и воспроизведение тестового звука. Реальные звонки, камера, показ экрана, вход после перезапуска и работа в XWayland требуют отдельной проверки.

</details>

---

## Установка и использование

### Поддержка платформ и форматов

| Формат | `x86_64` | `arm64` |
| :--- | :---: | :---: |
| `Flatpak` | ✅ | ❌ |
| `AppImage` | ❌ | ❌ |

| Формат | Нативный Wayland | XWayland | Нативный X11 |
| :--- | :---: | :---: | :---: |
| `Flatpak` | ❌ | Не проверено | Проверка запуска на виртуальном экране |

Для запуска нужен работающий сервис хранения паролей в сеансе пользователя, например GNOME Keyring или KWallet с поддержкой Secret Service. Если в журнале есть `libsecret unavailable`, проверьте, что сервис запущен и хранилище разблокировано.

### Как выходят обновления

Раз в сутки GitHub Actions проверяет официальный пакет MAX. [Последний выпуск](https://github.com/yrmuq/max-flatpak/releases/latest) и [все выпуски](https://github.com/yrmuq/max-flatpak/releases) доступны на GitHub. Файлы клиента и его внутренние библиотеки остаются без изменений. Исправления обёртки могут выходить под тем же номером MAX. Версию обёртки можно определить по ссылке на исходники в описании выпуска.

Обновления инструментов сборки и дополнительных библиотек попадают в следующую сборку. Перед публикацией проверяются запуск, установка и обновление с сохранением тестовых данных. Сначала обновляется подписанный источник Flatpak, затем файлы на GitHub.

### Установка с подключением источника обновлений (`.flatpakref`)

Скачайте файл `ru.max.Unofficial.flatpakref` со страницы [релизов](https://github.com/yrmuq/max-flatpak/releases/latest) и выполните установку:

```bash
flatpak install --user ru.max.Unofficial.flatpakref
flatpak run ru.max.Unofficial
```

Для последующего обновления пакета используйте стандартную команду:

```bash
flatpak update --user ru.max.Unofficial
```

Уже установленным приложением удобно управлять в [Warehouse](https://flathub.org/apps/io.github.flattool.Warehouse): там видны разрешения, данные и обновления. Самого MAX на Flathub нет. Warehouse не ставит этот пакет, он только управляет тем, что уже установлено с нашей страницы релизов.

### Автономная установка одним файлом (`.flatpak`)

Для установки без подключения репозитория автообновлений скачайте полный бандл `MAX.flatpak` со страницы [релизов](https://github.com/yrmuq/max-flatpak/releases/latest):

```bash
flatpak install --user MAX.flatpak
flatpak run ru.max.Unofficial
```

Для обновления скачайте новый файл и выполните `flatpak install --user --bundle --reinstall MAX.flatpak`. Предварительно удалять рабочую копию не нужно. Если MAX установлен через `.flatpakref`, обновляйте его командой `flatpak update --user ru.max.Unofficial`, чтобы сохранить источник обновлений.

### Запуск с ограниченным доступом к устройствам

Полностью закройте MAX, в том числе в трее. Для одного запуска можно ограничить прямой доступ к устройствам, оставив графический ускоритель.

```bash
flatpak run --nodevice=all --device=dri ru.max.Unofficial
```

Аудиосервер и PipeWire остаются доступны. Этот способ не гарантирует блокировку микрофона и камеры. Обычный запуск возвращает исходные разрешения.

### Проверка сборки

Для проверки загруженных файлов положите оба файла релиза и `SHA256SUMS` в одну папку и выполните `sha256sum --check SHA256SUMS`.

### Удаление

```bash
flatpak uninstall --user ru.max.Unofficial
flatpak remote-delete --user max-unofficial || true
```

---

## Лицензия и атрибуция

### Лицензия репозитория

Манифесты упаковки, конфигурационные файлы и скрипты автоматизации в этом репозитории распространяются под лицензией `GPL-3.0`. Подробности приведены в файле [LICENSE](LICENSE).

### Сторонние компоненты

| Компонент | Upstream | Лицензия | Детали интеграции |
| --- | --- | --- | --- |
| `MAX` | [download.max.ru](https://download.max.ru/linux/rpm/el/9/x86_64/) | Проприетарная (`VK`) | Официальный `rpm`-пакет `x86_64`, распакованный в `/app/opt/max`. |
| `Freedesktop Platform` | [freedesktop-sdk/freedesktop-sdk](https://gitlab.com/freedesktop-sdk/freedesktop-sdk) | Различные открытые лицензии | Базовая среда выполнения `org.freedesktop.Platform`. |
| `font-util` | [xorg/font/util](https://gitlab.freedesktop.org/xorg/font/util) | [Лицензии X.Org](https://www.x.org/releases/current/doc/xorg-docs/License.html) | Инструменты сборки шрифтов. |
| `libfontenc` | [xorg/lib/libfontenc](https://gitlab.freedesktop.org/xorg/lib/libfontenc) | [COPYING](https://gitlab.freedesktop.org/xorg/lib/libfontenc/-/blob/libfontenc-1.1.10/COPYING) | Кодировки шрифтов X11. |
| `libXmu` | [xorg/lib/libxmu](https://gitlab.freedesktop.org/xorg/lib/libxmu) | [COPYING](https://gitlab.freedesktop.org/xorg/lib/libxmu/-/blob/libXmu-1.3.1/COPYING) | Вспомогательные функции X11. |
| `libXaw` | [xorg/lib/libxaw](https://gitlab.freedesktop.org/xorg/lib/libxaw) | [COPYING](https://gitlab.freedesktop.org/xorg/lib/libxaw/-/blob/libXaw-1.0.16/COPYING) | Элементы интерфейса X11. |
| `libXRes` | [xorg/lib/libxres](https://gitlab.freedesktop.org/xorg/lib/libxres) | [COPYING](https://gitlab.freedesktop.org/xorg/lib/libxres/-/blob/libXres-1.2.3/COPYING) | Доступ к сведениям о ресурсах X11. |
| `krb5` | [krb5/krb5](https://github.com/krb5/krb5) | [Условия MIT Kerberos](https://web.mit.edu/kerberos/krb5-latest/doc/mitK5license.html) | Библиотеки совместимости. Вход через Kerberos не предусмотрен. |
