# PS5Launcher

A PS5-style home screen for jailbroken PS4 consoles (GoldHEN or nexHEN).

**Download (always the newest version):**
https://github.com/r1tec-store/PS5Launcher-PS4/releases/latest/download/PS5Launcher.pkg

**VirusTotal scan of v1.04** (0/58, clean): https://www.virustotal.com/gui/file/9c8cc475ed6260638630ae369396bf71c76ee12240625e32b830a21d4b3016d0  
SHA-256: `9c8cc475ed6260638630ae369396bf71c76ee12240625e32b830a21d4b3016d0`

All versions and their notes: https://github.com/r1tec-store/PS5Launcher-PS4/releases

## Install

1. Enable GoldHEN (or nexHEN).
2. Install `PS5Launcher.pkg` (title ID `PSLR00001`) with the PS4's Package Installer or any PKG installer.
3. Open PS5Launcher once. It sets up everything else by itself:
   - **Autostart:** it opens by itself every time the HEN loads (`/data/payloads/ps5launcher.bin` in GoldHEN's AutoRun list, `ps5launcher.elf` for nexHEN).
   - **PS button:** a small helper (`PSLR00002`) brings PS5Launcher back whenever you press PS, also from inside a game. The game is suspended without the PS4 asking first.

## Features

**Home screen**
- Games and Media rows, switched with **L1 / R1**.
- PS5-style wallpapers: each game's picture fades in and drifts slowly.
- Order: Recent (newly installed or opened first), A-Z, or your own (Options > Reorder).
- Folders: create, rename and fill them, or import the PS4's own folders (Settings > Import PS4 folders).
- Favourites, renaming, moving a title to the other row (Options > Move to Media / Move to Games).
- Optional limit of 12 tiles on the home row; everything else stays in the Library.
- Starting another game closes the open one by itself.

**Library**
- A tile at the end of the row: every installed title in a grid.
- Sections All, Games and Apps; sort by Recent, Name A-Z, Name Z-A or Size (Square), remembered per section.

**Information and trophies**
- Title ID, version, size, saved data and last save date for each title.
- Trophy totals from the PS4's own summary.

**Notifications**
- The PS4's notifications (trophies, downloads, installs) in a list behind the bell button, with an unread count.
- A banner when a new one arrives; delete one, the selected ones or all (only from PS5Launcher's list).

**Control Center** (touchpad)
- Resume or close the open game, notifications, sounds, system settings, rest mode, restart, turn off.

**Languages**
- English, Arabic, French, Spanish, Portuguese, Polish and Russian: the console's language, or one chosen in Settings > Language.
- Texts are in `tools/translations.py` (run it to write `ps4/translations.h`).

**Top bar**
- HEN button: opens the GoldHEN or nexHEN settings page directly.
- Settings, notifications and power buttons, and the clock.

## Files on the console

Everything PS5Launcher keeps is in `/user/data/ps5launcher/` (settings, folders, play times, icon cache, logs).
Pictures for the theme gallery can go in `/data/ps5launcher/themes`.

## Building

GitHub Actions builds the PKG on every push and attaches it to each published release.
Locally: `OO_PS4_TOOLCHAIN=/path/to/PS4Toolchain [APP_VERSION=1.00] bash ps4/build.sh`
(needs the [OpenOrbis PS4 toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain)).

## Thanks

PS5Launcher started as a fork of **Orbita** by [**kiabi-design**](https://github.com/kiabi-design):
[github.com/kiabi-design/Ps5-ui-](https://github.com/kiabi-design/Ps5-ui-). Thank you for the original
PS5-style home screen, its game pages, trophies, widgets, folders and PS-button pin, which all of this builds on.

Also thanks to:
- [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain), used to build the app.
- [GoldHEN](https://github.com/GoldHEN) (its logo is used on the HEN button) and nexHEN.
- [Itemzflow](https://github.com/LightningMods/Itemzflow), where `jb.prx` and the way to close apps come from.
- [stb_image](https://github.com/nothings/stb) by Sean Barrett, for loading pictures.

## License

GPL-3.0, see [LICENSE](LICENSE), the same as the original project.
