# Remote-mode fork review

**Recommendation — start from upstream 5.3.2 and implement the desktop boundary independently.** The fork demonstrates how much of the Qt UI can be reused. Its replacement of the process-wide session is the main reason to avoid adopting its branch. Fixing that decision would touch almost every layer of the remote implementation.

This is a source review of [parkerlreed/qBittorrent-webui, master at a1d7699](https://github.com/parkerlreed/qBittorrent-webui/tree/a1d769990616b515787c42b9ccd34fd7bfe47282), dated 2026-03-27. The [feature summary](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/README.md) describes intent. The findings below follow the code. I did not compile or exercise the fork. The [baseline build and server observations](UPSTREAM_ANALYSIS.md) concern stock qBittorrent.

## What changed

The two histories share [960c252](https://github.com/qbittorrent/qBittorrent/commit/960c2528d8391d688ab56e605693eb13dffdcf07) from 2026-03-22. Relative to that commit, the fork adds six commits, changing 40 files with 6,589 insertions and 174 deletions. The 5.3.2 side has 392 unique commits. Twenty paths changed on both sides. No fork changes land in `test/` or CI.

Reproduce in a full qBittorrent clone using public HTTPS. The last command simulates a merge without changing the branch, index or working tree.

```sh
git fetch --no-tags https://github.com/parkerlreed/qBittorrent-webui.git master
fork=a1d769990616b515787c42b9ccd34fd7bfe47282
stable=63f379494f2a95a49a977b235e5f48f06e883877
base=$(git merge-base "$stable" "$fork")
git rev-list --left-right --count "$stable...$fork"
git diff --stat "$base" "$fork"
git merge-tree --write-tree --name-only "$stable" "$fork"
```

Git 2.53.0 reported conflicts in `README.md`, `src/base/bittorrent/{peerinfo.cpp,sessionimpl.h,torrentcontenthandler.h}` and `src/gui/{CMakeLists.txt,optionsdialog.cpp}`. Even a clean text merge would leave incompatible overrides. Compare [the old Session contract](https://github.com/qbittorrent/qBittorrent/blob/960c2528d8391d688ab56e605693eb13dffdcf07/src/base/bittorrent/session.h) with [5.3.2](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/base/bittorrent/session.h). Individual share limit getters became grouped `ShareLimits` values, backup settings changed, and `addTorrentFailed` changed its reason type. Each change affects an alternative implementation of the entire interface.

## Coverage in the code

| Area | Useful work | Limits and consequences |
| --- | --- | --- |
| Connection | [Native dialog](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/gui/remoteconnectdialog.cpp#L48-L85), Qt Network and context-bound future continuations. | A temporary client logs in, passes credentials to the application, then the new session logs in again. No saved profile registry, secret-store integration or negotiated feature set. `disconnectFromRemote` exists in the application but has no UI caller in the reviewed tree. |
| Transfer list | [RemoteSession](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/remotesession.cpp#L190-L321) maintains an ID map and emits familiar batch signals. [TorrentData](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/torrentdata.cpp#L380-L423) separates decoding from presentation and merges sparse fields. | Removal-only responses are skipped. Existing rows get a patch even on a full update. Category patches replace whole records. Info-hash fields are ignored in later merges. No direct use of the main tracker map. |
| Actions and adding | [API calls](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/net/apiclient.cpp#L269-L310) cover start, stop, delete and recheck. [Add handling](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/remotesession.cpp#L1990-L2096) supports file uploads and hybrid magnets. | [A separate add dialog](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/gui/guiaddtorrentmanager.cpp#L189-L206) bypasses the normal metadata flow. Metadata download and cancellation return false. Add and remove can return true before a reply. Multipart add [absorbs failures](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/net/apiclient.cpp#L493-L509). |
| Properties | Tracker, peer, web seed, file and piece requests. [Priority grouping](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/remotetorrent.cpp#L161-L186) reduces requests for a multi-file edit. | [Piece states are returned as availability](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/remotetorrent.cpp#L681-L735), although download state and swarm availability have different meanings. [Tracker replacement only adds entries, peer connect is stubbed and export is unavailable](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/remotetorrent.cpp#L603-L678). |
| Settings | Cached preferences and a port-forwarder adapter let existing controls display server values. | [OptionsDialog](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/gui/optionsdialog.cpp#L1534-L1573) branches on concrete session type. [setPref](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/remotesession.cpp#L398-L402) updates the cache and posts one field at a time without confirming it. A WebUI port change can disrupt subsequent writes. |
| Search | [RemoteSearchHandler](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/gui/search/remotesearchhandler.cpp#L41-L145) adapts job IDs, offsets, result signals and cancellation during startup. | Repeating polls can overlap. No failure continuation in start or poll. Search support does not establish remote RSS, plugin management or watched-folder isolation. |

## Findings that drive the design

### 1. Switching can interrupt local work and redirect automation

[Application::connectToRemote](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/app/application.cpp#L364-L397) deletes the window and add manager, frees the local session, installs a remote singleton and constructs a new window. The [dialog handling](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/gui/mainwindow.cpp#L1334-L1347) already accounts for deletion of the signal receiver's window. [Session storage](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/sessionimpl.cpp#L381-L406) now permits another implementation to occupy the same global slot.

This ends the local libtorrent session. It also mixes consumers that captured the old object with consumers that look up the singleton on demand. For example, [TorrentFilesWatcher::onTorrentFound](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/torrentfileswatcher.cpp#L309-L313) still calls the global session. A watched directory on the desktop could submit a torrent to the newly selected server. Recreating two UI objects does not redo all the application startup connections. Keep automation tied to the local engine and change the visible data source only.

### 2. Login can reject a successful response

[ApiClient::login](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/net/apiclient.cpp#L74-L105) recognizes the body `Ok.`, as returned by [5.0.5](https://github.com/qbittorrent/qBittorrent/blob/release-5.0.5/src/webui/api/authcontroller.cpp#L60-L92). The [5.3.2 authentication controller](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/api/authcontroller.cpp#L43-L60) sets success status without a body. [The HTTP layer](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/webapplication.cpp#L391-L420) emits 204 in that case. This behavior was already present in the [fork's merge base](https://github.com/qbittorrent/qBittorrent/blob/960c2528d8391d688ab56e605693eb13dffdcf07/src/webui/webapplication.cpp#L375-L377). Both [stock 5.3.2 probes](UPSTREAM_ANALYSIS.md#build-and-smoke-results) returned an empty 204. The fork's login handler would report invalid credentials for that reply.

[Request construction](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/net/apiclient.cpp#L704-L800) overwrites the base path, so a URL under `/qbt/` loses its prefix. Manual `SID=` extraction duplicates Qt cookie handling and misses port-specific names. Qt's own jar may still handle those cookies. `NoLessSafeRedirectPolicy` does not restrict to the original host. Use one isolated authenticated client, preserve the prefix, reject redirects and verify a protected API response.

### 3. A valid delta can leave a ghost row

Start with torrent A in the model. The next reply carries only `rid` and `torrents_removed: [A]`. [onMaindataReceived](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/remotesession.cpp#L198-L233) advances the cursor but checks for `torrents` before reading removals. A remains visible. The same issue applies to tags and categories. A full update with no torrents can omit the collection entirely, so that path also fails to clear A. The [stock serializer](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/api/synccontroller.cpp#L747-L803) emits these keys independently.

The [1,500 ms timer](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/remotesession.cpp#L89-L123) does not wait for the preceding poll. A late reply can overwrite newer state. Login, preferences and sync do not share a recovery policy. Invalid JSON can turn into an empty map. Commit a validated patch and its cursor together, with one outstanding poll per stream.

### 4. Initial load scales with the number of torrents

[RemoteTorrent construction and updates](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/remotetorrent.cpp#L44-L87) fetch trackers per torrent, files when metadata exists and sometimes properties. For 10,000 rows with metadata this can schedule **20,000 to 30,000 detail requests** before any selection. This is a count derived from the call sites, not a timing measurement. Ordinary speed deltas can trigger another file refresh. [The pending flag](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/remotetorrent.cpp#L745-L759) clears only on the success path. Use the main tracker map for the sidebar and demand-load bounded details for the visible selection.

### 5. Synchronous local semantics hide unsupported operations

[Session pause and resume](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/remotesession.cpp#L1910-L1932) emit success immediately and call [`app/pause` and `app/resume`](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/net/apiclient.cpp#L166-L180). The [5.3.2 server](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/api/transfercontroller.cpp#L194-L202) exposes `transfer/pauseSession` and `transfer/resumeSession`. An enabled local action can appear to work while the server rejects it. A remote path also enters the ordinary [local Path interface](https://github.com/parkerlreed/qBittorrent-webui/blob/a1d769990616b515787c42b9ccd34fd7bfe47282/src/base/bittorrent/remotetorrent.cpp#L94-L125), leaving local file-opening actions without a reliable machine boundary.

## What to retain

Retain the feature inventory, sparse-field mapping approach, batched priority edits, native models and job cancellation cases as design and test inputs. Avoid importing the singleton swap, large virtual adapters or unchecked request helpers. The [proposed design](ARCHITECTURE.md) trades an initial extraction of the transfer model's read interface for smaller future merges and an explicit success or failure for each command. No code from the fork is included here. If code is reused later, record its origin and keep the applicable license and copyright notices.
