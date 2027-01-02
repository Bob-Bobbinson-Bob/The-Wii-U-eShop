# NUS downloads in your catalogue

The Wii U eShop can hand a catalogue entry to the integrated NUSspli backend and download/install it from
the Nintendo Update Server (NUS). This page is the usage guide; the internals are in
[NUSSPLI_INTEGRATION.md](NUSSPLI_INTEGRATION.md).

The catalogues in `data/nus_catalog_*.json` list the Wii U games in the public nus-info database.
Nintendo's NUS only holds titles Nintendo published, so downloading a commercial game from it is not
something Nintendo licenses; in most countries that is piracy. The catalogue is here because it is
the only complete public list of what the server has answered for, and this build is for consoles
their owners already have. You decide what you install.

The list is a snapshot: a title Nintendo has removed since still appears until the catalogue is
regenerated, and its page then reports that it is not available.

## 0. Quick start on the console

The NUS backend is in a plugin **built from this tree**. The `wiiu-eshop.wps` in the upstream v1.4.5
release does not contain it.

1. Copy only the built `wiiu-eshop.wps` to `sd:/wiiu/environments/aroma/plugins/` and restart the
   console. Do not copy `shop/ninja/store/` by hand.
2. Stay on the Wii U Menu with the console online once: the plugin downloads two indexed packs
   from the repository to `sd:/wiiu/wiiu-eshop/store-core.pack` (about 11 MB) and
   `sd:/wiiu/wiiu-eshop/store-art.pack` (about 63 MB), checks them and serves files directly
   from them without extracting. The eShop opens as soon as the core pack is ready; the artwork
   pack downloads in the background and placeholders show until it is ready. Then open the eShop.
   The store, its page and its Wii U catalogue ship inside the plugin, so there is nothing to run
   on a PC and no server to connect to.
3. Pick a title, press **Download**, choose NAND or USB, and watch the real progress. Cancel is
   available while downloading.

The catalogue is chosen from the console's region: the eShop applet id `000500301001410A` gives the
USA list (1054 titles), `…1001420A` Europe (864) and `…1001400A` Japan (791). The system menu ids
(`0005001010040000` Japan, `…10040100` USA, `…10040200` Europe) and HOME Menu ids map the same way.
Override it in `sd:/wiiu/wiiu-eshop.ini`:

```
region=auto      # auto (this console), usa, eur or jpn
```

Each title is a normal entry: `{"dest": "nus", "title_id": "000500001010EC00"}`. The list is built
once, not fetched at runtime:

```
python3 tools/build_nus_catalog.py --download   # data/nus_catalog_{usa,eur,jpn}.json
python3 tools/build_nus_art.py                  # data/nus_art/*.jpg
python3 tools/gen_web_assets.py                 # src/web_assets.cpp + shop/ninja/store/art/
python3 tools/pack_store.py                     # core + artwork packs + src/store_pack_data.h
tools/web_probe/check.sh                        # page bytes, catalogues and every icon
node tools/art_probe/check.js                   # progressive refresh for icons, covers, posters and dynamic art
tools/pack_probe/check.sh                       # both packs, lookup, corruption and resume
python3 tools/pack_store.py --check             # packs and header match the store files
```

`tools/build_nus_art.py` gives every entry an `icon` (`/ninja/art/<title id>.jpg`) and
`"icon_shape": "square"`. The plugin answers that path from the artwork pack on the SD card
(`sd:/wiiu/wiiu-eshop/store-art.pack`, path `art/<title id>.jpg`), so no artwork is fetched at
runtime and none is compiled into the plugin. `tools/gen_web_assets.py` copies the icons from
`data/nus_art/` to `shop/ninja/store/art/`, and `tools/pack_store.py` puts them in
`store-pack/wiiu-eshop-art.pack` (the plugin downloads that pack once on the Wii U Menu or in the
background while the eShop is open). They are not embedded
because the 8.8 MB icon blob made the loaded plugin about 12 MB, too large for Aroma's plugin
memory ("Failed to load plugin"). `data/nus_art.json` records where each icon came from (the
nus-info eShop icon URL or the IDBE fallback) and its size. The icons are Nintendo data and are not
in git; the generator stops with a clear message when `data/nus_art` is missing or empty.

