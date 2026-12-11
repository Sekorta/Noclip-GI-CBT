# Noclip для Genshin Impact CBT2-0.7.0

DLL внедряется в процесс клиента `Genshin.exe` и через IL2CPP-хук
главного потока отключает у персонажа физику, после чего двигает его вручную.

## Управление

| Клавиша | Действие |
|---|---|
| **F8** | включить / выключить noclip (свободный полёт) |
| **F7** | защита от возврата у границы карты |
| **F6** | защита от возврата Паймон |
| **W A S D** | горизонтальное перемещение |
| **Space** | вверх |
| **Left Ctrl** | вниз |
| **Shift** | ускорение (x4) |

Состояние F6/F7/F8 показывается плашкой поверх игры 3 секунды с нажатия.

## Как запустить

1. Загрузиться в мир.
2. В этой папке запустить **`NOCLIP_ACTIVATE.bat`**
   (или вручную: `python inject.py mod\noclip_mod.dll`).
3. Мод готов к работе.

## Порядок использования

**Полёт за границу карты:**

1. Встать в безопасном месте внутри карты.
2. Включить **F7** (ставит точку-якорь для полета за границы карты).
3. Включить **F6**, чтобы Паймон не мешала своим возвратом.
4. Включить **F8** для полёта.

Сервер при этом остаётся на якоре и не проверяет дальние точки, поэтому
возврата и перезагрузки сцены нет.

**Возврат:**

1. Прилететь обратно к точке, где включали F7 (достаточно оказаться в
   нескольких метрах от неё).
2. Подождать около 4 секунд: мод в это время ещё глотает движение, чтобы
   клиент успел синхронизировать позицию.
3. Выключить **F8**, затем **F7**.

**Если сервер всё-таки вернул персонажа** (телепорт, смена сцены, смерть):
мод сам выключает noclip, возвращает физику и даёт клиенту закончить переход.

## Структура папки

| Путь | Что это |
|---|---|
| `NOCLIP_ACTIVATE.bat` | внедрить мод в уже запущенную игру (главный файл запуска) |
| `inject.py` | инжектор DLL: `OpenProcess` + `CreateRemoteThread` + `LoadLibraryW` |
| `mod\noclip_mod.cpp` | исходник мода |
| `mod\noclip_mod.dll` | собранный мод — именно его внедряет `.bat` |
| `mod\build.bat` | сборка: `build.bat noclip_mod.cpp noclip_mod.dll` (MSVC 2022 BuildTools) |
| `mod\old\` | старые сборки DLL и исходники прошлых версий |
| `mod\research\` | разовые пробы и реверс-инструменты. Для игры не нужны, оставлены как история поиска адресов |
| `noclip.py` | исследовательский инструмент: `probe` / `watch` / `dump` / `fly`, чтение памяти и позиции |
| `rescue.py` | аварийный телепорт через GM-консоль: `pos`, `save`, `back`, `tp X Y Z`, `up N`, `wudi`, `cmd` |
| `tel.py` | одиночный безопасный телепорт с ожиданием загрузки сцены |
| `fastgm.py` | быстрая отправка команд в GM-консоль (используется `rescue.py`/`tel.py`) |
| `meminfo.py`, `scanpos.py`, `scanxf.py` | поиск структур позиции/трансформа в памяти клиента |
| `state.json` | кэш адресов для `noclip.py`, привязан к PID (создаётся при запуске) |
| `rescue.json` | сохранённая «безопасная точка» для `rescue.py back` (создаётся при сохранении) |

## Логи

`mod\noclip.log` — рядом с `noclip_mod.dll`.

## Нюансы

- Пока F8 включён, атака, планер и скиллы не срабатывают: ввод перехватывается.
- Сервер видит персонажа на якоре: не включайте F7 посреди боя или события, где важна синхронизация позиции.
- При перезапуске клиента заново запустите `NOCLIP_ACTIVATE.bat`.

## Описание работы от нейронки

[HOW_IT_WORK.md](HOW_IT_WORK.md)

---

# English — Noclip for Genshin Impact CBT2-0.7.0

The DLL is injected into the game client process `Genshin.exe` and, through an
IL2CPP hook on the main thread, disables the avatar's physics and then moves it
manually. 

## Controls

| Key | Action |
|---|---|
| **F8** | enable / disable noclip (free flight) |
| **F7** | protection against being returned at the map borders |
| **F6** | protection against Paimon returning you |
| **W A S D** | horizontal movement |
| **Space** | up |
| **Left Ctrl** | down |
| **Shift** | speed boost (x4) |

The F6/F7/F8 state is shown by a small overlay on top of the game for 3 seconds
after the key press.

## How to run

1. Log into the world.
2. In this folder run **`NOCLIP_ACTIVATE.bat`**
   (or manually: `python inject.py mod\noclip_mod.dll`).
3. The mod is ready to use. After restarting the client, inject it again.

## Usage

**Flying beyond the map boundary:**

1. Stand in a safe place inside the map — this point becomes the anchor.
2. Turn on **F7** (the anchor is captured at that moment).
3. If needed, turn on **F6** so the client does not show the black screen and
   does not push the character back at the limit-region border.
4. Turn on **F8** and fly.

The server stays at the anchor and never checks the far points, so there is no
return and no scene reload. Other players see the character at the anchor.

**Coming back:**

1. Fly back to the point where F7 was enabled (a few metres away is enough).
2. Wait about 4 seconds: the mod still swallows movement so the client can sync
   its position.
3. Turn off **F8**, then **F7**.

**If the server returned the character anyway** (teleport, scene change, death):
the mod turns noclip off, restores physics and lets the client finish the
transfer.

## Folder layout

| Path | Description |
|---|---|
| `NOCLIP_ACTIVATE.bat` | injects the mod into the already running game (main launcher) |
| `inject.py` | DLL injector: `OpenProcess` + `CreateRemoteThread` + `LoadLibraryW` |
| `mod\noclip_mod.cpp` | mod source code |
| `mod\noclip_mod.dll` | the compiled mod — this is what the `.bat` injects |
| `mod\build.bat` | build: `build.bat noclip_mod.cpp noclip_mod.dll` (MSVC 2022 BuildTools) |
| `mod\old\` | old DLL builds and sources of previous versions |
| `mod\research\` | one-off probes and reverse-engineering tools. Not needed to play, kept as a history of the address hunt |
| `noclip.py` | research tool: `probe` / `watch` / `dump` / `fly`, reads memory and position |
| `rescue.py` | emergency teleport through the GM console: `pos`, `save`, `back`, `tp X Y Z`, `up N`, `wudi`, `cmd` |
| `tel.py` | single safe teleport that waits for the scene to load |
| `fastgm.py` | fast GM console command sender (used by `rescue.py`/`tel.py`) |
| `meminfo.py`, `scanpos.py`, `scanxf.py` | locate position/transform structures in client memory |
| `state.json` | address cache for `noclip.py`, bound to the PID (created on the first run) |
| `rescue.json` | saved "safe point" for `rescue.py back` (created when saving) |

## Logs

`mod\noclip.log` — next to `noclip_mod.dll`. 

## Notes

- While F8 is on, attacks, the glider and skills do not trigger: the input is
  intercepted.
- The server sees the character at the anchor: do not enable F7 in the middle of combat or an event where position sync matters.
- After restarting the client, run `NOCLIP_ACTIVATE.bat` again.

## A job description from the AI

[HOW_IT_WORK.md](HOW_IT_WORK.md)
