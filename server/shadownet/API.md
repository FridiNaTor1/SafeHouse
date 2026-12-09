# ShadowNet API (v1)

ShadowNet is SafeHouse's optional online service: accounts (ThiefTag, email, password, country), Cross-Saves
(one cloud save per game), speedrun leaderboards for every game, Bentley's Hackpack's per-stage score boards, and
trophies (Bentley's Hackpack, Sly 4).
This document is for the client integration (launcher + games, every platform). The machine-readable schema is served
at `GET /v1/openapi.json`.

- **Base URL:** `https://master.thiefrush.fo/shadownet` (every path below is relative to it, e.g.
  `https://master.thiefrush.fo/shadownet/v1/auth/login`).
- **Transport:** HTTPS only, JSON bodies (`Content-Type: application/json`, UTF-8). No cookies, no CORS (native clients).
- **Times** are UNIX seconds (UTC). **Speedrun values** are milliseconds. **Scores** are integers.
- **Games:** `sly1`, `sly2`, `sly3`, `hackpack`, `sly4`.

## Headers on every request

| Header | Value |
|---|---|
| `X-ShadowNet-App-Key` | The official-build app key (see "Official builds"). Missing/wrong: `401 app_key_invalid`. |
| `X-ShadowNet-Client` | Recommended, informational: `SafeHouse/<version> (<platform>; <game or launcher>)`. |
| `Authorization` | `Bearer <access_token>` on endpoints marked **auth**. |

Endpoints marked **verified** additionally need a verified email address (`403 email_unverified` otherwise).
Admin endpoints need an admin account (`403 forbidden`).

## Errors

Every error is JSON:

```json
{"error": {"code": "save_conflict", "message": "Human-readable English text", "...": "optional extra fields"}}
```

Clients switch on `code` (stable) and may show `message`. Common codes: `invalid_request` (malformed body; `fields`
lists the problems), `app_key_invalid`, `unauthorized`, `token_invalid` (refresh and retry once), `banned` (`reason`,
`banned_until`), `rate_limited` (429, honour `Retry-After`), `internal_error`.

## Sessions and tokens

Sign-in (and register) returns:

```json
{"access_token": "...", "token_type": "Bearer", "expires_in": 900,
 "refresh_token": "...", "refresh_expires_in": 2592000,
 "account": { "...": "Account" }}
```

- The **access token** lives 15 minutes. On `401 token_invalid`, call `/v1/auth/refresh` once and retry.
- The **refresh token** lives 30 days and is **single-use**: every refresh returns a new pair; store the new refresh
  token at once (atomically replace the old one). Presenting an already-used refresh token ends the whole session
  (`401 refresh_reused`) — that is the theft detection, so never retry a refresh with the same token after it succeeded.
- Store the refresh token in the platform's secure storage where one exists (Keychain, Android Keystore, Windows DPAPI /
  Credential Manager, libsecret); otherwise in the user's config dir with 0600 permissions. Never log tokens.
- Banning an account, a password change/reset and `logout-all` end sessions; the client then gets `401` on refresh and
  shows the sign-in screen (a banned account gets the ban `reason` from `/v1/auth/login`).

**Account** object:

```json
{"id": 1, "thieftag": "FridiNaTor", "email": "user@example.com", "email_verified": true,
 "country": "FO", "country_name": "Faroe Islands", "flag": "🇫🇴", "role": "user", "created_at": 1796087984}
```

## Reference data

### `GET /v1/countries`
All 249 ISO 3166-1 countries/territories: `{"countries": [{"code": "FO", "name": "Faroe Islands", "flag": "🇫🇴"}, ...]}`.
`flag` is the emoji (regional-indicator pair). Game fonts usually have no emoji: render flags from a bundled image set
keyed by the lowercase code instead (e.g. the MIT-licensed `flag-icons` set: `fo.svg`), falling back to the code.

### `GET /v1/games`
```json
{"games": [{"id": "sly2", "name": "Sly 2: Band of Thieves",
            "boards": [{"id": "sly2.any", "game": "sly2", "kind": "speedrun", "title": "Any%", "order": "asc",
                        "min_value": 2400000, "max_value": 360000000, "active": true}]},
           {"id": "hackpack", "name": "Bentley's Hackpack", "boards": [], "arcades": [{"id": "AlterEgo", "name": "Alter Ego"}]}],
 "platforms": ["linux", "windows", "macos", "android", "ios", "switch", "quest", "steamframe", "steamdeck", "other"],
 "save_max_bytes": 4194304}
```

### `GET /v1/health` (no app key)
`{"ok": true, "service": "shadownet", "version": "1.0.0", "time": 1796087930, "app_key_required": true}`

