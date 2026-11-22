# AetherDE — Гибридная графическая оболочка для Pillarix OS

Модульная графическая оболочка, объединяющая **KDE Plasma** (Control Center, тема Breeze, System Monitor), **Hyprland** (Master-Stack авто-тайлинг, 4 воркспейса, настраиваемые gaps, светящиеся активные рамки) и **macOS** (полупрозрачная верхняя панель меню, светофор управления окнами, стеклянный Dock и Spotlight-лаунчер).

## Архитектура модулей
- `de_types.h` — базовые типы, геометрия и freestanding-строки без зависимости от libc.
- `de_theme.h` — палитры (`Hypr Aurora`, `KDE Breeze`, `Red Eclipse`), радиусы и отступы.
- `de_gfx.h / de_gfx.c` — пререндер градиентных обоев, клиппинг, тени, альфа-блендинг, векторные иконки и курсор.
- `de_wm.h / de_wm.c` — гибридный оконный менеджер (Тайлинг + Floating, 4 воркспейса, snap-зоны у краёв экрана, resize).
- `de_panel.h / de_panel.c` — верхняя панель меню macOS, пилюли воркспейсов Hyprland и всплывающий KDE Control Center.
- `de_dock.h / de_dock.c` — нижний стеклянный Dock с тултипами и индикаторами запущенных приложений.
- `de_launcher.h / de_launcher.c` — Spotlight/KRunner-лаунчер, сканирующий `.plx` бинарники на диске через `fs_list`.
- `de_apps.h / de_apps.c` — встроенные приложения: **Files**, **System Monitor**, **Terminal**, **Desktop Settings**, **About**.
- `main.c` — главный цикл композитора/оболочки.

## Сборка
1. Скопируйте папку `user/de/` в `user/de/` вашего проекта.
2. Добавьте содержимое `Makefile.inc` в корневой `Makefile` (или подключите через `include user/de/Makefile.inc`).
3. Соберите и запишите на образ диска:
   ```bash
   make de
   ```

## Горячие клавиши
- `1`–`4` — переключение воркспейсов Hyprland
- `Space` — открыть/закрыть Spotlight/KRunner лаунчер
- `T` — переключить режим `TILE` / `FLOAT` на текущем воркспейсе
- `Q` — закрыть активное окно
