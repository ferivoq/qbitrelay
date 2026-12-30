# M15 · Server preferences

Select a connected server with controls enabled. Open the gear or press **Alt+O** on Linux. Check the server name and address at the top. The sidebar follows the desktop preferences window. Switching back to **Local** restores your desktop settings.

| Section | Settings |
| --- | --- |
| Downloads | Inspect the server's default save path. Set the default content layout, automatic management, stopped state, queue position and disk preallocation for new torrents. |
| Connection | Limit total and per-torrent connections and upload slots. Uncheck a limit to make it unlimited. Affects running transfers. |
| Speed | Set normal and alternative download and upload limits. Choose how to count µTP, overhead and LAN peers. |
| BitTorrent | Configure DHT, Peer Exchange, Local Peer Discovery and the maximum number of concurrent checks. These discovery options affect the server's network privacy. |
| Queueing | Enable queueing, change the maximum active counts or adjust how the server accounts for slow transfers. Queue changes can start or stop transfers. |

Click **Save on server** to apply changed settings. Check **History** for the result. If another client changed a setting you edited, reopen preferences to review it. After an uncertain response, verify the server's current state before trying again.

The default save path is read-only here because changing it can move existing downloads. Choose a different server path for an individual torrent when [adding it](DESKTOP_UX.md#add-a-torrent) or use [Set location](REMOTE_MANAGEMENT.md). The server's stopped default affects clients that rely on it. qBitRelay starts its own remote add dialog with **Start torrent** unchecked.

## Validation and tests

The [worker's allowlist](../src/desktop/management.cpp) accepts 28 editable fields from the [stock preferences API](../src/webui/api/appcontroller.cpp). It also exposes a valid absolute server save path for display. Credentials, Web UI access, network binding, proxy settings, deletion rules, commands and other server configuration remain outside the editor. Missing or unsupported fields stay disabled.

Connection limits start at two, upload slots at one. Both accept up to 99,999 or the explicit unlimited value of −1. Layout names must be `Original`, `Subfolder` or `NoSubfolder`. [Speed and queueing units](TRACKERS_AND_LIMITS.md#server-preferences) are unchanged. The worker rereads the fields before writing, sends only changes, then reads them back for verification. Another client can still make changes between the read and write. An uncertain write is never replayed automatically.

Run `testremoteconnection serverLimits management serverPaths` and the [isolated stock server checks](DESKTOP_UX.md#verification). The stock tests modify only disposable profiles. They check the server defaults, apply a multi-section patch, reject a stale repeat and verify the resulting settings.
