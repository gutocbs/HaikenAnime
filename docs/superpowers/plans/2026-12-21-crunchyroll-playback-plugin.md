# Crunchyroll Playback Plugin Implementation Plan

> **Superseded:** do not execute. See `docs/superpowers/specs/2026-12-25-crunchyroll-rs-plugin-design.md`.

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add an incorporated Crunchyroll playback plugin that observes one selected profile while HaikenAnime runs and feeds episodes, movies, and specials into the generic recognition pipeline.

**Architecture:** Add generic raw playback content and default-false explicit completion evidence to the existing plugin contract, preserving mpv and Plex behavior. Implement the Crunchyroll private-API adapter, device authentication, polling state machine, settings UI, and composition behind infrastructure-specific classes; the application remains responsible for association, progress, history, and AniList outbox changes.

**Tech Stack:** C++20, Qt 6.8.3 Core/Network/QML/Sql, CMake/Ninja, Qt Test, SQLite migrations, Windows Credential Manager through `IPluginSecretStore`.

**Spec:** `docs/superpowers/specs/2026-12-21-crunchyroll-playback-plugin-design.md`

## Global Constraints

- Use Qt MinGW 6.8.3 from `C:/Qt/6.8.3/mingw_64` with `C:/Qt/Tools/mingw1310_64`; never mix MinGW and MSVC artifacts.
- Configure `build-mingw` with Ninja, explicit `gcc.exe`/`g++.exe`, `BUILD_TESTING=ON`, and Debug mode.
- Focused isolated test targets may be built and run; do not build the `HaikenAnime` target, run the complete test suite, or run a full project build.
- If broad validation becomes necessary, stop and ask the reviewer to run the applicable validation command and provide the result or `LastTest.log`.
- Use fake HTTP, fake players, temporary SQLite databases, and sanitized fixtures; automated tests never contact Crunchyroll.
- Never log or persist passwords, device codes, access tokens, refresh tokens, cookies, authorization headers, raw callback payloads, or raw response bodies.
- Do not edit existing migrations; add migration 027 and update `tests/fixtures/sqlite/migrated-schema.txt`.
- Keep Crunchyroll details under `src/infrastructure/recognition/crunchyroll/`; dynamic plugin loading and plugin extraction remain out of scope.
- Update `SERVICE.md` and plugin documentation in the same work.
- Use one explicit-file commit per task; preserve unrelated `AGENTS.md` and `docs/code-review/` changes.

## Review Focus

- A successful HTTP status with a missing or malformed `data` field must preserve the last valid baseline and sessions, not look like empty history; Task 4 adds the parser test and Task 6 adds the state-preservation test.
- A baseline item already fully watched that later restarts from a lower playhead must create a new timed generation without emitting immediate explicit completion; Task 6 tests this replay path.
- Dub, subtitle, or version variants for the same logical Crunchyroll content must not create duplicate recognition; Task 4 pins logical IDs and Task 6 pins session deduplication.
- A selected profile that is removed, inaccessible, or rejected during profile-scoped refresh must leave the plugin idle with a safe actionable error and must never fall back to another profile; Tasks 5 and 7 test this.
- A movie or unnumbered special that cannot be associated must persist as uncertain with raw metadata and remain correctable without an invented plugin episode; Tasks 2 and 3 test storage and application behavior.

---

### Task 1: Characterize Existing Playback Behavior

**Files:**
- Modify: `tests/unit/MpvPluginTests.cpp`
- Modify: `tests/unit/PlexPluginTests.cpp`
- Modify: `tests/unit/EpisodeRecognitionServiceTests.cpp`
- Modify: `tests/unit/RecognitionHistoryServiceTests.cpp`

**Interfaces:**
- Consumes: current `IPlaybackPlugin`, `IPlaybackObserver`, `EpisodeCandidate`, and recognition-history contracts.
- Produces: regression tests that later contract changes must continue to pass unchanged in meaning.

- [ ] **Step 1: Add characterization cases before production changes**

Add tests asserting: mpv and Plex report the same session identity and episode metadata they report today; three minutes of eligible playback records one result; an unknown title remains uncertain; repeated completion does not apply progress twice; and stopping below the threshold records nothing.

- [ ] **Step 2: Configure the focused MinGW build directory if it does not exist**

Run:

```powershell
cmake -S . -B build-mingw -G Ninja -DCMAKE_C_COMPILER=C:/Qt/Tools/mingw1310_64/bin/gcc.exe -DCMAKE_CXX_COMPILER=C:/Qt/Tools/mingw1310_64/bin/g++.exe -DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/mingw_64 -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Debug
```

