# Background install (route I) — build plan

**Status: plan only, 2026-12-09. Nothing in this file is built yet.**

## 0. First answer: it does not remove the store

Background install **adds** a download queue. The store stays as it is today:

- the eShop page, the applet URL rewrite and the Inkay behaviour do not change;
- the catalogue, themes, music, news, reviews and the install dialog do not change;
- the NUS backend (`src/nus/*`) is used as it is, not copied or rewritten.

The new code is one queue folder plus a runner that starts when the Wii U Menu is in front. The old
Download Management work stays removed (see [the research plan](DOWNLOAD_MANAGEMENT_RESEARCH_PLAN.md)).

The cheapest version of the goal — "the download I started keeps going after I close the eShop" —
is **Phase 1** below, about 150 lines. The full queue (start downloads, close the store, do
something else) is Phase 2.

## 1. Why a download stops when the eShop closes

| Fact | Where |
|---|---|
| The job runs on a thread of the process that starts it | `nus_job_start()`, `src/nus/nus_job.cpp:538` |
| In the store, that process is the eShop applet | `/nus/download` → `src/nus/nus_api.cpp`, `handle_download()` |
| Closing the eShop kills the process and its threads | `local_server_on_applet_closed()` → `nus_api_forget()` → `nus_job_forget()`, `src/local_server.cpp:1841` |
| The applet also shuts the socket library down, which stops the transfer | `nus_api_closing()` in `src/nus/nus_api.cpp` |

The backend is not the problem. `nus_job.cpp` already does the TMD, the ticket, the contents, the
H3 files, the resume and the install. The problem is **where** it runs. The fix is to run the same
job in a process that outlives the eShop: the Wii U Menu.

## 2. Design: the Menu owns the job, the SD card is the hand-off

The plugin loads in every process, and the Menu process already works for the store
(`local_server_cache_titles()`, `news_watch_start()`, `assets_start()` in `ON_APPLICATION_START`).

Rules:

1. **One job at a time, in one owner process.** The eShop runs its job while it is open, as today.
   The Menu runner starts a job only when no other job is alive.
2. **The runner never trusts its own memory for the queue.** Each request is its own file, written
   by the store and deleted by the runner. No shared file is rewritten.
3. **Both owners publish their job** in one status file, with a beat every 2 s. A beat younger than
   5 s means "a job is alive": the runner waits, and the store does not start a second one.
4. **Every request has a nonce.** The cancel file names the nonce, so a stale cancel cannot stop a
   later job for the same title.
5. **A job is deleted only after it reports done.** An interrupted job stays and resumes on the next
   boot; the NUS resume skips the files already on the SD card.

```
 eShop process (store page)                     Wii U Menu process (plugin)
 ──────────────────────────                     ───────────────────────────
 /nus/download
   queue=0 → nus_job_start() as today            runner poll (every 2 s):
   queue=1 → write queue/q-00000042.job   ──▶     no live beat? take the first
            (SD)                                  file → nus_job_start(req)
                                                  → write dl-status.tsv every 2 s
                                                  → notifications on the GamePad
 /nus/status reads ◀──────── SD card ──────────   → delete the file when done
   dl-status.tsv                                  → next file
 eShop job also publishes
   owner=eshop in dl-status.tsv
```

### Files (all in `sd:/wiiu/wiiu-eshop/`)

| File | Written by | Deleted by | Content |
|---|---|---|---|
| `queue/q-<seq>.job` | the store | the runner, after done | one request, tab separated: `tid  version  to  install  keep  key_kind  key_hex  name  nonce` |
| `queue/next` | the store | — | the next sequence number; the store increments it |
| `dl-status.tsv` | the process that runs the job | — | one line: `owner  state  tid  version  to  install  keep  key_kind  key_hex  nonce  phase  got  total  igot  itotal  err  beat` |
| `dl-cancel` | the store | the runner | `<nonce> <tid>` |
| `dl.log` | the runner | — | one line per change: start, 25/50/75/100 %, install, error, resume |

`beat` is `OSGetSystemTime()` in milliseconds. Every write goes to `.tmp` and is renamed, so a power
cut cannot leave half a line. `name` is only for the notification text.

`queue/<seq>` sorts as text when the number is zero-padded, so the runner takes files in order.

## 3. The pieces

| # | Piece | Files | What it does | Size |
|---|---|---|---|---|
| 1 | Queue folder | new `src/nus/nus_queue.cpp/.h` | write, list, delete entry files; read `next`; read `dl-cancel`; refuse a bad line | 150 lines |
| 2 | Runner | new `src/bg_install.cpp/.h` | poll, check the beat, start the job, publish the status, notify, delete, next, resume | 200 lines |
| 3 | Hooks | `src/main.cpp` | start the runner in the Menu; on `ON_ACQUIRED_FOREGROUND`, turn a killed eShop job into a resume entry | 40 lines |
| 4 | Publishing and endpoints | `src/nus/nus_api.cpp` | the eShop publishes `owner=eshop` every 2 s while its job runs; `/nus/download?queue=1`; `/nus/queue`; `/nus/queue_cancel`; `/nus/status` merges the file | 110 lines |
| 5 | Setting | `src/config.h`, `src/main.cpp`, `src/i18n.cpp` | `background=1` in `wiiu-eshop.ini` and a switch in the Aroma config menu | 20 lines |
| 6 | Store UI | `shop/ninja/js/eshop.js` | queue when the switch is on; queue list on **Downloads → Download status**; the live bar reads the Menu job | 100 lines |
| 7 | Text | `shop/ninja/js/i18n.js` | about 8 strings in the 8 languages | 80 lines |
| 8 | Version | `src/main.cpp`, `INITIALIZE_PLUGIN()` | the log line still says `v1.5.16`; set it to the new version | 1 line |
| 9 | Docs | this file; a link from the research plan. The README gets a line only when the feature ships | | |

