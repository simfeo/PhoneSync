# PhoneSync

Copies new camera photos and videos from an Android phone into a photo archive on a
Windows PC, one dated folder per sync, in the spirit of the old Windows Mobile ActiveSync.
Works over USB (MTP) or over Wi-Fi with the companion app.

```
D:\Photos\DCIMS22\2026-11-27\20261126_181502.jpg
          \--- device folder, one per phone
                   \--- date of the newest new file by default (or --today, --yesterday, --date)
```

A phone file counts as new when no file with the same name exists anywhere under the
device folder, and it is not older than the newest archived file minus one day. The
cutoff keeps photos you deleted from the archive from coming back; `--all` or the
"older files" checkbox turns it off.

Nothing runs in the background unless you ask for it: the PC app starts when you start
it, and automatic sync on the phone is off by default.

## Layout

```
windows/    Qt 6 desktop app (GUI and command line)
android/    companion app for Wi-Fi sync
external/   FancyArgumentParser (submodule)
```

## Windows app

Windows only (uses Windows Portable Devices). Qt 6, MSVC, CMake.

```
git submodule update --init
cmake -S windows -B windows/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.12.0/msvc2022_64
cmake --build windows/build
windeployqt windows/build/PhoneSync.exe
```

Without arguments the GUI opens. It watches for phones on USB, scans automatically and
shows how many files are new; press "Sync now". Closing the window keeps PhoneSync in the
tray so phones can sync over Wi-Fi; Quit exits.

```
PhoneSync --list                         list phones connected over USB
PhoneSync --dry-run                      show what would be copied
PhoneSync --device S22                   sync the matching phone
PhoneSync --device S22 --yesterday       ...into yesterday's folder
PhoneSync --date 2026-11-20 --all        explicit folder date, ignore the cutoff
PhoneSync --device Pixel --folder DCIMPixel --remember
```

Settings (archive root, phone folders, device to folder mapping, paired phones) live in
`%APPDATA%\simfeo\PhoneSync.ini`, shared by GUI and CLI. Device folders default to
`DCIM<model>` (for example `DCIMS22`).

## Wi-Fi sync

The phone starts every exchange, so it also works over a VPN into the home network.

- While PhoneSync runs, the PC listens on TCP 8765 and answers discovery broadcasts on
  UDP 8766. Allow it through Windows Firewall on private networks.
- Pairing: "Wi-Fi phones" > "Pair a new phone" on the PC shows a code; the phone finds the
  PC (or takes its address) and sends the code once.
- "Sync now" on the phone sends its camera file list; the PC picks what is new with the
  same rules as USB and the phone uploads only those files.
- Either side can disconnect without unpairing: a Connected/Disconnected toggle per phone
  on the PC, and one for the PC on the phone.
- Automatic background sync (about every 15 minutes, Wi-Fi only) is off by default.

## Android app

```
cd android
./gradlew assembleRelease
```

To sign release builds, copy `android/keystore.properties.example` to
`android/keystore.properties` (ignored by git) and fill in the keystore path, alias and
passwords. Without it the release is left unsigned.

## Languages

Both apps follow the system language: English, German, Spanish, French, Italian,
Japanese, Korean, Portuguese, Ukrainian and Chinese (Simplified). On Windows,
`PHONESYNC_LANG=de` (or any other code) shows a language without changing Windows settings.

Translations are machine-made with DeepL and corrected by hand where needed. After adding
or changing texts:

```
cmake --build windows/build --target update_translations
python tools/translate.py --key <file with the DeepL API key>
```

The script only fills in missing entries, so hand corrections are kept.

## License

PhoneSync is free for non-commercial use under the
[PolyForm Noncommercial License 1.0.0](LICENSE.md). Third-party components and their
licenses are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