Expected: configure succeeds and `Qt6_DIR` in `build-mingw/CMakeCache.txt` contains `mingw_64`.

- [ ] **Step 3: Run only the characterization suites**

Run:

```powershell
cmake --build build-mingw --target MpvPluginTests PlexPluginTests EpisodeRecognitionServiceTests RecognitionHistoryServiceTests --parallel
ctest --test-dir build-mingw -R '^(MpvPluginTests|PlexPluginTests|EpisodeRecognitionServiceTests|RecognitionHistoryServiceTests)$' --output-on-failure
```

Expected: four focused suites pass before refactoring.

- [ ] **Step 4: Commit the characterization tests**

```powershell
git add tests/unit/MpvPluginTests.cpp tests/unit/PlexPluginTests.cpp tests/unit/EpisodeRecognitionServiceTests.cpp tests/unit/RecognitionHistoryServiceTests.cpp
git commit -m "test: characterize playback recognition plugins"
```

### Task 2: Persist Generic Playback Content

**Files:**
- Create: `src/domain/recognition/PlaybackContent.h`
- Create: `src/domain/recognition/PlaybackContent.cpp`
- Modify: `src/domain/recognition/RecognitionRecord.h`
- Modify: `src/domain/recognition/RecognitionRecord.cpp`
- Modify: `src/application/recognition/IRecognitionHistoryRepository.h`
- Modify: `src/application/recognition/RecognitionHistoryService.h`
- Modify: `src/application/recognition/RecognitionHistoryService.cpp`
- Modify: `src/infrastructure/database/SqliteRecognitionHistoryRepository.cpp`
- Modify: `src/presentation/recognition/RecognitionListModel.cpp`
- Create: `resources/sqlite/migrations/027-generalize-recognition-content.sql`
- Modify: `resources/sqlite/queries/insert-recognition-record.sql`
- Modify: `resources/sqlite/queries/read-recognition-history.sql`
- Modify: `resources/sqlite/queries/update-recognition-record.sql`
- Modify: `tests/fixtures/sqlite/migrated-schema.txt`
- Modify: `tests/unit/RecognitionDomainTests.cpp`
- Modify: `tests/unit/RecognitionHistoryServiceTests.cpp`
- Modify: `tests/unit/RecognitionSyncFeedbackTests.cpp`
- Modify: `tests/unit/SqliteRecognitionHistoryRepositoryTests.cpp`
- Modify: `tests/unit/EpisodeRecognitionControllerTests.cpp`

**Interfaces:**
- Consumes: `PlaybackSession`, optional `EpisodeCandidate`, existing correction and synchronization states.
- Produces: `PlaybackContentKind`, `PlaybackContent::create(...)`, `PlaybackContent::logicalKey()`, and recognition records that store raw `PlaybackContent` plus an optional resolved `EpisodeCandidate`.

- [ ] **Step 1: Write failing domain and repository tests**

Add tests named `playbackContentPreservesEpisodeMovieAndSpecialMetadata`, `playbackContentLogicalKeyUsesProviderIdentity`, `legacyAndGenericEpisodeShareDeduplicationKey`, `recordAllowsUnresolvedPlaybackContent`, `roundTripsUnresolvedMovieMetadataAcrossReopen`, `migrationPreservesVersionTwentyFiveRecords`, `correctionResolvesPreviouslyUnresolvedContent`, and `modelShowsRawTitleWithoutInventedEpisode`. Assert optional numbering stays null, provider IDs and kind round-trip, an equivalent mpv/Plex episode retains the legacy episode-key format, old rows become valid generic episode content, an unresolved record remains correctable, and presentation uses raw title with a null episode role.

- [ ] **Step 2: Run the focused tests and verify RED**

```powershell
cmake --build build-mingw --target RecognitionDomainTests RecognitionHistoryServiceTests RecognitionSyncFeedbackTests SqliteRecognitionHistoryRepositoryTests EpisodeRecognitionControllerTests --parallel
ctest --test-dir build-mingw -R '^(RecognitionDomainTests|RecognitionHistoryServiceTests|RecognitionSyncFeedbackTests|SqliteRecognitionHistoryRepositoryTests|EpisodeRecognitionControllerTests)$' --output-on-failure
```

Expected: failure because `PlaybackContent` and migration 027 do not exist.

- [ ] **Step 3: Add the generic domain value**

Implement:

```cpp
enum class PlaybackContentKind { Unknown, Episode, Movie, Special };

static std::optional<PlaybackContent> PlaybackContent::create(
    QString providerContentId, QString providerSeriesId, QString providerSeasonId,
    PlaybackContentKind kind, QString seriesTitle, QString title,
    std::optional<int> season, std::optional<int> episode,
    std::optional<int> durationSeconds, std::optional<int> mediaId,
    double confidence);

QString PlaybackContent::logicalKey() const;
```

