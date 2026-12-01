# AutoLaunch

Automatic start for the Wii U. AutoLaunch is an Aroma plugin that starts a game or a homebrew app when the console boots.
It can also skip the Wii U Menu, so the menu is never loaded on the first boot.

> **Status:** Work in progress. AutoLaunch has been tested on a single console with a small number of games and apps. Use at your own Risk. This is a Vibecoded project: I organized, planned and tested it myself on my own hardware. If you don't like that, don't use it!

## Features
- Autostart of any installed game or app, including installed forwarder channels
- Autostart of any `.wuhb` or `.rpx` file below `sd:/wiiu/apps`
- Optional: skip the Wii U Menu; the target starts about a second earlier and the menu does not load on the first boot
- Optional delay of 0 to 60 seconds when the Wii U Menu is not skipped
- Cancel buttons: hold them while booting to get the normal Wii U Menu. Set them by pressing them in the menu (default: Y)
- Safety net: if the target does not start after the menu was skipped, the Wii U Menu is started after 30 seconds
- Menu in English and German; follows the system language by default
- Game names are cached, so the menu opens quickly

## Requirements
- Wii U with [Aroma](https://wiiu.hacks.guide/)

## Installation
1. Download the latest `AutoLaunch_vX.Y.Z.zip` from the releases page.
2. Extract the `wiiu` folder to the root of the SD card. The archive contains:

   | File | Purpose |
   |---|---|
   | `wiiu/environments/aroma/plugins/AutoLaunch.wps` | Plugin |

3. Restart the console.

To remove the plugin, delete or rename `AutoLaunch.wps`.

## Usage
Open the Aroma plugin menu (L + D-Pad Down + Minus on the GamePad) and select **AutoLaunch**.

1. Select the game or app under **Game / app**.
2. Switch **Autostart** on.
3. Optional: switch **Skip Wii U Menu** on.
4. Restart the console.

To cancel the autostart for one boot, hold the cancel buttons from the moment you power on the console until the screen changes.

### Settings
| Setting | Description |
|---|---|
| Autostart | Switches the autostart on or off |
| Skip Wii U Menu (experimental) | Starts the target before the Wii U Menu loads |
| Game / app | Installed games and apps, and `.wuhb` or `.rpx` files below `sd:/wiiu/apps` |
| Delay (seconds) | Waits before starting; only used when the Wii U Menu is not skipped |
| Cancel buttons | Buttons to hold while booting; press them in the menu to set them |
| Settings > Language | Automatic (system), Deutsch or English |
| Settings > Log file | Writes diagnostic output to `sd:/wiiu/AutoLaunch.log`; disabled by default |
| Settings > Clear name cache | Deletes `sd:/wiiu/AutoLaunch.cache`, see below |

The name cache stores the names of installed games so that the menu does not read them from the system every time it opens.
Clear it if a name is outdated; it is rebuilt the next time the menu opens.

## Known limitations
- The Wii U Menu is skipped only for the first start after booting. Returning to the Wii U Menu from the app works normally.
- With **Skip Wii U Menu** switched on, the delay setting is not used.
- Only games and apps are listed; vWii titles are not.
- Skipping the Wii U Menu replaces the call that starts the menu. This has been tested with a single homebrew app and a single game.

## Contributing
Contributions are welcome. For bug reports, please open an issue and include a log: enable **Settings > Log file**,
reproduce the problem and attach `wiiu/AutoLaunch.log` from the SD card. For larger changes, please open an issue first.

## Building
Requires devkitPPC, [wut](https://github.com/devkitPro/wut), [WiiUPluginSystem](https://github.com/wiiu-env/WiiUPluginSystem)
and [librpxloader](https://github.com/wiiu-env/librpxloader).
```
export DEVKITPRO=/opt/devkitpro DEVKITPPC=/opt/devkitpro/devkitPPC
make
```
The plugin is written to `AutoLaunch.wps`.

## Credits
- [wiiu-env](https://github.com/wiiu-env): Aroma, WUPS (LGPL-3.0) and librpxloader (LGPL-3.0)
- [wut](https://github.com/devkitPro/wut) by devkitPro (zlib)
- [RiiBootMii](https://github.com/Sudachi-E/RiiBootMii): example for the button combo setting

## License
GNU General Public License v3 or later. See `LICENSE`.
