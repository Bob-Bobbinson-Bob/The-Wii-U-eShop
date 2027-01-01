# NUSspli eShop Visual Overhaul - Phase 1 Plan

## Goal
Transform NUSspli's text-only UI into an eShop-like experience: **tile grid browser**, **banner artwork**, **blue gradient theme**, **smooth animations** — while keeping all existing download/install functionality intact.

---

## Files to Modify

### 1. `src/renderer.c` — Core Rendering Extensions
**New functions:**
- `loadIcon(tid)` → loads `/wiiu/icons/<TID16>.png` from SD, returns SDL_Texture*
- `loadBanner(tid)` → loads `/wiiu/banners/<TID16>.png` from SD
- `drawTile(x, y, w, h, tex, selected, progress)` — draws game tile with hover scale, selection highlight, download progress overlay
- `drawGradientBackground()` — eShop blue gradient (top: #0078FF, bottom: #0033AA)
- `drawTabBar(tabs[], activeTab)` — horizontal category tabs with indicator
- `uiAnim` helpers for tile pop-in, page slide, progress bar easing

**Changes to existing:**
- `initRenderer()` — pre-load default placeholder icon/banner textures
- `resumeRenderer()` — add icon/banner texture cache (LRU, max 32)

### 2. `src/menu/titlebrowserMenu.c` — Complete Rewrite (Grid Browser)
**Replace vertical list with:**
- **4×3 tile grid** (12 games/screen) — D-pad/analog 2D navigation
- **Tile content**: Icon (128×128) + name overlay (bottom, semi-transparent)
- **Category tabs** at top: Games / Updates / DLC / Demos / All (styled like eShop)
- **Page animation**: Slide left/right on tab change (300ms ease-out)
- **Tile animation**: Staggered pop-in on screen enter (100ms delay each)
- **Selection**: Scale 1.05×, white border, drop shadow
- **GamePad touch**: Tap tile → select, drag → scroll
- **Fallback**: No icon → colored placeholder with first letter of name
- **Search (Y)**: Keep existing, but overlay on grid

**State changes:**
- `cursorPos` → `gridCursorX, gridCursorY, pageOffset`
- `filteredTitleEntries` → same, but rendered as grid
- Add `tileAnim[]` array for per-tile animation state

### 3. `src/menu/predownloadMenu.c` — eShop-Style Detail Screen
**Layout:**
```
┌─────────────────────────────────────┐
│  [BANNER 400×160]                   │  ← Load /wiiu/banners/<TID>.png
│                                     │
│  [ICON 128×128]  Game Name          │  ← Load /wiiu/icons/<TID>.png
│              Region: USA/EUR/JPN    │
│              Size: 2.3 GB           │
│              Version: [LATEST] ▼    │
│              Folder: [Auto] ▼       │
│                                     │
│  [Download to: SD ▼] [Keep: Yes ▼]  │
│                                     │
│  ┌─────────────────────────────┐   │
│  │  DOWNLOAD + INSTALL    (A)  │   │  ← Big blue button, A to start
│  └─────────────────────────────┘   │
│  [Queue (-)]  [Back (B)]          │
└─────────────────────────────────────┘
```

**Changes:**
- Load banner at top (full width, 160px tall)
- Icon left, metadata right
- Dropdowns for version/folder/device (styled)
- Big CTA button at bottom (A to confirm)
- Remove text-heavy list, use visual hierarchy

### 4. `src/menu/mainMenu.c` — eShop Landing Page
- **Top**: eShop logo (from ROMFS)
- **Middle**: 3 featured tiles (recent/large downloads)
- **Bottom**: Category buttons → push titleBrowser with tab pre-selected
- **Background**: Gradient + subtle animated particles (optional)

### 5. `src/menu/bootScreen.c` — eShop Boot Animation
- eShop logo fade-in (500ms)
- Progress bar: eShop style (blue fill, white highlight sweep)
- "Loading..." text with dot animation

### 6. `meta/menu/app.xml` & `meta/menu/meta.xml` — Channel Branding
- Title ID: `000500101000400A` (eShop)
- Names: "Nintendo eShop" (all languages)
- Product code: `WUP-P-AE?E` (eShop pattern)
- Boot TV/DRC textures: Replace with eShop logo

### 7. `build.py` — Asset Inclusion
- Add default placeholder icon/banner to ROMFS
- Copy eShop logo textures to meta/menu/

---

## Artwork Pipeline (User-Side)

```
SD Card Structure:
/wiiu/
  icons/      # 128×128 PNG, named <TID16>.png
  banners/    # 400×160 PNG, named <TID16>.png
```

**Fallback chain:** SD icon → ROMFS placeholder → colored square + letter

**Tool provided:** `tools/fetch_steamgriddb.py` (optional, requires API key)
- Reads `gtitles.c` for name + TID mapping
- Searches SteamGridDB, downloads, resizes, saves to SD paths
- Rate-limited (100/day free tier)

---

## Validation Steps (You Test on Aroma Wii U)

| Build | Test | Pass Criteria |
|-------|------|---------------|
| **1. Channel** | Install channel, launch from home menu | Opens as "Nintendo eShop", correct icon |
| **2. Boot** | Cold boot | eShop logo → progress bar → main menu |
| **3. Main Menu** | Navigate | Gradient BG, featured tiles, category buttons work |
| **4. Grid Browser** | Enter "Download Content" | 4×3 grid, icons load, D-pad 2D nav, tab switch slides |
| **5. Predownload** | Select game | Banner + icon load, metadata shows, big CTA button works |
| **6. Download** | Start download | Progress overlay on tile, completes → install works |
| **7. GamePad** | Touch screen | Tap tile = select, drag = scroll |
| **8. Fallback** | Game without icon | Shows placeholder, no crash |
| **9. Performance** | 100+ games | 60fps sustained, no memory leaks |

---

## Implementation Order

1. **Renderer extensions** (icon/banner loading, gradient, tile drawing)
2. **Channel branding** (meta XML, boot textures)
3. **Boot screen** (eShop animation)
4. **Main menu** (landing page)
5. **Grid title browser** (core rewrite)
6. **Predownload menu** (detail screen)
7. **Integration testing** (full flow)
8. **Artwork fetcher tool** (optional)

---

## Risks & Mitigations

| Risk | Mitigation |
|------|------------|
| VRAM exhaustion (many icons) | LRU cache (32 textures), load on-demand, unload off-screen |
| SD card slow → UI lag | Async load: show placeholder, swap when ready (double-buffer) |
| GX2 texture format issues | Use SDL_image → convert to RGBA8888, let SDL handle upload |
| 60fps drops on grid | Profile: tile draw < 0.5ms each, 12 tiles = 6ms budget |
| Channel install conflicts | Document: install to USB/SD first, MLC only with sigpatches |

---

## Deliverables

1. **Forked repo** in workspace with all changes
2. **Build instructions** for channel + Aroma `.wuhb`
3. **Artwork guide** for users (SD structure, tools)
4. **Test builds** at each milestone for your Wii U