## Accounts

### `POST /v1/auth/register` → 201 + session
```json
{"thieftag": "SlyFan", "email": "me@example.com", "password": "at least 8 chars", "country": "FO", "device": "Steam Deck"}
```
Rules: ThiefTag 3–16 chars `[A-Za-z0-9_.-]`, starts with a letter/digit, unique ignoring case, some names reserved;
password 8–256 chars, not equal to the ThiefTag/email; country = ISO alpha-2 code. Returns a session for an
**unverified** account and emails a 6-digit code + link. Errors: `invalid_thieftag`, `thieftag_reserved`,
`thieftag_taken` (409), `invalid_email`, `email_taken` (409), `weak_password`, `invalid_country`, `rate_limited`
(5 registrations per IP per hour). Accounts never verified are deleted after 7 days.

### `POST /v1/auth/verify-email` (auth) `{"code": "123456"}` → `{"account": {...}}`
`400 code_invalid` (with `attempts_left`); 5 wrong tries burn the code. The emailed link
(`/v1/auth/verify-email/link?token=...`) verifies in a browser instead. Codes expire after 30 minutes.

### `POST /v1/auth/resend-verification` (auth) → 202
3 per hour. `409 already_verified`.

### `POST /v1/auth/login` `{"login": "ThiefTag or email", "password": "...", "device": "optional name"}` → session
`401 invalid_credentials`, `403 banned` (`reason`, `banned_until` or null = permanent), `429 rate_limited`
(30 tries per IP per 15 min; 10 failures per account per 15 min).

### `POST /v1/auth/refresh` `{"refresh_token": "..."}` → new session pair + `account`
`401 refresh_invalid` / `refresh_reused` → sign in again.

### `POST /v1/auth/logout` (auth) → 204 — ends this session. `POST /v1/auth/logout-all` (auth) → 204 — every session.

### Forgotten password
1. `POST /v1/auth/forgot-password` `{"email": "..."}` → always `202` (does not reveal whether the address exists).
   The mail has a 6-digit code and a browser link; both expire after 30 minutes.
2. In the client: `POST /v1/auth/reset-password` `{"email": "...", "code": "123456", "new_password": "..."}` →
   `{"reset": true}` (or `{"token": "<from the link>", "new_password": "..."}`). In a browser the link shows a form.
   A reset verifies the email and ends every session; sign in again. Errors: `code_invalid`, `weak_password`
   (the code stays usable after `weak_password`).

### `GET /v1/account` (auth) → `{"account": {...}}`

### `PATCH /v1/account` (auth) `{"country": "IS", "thieftag": "NewTag"}` (both optional) → `{"account": {...}}`
ThiefTag changes: 3 per day; `thieftag_taken`.

### `POST /v1/account/password` (auth) `{"current_password": "...", "new_password": "..."}` → `{"changed": true}`
Ends the other sessions. `403 wrong_password`.

### Email change
`POST /v1/account/email` (auth) `{"new_email": "...", "password": "..."}` → 202, code sent to the new address;
then `POST /v1/account/email/confirm` (auth) `{"code": "123456"}` → `{"account": {...}}` (the old address gets a notice).

### `GET /v1/account/export` (auth)
GDPR data export: the account row (no password hash), sessions, save metadata, leaderboard entries, trophies.

### `POST /v1/account/delete` (auth) `{"password": "..."}` → 204
Deletes the account and everything stored for it (saves, entries, trophies, sessions) immediately. Confirm in the UI first.

## Cross-Saves (one save per game)

**SaveMeta** object:
```json
{"game": "sly2", "revision": 3, "size": 18432, "sha256": "<hex>",
 "summary": "Episode 4: Jailbreak - 52%", "progress": {"percent": 52, "episode": 4, "bottles": 210},
 "safehouse_version": "0.3.153", "platform": "linux", "client_saved_at": 1796000000, "uploaded_at": 1796087000}
```

- `GET /v1/saves` (auth) → `{"saves": [SaveMeta...], "max_bytes": 4194304}`
- `GET /v1/saves/{game}` (auth) → `{"save": SaveMeta}`; `404 no_save`
- `GET /v1/saves/{game}/data` (auth) → the raw bytes (`application/octet-stream`), headers `X-ShadowNet-Revision`,
  `X-ShadowNet-SHA256` (verify before writing the local save; keep a backup of the save being replaced).
