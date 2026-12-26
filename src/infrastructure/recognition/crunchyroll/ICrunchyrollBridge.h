#ifndef HAIKENANIME_ICRUNCHYROLLBRIDGE_H
#define HAIKENANIME_ICRUNCHYROLLBRIDGE_H

#include <functional>

#include "CrunchyrollTypes.h"

/// Asynchronous access to Crunchyroll. Each callback runs at most once, never inside the call itself,
/// and never after shutdown() or destruction.
class ICrunchyrollBridge {
public:
    using LoginCallback = std::function<void(CrunchyrollError, const CrunchyrollLogin &)>;
    using HistoryCallback = std::function<void(CrunchyrollError, const CrunchyrollHistory &)>;

    virtual ~ICrunchyrollBridge() = default;

    [[nodiscard]] virtual bool isAvailable() const = 0;
    /// Opens the login window; completes when the user closes it.
    virtual void login(LoginCallback completion) = 0;
    /// Closes the login window; the pending login completes with LoginCancelled.
    virtual void cancelLogin() = 0;
    virtual void resume(const CrunchyrollSession &session, LoginCallback completion) = 0;
    /// Requires a completed login() or resume() since the bridge started.
    virtual void history(HistoryCallback completion) = 0;
    /// Drops pending requests and ends the bridge. A later request starts it again.
    virtual void shutdown() = 0;
};

#endif // HAIKENANIME_ICRUNCHYROLLBRIDGE_H
