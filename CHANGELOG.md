# Changelog

## [1.0.2]

**Fixes**
- Starting the Windows app while it is already running, also in the tray, brings the running
  window to the front instead of opening a second copy.
- Restarting after a language change waits until the old copy has released its Wi-Fi ports.

## [1.0.1]

**Windows app**
- Wi-Fi phones with the app open appear in the device list, so their device folder can be
  set from the main window; the screen follows the phone that is sending.
- Folder picker for the device folder, in the main window and in Wi-Fi phones.
- Language setting in About, instead of only following Windows.
- Wi-Fi phones shows whether the phone app is open right now.
- Quits when an installer or Windows shutdown asks, so updating over a running copy works.

**Android companion app**
- Tells the PC while the app is open and when you tap Quit.

**Fixes**
- A device folder typed for a Wi-Fi phone was not saved, and syncs went to the generic folder.
- After switching phones the main window kept showing the previous phone's details.
- The PC kept showing a phone as present after its app was closed.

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