No change to `nus_job.cpp`, `nus_install.cpp`, `nus_net.cpp`, `nus_ticket.cpp`, `nus_tmd.cpp`.
Only NUS entries (`"dest": "nus"`) use the queue. SD file downloads (`/dl`) stay short and stay in
the eShop.

## 4. Order

**Phase 0 — prove the Menu can do a job (half a day, ~40 lines).**
One hidden item in the Aroma config menu: **Test: background install**, with a small title ID
built in. It calls `nus_job_start()` from the Menu process. This answers the one unknown the whole
plan rests on: MCP, sockets, the SD card and the title key from the Menu process. Run T0 and T1
below. **If they fail, stop: route I as designed is not possible, and the report says why.**

**Phase 1 — finish a job after the eShop closes (1–2 days, ~150 lines).**
Pieces 1, 2, 3, and the status publishing in piece 4. No new UI and no new setting: the store keeps
its download button. When the eShop closes with a job running, the Menu sees the last
`owner=eshop` status, writes one `q-*.job` file, and the runner finishes the download and install.
Tests T2–T5, T7, T9. **This is the answer to "just background install".**

**Phase 2 — an explicit queue (2–3 days).**
Pieces 5, 6, 7, and the queue endpoints in piece 4. A switch: "Keep downloading after I close the
eShop". With it on, every NUS download becomes a queue entry and the user can close the store at
once. Queue list, cancel, the live bar. Tests T6, T8, T10.

**Phase 3 — robustness (1–2 days).**
One retry after a network error; free-space check before a job starts; a **Remove** button for a
title left half-installed by a power cut (`nus_uninstall_title()` exists, nothing calls it yet);
a clear state after a forced shutdown. Test T9 again.

**Phase 4 — optional Menu channel (2–3 days).**
A small `.wuhb` installed with `homebrew_on_menu_plugin` that shows the queue and offers cancel.
It must **only** display and control: the runner stays in the plugin, so a broken channel can never
stop downloads. Drop this phase if Phase 0 shows that the Menu process pauses in the background:
the channel cannot fix that.

Build check after every phase: `scripts/build-wsl.sh` compiles.

## 5. What to test on the console, in this order

| Test | What to do | What it proves |
|---|---|---|
| **T0** | Phase 0 item: start a small NUS title (~50 MB demo) from the Menu, eShop never opened | MCP install, sockets, SD and the title key work in the Menu process |
| T1 | The same, to USB, and to NAND | both targets work from the Menu process |
| T2 | Start a download in the store, close the eShop at ~30 % | the Menu resumes it to the end (the Phase 1 goal) |
| T3 | Queue a title, open the eShop, watch `dl-status.tsv` grow | the Menu thread keeps running while the applet is in front |
| T4 | Start a download, then start a game | the job continues while a game runs |
| T5 | Pull the power at ~50 %, boot again | the queue entry survives and the job resumes; size and version are correct |
| T6 | Queue three titles | one at a time, in order, no overlap |
| T7 | Cancel from the store | the runner stops within one chunk and the entry is gone |
| T8 | Finish a job, reopen the store | **Download status** shows "done" and the queue is empty |
| T9 | Turn the console off during the MCP install step | the next boot shows a clear state, not a silent failure |
| T10 | Start a store job, then queue a second title in the same session | the runner waits for the fresh beat: never two jobs at once |

Watch `sd:/wiiu/wiiu-eshop/wiiu-eshop.log` (the Menu lines) and `dl.log`.

## 6. Risks, and what decides them

| Risk | Decided by | If it goes wrong |
|---|---|---|
| The Menu process pauses while an applet or a game is in front | T3, T4 | downloads run only while the Menu is in front; the doc says so, and Phase 4 is dropped |
| Installing to USB while a game runs from that same USB drive | T4 with a USB game | MCP and the game fight over the drive; the plan pauses the queue while a USB title is open |
| Sleep mode stops the network | T3 / T4 with sleep | the entry survives and resumes on wake; the store shows a note |
| Power loss during the install step | T9 | an incomplete title stays on the console; Phase 3 adds a Remove button |
| NAND or USB is full | free-space check in Phase 3 | the job stops before it starts, with the size shown |
| A job dies with the plugin, not the console | design | a plugin update is a **manual** `.wps` copy and a reboot in this build (`WIIUESHOP_NUS_BUILD` refuses staged updates); the entry survives and resumes |

## 7. Effort

| Part | Time |
|---|---|
| Phase 0 | half a day |
| Phase 1 (the goal) | 1–2 days |
| Phase 2 (queue + UI) | 2–3 days |
| Phase 3 (robustness) | 1–2 days |
| Phase 4 (optional channel) | 2–3 days |
| Console tests | 1 day |

Phase 0 and Phase 1, with the tests: about three days. The full plan without the channel: about two
weeks.

## 8. Out of scope

- Download Management, tickets, Pretendo: see the research plan.
- Downloads while the console is off.
- Non-NUS content.
- A second store, a second server, or any change to the eShop page.