Require at least a provider content ID, nonblank series/title, or local media ID; reject nonpositive optional numbers and confidence outside `[0,1]`. Use provider content ID when supplied. Otherwise preserve the exact legacy `EpisodeCandidate::episodeKey()` representation for local media/title plus season and episode so existing mpv/Plex deduplication keys remain stable.

- [ ] **Step 4: Generalize recognition records without weakening correction rules**

Change `RecognitionRecord::create`/`restore` to carry raw `PlaybackContent` and optional automatic `EpisodeCandidate`. Make `effectiveCandidate()` return `std::optional<EpisodeCandidate>`. Deduplicate on session ID plus `PlaybackContent::logicalKey()`. Adapt history-service sync/removal logic and the list model to the optional target. Manual edits create raw content from their resolved candidate; progress/sync queries ignore records with no effective candidate.

- [ ] **Step 5: Add migration 027 and update SQL bindings**

Rebuild `recognition_record` in migration 027 so existing rows are copied atomically, raw provider fields are added, and automatic `episode`/`confidence` may be null for unresolved content. Preserve the existing unique deduplication keys, indexes, statuses, corrections, and timestamps. Bind/read the new columns in all three recognition-history queries and update the schema fixture.

- [ ] **Step 6: Run the focused persistence tests**

Use the Step 2 command.

Expected: all five suites pass, including migration from the prior schema, corrupted-row pagination, sync filtering, and unresolved presentation.

- [ ] **Step 7: Commit generic content persistence**

```powershell
git add src/domain/recognition/PlaybackContent.h src/domain/recognition/PlaybackContent.cpp src/domain/recognition/RecognitionRecord.h src/domain/recognition/RecognitionRecord.cpp src/application/recognition/IRecognitionHistoryRepository.h src/application/recognition/RecognitionHistoryService.h src/application/recognition/RecognitionHistoryService.cpp src/infrastructure/database/SqliteRecognitionHistoryRepository.cpp src/presentation/recognition/RecognitionListModel.cpp resources/sqlite/migrations/027-generalize-recognition-content.sql resources/sqlite/queries/insert-recognition-record.sql resources/sqlite/queries/read-recognition-history.sql resources/sqlite/queries/update-recognition-record.sql tests/fixtures/sqlite/migrated-schema.txt tests/unit/RecognitionDomainTests.cpp tests/unit/RecognitionHistoryServiceTests.cpp tests/unit/RecognitionSyncFeedbackTests.cpp tests/unit/SqliteRecognitionHistoryRepositoryTests.cpp tests/unit/EpisodeRecognitionControllerTests.cpp
git commit -m "feat: persist generic playback content"
```

### Task 3: Generalize the Observation Pipeline and Add `markAsWatched`

**Files:**
- Modify: `src/domain/recognition/PlaybackSession.h`
- Modify: `src/application/recognition/IPlaybackPlugin.h`
- Modify: `src/application/recognition/PlaybackObservationService.h`
- Modify: `src/application/recognition/PlaybackObservationService.cpp`
- Modify: `src/application/recognition/EpisodeRecognitionService.h`
- Modify: `src/application/recognition/EpisodeRecognitionService.cpp`
- Modify: `src/application/recognition/ActiveSessionRegistry.h`
- Modify: `src/application/recognition/ActiveSessionRegistry.cpp`
- Modify: `src/application/recognition/RecognitionHistoryService.h`
- Modify: `src/application/recognition/RecognitionHistoryService.cpp`
- Modify: `src/infrastructure/recognition/mpv/MpvPlugin.cpp`
- Modify: `src/infrastructure/recognition/plex/PlexPlugin.cpp`
- Modify: `src/presentation/recognition/NowWatchingController.cpp`
- Modify: `tests/unit/PlaybackObservationServiceTests.cpp`
- Modify: `tests/unit/ActiveSessionRegistryTests.cpp`
- Modify: `tests/unit/EpisodeRecognitionServiceTests.cpp`
- Modify: `tests/unit/MpvPluginTests.cpp`
- Modify: `tests/unit/PlexPluginTests.cpp`
- Modify: `tests/unit/NowWatchingControllerTests.cpp`

**Interfaces:**
- Consumes: persisted `PlaybackContent` and optional resolved candidates from Task 2.
- Produces: `IPlaybackObserver::onSessionStarted(const PlaybackSession &, const PlaybackContent &)`, default `PlaybackSnapshot::markAsWatched = false`, and `CatalogPlaybackContentResolver::resolve(const PlaybackContent &) -> PlaybackResolution`.