`tools/build_nus_catalog.py` reads the public nus-info regional Wii U dumps
(`complete-wup-us.json`, `complete-wup-gb.json`, `complete-wup-jp.json`, cached under
`.cache/nus-info/`): each dump supplies the titles sold in that region with their own names,
publisher, genre, release date, icon URL and `platform` id. The script keeps Wii U games, drops duplicates and writes each catalogue in the same JSON shape `shop/catalog.json` uses; every item now has a `platform` field. `titles.json` alone was not reliable for regional catalogues: its product-code suffix put N64 Virtual Console games in the wrong region and dropped titles without a name, so European N64 had only 5 of 21 titles.

The home console tiles open the whole console category from that field: NES `9100` = platform 163,
Super Nintendo `9101` = 164, Nintendo 64 `9102` = 170, Game Boy Advance `9103` = 168,
Nintendo DS `9104` = 169, TurboGrafx-16 `9105` = 166, Wii `9004` = 171 and Wii U `9001` = platforms
124, 125 and 30 (548 European titles; the archived Wii U collection alone covered only 206 of them).
Archived store collections still add any extra titles they contain: collection ids that are missing
from the region's catalogue (they are mostly the Japanese listing ids) are mapped through their
NSUID, which is shared across regions. Genre and theme collections use that collection path.

`tools/gen_web_assets.py` also builds `data/store_catalog.json`: it includes a real `rank` map from
the archived eShop best-seller charts (chart 2 All Best Sellers, then chart 1 Recent Best Sellers,
unfiltered lists only). The store never invents download counts: list and search sorting uses a
numeric `downloads` value only when one exists, then best-seller `rank`, then the number of archived
star-rating votes, then the title name.

### Adding NUS entries to a catalogue

Add `"dest": "nus"` entries to the catalogue — see §1 — and the backend downloads and installs
them. The plugin always serves the built-in catalogue; there is no server switch. A free demo is
enough to try the path:

```json
{
  "id": "nus-demo",
  "name": "NUS demo",
  "publisher": "Nintendo",
  "category": "games",
  "description": "Free demo installed from the NUS by the NUSspli backend.",
  "download": { "dest": "nus", "title_id": "0005000210135001", "size": 167641228 }
}
```

`0005000210135001` is the USA *Art of Balance* demo (about 160 MB).

## 1. Add an entry

A catalogue entry becomes NUS-driven when its `download` block has `"dest": "nus"` and a
`title_id`. Everything else works like any other The Wii U eShop entry (artwork, texts, categories, price).

```json
{
  "id": "my-nus-title",
  "name": "My Title",
  "publisher": "Publisher",
  "category": "games",
  "description": "Description shown on the detail page.",
  "icon": "https://example.com/icon.png",
  "banner": "https://example.com/banner.jpg",
  "download": {
    "dest": "nus",
    "title_id": "0005000010112900"
  }
}
```

No key is needed: the plugin carries NUSspli's title-key database and picks the right keygen
password for the title itself (see `key` below).

| Field | Required | Meaning |
| --- | --- | --- |
| `dest` | yes | `"nus"` selects the NUSspli backend |
| `title_id` | yes | 16 hex digits: game `00050000…`, demo `00050002…`, update `0005000E…`, DLC `0005000C…` |
| `key` | no | Overrides the built-in database: a NUSspli key name (`mypass`, `nintendo`, `test`, `1234567890`, `Lucy131211`, `fbf10`, `5678`, `1234`, `none`) or a raw 32-hex title key |
| `ver` | no | pin a version; without it the NUS's current version is installed. A mismatched pin stops with `version` before anything is downloaded |
| `size` | no | shown before the NUS metadata arrives; the real size from `title.tmd` replaces it |

Only games, demos, updates (`0005000E`) and DLC (`0005000C`) can be installed. System titles and
applets (`00050010`, `00050030`, …) are refused with *"Only games, demos, updates and DLC can be
installed"* — that is deliberate, it protects the console from a catalogue entry that would
overwrite a system title.

