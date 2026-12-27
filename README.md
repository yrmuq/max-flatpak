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

* **Строгая изоляция файловой системы:** Доступ ко всей домашней папке закрыт. Выбранные файлы доступны через `XDG Desktop Portal`. Для звонков оставлен доступ к устройствам (`--device=all`), включая камеру и микрофон. Клиенту также доступны X11 и аудиосервер.
* **Графический стек и мультимедиа:** Отрисовка окна выполняется через `X11` (или `XWayland` в сессиях `Wayland`, так как в официальном `rpm`-пакете отсутствует нативный плагин `Wayland`). Аудио- и видеозвонки работают через `PipeWire`, с поддержкой системных уведомлений и иконки в трее.
* **Автоматизированные обновления (`CI/CD`):** `GitHub Actions` ежедневно по расписанию проверяет подпись метаданных MAX, версию и контрольную сумму RPM, автоматически собирает `MAX.flatpak`, подписывает репозиторий обновлений и публикует актуальный `ru.max.Unofficial.flatpakref` в разделе релизов.
* **Внутренняя структура:** Приложение размещается в `/app/opt/max` и запускается через обёртку `/app/bin/run_max.sh` поверх `/app/opt/max/bin/max` с идентификатором `ru.max.Unofficial`.

---

## Установка и использование

### Поддержка платформ и форматов

| Формат | `x86_64` | `arm64` |
| :--- | :---: | :---: |
| `Flatpak` | ✅ | ❌ |

| Формат | Нативный Wayland | XWayland | Нативный X11 |
| :--- | :---: | :---: | :---: |
| `Flatpak` | ❌ | ✅ | Не проверено |

Для запуска нужен работающий сервис хранения паролей в сеансе пользователя, например GNOME Keyring или KWallet с поддержкой Secret Service. Если в журнале есть `libsecret unavailable`, проверьте, что сервис запущен и хранилище разблокировано.

### Как выходят обновления

Раз в сутки сборка проверяет официальный пакет MAX. Файлы клиента и его внутренние библиотеки остаются без изменений. Исправления обёртки могут выходить под тем же номером MAX. Версию обёртки можно определить по ссылке на исходники в описании [выпуска](https://github.com/yrmuq/max-flatpak/releases).

Обновления инструментов сборки и дополнительных библиотек попадают в следующую сборку. Перед публикацией проверяются запуск, установка и обновление с сохранением тестовых данных. Сначала обновляется подписанный источник Flatpak, затем файлы на GitHub.

### Установка с автообновлением (`.flatpakref`)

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

Полностью закройте MAX, в том числе в трее. Если камера не нужна, для одного запуска можно оставить из устройств только графический ускоритель.

```bash
flatpak run --nodevice=all --device=dri ru.max.Unofficial
```

Доступ к микрофону через аудиосервер при этом сохраняется. Обычный запуск возвращает исходные разрешения.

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
