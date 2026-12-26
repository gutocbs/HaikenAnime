# Crunchyroll Playback Plugin Design

**Date:** 2026-12-21
**Status:** Superseded by `2026-12-25-crunchyroll-rs-plugin-design.md`

## 1. Purpose

Add a Crunchyroll playback plugin to HaikenAnime so playback performed in a browser, television, phone, or
other Crunchyroll client can update the local recognition pipeline while HaikenAnime is running.

The integration uses Crunchyroll's private, undocumented API. It is read-only apart from authentication and
may require maintenance when Crunchyroll changes endpoints, client credentials, or response formats.

Success means:

- a selected Crunchyroll profile is monitored only while HaikenAnime is running;
- the current run starts from an in-memory baseline and never imports activity from while the app was closed;
- episodes, movies, and specials are reported with their original provider metadata;
- the HaikenAnime application, not the plugin, decides association and progress changes;
- either observed playback time or an explicit generic `markAsWatched` signal can complete recognition;
- existing mpv and Plex behavior remains equivalent;
- Crunchyroll failure never prevents the application from opening or closing.

## 2. Scope

### Included

- An incorporated `CrunchyrollPlugin` under `src/infrastructure/recognition/crunchyroll/`, registered by
  `RecognitionComposition` in the same way as the existing mpv and Plex plugins.
- Native Qt networking with an injectable HTTP boundary.
- Device-code authentication and refresh-token renewal.
- Selection of exactly one Crunchyroll profile.
- Polling of recent watch history and playheads.
- Recognition of episodes, movies, and specials.
- A generic playback-content contract and `markAsWatched = false` in playback snapshots.
- Persistence of raw provider metadata and unresolved content.
- Settings UI, focused automated tests, fixtures, and documentation.

### Excluded

- Dynamic loading from a plugins folder.
- A public plugin SDK or stable binary ABI.
- Moving mpv, Plex, or Crunchyroll into separate projects.
- Browser extensions or background operation after HaikenAnime exits.
- Importing activity that occurred while HaikenAnime was closed.
- Writing playheads, watch state, or history back to Crunchyroll.
- Fetching or playing Crunchyroll streams.

The later plugin-separation project will design loading and distribution boundaries. This work must not add
speculative loader abstractions. Crunchyroll-specific code remains isolated in its infrastructure directory.

## 3. Architectural Placement

The existing direction remains:

```text
Crunchyroll private API
    -> Crunchyroll HTTP client and authentication
    -> CrunchyrollPlugin
    -> IPlaybackObserver
    -> generic playback observation
    -> HaikenAnime association and progress decision
    -> recognition history
    -> local progress and AniList outbox
```

Crunchyroll endpoint paths, client identity, response DTOs, token handling, and polling rules stay inside
`infrastructure/recognition/crunchyroll`. Application and domain code know only generic playback content and
completion evidence.

`RecognitionComposition` owns the transport, API client, authentication service, and plugin. Construction
failure becomes a safe warning and does not abort application initialization.

## 4. Generic Playback Contract

### 4.1 Playback content

Introduce a generic playback-content value carrying the observation received from a provider:

- provider content ID;
- provider series and season IDs when available;
- kind: `Unknown`, `Episode`, `Movie`, or `Special`;
- series title and content title;
- optional season and episode numbers;
- optional duration;
- optional known HaikenAnime media ID, retained for the mpv path.

The plugin must not invent an episode number for a movie or special. HaikenAnime resolves the raw content to
its library and decides the effective progress operation. Existing mpv and Plex event construction is adapted
mechanically to the generic value without changing observable behavior.

### 4.2 Completion evidence

Append a defaulted field to `PlaybackSnapshot`:

```cpp
bool markAsWatched = false;
```

Semantics:

