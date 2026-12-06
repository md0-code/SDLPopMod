# Changelog

## 0.3.1 (2026-12-06)

- Level sets download only when chosen: the catalog no longer downloads every missing set in the background.
- Level sets whose archive nests a folder of the same name (such as Journey In Mystery) install correctly.

## 0.3.0 (2026-12-06)

- Generate and replay single levels in four difficulties and twelve-level campaigns.
- Custom Levels shows the active set and provides scrollable catalog details with tags, rating and changed-level counts.
- Nested level sets can store quicksaves and regular saves in their own folders.

## 0.2.1 (2026-11-27)

- Download opens the selected ZIP in the default browser automatically when PoPOT sends its browser check. Completed files install from Downloads.
- On Windows, SDL sets display scaling before it creates the game window.

## 0.2.0 (2026-11-27)

- Search the custom-level catalog by title or author, change its sort order and view screenshots.
- Open the official ZIP or an empty catalog in the desktop browser. Finished downloads install while the game is running, including while automatic requests are paused.
- Gamepad vibration follows the controller used to play.

## 0.1.2 (2026-11-27)

- Windows portable folders can contain characters outside the system code page.
- Building with the skip-patch option preserves the supplied game source tree.
- Settings files load without a false end-of-file error.
- Closing the game cancels the background downloader and waits for it to finish.
- Failed catalog writes preserve the last saved catalog and do not mark failed downloads as installed.

## 0.1.1 (2026-11-27)

- Custom level downloads recover invalid cached archives and retry when popot.org returns a verification page.
- Windows can extract level sets when launched from PowerShell 7.