- `PUT /v1/saves/{game}` (**verified**) → `{"save": SaveMeta}`
  ```json
  {"data_base64": "...", "sha256": "<hex of the raw bytes>", "summary": "<= 200 chars",
   "progress": {"any": "small JSON object <= 4 KiB"}, "safehouse_version": "0.3.153", "platform": "linux",
   "client_saved_at": 1796000000, "replace_revision": 3}
  ```
  `replace_revision` is how the overwrite warning works: first `GET /v1/saves/{game}`; if a cloud save exists, show its
  `summary` / `progress` / `uploaded_at` / `platform` / version and ask; then upload with `replace_revision` = the
  revision the player saw (`0` = "there was no cloud save"). If the cloud save changed in between, the server answers
  `409 save_conflict` with `current` (the new SaveMeta) — ask again. Omitting `replace_revision` overwrites
  unconditionally (avoid). Errors: `save_too_large` (413; 4 MiB raw per save by default), `checksum_mismatch`,
  `invalid_data`, `invalid_version`, `invalid_platform`, `unknown_game`, `rate_limited` (60 uploads per hour).
- `DELETE /v1/saves/{game}` (auth) → 204

`progress` is free-form per game; suggested fields: `percent`, plus e.g. Sly 1 `keys` / `bosses`, Sly 2/3 `episode` /
`bottles`, Hackpack `coins` / `stages`, Sly 4 `episode`. Clients show `summary` and may use known fields.

## Trophies (Bentley's Hackpack, Sly 4)

Each game keeps its trophies in a local file next to its saves and works fully offline; signed in, it syncs that set
with the account. The account's set per game **only grows**: an upload is merged into what the server has (union by
trophy id, per trophy the earliest unlock time), so devices can upload in any order, repeat an upload after a lost
answer, or upload at the same time, and no earned trophy is ever lost. Trophies are cosmetic: Debug mode and mods do
not block them (unlike leaderboard entries). Signed in is enough (no verified email needed).

Trophy ids are the original PS3 set's (`hackpack`: NPWR04194_00, ids 0..14, no platinum; `sly4`: NPWR03581_00,
ids 0..49, id 0 = the platinum). `GET /v1/games` lists the set size as `trophies` for the games that have one.

**TrophySet** object: `{"game": "hackpack", "count": 15, "trophies": [{"id": 3, "unlocked_at": 1796000000, "platform": "linux"}]}`
(`platform`: where the kept, earliest unlock came from).

- `GET /v1/trophies` (auth) → `{"games": [TrophySet...]}` (every trophy game; the launcher's Trophies tab)
- `GET /v1/trophies/{game}` (auth) → TrophySet
- `PUT /v1/trophies/{game}` (auth) → TrophySet (the merged set)
  ```json
  {"trophies": [{"id": 3, "unlocked_at": 1796000000}], "safehouse_version": "0.3.153", "platform": "linux"}
  ```
  Upload the whole local set (at most 256 entries); the answer is the union, which the client writes back to its local
  file (merging again, so a trophy earned meanwhile stays). An `unlocked_at` before 2026 or more than a day in the
  future is stored as the upload time. Errors: `unknown_game` (404: no trophies for that game), `invalid_request`
  (an id outside the set; `fields`), `invalid_version`, `invalid_platform`, `rate_limited` (240 uploads per hour).

Client behaviour: sync (PUT the local set) when the game starts signed in, after every unlock (queued while offline:
the local file keeps a `dirty` flag and the next start / unlock / sign-in retries), and when the launcher signs in.

## Leaderboards

**Board** object: `{"id", "game", "kind": "speedrun"|"score", "title", "order": "asc"|"desc", "min_value", "max_value", "active"}`.
Speedrun boards rank lower times first; score boards higher scores first. Each account appears once per board with its
best entry (equal values share a `rank`; the earlier run is listed first).

Board ids: speedruns `<game>.<category>` (`sly1.any`, `sly1.100`, `sly1.all-keys`, `sly2.any`, `sly2.100`,
`sly3.any`, `sly3.100`, `hackpack.any`, `hackpack.100`, `sly4.any`, `sly4.100`; admins can add more — list them from
`/v1/games`). Hackpack stage boards: `hackpack.<Arcade>.<Stage>` with Arcade `SparkRunner` | `SystemCracker` |
`AlterEgo` and Stage the stage's level name as the local board keys it (`games[i].level` in
`Bentley-Release/game/arcade.cpp`, e.g. `AlterEgoA`). A stage board is created by its first valid score (at most 24
per arcade).

- `GET /v1/boards?game=sly2` → `{"boards": [Board...]}`
- `GET /v1/boards/{id}?offset=0&limit=50&platform=linux&version=0.3.153` (filters optional, limit <= 100) →
  ```json
  {"board": {"...": "Board"}, "total": 2, "offset": 0,
   "entries": [{"rank": 1, "entry_id": 17, "thieftag": "Carmelita", "country": "US", "flag": "🇺🇸",
                "value": 5400000, "safehouse_version": "0.3.153", "platform": "windows",
                "proof_url": "https://youtu.be/...", "created_at": 1796087000}]}
  ```
