@echo off
rem ============================================================
rem  Genshin CBT 1.1 - client-side noclip / free-fly
rem  Inject the mod DLL into the running YuanShen.exe.
rem  Run this AFTER the game is fully loaded and your avatar is
rem  standing in the world.
rem
rem    F7  no map-boundary return  (turn ON before flying far)
rem    F8  noclip / free-fly
rem    F6  no Paimon / abyss return (turn ON before falling
rem        out of the world / below the terrain)
rem ============================================================
cd /d "%~dp0"
echo Injecting noclip_mod.dll ...
python inject.py mod\noclip_mod.dll
echo.
echo Done.  In game:
echo   F7 = map-boundary return protection (server never sees the far position)
echo   F8 = toggle noclip / free-fly
echo   F6 = Paimon / abyss return protection (no teleport back)
echo   move = WASD, up = Space, down = Left Ctrl, boost = Shift
echo.
pause
