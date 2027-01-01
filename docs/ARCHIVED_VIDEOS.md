# Archived video shelf

The built-in NUS catalogue is the shop's software catalog. Archived Nintendo eShop trailers live in a separate **Archived Videos** browser. On the home page, the **Videos** (and **Video on Demand**) tile opens it; each title page also lists the videos linked to that title via `title-videos.json`.

## Source and playback

`shop/ninja/store/data/videos.json` (in the core pack `store-core.pack`; served as `/archived-videos.json` on the console and by the Python server) contains movie titles, genre labels, Nintendo CDN artwork URLs, and MP4 stream identifiers. Its `captures` map gives each MP4's Wayback timestamp and size. `shop/ninja/store/data/title_videos.json` (embedded in the plugin; served as `/title-videos.json`) maps catalogue item ids to video ids. The video bytes are not stored in this repository. The plugin relays the original MP4 from the Internet Archive Wayback Machine: the page asks the local server for `/__archive__/<timestamp>/<sha256>.mp4`, and the local server requests `web.archive.org` with the browser's byte range, over plain HTTP first and HTTPS (mbedTLS) as fallback, following up to two same-host redirects, retrying 429/5xx/connection failures up to three times, and answering with HTTP/1.0 `206`/`200`, `Content-Type: video/mp4`, `Content-Length`, `Content-Range` and `Accept-Ranges: bytes`. A failed relay answers `502`/`503`/`504` instead of closing with no reply. The old `eshop-u-archive-stream` Cloudflare Worker is no longer used. The local Python server streams the same captures at `/ninja/wayback/<sha256>.mp4` for the PC preview.

On the console the player follows LarpShop: the page keeps two off-screen 1×1 `<video>` elements (`#archive-hq`, `#archive-lq`, MP4 H.264/AAC, which the Wii U browser plays; they are not `display:none` because the console video player needs a rendered element), sets `window.wiiu.videoplayer.viewMode = false` while playing, calls `play()` after a user tap (the browser needs a tap to start media) and calls `window.wiiu.videoplayer.end()` on the `wiiu_videoplayer_end` event or when leaving the player page. On a desktop browser the same streams play in an inline `<video>` player. Quality can be switched between High and Low; a failed load shows Try again. The player shows loading, buffering and failure messages. A 30-second startup/stall watchdog fails a stream that never starts or stops, so the page cannot spin forever; **Play / retry** reloads the stream. This flow has been checked in a desktop browser with a simulated `window.wiiu.videoplayer` and with real range playback through the PC preview's `/ninja/wayback/` route; the plugin relay and native player path have not been run on Wii U hardware in this workspace.

Video catalog cover JPEGs are packaged under `shop/ninja/store/archive-thumbs/` (in the artwork pack `store-art.pack`; served on the console as `archive-thumbs/<name>` from `sd:/wiiu/wiiu-eshop/store-art.pack`, with the built-in movie placeholder until that pack is ready) and served from the same site origin so the Wii U browser does not need to contact Nintendo's legacy image CDN or Wayback directly.

The browser preview is available at `/preview.html`. It embeds the same 1280×720 shop page and scales it to fit a desktop or mobile screen. Static video streaming requires an internet connection, and Wayback playback can be slow while it starts.

## Playback troubleshooting

Some archived videos may take longer to start and then fail with error `11-2052`. On the video page, change **Quality** and select **Play / retry** again. Try **Low** first when **High** is selected because the low-quality stream is smaller; if it is already set to Low, try High. This is a workaround to test when a stream is slow or unreliable, not a guarantee that every video will play.

## Refreshing the metadata

Run the importer with a source ZIP containing archived video metadata:

```powershell
python tools/import_archived_videos.py C:\path\to\source.zip
```

The importer keeps only MP4 files with a successful Wayback capture, and writes a compact client catalog plus a server-side capture index. It does not extract video media.
