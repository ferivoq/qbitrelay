# qBitRelay

![qBitRelay icon](assets/icon.svg)

**[M24 beta preview](docs/BETA_PREVIEW.md)** · Linux x86-64 tested locally. Windows and macOS qualification is pending.

Created in [T3 Code](https://t3.codes).

qBitRelay is a native C++/Qt fork of [qBittorrent 5.3.2](https://github.com/qbittorrent/qBittorrent/tree/release-5.3.2). The desktop starts on **Local**. Choose **Add server…** (under **Servers…** after your first connection) to enter a Web UI address and sign in. Select **Enable controls when I connect to this server** once to manage torrents on future connections. Leave it off for read-only access. Use HTTPS when possible. The [password menu](docs/DAILY_USE.md#sign-in-once) supports session memory and the system keychain on supported builds. HTTP requires explicit permission to remember a password and sends it without encryption.

On a server, use [**Filter by**](docs/BETA_PREVIEW.md#find-and-inspect-torrents) to search by name, category, tags, path, tracker host or info hash. Double-click a torrent to see its files. Right-click to copy names, hashes or server save paths. These tools work in read-only mode.

Open a `.torrent` file or a magnet link and choose **Add to** in the [destination picker](docs/DAILY_USE.md#open-a-torrent-file). Select Local or a saved server, review its settings and confirm the add. The server review keeps the folder visible beside the confirmation controls. Remote adds support categories, tags, names, content layout, download order and queue position. Local transfers continue running.

With controls enabled, [review up to 100 torrents together](docs/BATCH_ADDS.md). Choose files from the file manager, drop them on the server list or paste magnet links and hashes one per line. Open a single torrent to pick individual files and priorities. The [add dialog](docs/DESKTOP_UX.md) shows the server default folder and free space. You can remember manual folders separately for each account. Check **Start torrent** to start immediately, or leave it unchecked to add stopped. Right-click one or more torrents and open [**Transfer options**](docs/TRANSFER_OPTIONS.md) to change force start, sequential downloading or first and last piece priority.

On tested qBittorrent 5.2.4 and 5.3.2 servers, uncheck files or whole folders and set priorities before uploading. Custom selections are added stopped. Check **History** for verification and press **Start** when ready.

Right-click a remote selection to review moves, category changes, automatic management or removal. Removal keeps files by default. Deleting server files requires a separate confirmation. The menu shows your current download and upload limits, including mixed values across a selection.

[M12](docs/ORGANIZATION.md) adds a searchable folder tree in **Files** and more server details in **General**. Press **F2** in the transfer list to change a torrent's display name. In **Files**, **F2** [renames the actual file or folder on the server](docs/CONTENT_MANAGEMENT.md). Right-click a row under **Categories** or **Tags** in the sidebar to manage server labels.

For [tracker management](docs/TRACKERS_AND_LIMITS.md), select one torrent and open **Trackers → Manage trackers** to add, replace or remove a tracker. The settings gear opens [server preferences](docs/SERVER_PREFERENCES.md) for downloads, connections, speed, BitTorrent and queueing. Changes apply to the selected server.

Press **Ctrl+F** (**⌘F** on macOS) to search the remote list. **Esc** clears the search and returns to the table. **History** shows recent command results. Press **F5** to refresh a connected server. Hover over the connection status to check the server and Web API versions.

The Linux GUI executable is `qbitrelay`. The desktop uses its own default settings and data directories. Explicit profiles retain their original layout, including the M5–M24 Linux preview AppImages. Quit the old preview before opening the new one. The headless executable remains `qbittorrent-nox`.

The [AppImage upgrade guide](docs/APPIMAGE_UPDATES.md) explains how to replace an AppImageLauncher-managed preview and apply stable GitHub updates in place.

[Compare main with upstream master](https://github.com/ferivoq/qbitrelay/compare/qbittorrent:master...ferivoq:main). GitHub counts commits unique to the stable release branch alongside qBitRelay changes.

- [M24 preview, server workflows and release checks](docs/BETA_PREVIEW.md)
- [M17 file and folder renames](docs/CONTENT_MANAGEMENT.md)
- [M16 batch adds](docs/BATCH_ADDS.md)
- [M15 server preferences](docs/SERVER_PREFERENCES.md)
- [M14 desktop controls, folders and add dialog](docs/DESKTOP_UX.md)
- [M13 magnet destinations and transfer options](docs/TRANSFER_OPTIONS.md)
- [M12 folder selection, renaming, categories, tags and details](docs/ORGANIZATION.md)
- [M11 tracker management, speed limits and server queueing](docs/TRACKERS_AND_LIMITS.md)
- [M10 file selection, supported servers and verification](docs/FILE_SELECTION.md)
- [M9 sign-in, controls, torrent destinations and verification](docs/DAILY_USE.md)
- [M8 preview, support matrix, launch overrides and rollback](docs/RELEASE_QUALIFICATION.md)
- [M7 file operations, server folders, limits and verification](docs/REMOTE_MANAGEMENT.md)
- [M6 remote controls, supported servers and verification](docs/REMOTE_CONTROLS.md)
- [M5 desktop preview, setup and verification](docs/REMOTE_DESKTOP.md)
- [M4 synchronization, compatibility and scale results](docs/REMOTE_SYNC.md)
- [M3 profiles, Web API connections and tests](docs/REMOTE_CONNECTIONS.md)
- [M2 transfer list, actions and verification](docs/LOCAL_TRANSFERS.md)
- [Local regression tests and build results](docs/LOCAL_REGRESSION.md)
- [Implementation plan](docs/IMPLEMENTATION_PLAN.md)
- [Architecture proposal](docs/ARCHITECTURE.md)
- [Upstream analysis and build instructions](docs/UPSTREAM_ANALYSIS.md)
- [Remote fork review](docs/REMOTE_FORK_ANALYSIS.md)

The following README, badges, support channels and signing information belong to upstream qBittorrent. Report qBitRelay-specific issues to this project.

-----------------------------------------------------

## qBittorrent - A BitTorrent client in Qt

[![GitHub Actions CI Status](https://github.com/qbittorrent/qBittorrent/actions/workflows/ci_ubuntu.yaml/badge.svg)](https://github.com/qbittorrent/qBittorrent/actions)
[![Coverity Status](https://scan.coverity.com/projects/5494/badge.svg)](https://scan.coverity.com/projects/5494)

qBittorrent is a [BitTorrent] client programmed in C++ / Qt that uses
[libtorrent] (sometimes called libtorrent-rasterbar) by Arvid Norberg.

It aims to be a good alternative to all other BitTorrent clients
out there. qBittorrent is fast, stable and provides Unicode
support as well as many features.

The free [IP to Country Lite database] by [DB-IP] is used for resolving the countries of peers.
The database is licensed under the [Creative Commons Attribution 4.0 International License].

[BitTorrent]: https://en.wikipedia.org/wiki/BitTorrent
[Creative Commons Attribution 4.0 International License]: https://creativecommons.org/licenses/by/4.0/
[DB-IP]: https://db-ip.com/
[IP to Country Lite database]: https://db-ip.com/db/download/ip-to-country-lite
[libtorrent]: https://libtorrent.org/

### Installation

Refer to the [INSTALL] file.

[INSTALL]: INSTALL

### License

Refer to the [COPYING] file.

[COPYING]: COPYING

### PGP Public Key

Starting from v3.3.4 all source tarballs and binaries are signed. \
The key currently used is 4096R/[5B7CC9A2](https://pgp.mit.edu/pks/lookup?op=get&search=0x6E4A2D025B7CC9A2) with fingerprint `D8F3DA77AAC6741053599C136E4A2D025B7CC9A2`. \
You can also [download it](https://github.com/qbittorrent/qBittorrent/raw/master/5B7CC9A2.asc). \
**PREVIOUSLY** the following key was used to sign the v3.3.4 source tarballs and v3.3.4 Windows installer **only**: 4096R/[520EC6F6](https://pgp.mit.edu/pks/lookup?op=get&search=0xA1ACCAE4520EC6F6) with fingerprint `F4A5FD201B117B1C2AB590E2A1ACCAE4520EC6F6`.

### Misc

For more information please visit:
<https://www.qbittorrent.org>

Check out our wiki at:
<https://wiki.qbittorrent.org>

Use the forum for troubleshooting before reporting bugs:
<https://forum.qbittorrent.org>

Please report any bug (or feature request) to:
<https://bugs.qbittorrent.org>

Official IRC channel:
[#qbittorrent on irc.libera.chat](ircs://irc.libera.chat:6697/qbittorrent)

-----------------------------------------------------

sledgehammer999 \<<sledgehammer999@qbittorrent.org>\>
