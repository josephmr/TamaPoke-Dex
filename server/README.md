# TamaPoke online Pokédex server

Receives each board's Pokédex and serves a shareable page for it at
`/d/<code>`. SvelteKit (`adapter-node`) + SQLite, in one container.

## Deploy on Dokploy

1. **Create an Application** from this repository. Set **Build Type** to
   *Dockerfile* and **Build Path** to `server`.
2. **Add a volume** mounted at `/data`. The database lives there, so without a
   volume every redeploy starts empty.
3. **Set the environment:** `PUBLIC_BASE_URL=https://dex.your-domain` (the public
   origin, used to build share links).
4. **Add a domain** pointing at container port **3000** with HTTPS on. Dokploy's
   Traefik issues a Let's Encrypt certificate, or Cloudflare in front of it
   serves one from Google Trust Services or SSL.com. The firmware trusts all of
   those (`netca.h`); a certificate from any other CA needs its root added to
   `tools/gen_netca.py`.
5. **Point the firmware at it:** change `NET_DEFAULT_URL` in `netsync.h` before
   building, or per board with `SYNCURL https://dex.your-domain` on the serial
   console or the installer page.

The image runs the tests during its build, so a failing test fails the deploy.

The container trusts one hop of `X-Forwarded-For` (`ADDRESS_HEADER`,
`XFF_DEPTH=1`) because it sits behind Traefik. If you expose port 3000 directly,
unset both, or clients can pick their own address for the rate limit.

## What it stores

| table | what |
|---|---|
| `devices` | the board's MAC (never shown), `sha256` of its secret, its share code, trainer name, avatar, badges, medals, current creature, firmware, timestamps |
| `dex` | the caught and shiny bitmaps (1 bit per species) and the dex size they cover |
| `dex_events` | the timeline: one row per species (and per first shiny) with the time of the sync that first carried it |

**The timeline is worked out here, not on the board.** Each sync's merge knows
exactly which bits it added, and those are recorded with the server's clock. So
a time is when the board *synced* the species, which can trail the catch by
minutes to hours (an auto-sync waits for the panel to dim, at least 15 minutes
apart). Everything in a device's FIRST sync is a *baseline* (`baseline = 1`):
it was caught before syncing, on dates nobody knows, and the page shows it as
one group rather than inventing a date. Devices that existed before the
timeline was added were given the same baseline by a one-off migration
(`PRAGMA user_version` 1).

No Wi-Fi details ever reach the server, and no player account exists: the share
code is the only way to find a Pokédex. Pages are marked `noindex`.

## API

`POST /api/v1/sync`, with headers `X-Device-Id: <12 hex>` and
`Authorization: Bearer <32 hex>`:

```json
{ "v": 1, "fw": "3.14", "dexCount": 809,
  "caught": "<base64, ceil(dexCount/8) bytes>", "shiny": "<base64>",
  "trainer": "ASH", "avatar": 2, "medals": 5,
  "badges": [{ "easy": 63, "hard": 3 }],
  "pet": { "dex": 6, "level": 42, "shiny": false, "nick": "BLAZE" } }
```

The reply is `{ "shareCode": "K7QM-2XRA", "url": "...", "caughtCount": 82, "shinyCount": 2 }`.

- **Identity.** The first sync from an id registers it and stores the hash of its
  secret. Later syncs must present the same secret, or they get **401**.
- **Merge.** Bitmaps and badges are OR'd into what is stored, so nothing is ever
  removed. A bigger `dexCount` widens the stored bitmap; a smaller one leaves it.
- **Limits.** Bodies over 4 KB get **413**; malformed ones **400**. Each client
  address may make 30 requests a minute, and each authenticated device 4 a
  minute (**429** with `Retry-After`).

`POST /api/v1/relink` (same headers, body ignored) issues a new share code; the
old link stops working.

`GET /api/v1/trainers?codes=K7QM-2XRA,ABCD-EFGH` (at most 6) returns
`[{ "code", "trainer", "pet": { "dex", "shiny" } | null }]` for the codes it
knows, in the order asked. It feeds the pages' "Recently viewed" strip: the
browser stores only the codes it has viewed (`localStorage` `tamapoke.recent`)
and asks here every time, so a rename or a new creature shows at once, and a
relinked code drops out of the list.

## Admin

Inside the container (Dokploy: the application's *Terminal*):

```bash
node scripts/admin.js list                   # devices, codes, counts, last sync
node scripts/admin.js reset-secret <id|code> # the next sync adopts a new secret
node scripts/admin.js rotate-code <id|code>  # new share link
node scripts/admin.js delete <id|code>
```

`reset-secret` is the recovery for a board whose flash was fully erased: it made
a new secret on its next boot, and the server refuses it until the old one is
cleared.

## Develop

```bash
npm install
npm test            # vitest: identity, merge, validation
npm run dev         # http://localhost:5173
```

Then `SYNCURL http://<your-machine>:5173` on a board (or the emulator, whose
transport really POSTs with curl), and `SYNC`.

The page's species names, regions, ladders and sprite sheet come from the
firmware's own tables. After a dex expansion, regenerate them:

```bash
python3 tools/export_web_dex.py   # writes server/static/dex/{dex.json,sheet.png,badges.png}
```

The sprites are the PMD SpriteCollab art (CC BY-NC 4.0), the same thumbnails
the board's Pokédex shows. The badges are the board's own `badges.h` art
(SteGriff/pokemon-badges, CC BY 3.0, and MarillTachiquin's Kalos set). Both
credits are in every page's footer and must stay there.
