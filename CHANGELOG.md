# Changelog

## [1.0.0]

First release.

**Windows app**
- Copies new camera photos and videos from an Android phone over USB (MTP) into a photo
  archive, one dated folder per sync, named after the newest new file by default.
- Skips files already in the archive and, by default, files older than the newest archived
  one, so photos you deleted from the archive do not come back.
- Receives photos over Wi-Fi from the companion app, also through a VPN into the home
  network. Paired phones can be disconnected without unpairing.
- Graphical interface and a command line (`PhoneSync --help`).
- Stays in the tray while it runs so phones can sync; nothing starts with Windows.

**Android companion app**
- Finds the PC on the network, pairs with a six-digit code, and sends only the files the PC
  does not have yet, with GPS data kept.
- "Sync now" on demand; automatic background sync every 15 minutes on Wi-Fi is optional
  and off by default.

Both apps are available in English, German, Spanish, French, Italian, Japanese, Korean,
Portuguese, Ukrainian and Chinese (Simplified).
