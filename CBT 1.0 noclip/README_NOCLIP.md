# Noclip для Genshin Impact CBT 1.0

DLL внедряется в процесс клиента `GS.exe` и через IL2CPP-хук
главного потока отключает у персонажа физику, после чего двигает его вручную.

## Управление
| Клавиша | Действие |
|---|---|
| **F8** | включить / выключить noclip |
| **W A S D** | гоизонтальное перемещение |
| **Space** | вверх |
| **Left Ctrl** | вниз |
| **Shift** | ускорение (x4) |
| **F7** | защита от возврата у границ карты |
| **F6** | защита от возврата Паймон |

Состояние F6/F7/F8 показывается плашкой поверх игры 3 секунды с нажатия.

## Как запустить
1. Загрузиться в мир.
2. В папке соответствующей версии запустить **`NOCLIP_ACTIVATE.bat`**
   (или вручную: `python inject.py mod\noclip_mod.dll`).
3. Мод готов к работе.

## Порядок использования

**Полёт далеко за карту:**
1. Включаем **F6**, чтобы Паймон не мешала.
2. Включаем **F7** на земле в допустимой зоне - точка запоминается и передается серверу вместо реального положения.
3. Далее **F8** для полёта.
4. При возращению в допустимую зону **F7** выключить, тк телепорты не работают.

