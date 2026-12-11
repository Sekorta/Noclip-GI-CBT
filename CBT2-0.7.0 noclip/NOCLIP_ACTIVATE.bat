@echo off
rem ============================================================
rem  Genshin Impact CBT2-0.7.1 - client-side noclip / free-fly
rem  Inject the mod DLL into the running Genshin.exe.
rem  Run this AFTER the game is fully loaded and your avatar is
rem  standing in the world.
rem
rem    F7  no map-boundary return: remember the point you stand on
rem        and stop reporting movement away from it
rem    F8  noclip / free-fly
rem    F6  no Paimon / limit-region return (turn ON before flying
rem        out of the world / below the terrain)
rem
rem  Fly back near the F7 anchor before turning F8 and F7 off.
rem ============================================================
cd /d "%~dp0"
echo Injecting noclip_mod.dll ...
python inject.py mod\noclip_mod.dll
echo.
echo Done.  In game:
echo   F7 = map-boundary protection (server never sees the far position)
echo   F8 = toggle noclip / free-fly
echo   F6 = Paimon / limit-region return protection (no teleport back)
echo   move = WASD, up = Space, down = Left Ctrl, boost = Shift
echo.
pause