- [ ] **Step 1: Write failing completion and generic-resolution tests**

Add tests named `markAsWatchedDefaultsFalse`, `explicitMarkCompletesBeforeTimeThreshold`, `timeStillCompletesWithoutExplicitMark`, `timeAndExplicitMarkCompleteOnlyOnce`, `unresolvedMovieIsRecordedUncertain`, `numberedEpisodeStillResolvesBySeriesTitle`, and `unnumberedSpecialStaysUnresolved`. Retain every Task 1 assertion for mpv and Plex.

- [ ] **Step 2: Run focused tests and verify RED**

```powershell
cmake --build build-mingw --target PlaybackObservationServiceTests ActiveSessionRegistryTests EpisodeRecognitionServiceTests MpvPluginTests PlexPluginTests NowWatchingControllerTests --parallel
ctest --test-dir build-mingw -R '^(PlaybackObservationServiceTests|ActiveSessionRegistryTests|EpisodeRecognitionServiceTests|MpvPluginTests|PlexPluginTests|NowWatchingControllerTests)$' --output-on-failure
```

Expected: failure because snapshots and observer callbacks lack the new contract.

- [ ] **Step 3: Change the observer and observation service**

Append `bool markAsWatched = false` to `PlaybackSnapshot`. Store `PlaybackContent` in observations, active sessions, and completion callbacks. In `PlaybackObservationService::update`, invoke completion once when either accumulated time reaches policy or `snapshot.markAsWatched` is true; `false` never changes timing or progress.

- [ ] **Step 4: Resolve content in the application**

Introduce:

```cpp
struct PlaybackResolution final {
    PlaybackContent content;
    std::optional<EpisodeCandidate> candidate;
    QString diagnostic;
};

PlaybackResolution CatalogPlaybackContentResolver::resolve(const PlaybackContent &content);
```

Resolve numbered episodes as today, resolve a matched movie to application progress unit 1, and keep an unnumbered special/unknown content unresolved unless it carries a known local media ID and valid progress target. Record unresolved completion as uncertain with the resolver diagnostic; never ask the plugin to invent numbering.

- [ ] **Step 5: Adapt mpv, Plex, active sessions, and history**

Have mpv and Plex construct equivalent `PlaybackContent` values from their current candidates. Preserve current display fields and confidence. Pass raw content and optional automatic association into `RecognitionHistoryService::record`; only call `ProgressDecisionService` when a candidate exists. Make Now Watching render raw titles/optional numbering when association is absent and retain associated covers/progress when a candidate exists.

- [ ] **Step 6: Run the focused pipeline tests**

Use the Step 2 command.

Expected: six suites pass, Task 1 characterizations remain green, unresolved sessions render safely, and explicit completion is idempotent.

- [ ] **Step 7: Commit the generic observation contract**

```powershell
git add src/domain/recognition/PlaybackSession.h src/application/recognition/IPlaybackPlugin.h src/application/recognition/PlaybackObservationService.h src/application/recognition/PlaybackObservationService.cpp src/application/recognition/EpisodeRecognitionService.h src/application/recognition/EpisodeRecognitionService.cpp src/application/recognition/ActiveSessionRegistry.h src/application/recognition/ActiveSessionRegistry.cpp src/application/recognition/RecognitionHistoryService.h src/application/recognition/RecognitionHistoryService.cpp src/infrastructure/recognition/mpv/MpvPlugin.cpp src/infrastructure/recognition/plex/PlexPlugin.cpp src/presentation/recognition/NowWatchingController.cpp tests/unit/PlaybackObservationServiceTests.cpp tests/unit/ActiveSessionRegistryTests.cpp tests/unit/EpisodeRecognitionServiceTests.cpp tests/unit/MpvPluginTests.cpp tests/unit/PlexPluginTests.cpp tests/unit/NowWatchingControllerTests.cpp
git commit -m "feat: accept generic playback completion evidence"
```

### Task 4: Implement the Crunchyroll HTTP and API Client