The version shown on the detail page, the "installed" badge and the free-space check all come from
the backend (`/nus/info`, `/nus/installed`, and MCP's title list), not from the catalogue.

## 2. What the user sees

Nothing new to learn: the same store, the same detail page, the same download button.

1. **Detail page** — a *Download from the NUS* block with availability, the NUS version, the number
   of files, the exact size, and whether the title is already installed (and on which device).
2. **Download** — asks *NAND or USB*, then shows a dialog with the real transferred bytes, the
   percentage, the file being fetched, and a **Cancel** button. Cancelling stops the transfer at the
   next chunk; installation cannot be cancelled safely and the dialog then shows the install
   percentage from MCP instead.
3. **Download queue page** — the running NUS job appears with a progress bar and its own Cancel link.
4. **Completion** — *"[title] was downloaded and installed to [NAND/USB]. It will appear on the Wii U
   Menu."* The title is then listed as installed and counted in the free-space display.
5. **Failure** — the store's own error dialogs, e.g. *"There is not enough free space on the
   target"*, *"The title key or the console OTP is missing (is Aroma/Mocha active?)"*, *"The title is
   not on the NUS"*, plus the backend's technical detail underneath.

All strings are translated into the store's 8 languages.

## 3. Configuration

`sd:/wiiu/wiiu-eshop.ini` (created on first run) gained two keys:

```ini
# NUS download server used by the store's download buttons (NUSspli's CDN)
nus_host=ccs.cdn.wup.shop.nintendo.net
nus_port=80
```

The defaults are the real CDN; change them only to point at a mirror (the URL pattern is
`http://<nus_host>:<nus_port>/ccs/download/<title id>/…`). The other keys (`lang`, `bgm`, …) are
unchanged. The old `server` and `port` keys are ignored: the plugin always uses the built-in store.

`GET /nus/version` on the console's loopback server (the plugin listens on `127.0.0.1:8571`, so a
PC cannot query it) reports the backend, the host in use and whether the console's OTP (needed for
ticket generation) could be read:

```json
{"ok":1,"backend":"nusspli","v":"1.5.11","host":"ccs.cdn.wup.shop.nintendo.net","port":80,"otp":1}
```

## 4. Requirements

- Aroma + Mocha (The Wii U eShop already requires them): MCP installation and `Mocha_ReadOTP` come from there.
- An SD card for the staging folder (`sd:/install/nus-<tid>-v<ver>/`, removed after a successful
  install unless the entry sets `keep`).
- Free space on the target: the backend asks for the content size + 16 MB and refuses cleanly
  otherwise.
- Nothing about keys: the title-key database is compiled in. It holds the 142 titles that use a
  password other than `mypass` and the 46 that NUSspli lists without a usable key (those stop with
  *"The title key or the console OTP is missing"*; give one with `download.key` if you have it).
- The console's common key, which is read from the OTP at runtime — nothing to install.

## 5. Error codes

The store maps these to translated messages; the raw code also appears in `/nus/status`:

| `err` | Meaning |
| --- | --- |
| `not-available` | `title.tmd` 404 — the title is not on the NUS |
| `tmd` | `title.tmd` failed validation (or is for another title ID) |
| `version` | the NUS serves a different version than the entry pinned |
| `space` | not enough free space on NAND/USB |
| `key` / `otp` | no usable title key, or the console OTP could not be read |
| `content` | a `.app`/`.h3` failed to download |
| `install` / `mcp` / `info` / `not-installed` | MCP could not install (see `msg` for the raw error) |
| `uninstall` | the previously installed copy could not be replaced |
| `not-allowed` | not a game/demo/update/DLC title ID |
| `busy` | another download is already running |
| `cancelled` | cancelled by the user |
| `net` / `sd` | network or SD card problem |

## 6. Trying it without a console build

The protocol layer can be exercised on a PC (no Wii U required):

```bash
tools/nus_probe/run.sh 0005000010101c00              # metadata: TMD parse, sizes, h3 lengths
tools/nus_probe/run.sh 0005000010101c00 --content 0  # + download one whole content
```