- `GET /v1/boards/{id}/me` (**verified**) → `{"board": {...}, "best": Entry|null}` (with the account's rank)
- `POST /v1/boards/{id}/entries` (**verified**) → 201
  ```json
  {"value": 5400000, "safehouse_version": "0.3.153", "platform": "linux",
   "debug_mode": false, "mods_active": false, "mods": [],
   "proof_url": "https://... (optional)", "details": {"splits": [61234, 130000]}}
  ```
  → `{"entry_id": 18, "personal_best": true, "previous_best": 5600000, "best": Entry, "board": Board}`.
  Refusals: `422 cheat_flags` (Debug mode on, any mod active, or `mods` non-empty — the client must report these
  truthfully and should not offer the upload then), `422 implausible` (outside `[min_value, max_value]`: a speedrun
  faster than the board's minimum, a score above the stage maximum; logged for admins), `404 unknown_board`,
  `rate_limited` (120 per hour). `details` (<= 2 KiB JSON) is stored for moderators.

## Admin (admin role)

| Request | Effect |
|---|---|
| `GET /v1/admin/accounts?q=&banned=&offset=&limit=` | Search by ThiefTag/email substring |
| `GET /v1/admin/accounts/{id}` | Account, sessions, saves metadata, last 200 entries (with client flags) |
| `POST /v1/admin/accounts/{id}/ban` `{"reason": "...", "days": 7}` | Ban (omit `days` = permanent); signs out everywhere; entries hidden while banned |
| `POST /v1/admin/accounts/{id}/unban` | Lift a ban |
| `PUT /v1/admin/accounts/{id}/email` `{"email": "...", "verified": true}` | Change an account's email |
| `DELETE /v1/admin/entries/{entry_id}` | Delete one leaderboard entry |
| `DELETE /v1/admin/boards/{id}/entries[?account_id=]` | Clear a board (or one account's entries on it) |
| `DELETE /v1/admin/boards/{id}` | Delete a board with its entries |
| `GET /v1/admin/boards` | Every board, inactive ones too |
| `PUT /v1/admin/boards/{id}` `{"game", "kind", "title", "min_value", "max_value", "active"}` | Create/update a board and its plausibility limits; `active: false` closes it |
| `GET /v1/admin/audit?offset=&limit=` | Audit log (admin actions, implausible submissions, refresh-token reuse, resets) |

Admins cannot be banned through the API; the last admin cannot delete their account.

## Official builds (app key)

Requests must carry `X-ShadowNet-App-Key`. The key exists only on the server (`/etc/shadownet/shadownet.env`) and as
the GitHub Actions secret `SHADOWNET_APP_KEY`. Recommended build wiring (client side):

- CMake reads it from the environment at configure time (`$ENV{SHADOWNET_APP_KEY}`) and generates a header into the
  build dir (never the source tree), with the key split/XOR-ed so it is not one plain string in the binary. If it is
  empty, the build defines `SHADOWNET_ENABLED 0`: it builds and runs normally and the ShadowNet UI says "ShadowNet is
  only available in official SafeHouse builds" — forks and local builds need no secret.
- In the workflows: `env: SHADOWNET_APP_KEY: ${{ secrets.SHADOWNET_APP_KEY }}` on the configure step. GitHub does not
  give secrets to workflows run for pull requests from forks, so those builds simply have ShadowNet disabled.
- Never print it in logs (GitHub masks it, but avoid `set -x` around it).

**Limits, honestly:** a key shipped in released binaries can be extracted by anyone determined (strings, a debugger,
a TLS-intercepting proxy on their own machine), so it only keeps casual forks and scripts out; it is not
authentication. The real protections are server-side: per-user accounts with short-lived tokens, email verification
before saves and leaderboards, rate limits (nginx per IP plus per account in the service), plausibility limits per
board, the audit log, and bans. Keys can be rotated with overlap: `deploy/set-app-key.sh --add` on the server, ship
new builds, later remove the old key.

## Client behaviour checklist

- ShadowNet is optional: every game works offline/signed-out; network failures never block play.
- Run requests off the game thread; time out after ~15 s; show `message` on errors.
- Do not offer leaderboard submission while Debug mode or mods are active (the server refuses anyway).
- A Cross-Save download replaces the local save only after the player confirms and the SHA-256 matches; keep a backup.
- Sign-out deletes the stored tokens; account deletion asks for the password and explains it is permanent.