**Files:**
- Create: `src/infrastructure/recognition/crunchyroll/CrunchyrollHttp.h`
- Create: `src/infrastructure/recognition/crunchyroll/CrunchyrollHttp.cpp`
- Create: `src/infrastructure/recognition/crunchyroll/CrunchyrollApiClient.h`
- Create: `src/infrastructure/recognition/crunchyroll/CrunchyrollApiClient.cpp`
- Create: `tests/unit/CrunchyrollTestSupport.h`
- Create: `tests/unit/CrunchyrollApiClientTests.cpp`
- Create: `tests/fixtures/crunchyroll/device-code.json`
- Create: `tests/fixtures/crunchyroll/token.json`
- Create: `tests/fixtures/crunchyroll/profiles.json`
- Create: `tests/fixtures/crunchyroll/history.json`
- Create: `tests/fixtures/crunchyroll/playheads.json`
- Create: `tests/fixtures/crunchyroll/content.json`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: `PlaybackContent` from Task 2 and Qt networking.
- Produces: injectable `ICrunchyrollHttp`; `CrunchyrollApiError`; device-code, token, profile, and activity DTOs; and asynchronous `CrunchyrollApiClient` operations used by Tasks 5-6.

- [ ] **Step 1: Add failing API parsing and request tests**

Test exact request method/host/path/form fields, authorization and user-agent headers, timeout/no-redirect behavior, profile parsing, 50-item history limit, playhead `fully_watched`/`last_modified`, movie/special/episode metadata, same-logical-content normalization across variants, and error mapping for `401`, `403`, `429`, status 0, malformed JSON, and HTTP 200 without required `data`.

- [ ] **Step 2: Register and run the new test target to verify RED**

Add `haiken_add_test(CrunchyrollApiClientTests QT Network SOURCE_DIR)` and run:

```powershell
cmake --build build-mingw --target CrunchyrollApiClientTests --parallel
ctest --test-dir build-mingw -R '^CrunchyrollApiClientTests$' --output-on-failure
```

Expected: build/test failure because the client is absent.

- [ ] **Step 3: Implement the HTTP boundary**

Define `CrunchyrollHttpRequest { method, url, headers, body }`, `CrunchyrollHttpResponse { status, body }`, `ICrunchyrollHttp::send(...)`, and `QtCrunchyrollHttp`. Use the configured per-request timeout and manual redirect policy so authorization is never forwarded by Qt to another host.

- [ ] **Step 4: Implement the API client surface**

Provide asynchronous methods:

```cpp
void requestDeviceCode(DeviceCodeCompletion completion);
void exchangeDeviceCode(const QString &deviceCode, TokenCompletion completion);
void refreshSession(const QString &refreshToken, const QString &profileId, TokenCompletion completion);
void listProfiles(const QString &accessToken, ProfilesCompletion completion);
void readRecentHistory(const CrunchyrollSession &session, int limit, HistoryCompletion completion);
void readPlayheads(const CrunchyrollSession &session, const QStringList &contentIds, PlayheadsCompletion completion);
void readContent(const CrunchyrollSession &session, const QStringList &contentIds, ContentCompletion completion);
```

Keep base URLs, compiled client identity, headers, and response DTO parsing in this directory. Accept only expected Crunchyroll HTTPS hosts. Return typed errors and safe retry metadata; never return raw response bodies as messages.

- [ ] **Step 5: Run the API client tests**

Use the Step 2 command.

Expected: the single focused suite passes with fixtures and no network.

- [ ] **Step 6: Commit the private-API adapter**

```powershell
git add CMakeLists.txt src/infrastructure/recognition/crunchyroll/CrunchyrollHttp.h src/infrastructure/recognition/crunchyroll/CrunchyrollHttp.cpp src/infrastructure/recognition/crunchyroll/CrunchyrollApiClient.h src/infrastructure/recognition/crunchyroll/CrunchyrollApiClient.cpp tests/unit/CrunchyrollTestSupport.h tests/unit/CrunchyrollApiClientTests.cpp tests/fixtures/crunchyroll/device-code.json tests/fixtures/crunchyroll/token.json tests/fixtures/crunchyroll/profiles.json tests/fixtures/crunchyroll/history.json tests/fixtures/crunchyroll/playheads.json tests/fixtures/crunchyroll/content.json
git commit -m "feat: add Crunchyroll private API client"
```

### Task 5: Implement Device Authentication and Profile Scoping

