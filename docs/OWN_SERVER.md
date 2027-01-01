# Running your own The Wii U Eshop server

**Removed from the console in 1.5.5.** The plugin always serves its built-in store now. The
**Settings → Store server** screen, the `/server` endpoint and the `builtin=0` mode are gone, and
`wiiu-eshop.ini` no longer changes the store host. This page is kept only as a reference for the
`server/` code in the tree; it does not describe a working console setup.

The homebrew support is gone in this fork: the plugin no longer installs `.wuhb` / `.rpx` / `.wps` app files or WUP channels, and the Homebrew App Store list is no longer loaded. Catalogue entries install through NUS only (`"download": {"dest": "nus", "title_id": "…"}`).

Run the server from **this tree's** folder: it contains the server, the storefront files (including the NUS download UI), the admin portal and these guides. The upstream `wiiu-eshop-server-v1.4.5.zip` predates the NUS backend, so do not use it for NUS catalogue entries.

With your own server, global apps and news from the default store are also added to your store; your `/admin` manages only your own server.

Reviews of your own catalogue entries stay on your server. Titles from the default catalogue always use the global reviews, shared by every console, even in your store.

## 1. Start the server

On the PC (with Python 3), from the project folder:

```
python3 server/shop_server.py 8080    # 8080 avoids root on macOS/Linux; any free port works
python3 server/shop_server.py         # port 80 (needs root on macOS/Linux)
```

What it serves:

| Path | What it is |
|---|---|
| `shop/ninja/` | The store page (no need to change it) |
| `shop/catalog.json` | Your catalog: programs, prices, news |
| `shop/ninja/store/data/videos.json`, `title_videos.json`, `reviews.json` | Archived video catalog, title-to-video map and Wikipedia reception data (PC server; on the console `videos.json` comes from the core store pack, and `title_videos.json` and `reviews.json` are embedded in the plugin) |
| `shop/ninja/store/archive-thumbs/` | Archived video cover thumbnails (served at `/archive-thumbs/<sha256>.jpg`; on the console they come from the artwork pack) |
| `shop_cache/reviews.json` | Reviews written by your store's users (created automatically) |

Find the PC's LAN address (macOS `ipconfig getifaddr en0`, Windows `ipconfig`, Linux `hostname -I`) and allow Python through the PC's firewall. The console no longer connects to this server: it always loads the built-in store. Use the server for PC access only.

## 2. Admin portal

With the server running, open **`http://localhost:8080/admin`** on the server PC (use your port if it is not 8080).

- **First time:** create the admin password (8 characters or more). It can only be created from that PC.
- **After that:** you can sign in from any device on your network, at `http://<PC IP>:8080/admin`.

What the portal does:

| Section | What it does |
|---|---|
| Overview | Users, active today, downloads, reviews, and the latest downloads |
| Users | Every console that opens the store (account, Mii, IP, visits). **Block**: the store shows them a notice and they cannot download or write reviews. You can also block the whole console (its IP) |
| Programs | Add, edit or remove programs: upload the `.wuhb`, `.rpx` or `.wps`, icon, banner and screenshots. Set price, version, release date, genre, license, website, category, featured status and icon shape |
| News | Publish, edit and delete news |
| Reviews | Read and delete reviews |
| Store | Store name, a notice shown when the store opens (for example, maintenance), and the password |

Changes are saved to `shop/catalog.json`, and consoles see them the next time they open the store. User data, statistics and the password (only its hash) are kept in `shop_cache/`, which is never published.

The portal's interface is in English.

For program artwork, the portal recommends a **512×512 square icon** or a **512×300 wide icon** (1024×1024 or 1024×600 for best quality), a **1280×330 banner**, and **1280×720 screenshots**. Select the icon shape when adding or editing a program.

The storefront also supports dark mode and the orange, blue, green, Pretendo purple and Protarium red accent themes. Users can choose these in **Settings**.

The simulated balance is limited to **$100,000 USD**. In **Settings → Currency**, each console can choose a display currency; program prices and balances are converted from USD and the choice is saved on that console. Exchange rates (floatrates.com daily USD rates on the console; ExchangeRate-API open endpoint on the PC preview) are cached for 12 hours and refreshed when the cache expires. Catalog prices remain denominated in USD cents, and no real payment is made.

## Plugin updates

The upstream self-updater is **disabled in this fork**: the upstream release of the original projects do not contain the NUSspli backend, so accepting one would replace this plugin with a build that has no `/nus/*` endpoints. The store shows a note in Settings instead of offering the update. Update by rebuilding this tree and copying the new `wiiu-eshop.wps` over the old one. Users copy only the `.wps`; the two store packs live in the repository at `store-pack/wiiu-eshop-core.pack` and `store-pack/wiiu-eshop-art.pack` (the plugin downloads them from the raw GitHub URLs on first run), so the GitHub release only needs `wiiu-eshop.wps`.

## 3. Adding titles to the catalog by hand

You can also edit `shop/catalog.json` directly. Each title is an entry in `"items"`:

```json
{
  "id": "my-title",
  "name": "My Title",
  "publisher": "Nintendo",
  "genre": "Action",
  "description": "What the title is.",
  "icon": "/img/my-title/icon.png",
  "banner": "/img/my-title/banner.png",
  "download": {
    "dest": "nus",
    "title_id": "000500001010E600"
  }
}
```

- **`id`**: unique; letters, numbers and hyphens only.
- **`price`**: text such as `"$2.99"`; `"price_cents": 299` also works. Without a price the title is free. Purchases use the store's simulated balance: no real money is charged.
- **`download.dest`**: `"nus"` is the only installer this fork has. Entries with `"apps"`, `"plugins"` or `"wup"` from older guides are ignored.
- **`download.title_id`**: the 16-hex Wii U title ID; the NUSspli backend fetches and installs it.
- **Artwork**: `icon`, `banner` and `screens` are plain URLs on your server.

## 4. Connect the Wii U

This is no longer possible in 1.5.5. The console always loads the built-in store; the Settings
screen, the saved-server list, the plugin menu's server IP and port items, and the `builtin=0` mode
are gone. The `server/` code in this tree is for PC use only.

## Versions and updates

Put `"ver": "1.2"` inside `download`. When you upload a new version and change `ver`, users with the old one see "N updates available" on the store's home page.

## Categories

Add `"category": "games"` to each program. For nicer or translated names, add to the catalog:

```json
"categories": [
  { "id": "games", "name": "Games", "i18n": { "es": { "name": "Juegos" } } },
  { "id": "tools", "name": "Tools" }
]
```

They appear on the home page, under "Categories in this store".

## NUS downloads

A catalogue entry with `"download": {"dest": "nus", "title_id": "…"}` is fetched from the Nintendo Update Server and installed by the NUSspli backend that runs inside the plugin. No key is needed: the title-key database is compiled in. See [NUS_CATALOGUE.md](NUS_CATALOGUE.md) for the entry format, the free demo entry, the console checklist and the error codes. The backend needs Aroma + Mocha (as the store already does); the console side is not hardware-tested yet.

## What it does not do

- It cannot install app packages or WUP channels: this fork ships the NUS installer only.

## Security

- NUS downloads fetch only from the configured NUS host and only install games, demos, updates and DLC. The local server listens on `127.0.0.1` only.
- The plugin's local server listens on `127.0.0.1` only, so other devices on the network cannot reach it.
- The server speaks plain HTTP. Do not expose it to the internet.
