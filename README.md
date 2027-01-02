# The Wii U eShop
Just for U. No account needed.

See the announcement video below.

[![Watch the video](https://img.youtube.com/vi/Vt5S4BJmugY/maxresdefault.jpg)](https://www.youtube.com/watch?v=Vt5S4BJmugY)

## Key features
* Looks very similar to the original eShop
* Downloads from Nintendo's NUS servers
* Adds titles to the Wii U's download management
* Fake purchase and currency system with currency conversion as well
* No NNID or PNID needed to access this eShop

## Installation guide
A modded Wii U with an internet connection and Aroma CFW is required to use this (other CFW's such as Tirumisu are untested).
1. Grab the latest wiiu-eshop.wps GitHub release as well as your Wii U's SD card
2. Copy it to the wiiu/environments/aroma/plugins/ folder on your SD card
3. Plug your SD card into your Wii U and turn it on. On the first start, keep the console connected to the Internet on the Wii U Home Menu until the setup notification says the store is ready. The small core file is about 11 MB and downloads first; the extra artwork (about 63 MB) downloads in the background and the eShop stays usable meanwhile.
4. After the artwork downloading, you now have a fully working Wii U eShop. :)

On the first start, the plugin downloads two indexed store files from this repository and saves them on the SD card: `store-core.pack` (about 11 MB) and `store-art.pack` (about 63 MB). The SD card needs at least 100 MB free for this one-time setup. Only `wiiu-eshop.wps` is in the GitHub release; both packs are in `store-pack/` in the repository.

## How this was made and its AI usage

* Firstly, this project is made by AI. I want to make that clear at the start and not hide it, so if you choose not to use it for this reason, then feel free to do so. There is lots of AI slop out there, and if you think that this project is an example of 'AI Slop', then you don't have to use this. I personally think that since this isn't something originally made by me, like how a game or a work of art is original for example, then this use of AI is fine, as it is recreating something that already DID exist but was then removed (UNTIL TODAY!!!!!). The AI isn't creating some form of art, it is putting pieces of a jigsaw puzzle together that already exist on GitHub (this might not make sense, read more below to understand what I mean).
* I was using a free AI model to make this, and while it WAS obviously able to complete this project, there were still things I had to help it with. For the AI, it was kinda just 'putting jigsaw pieces together', as this project started as a fork of eshop-U with the Nusspli backend being integrated for downloads. Then, it had to reverse engineer the existing Wii U eShop app on the Wii U, as well as the Wii U's fw.img and Download Management app, in order to get dowload management working. Then, it had to do some more reverse engineering of the home menu on the Wii U to allow you to launch the eShop without an NNID or PNID, in case you didn't have a PNID or an original NNID (also, just to make is clear, this doesn't connect the Wii U to some other server made by me for online play, this is just patches for this eShop, so you can use Pretendo as well as any other networks alongside it if you want too). The files that it reverse engineered were all provided from my own European Wii U, and I had to guide the AI to actually make this thing along the way. Finally, I asked it to integrate the LarpShop frontend, as parts of it look more accurate thn eshop-U, with some bits of eShop-U staying in there e.g. the purchase system.
* In short, I didn't just go the AI and say 'Make the Wii U's eShop work, make no mistakes'. I had to guide it along the way what to do and which pieces of the 'jigsaw' to put together to produce this final piece of work.

## Publishing notes
* Only `wiiu-eshop.wps` goes in the GitHub release. Commit `store-pack/wiiu-eshop-core.pack` and `store-pack/wiiu-eshop-art.pack` in the repository so the plugin can download them from the raw GitHub URLs on first start.
* For a clean repository, use a fresh initial commit or a new repository. Earlier commits in the existing local history still contain the removed eShop images and screenshots.
* To rebuild the packs, keep the ignored `shop/ninja/store/` folder locally (except the embedded files) and run `python3 tools/pack_store.py`. The normal `make` build also regenerates the packs when `shop/ninja/store/` is present, or checks them when it is not.

## Using the eShop

* Open the eShop from the Wii U Menu or the HOME Menu. The plugin starts the eShop applet and loads this store.
* On a NUS title page, press **Send to Download Management**. The console downloads the title from Nintendo's NUS servers and installs it in the background. Check the progress in **HOME Menu → Download Management**.
* By default, the console uses its normal install location: USB storage when a USB drive is connected, otherwise system memory. Turn on **Settings → Downloads → Ask where to install titles** to choose System Memory or USB before each handoff.
* Turn on **Settings → Downloads → Download to SD option** to show a **Download to SD only** button on NUS title pages. This saves the files to `sd:/install` and installs nothing.
* Your installed games, updates, DLC and their sizes are in **My Menu → Your Downloads**.

## More features

* **Built-in store:** the store pages and catalogues are built into the plugin. The other store files and artwork are read directly from two indexed packs on the SD card, without extracting thousands of files. The store opens once the core pack is ready and extra artwork loads in the background with placeholders until then. No PC, Python or separate server is needed.
* **Download bar:** a small progress bar stays at the bottom of every store page while a NUS download runs. Tap it to open **Download status**.
* **Reviews:** star ratings and comments, including shared reviews from other consoles, signed with your account and Mii.
* **Archived Videos:** a searchable shelf of classic eShop trailers with high and low quality streams. The video files stream from the Internet Archive.
* **Themes and music:** dark mode, orange, blue, green, Pretendo purple and Protarium red accent themes, and background music. You can put your own seasonal `.bfstm` files on the SD card.
* **8 languages:** Spanish, English, French, German, Italian, Portuguese, Dutch and Japanese.

## Redownloading owned Nintendo purchases

The store's **My Menu → Your Downloads → Redownload Nintendo purchases** entry explains how to return to Nintendo's eShop. Close the eShop, turn off **Enable The Wii U eShop** in the Aroma plugin menu, and open Nintendo eShop with the account that owns the purchase. In **My Menu → Your Downloads**, select the software or content and choose **Download**. The console handles the download and installation. Check the progress in **HOME Menu → Download Management**. Turn **Enable The Wii U eShop** back on to return to this store. This route depends on Nintendo's redownload service and on the account's access to the purchase.

## Settings

Open the Aroma plugin menu with **L + Down + Select** to change the main plugin settings. The plugin saves them in `sd:/wiiu/wiiu-eshop.ini`, which it creates on first start.

| Key | Default | What it does |
| --- | --- | --- |
| `enabled` | `1` | `0` leaves the eShop unchanged. |
| `account_compat` | `1` | `1` allows the eShop to start without an NNID or PNID. |
| `logging` | `1` | `1` writes logs to `sd:/wiiu/wiiu-eshop/`. `0` stops all project logs. |
| `region` | `auto` | Catalogue region: `auto`, `usa`, `eur` or `jpn`. |
| `ask_install` | `0` | `1` shows **Download to SD only** on NUS title pages. |
| `ask_dest` | `0` | `1` asks for System Memory or USB before each Download Management handoff. |
| `assets` | `1` | `1` downloads the original eShop images once to `sd:/wiiu/wiiu-eshop/img/`. `0` disables them. |
| `bgm` | `auto` | Background music: `auto`, `BGM_WOOD_MAIN`, `BGM_WOOD_SETTING`, `BGM_WOOD_BOOT_0` or `sd:<name>`. |
| `lang` | `en` | Store language: `es`, `en`, `fr`, `de`, `it`, `pt`, `nl` or `ja`. On first start the plugin uses the console language. |
| `nus_host` | `ccs.cdn.wup.shop.nintendo.net` | NUS server for title downloads. Change it only to use a mirror. |
| `nus_port` | `80` | Port for `nus_host`. |
| `iosu_syslog` | `0` | `1` sends the IOSU diagnostic syslog to a PC on the local network. |

With `bgm=auto`, the plugin uses seasonal files from `sd:/wiiu/wiiu-eshop/music/` when they exist: `christmas.bfstm`, `halloween.bfstm`, `spring.bfstm`, `summer.bfstm`, `autumn.bfstm` and `winter.bfstm`. With `bgm=sd:<name>`, it uses `sd:/wiiu/wiiu-eshop/music/<name>.bfstm`.

Some options are also in the store under **Settings**, for example **Download to SD option** and **Ask where to install titles** under **Settings → Downloads**. The Aroma plugin menu also has **Rescan installed games on close**.

## Logs and troubleshooting

The plugin writes these logs to `sd:/wiiu/wiiu-eshop/` when `logging=1`: `wiiu-eshop.log`, `wiiu-eshop-home.log`, `wiiu-eshop-diag.txt`, `wiiu-eshop-diag-job.txt`, `wiiu-eshop-note.txt` and `wiiu-eshop-trace.txt`. The two store packs are `sd:/wiiu/wiiu-eshop/store-core.pack` and `sd:/wiiu/wiiu-eshop/store-art.pack`. An extracted `store/` folder from an older version is no longer used and can be deleted. Turn off **Enable logging (wiiu/wiiu-eshop)** in the Aroma plugin menu or set `logging=0` to stop all project logs.

If the first setup does not finish, keep the console on the Wii U Menu and connected to the Internet. The plugin retries the download and resumes it on the next start; both packs are checked for size, SHA-256 and a valid index before use. Check that the SD card has at least 100 MB free. The setup page reports the current state, and the logs show the details.

## Documentation

* [NUS downloads and catalogue](docs/NUS_CATALOGUE.md)
* [NUSspli backend integration report](docs/NUSSPLI_INTEGRATION.md)
* [Archived Videos guide](docs/ARCHIVED_VIDEOS.md)
* [Release notes and changelog](CHANGELOG.md)

Current version: **1.0.0**.

## Build

To build the plugin yourself, install devkitPro with devkitPPC, wut, WUPS, libmocha, libnotifications, libkernel, mbedTLS and zlib. Then run:

```sh
make
```

A successful build writes `wiiu-eshop.wps` in the project root. On Windows with WSL, run:

```sh
wsl -d Ubuntu -- bash scripts/build-wsl.sh
```

Local checks that need no Wii U toolchain:

```sh
bash tools/web_probe/check.sh   # also runs node tools/art_probe/check.js
bash tools/pack_probe/check.sh
python3 tools/pack_store.py --check
```

Keep the generated files (`src/web_assets.cpp`, `data/nus_catalog_*.json`, `data/store_catalog.json`, `src/store_pack_data.h`, `store-pack/wiiu-eshop-core.pack` and `store-pack/wiiu-eshop-art.pack`) in the repository, and commit all new source, data and store-pack files before you publish, so a fresh clone can build without the ignored store files. To rebuild the store files from the local `shop/ninja/store/` folder (ignored by git) and the downloaded icons (`data/nus_art/`, ignored by git), run:

```sh
python3 tools/build_nus_catalog.py --download
python3 tools/build_nus_art.py
python3 tools/gen_web_assets.py
python3 tools/pack_store.py
```

`tools/pack_store.py` writes both packs and `src/store_pack_data.h`. If the repository owner, name, branch or pack path changes, update `HOST`, `REPO`, `BRANCH`, `CORE_PACK_REL` and `ART_PACK_REL` in `tools/pack_store.py` before you run it. Rebuild `wiiu-eshop.wps` after any change to the embedded store files or to the pack header.

## Credits

* **The Wii U eShop** - Bob Bobbinson. This fork: NUS download and install backend, built-in store, account compatibility, catalogue, console pages and video relay. GPL-3.0.
* [eShop-U](https://github.com/eithancrea-true/eshop-u) - eithancrea-true (original project). Base plugin, eShop applet redirect, store pages, reviews service and purchase screens of this fork. GPL-3.0.
* [LarpShop](https://github.com/Sudou64/LarpShop) - Sudou64. Archived original eShop front page, catalogue metadata, title details, Archived Videos browser and the Wii U video player flow. The repository has no licence file (all rights reserved by its author); used with attribution.
* [NUSspli](https://github.com/V10lator/NUSspli) - V10lator, Pokes303 and contributors, including PR #500 by malik05051. NUS download and install backend and Download Management handoff. GPL-3.0.
* [Pretendo Network](https://pretendo.network) and [Inkay](https://github.com/PretendoNetwork/Inkay) - Inkay provides eShop applet access patching and URL/identity hooks. Inkay is GPL-3.0.
* [Aroma / Wii U Plugin System (WUPS)](https://github.com/wiiu-env/WiiUPluginSystem), [libmocha](https://github.com/wiiu-env/libmocha) and [libkernel](https://github.com/wiiu-env/libkernel) - Maschell and the wiiu-env contributors. LGPL-3.0.
* [MochaPayload (Mocha)](https://github.com/wiiu-env/MochaPayload) - Maschell and the wiiu-env contributors. GPL-2.0.
* [NotificationModule](https://github.com/wiiu-env/NotificationModule) - Maschell (wiiu-env). GPL-3.0.
* [wut](https://github.com/devkitPro/wut) and the devkitPPC / devkitPro toolchain - devkitPro. wut uses the zlib licence. The toolchain is GPL-3.0; a runtime exception applies to the built code.
* [mbedTLS](https://github.com/Mbed-TLS/mbedtls) - ARM Limited and Mbed TLS contributors. Apache-2.0 (or GPL-2.0-or-later). [zlib](https://zlib.net) - Jean-loup Gailly and Mark Adler. Zlib licence.
* [jQuery](https://jquery.com/) 1.9.1, [Backbone.js](https://backbonejs.org/) 1.0.0 and [Underscore.js](https://underscorejs.org/) 1.5.1 - MIT licence. These are bundled in the original eShop page runtime.
* [English Wikipedia](https://www.wikipedia.org/) - critic reception text and review scores built into `reviews.json` ([CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/)). [Internet Archive](https://archive.org/) - archived eShop pages and trailer captures. [floatrates.com](https://www.floatrates.com/) and [ExchangeRate-API](https://www.exchangerate-api.com/) - exchange rates.
* Payment card brand logos (Visa, MasterCard, American Express, Discover and JCB): Wikimedia Commons. They are trademarks of their owners.
* Wii U, Nintendo eShop, Nintendo Network, Mii and related names, logos and artwork are trademarks or copyright works of Nintendo. Original eShop interface artwork, icons, banners, sounds and trailers belong to Nintendo and are included only for personal preservation use. The archived-video shelf includes its catalog cover thumbnails. No affiliation or endorsement by Nintendo is claimed.

## License

The Wii U eShop is licensed under the [GNU General Public License v3.0](LICENSE) (GPL-3.0). The NUS backend files in `src/nus/` come from NUSspli, which is also GPL-3.0. The third-party components listed under [Credits](#credits) keep their own licences.

## Disclaimer

The Wii U eShop is an unofficial homebrew project. It is not affiliated with, endorsed by or supported by Nintendo. Wii U, Nintendo eShop, Nintendo Network, Mii and related names, logos and artwork are trademarks or copyright works of Nintendo.

The store does not sell games. All balances and purchases are simulated, and no real money is charged. Title downloads are requested from Nintendo's NUS servers. Only download and install content you are allowed to use; in many countries, downloading a commercial game you do not own is piracy. You are responsible for your console and for the laws in your country.