**Files:**
- Create: `src/infrastructure/recognition/crunchyroll/CrunchyrollAuthentication.h`
- Create: `src/infrastructure/recognition/crunchyroll/CrunchyrollAuthentication.cpp`
- Create: `tests/unit/CrunchyrollAuthenticationTests.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: Task 4 API client, `IPluginSecretStore`, injected URL opener/scheduler/clock.
- Produces: `CrunchyrollAuthentication::beginDeviceLogin`, `cancel`, `disconnect`, `hasRefreshToken`, `listProfiles`, and `sessionForProfile` for UI and polling.

- [ ] **Step 1: Write failing authentication tests**

Cover prompt publication before polling, pending responses, server `slow_down`, success, denial, expiration, cancellation, safe storage under plugin ID `crunchyroll` and key `refreshToken`, startup refresh, profile-scoped refresh, selected-profile rejection without fallback, disconnect, and proof that codes/tokens never appear in safe messages or captured logs.

- [ ] **Step 2: Register and run the test to verify RED**

Add `haiken_add_test(CrunchyrollAuthenticationTests QT Network SOURCE_DIR)` and run:

```powershell
cmake --build build-mingw --target CrunchyrollAuthenticationTests --parallel
ctest --test-dir build-mingw -R '^CrunchyrollAuthenticationTests$' --output-on-failure
```

Expected: failure because authentication is absent.

- [ ] **Step 3: Implement authentication state and lifecycle**

Expose:

```cpp
void beginDeviceLogin(DevicePromptCallback prompt, LoginCompletion completion);
void cancel();
bool disconnect(QString &error);
bool hasRefreshToken() const;
void listProfiles(ProfilesCompletion completion);
void sessionForProfile(const QString &profileId, SessionCompletion completion);
```

Honor server poll interval/expiry, generation-cancel late callbacks, keep access tokens only in memory, store only the refresh token, and require explicit selected-profile refresh. Never silently use the default or another profile.

- [ ] **Step 4: Run authentication tests**

Use the Step 2 command.

Expected: suite passes, including secret-redaction and removed-profile cases.

- [ ] **Step 5: Commit authentication**

```powershell
git add CMakeLists.txt src/infrastructure/recognition/crunchyroll/CrunchyrollAuthentication.h src/infrastructure/recognition/crunchyroll/CrunchyrollAuthentication.cpp tests/unit/CrunchyrollAuthenticationTests.cpp
git commit -m "feat: authenticate Crunchyroll by device code"
```

### Task 6: Implement Crunchyroll Polling and Session Inference

**Files:**
- Create: `src/infrastructure/recognition/crunchyroll/CrunchyrollPlugin.h`
- Create: `src/infrastructure/recognition/crunchyroll/CrunchyrollPlugin.cpp`
- Create: `tests/unit/CrunchyrollPluginTests.cpp`
- Modify: `src/application/recognition/IPlaybackPlugin.h`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: Task 4 API DTOs, Task 5 profile-scoped sessions, and Task 3 generic observer contract.
- Produces: `CrunchyrollPlugin : IPlaybackPlugin` with profile/poll configuration, baseline, backoff, activity generations, and safe connection testing.

- [ ] **Step 1: Write failing plugin-state tests**

Cover schema defaults/range (`pollSeconds` 60, 30-300), no token/profile idle behavior, first-valid-poll baseline suppression, invalid first response not becoming an empty baseline, new completed content, false-to-true completion, already-complete replay from a lower playhead using time only, play/pause/resume, replacement, ten-minute inactivity, two completion sources yielding one record, logical-variant deduplication, transient failure preservation, backoff capped at five minutes, unauthorized refresh/reconnect behavior, and `stop()` ignoring late callbacks.

- [ ] **Step 2: Register and run the test to verify RED**

Add `haiken_add_test(CrunchyrollPluginTests QT Network SOURCE_DIR)` and run:

```powershell
cmake --build build-mingw --target CrunchyrollPluginTests --parallel
ctest --test-dir build-mingw -R '^CrunchyrollPluginTests$' --output-on-failure
```

Expected: failure because the plugin is absent.

- [ ] **Step 3: Implement the plugin contract and settings**

Add `PluginCapability::ProfileSelection = 0x08`. Implement `id() == "crunchyroll"`, display name, browser authentication/connection test/profile-selection capabilities, schema, `observe`, `testConnection`, idempotent `stop`, `resume`, `setProfileId`, and `setPollInterval`. Clamp only after schema validation; do not silently accept invalid settings.

- [ ] **Step 4: Implement polling and activity generations**

Read 50 recent entries, merge playheads and missing CMS metadata, validate the whole result, and compare it with the last valid state. Key generations by selected profile plus logical content ID plus local generation. Emit Playing only on advance, Paused on no advance, Replaced when another item advances, Closed after ten inactive minutes, and `markAsWatched=true` only for a new completed item or a false-to-true transition after the baseline.

- [ ] **Step 5: Implement failure and retry rules**

Preserve baseline/sessions on failures; exponential backoff from the configured interval to 300 seconds; one authentication renewal attempt; stop and expose a safe reconnect error after definitive rejection. `testConnection` validates session, profile, and a read-only history request.

- [ ] **Step 6: Run plugin tests**

Use the Step 2 command.

Expected: suite passes without real network or timers.

- [ ] **Step 7: Commit the polling plugin**

```powershell
git add CMakeLists.txt src/application/recognition/IPlaybackPlugin.h src/infrastructure/recognition/crunchyroll/CrunchyrollPlugin.h src/infrastructure/recognition/crunchyroll/CrunchyrollPlugin.cpp tests/unit/CrunchyrollPluginTests.cpp
git commit -m "feat: observe Crunchyroll playback activity"
```

### Task 7: Add Crunchyroll Settings and Profile UI

**Files:**
- Modify: `src/presentation/settings/PluginSettingsController.h`
- Modify: `src/presentation/settings/PluginSettingsController.cpp`
- Modify: `resources/qml/PluginSettingsScreen.qml`
- Modify: `tests/unit/PluginSettingsControllerTests.cpp`
- Modify: `tests/unit/QmlRecognitionStructureTests.cpp`
- Modify: `tests/unit/QmlScreensLoadTests.cpp`

**Interfaces:**
- Consumes: Task 5 authentication/profile operations and Task 6 plugin/schema.
- Produces: controller properties/actions for device prompt and single-profile selection, and QML controls for the approved flow.

- [ ] **Step 1: Write failing controller and QML tests**

Assert Crunchyroll advertises profile selection; Connect publishes activation URL/code/expiry then connected state; Disconnect clears state; LoadProfiles lists profiles; SelectProfile stages one `profileId`; Save applies it; removed-profile errors are safe and do not select another profile; device codes/tokens never enter `errorMessage`, `statusMessage`, or logs; and the QML screen loads without warnings.

- [ ] **Step 2: Run focused presentation tests and verify RED**

```powershell
cmake --build build-mingw --target PluginSettingsControllerTests QmlRecognitionStructureTests QmlScreensLoadTests --parallel
ctest --test-dir build-mingw -R '^(PluginSettingsControllerTests|QmlRecognitionStructureTests|QmlScreensLoadTests)$' --output-on-failure
```

Expected: failure because profile-selection UI and account services are absent.

- [ ] **Step 3: Extend capabilities and controller state**

Add `CrunchyrollAccountServices`, `profiles`, activation URL/code/expiry properties, and `LoadProfiles`/`SelectProfile` actions. Dispatch Connect/Disconnect/connection state by selected plugin while preserving existing Plex server/user behavior. Clear transient profile/prompt data when selection changes, login is cancelled, or the account disconnects.

- [ ] **Step 4: Render the Crunchyroll account flow in QML**

Show activation information only while the Crunchyroll login is pending; show a Load Profiles action only when connected and profile selection is supported; render profiles as radio buttons; keep Plex servers and multi-user checkboxes unchanged. All new visible Portuguese source strings use `qsTr()`.

- [ ] **Step 5: Run focused presentation tests**

Use the Step 2 command.

Expected: all three suites pass without QML warnings.

- [ ] **Step 6: Commit settings UI**

```powershell
git add src/presentation/settings/PluginSettingsController.h src/presentation/settings/PluginSettingsController.cpp resources/qml/PluginSettingsScreen.qml tests/unit/PluginSettingsControllerTests.cpp tests/unit/QmlRecognitionStructureTests.cpp tests/unit/QmlScreensLoadTests.cpp
git commit -m "feat: configure Crunchyroll account profiles"
```

### Task 8: Wire Crunchyroll into Application Composition

**Files:**
- Modify: `src/app/RecognitionComposition.h`
- Modify: `src/app/RecognitionComposition.cpp`
- Modify: `src/app/PresentationComposition.cpp`
- Modify: `tests/unit/RecognitionCompositionTests.cpp`
- Modify: `tests/unit/PresentationCompositionTests.cpp`
- Modify: `tests/unit/ApplicationCompositionTests.cpp`

**Interfaces:**
- Consumes: Tasks 4-7 infrastructure and presentation services.
- Produces: an instantiated, registered, configured Crunchyroll plugin and settings controller services in the running application.

- [ ] **Step 1: Write failing composition tests**

Assert the registry contains `crunchyroll`; its schema is registered; stored `pollSeconds` and `profileId` are applied; missing token/profile leaves it idle; startup with HTTP/auth failure produces a warning but a usable context; settings actions receive the same authentication/plugin instances; stop/destruction cancels all scheduled callbacks; and mpv/Plex composition behavior remains unchanged.

- [ ] **Step 2: Run focused composition tests and verify RED**

```powershell
cmake --build build-mingw --target RecognitionCompositionTests PresentationCompositionTests ApplicationCompositionTests --parallel
ctest --test-dir build-mingw -R '^(RecognitionCompositionTests|PresentationCompositionTests|ApplicationCompositionTests)$' --output-on-failure
```

Expected: failure because composition does not construct Crunchyroll services.

- [ ] **Step 3: Extend recognition composition**

Own `QtCrunchyrollHttp`, `CrunchyrollApiClient`, `CrunchyrollAuthentication`, and `CrunchyrollPlugin` in `RecognitionContext`, sharing the existing `QNetworkAccessManager`, secret store, URL opener, scheduler, clocks/log sinks, and context lifetime. Register the schema/plugin, apply saved settings, resume only with token plus selected profile, and keep all failures nonfatal.

- [ ] **Step 4: Extend presentation composition**

Pass `CrunchyrollAccountServices` to `PluginSettingsController` using the exact objects owned by `RecognitionContext`; do not create parallel authentication state.

- [ ] **Step 5: Run focused composition tests**

Use the Step 2 command.

Expected: three suites pass and clean destruction has no late action.

- [ ] **Step 6: Commit composition wiring**

```powershell
git add src/app/RecognitionComposition.h src/app/RecognitionComposition.cpp src/app/PresentationComposition.cpp tests/unit/RecognitionCompositionTests.cpp tests/unit/PresentationCompositionTests.cpp tests/unit/ApplicationCompositionTests.cpp
git commit -m "feat: compose Crunchyroll recognition plugin"
```

### Task 9: Update Documentation, Translations, and Focused Regression Evidence

**Files:**
- Modify: `SERVICE.md`
- Modify: `docs/plugins/README.md`
- Create: `docs/plugins/crunchyroll.md`
- Modify: `translations/HaikenAnime_pt_BR.ts`
- Modify: `translations/HaikenAnime_en.ts`

**Interfaces:**
- Consumes: completed behavior from Tasks 1-8.
- Produces: maintained service reference, plugin guide, localized UI strings, and focused verification evidence.

- [ ] **Step 1: Update the service and plugin documentation**

Document generic `PlaybackContent`, default-false `markAsWatched`, raw/associated/corrected persistence, Crunchyroll device authentication, single-profile selection, baseline, 30-300 second polling, 50-item history read, ten-minute inactivity, five-minute backoff, read-only API use, private-API compatibility risk, and safe logging. State explicitly that dynamic loading/extraction remains future work.

- [ ] **Step 2: Update translation catalogs without building the application**

Run only the translation target:

```powershell
cmake --build build-mingw --target update_translations --parallel
```

Review the resulting `.ts` diff and supply English translations for every new Portuguese source string; do not accept unrelated obsolete-string churn.

- [ ] **Step 3: Run the complete focused feature set, not the full suite**

```powershell
cmake --build build-mingw --target RecognitionDomainTests SqliteRecognitionHistoryRepositoryTests PlaybackObservationServiceTests RecognitionHistoryServiceTests EpisodeRecognitionServiceTests MpvPluginTests PlexPluginTests CrunchyrollApiClientTests CrunchyrollAuthenticationTests CrunchyrollPluginTests PluginSettingsControllerTests QmlRecognitionStructureTests QmlScreensLoadTests RecognitionCompositionTests PresentationCompositionTests ApplicationCompositionTests --parallel
ctest --test-dir build-mingw -R '^(RecognitionDomainTests|SqliteRecognitionHistoryRepositoryTests|PlaybackObservationServiceTests|RecognitionHistoryServiceTests|EpisodeRecognitionServiceTests|MpvPluginTests|PlexPluginTests|CrunchyrollApiClientTests|CrunchyrollAuthenticationTests|CrunchyrollPluginTests|PluginSettingsControllerTests|QmlRecognitionStructureTests|QmlScreensLoadTests|RecognitionCompositionTests|PresentationCompositionTests|ApplicationCompositionTests)$' --output-on-failure
git diff --check
```

Expected: 16 named suites pass; `git diff --check` prints nothing. This is focused evidence, not a full build, live Crunchyroll proof, or complete regression suite.

- [ ] **Step 4: Record remaining manual validation**

In `docs/plugins/crunchyroll.md`, mark a real-account device login, profile selection, TV playback, browser playback, Cloudflare behavior, token refresh, and upstream API compatibility as pending manual validation; do not represent fixture tests as live proof.

- [ ] **Step 5: Commit documentation and translations**

```powershell
git add SERVICE.md docs/plugins/README.md docs/plugins/crunchyroll.md translations/HaikenAnime_pt_BR.ts translations/HaikenAnime_en.ts
git commit -m "docs: document Crunchyroll recognition plugin"
```