- omission and `false` mean no explicit completion evidence;
- `true` asks the application to evaluate the current content as watched immediately;
- it never lowers or undoes progress;
- repeated `true` updates for the same session and content are idempotent;
- the existing continuous-time threshold remains independent;
- reaching either condition completes the observation once.

mpv and Plex do not need to set the new field and retain the default behavior.

### 4.3 Resolution and uncertain content

The application converts generic playback content into a resolved progress target when it can associate the
content safely. If association fails, the recognition is stored as `Uncertain` with the raw provider metadata
and remains available for correction or ignore, as today.

The persistence model therefore separates:

1. raw observed content;
2. automatic association, when present;
3. manual correction, when present.

## 5. Authentication and Profiles

### 5.1 Device-code flow

The settings screen starts a device-code login, opens the Crunchyroll activation page, and displays the code,
expiration, and current state. Polling the token endpoint is asynchronous and honors the interval and status
returned by the service.

After authorization:

- the refresh token is stored only through `IPluginSecretStore` in Windows Credential Manager;
- password, device code, access token, refresh token, and authorization headers are never logged;
- non-secret account data remains in memory unless required as an ordinary setting;
- disconnect removes the stored token, stops polling, and clears runtime state.

The compiled client identity is isolated in the Crunchyroll infrastructure. It is not downloaded dynamically
from a community service. If invalidated upstream, the plugin requires an application update.

### 5.2 Profile selection

The plugin lists the authenticated account's profiles and requires exactly one selected profile. The selected
profile ID is an ordinary persisted plugin setting. Activity from every other profile is ignored.

The settings system gains a single-choice `ProfileSelection` capability, separate from Plex's multi-user
selection. Because dynamic plugins are out of scope, the current controller receives the minimum
Crunchyroll-specific account services required for connection and profile actions; no general action SDK is
introduced in this work.

## 6. Runtime Behavior

### 6.1 Settings

The Crunchyroll schema contains:

- `pollSeconds`: number, default 60, minimum 30, maximum 300;
- `profileId`: selected through the profile UI, never entered manually.

The plugin also exposes browser authentication and connection-test capabilities.

### 6.2 Baseline

On startup, the plugin remains idle unless a token and selected profile are available. The first valid history
and playhead response forms an in-memory baseline and emits no recognition events.

An error or invalid response must not create an empty baseline. Every new application run creates a new
baseline; no cursor is persisted between runs.

### 6.3 Polling

Each successful cycle:

1. reads the first 50 recent history items;
2. reads playheads for recent or currently tracked items;
3. requests CMS metadata only when required fields are missing;
4. validates the complete response before replacing the last valid state;
5. compares entries by stable provider content ID.

The integration performs no remote mutations.

### 6.4 Sessions

A local session identity combines selected profile, logical content ID, and a runtime playback generation.
A new generation begins when content appears after the baseline, its playhead restarts, or an ended session
later advances again.

State inference is:

- advancing playhead: `Playing`;
- unchanged playhead: `Paused`;
- another content item begins advancing: prior session is `Replaced`;
- a new completed state: emit `markAsWatched=true`, then end the session;
- ten minutes without activity: session is `Closed`;
- network failure: preserve state and emit no pause or stop.

For a baseline entry already marked fully watched, the plugin emits no immediate completion. A later replay
may still complete through observed time. A new item that first appears completed, or an existing item that
transitions from incomplete to complete, emits `markAsWatched=true`.

Time evidence and explicit completion converge on the same one-shot completion path. Audio, subtitle, or
version changes do not create duplicate recognition when they identify the same logical content.

### 6.5 Failure handling

- Transient failures retain the last valid baseline and tracked sessions.
- Retry delay grows progressively to at most five minutes.
- Authentication renewal is attempted once before requiring reconnection.
- `401`/`403`, `429`, timeout, unavailable service, and incompatible responses remain distinct safe errors.
- Invalid or partial payloads are never interpreted as an empty history.
- `stop()` invalidates scheduled work and ignores late callbacks.