## Структура папки
| Путь | Что это |
|---|---|
| `NOCLIP_ACTIVATE.bat` | внедрить мод в уже запущенную игру (главный файл запуска) |
| `inject.py` | инжектор DLL: `OpenProcess` + `CreateRemoteThread` + `LoadLibraryW` |
| `mod\noclip_mod.cpp` | исходник мода |
| `mod\noclip_mod.dll` | собранный мод - именно его внедряет `.bat` |
| `mod\build.bat` | сборка: `build.bat noclip_mod.cpp noclip_mod.dll` (MSVC 2022 BuildTools) |
| `mod\old\` | старые сборки DLL; `mod\old\src\` - старые версии исходника |
| `mod\research\` | разовые пробы и реверс-инструменты: `probe*`, `recon_*`, `crawl*`, `dump_*`, `mt_probe*`, `symscan*`, `tether`, `guardprobe`, `kbctl`, `spoof` и их `.obj`/`.dll`. Для игры не нужны, оставлены как история поиска адресов |
| `noclip.py` | внешний исследовательский инструмент: `probe` / `watch` / `dump` / `fly`, чтение памяти и позиции |
| `rescue.py` | аварийный телепорт через GM-консоль: `pos`, `save`, `back`, `tp X Y Z`, `up N`, `wudi`, `cmd` |
| `tel.py` | одиночный безопасный телепорт с ожиданием загрузки сцены |
| `fastgm.py` | быстрая отправка команд в GM-консоль (используется `rescue.py`/`tel.py`) |
| `meminfo.py`, `scanpos.py`, `scanxf.py` | поиск структур позиции/трансформа в памяти клиента |
| `state.json` | кэш адресов для `noclip.py`, привязан к PID (старый игнорируется) |
| `rescue.json` | сохранённая «безопасная точка» для `rescue.py back` |

## Логи
`mod\noclip.log` — рядом с `noclip_mod.dll`. Если папка недоступна для записи,
мод возвращается к `%TEMP%\opencode\noclip.log`.

## Нюансы
- Кастомные спринты за границей не работают, сразу пытается тепнуть обратно.
- Если F7 выключить далеко за картой, персонажи умрут и воскреснут в ближайшей точке в допустимой зоне.
- Пока F7 включён, игровые телепорты не работают.
- При перезапуске клиента заново запустите `NOCLIP_ACTIVATE.bat`

## Отличия от сборки для CBT 1.3
- Клиент называется `GS.exe` (в CBT 1.3 — `Genshin.exe`).
- `MoleMole.BaseActor.TryTransmitPlayer` в 1.0 принимает 6 аргументов
  (в 1.3 — 8), а `RequestTransmitInternal` и `TransmitPlayerInternal`
  в 1.0 отсутствуют, поэтому патчатся только найденные методы.
- Низкоуровневые хуки клавиатуры и мыши в 1.0 приходится ставить с
  `hMod` = EXE: вариант с `hMod` = DLL падает с `ERROR_MOD_NOT_FOUND`.

## Описание работы от нейронки

[HOW_IT_WORK.md](HOW_IT_WORK.md)

---

# English — Noclip for Genshin Impact CBT 1.0

The DLL is injected into the game client process `GS.exe` and, through an
IL2CPP hook on the main thread, disables the avatar's physics and then moves it
manually.

## Controls
| Key | Action |
|---|---|
| **F8** | enable / disable noclip |
| **W A S D** | horizontal movement |
| **Space** | up |
| **Left Ctrl** | down |
| **Shift** | speed boost (x4) |
| **F7** | protection against being returned at the map borders |
| **F6** | protection against Paimon returning you |

The F6/F7/F8 state is shown by a small overlay on top of the game for 3 seconds
after the key press.

## How to run
1. Log into the world.
2. In the folder of the matching version run **`NOCLIP_ACTIVATE.bat`**
   (or manually: `python inject.py mod\noclip_mod.dll`).
3. The mod is ready to use.

## Usage

**Flying far beyond the map:**
1. Turn on **F6** so that Paimon does not interfere.
2. Turn on **F7** while standing on the ground in a valid area — the point is
   remembered and sent to the server instead of the real position.
3. Then press **F8** to fly.
4. After returning to a valid area turn **F7** off, because teleports do not
   work while it is on.

## Folder layout
| Path | Description |
|---|---|
| `NOCLIP_ACTIVATE.bat` | injects the mod into the already running game (main launcher) |
| `inject.py` | DLL injector: `OpenProcess` + `CreateRemoteThread` + `LoadLibraryW` |
| `mod\noclip_mod.cpp` | mod source code |
| `mod\noclip_mod.dll` | the compiled mod — this is what the `.bat` injects |
| `mod\build.bat` | build: `build.bat noclip_mod.cpp noclip_mod.dll` (MSVC 2022 BuildTools) |
| `mod\old\` | old DLL builds; `mod\old\src\` — old source versions |
| `mod\research\` | one-off probes and reverse-engineering tools: `probe*`, `recon_*`, `crawl*`, `dump_*`, `mt_probe*`, `symscan*`, `tether`, `guardprobe`, `kbctl`, `spoof` and their `.obj`/`.dll`. Not needed to play, kept as a history of the address hunt |
| `noclip.py` | external research tool: `probe` / `watch` / `dump` / `fly`, reads memory and position |
| `rescue.py` | emergency teleport through the GM console: `pos`, `save`, `back`, `tp X Y Z`, `up N`, `wudi`, `cmd` |
| `tel.py` | single safe teleport that waits for the scene to load |
| `fastgm.py` | fast GM console command sender (used by `rescue.py`/`tel.py`) |
| `meminfo.py`, `scanpos.py`, `scanxf.py` | locate position/transform structures in client memory |
| `state.json` | address cache for `noclip.py`, bound to the PID (a stale one is ignored) |
| `rescue.json` | saved "safe point" for `rescue.py back` |

## Logs
`mod\noclip.log` — next to `noclip_mod.dll`. If that folder is not writable the
mod falls back to `%TEMP%\opencode\noclip.log`.

## Notes
- Custom sprints abroad don’t work — it immediately tries to teleport back.
- If F7 is turned off far beyond the map, the characters will die and respawn
  at the nearest point in a valid area.
- While F7 is on, in-game teleports do not work.
- After restarting the client, run `NOCLIP_ACTIVATE.bat` again.

## Differences from the CBT 1.3 build
- The client is `GS.exe` (CBT 1.3 uses `Genshin.exe`).
- `MoleMole.BaseActor.TryTransmitPlayer` takes 6 arguments in 1.0 (8 in 1.3),
  and `RequestTransmitInternal` / `TransmitPlayerInternal` do not exist in
  1.0, so only the methods that are found are patched.
- Low-level keyboard and mouse hooks have to be installed with `hMod` = the
  EXE in 1.0: the `hMod` = DLL variant fails with `ERROR_MOD_NOT_FOUND`.

## A job description from the AI

[HOW_IT_WORK.md](HOW_IT_WORK.md)