## 7. Persistence

Create a new migration; never edit migration 025 or any other existing migration. The new migration must:

- preserve all existing recognition records;
- add raw provider content identifiers, kind, titles, and optional reported numbering;
- permit an uncertain record without a resolved episode target;
- retain automatic association and manual correction separately;
- preserve existing uniqueness and idempotency guarantees;
- update `tests/fixtures/sqlite/migrated-schema.txt`.

Repository queries and restoration validation must distinguish malformed rows from valid unresolved content.

## 8. Settings Experience

For Crunchyroll, the settings screen provides:

- Connect, Disconnect, and Test Connection;
- activation URL, device code, expiry, and authorization status;
- Load Profiles and single-profile selection;
- polling interval;
- safe error and success messages.

Test Connection validates the token, selected profile, and read access to history without modifying remote
state. A removed or inaccessible selected profile leaves the plugin idle and tells the user to select again.

## 9. Security and Privacy

- Store refresh tokens only in Credential Manager.
- Never persist access tokens or device codes in SQLite.
- Never log tokens, cookies, authorization headers, device codes, raw response bodies, or profile names.
- Log only safe operation category, response category or HTTP status, and retry state.
- Treat all API payloads as untrusted and validate types, ranges, required identity, and pagination.
- Keep authentication and content requests on expected Crunchyroll HTTPS hosts.
- Do not follow a redirect that would carry authorization to another host.

Community references used to validate feasibility as of 2026-12-21 include:

- `crunchyroll-rs` device authentication and profile support:
  <https://docs.rs/crunchyroll-rs/latest/crunchyroll_rs/crunchyroll/struct.Crunchyroll.html>
- private endpoint mapping for authentication, profiles, history, and playheads:
  <https://github.com/PD-Codes/crunchyroll-api/blob/main/src/crunchyroll_api/endpoints.py>
- playhead fields including `fully_watched` and `last_modified`:
  <https://docs.rs/crunchyroll-rs/latest/crunchyroll_rs/media/struct.PlayheadInformation.html>

These are implementation references, not compatibility guarantees or dependencies.

## 10. Test Strategy

All network and player behavior uses fake transports and sanitized fixtures. No automated test uses a real
Crunchyroll account.

### Characterization

Before changing the generic contract, characterize mpv and Plex session start, update, stop, association,
time threshold, history, deduplication, and uncertain outcomes. Their adapted implementations must retain the
same results.

### Domain and application

Cover default-false `markAsWatched`, explicit completion, time completion, convergence of both evidence
sources, repeated events, generic episodes/movies/specials, unresolved content, correction, and idempotency.

### Authentication and API

Cover device-code pending/success/denial/expiry, refresh, rejected tokens, profile listing and removal,
history pagination, playhead parsing, incomplete payloads, HTTP failure categories, retry guidance, and secret
redaction.

### Plugin state

Cover baseline suppression, new completed content, incomplete-to-complete transition, replay of already
completed content, advance/pause/resume/replacement/inactivity, logical-version deduplication, transient
failure preservation, backoff recovery, and late callbacks after stop.

### Persistence and presentation

Cover migration from the existing schema, round-trip of raw content, unresolved records, manual correction,
settings fields, device-code state, single-profile selection, connection actions, composition failure, and QML
screen loading without warnings.

Focused isolated tests may be executed during implementation. Do not run a full project build or the complete
test suite. When broad validation becomes necessary, stop and ask the reviewer to run the applicable
`scripts/validate.ps1` command and provide its result or `LastTest.log`.

## 11. Documentation

The implementation updates in the same work:

- `SERVICE.md`, especially recognition flow, composition, persistence, security, and tests;
- `docs/plugins/README.md`, including the generic content and `markAsWatched` contract;
- new `docs/plugins/crunchyroll.md`, documenting authentication, settings, polling, baseline, endpoints used,
  privacy, and private-API compatibility risk.
