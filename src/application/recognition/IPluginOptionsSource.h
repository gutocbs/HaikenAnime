#ifndef HAIKENANIME_IPLUGINOPTIONSSOURCE_H
#define HAIKENANIME_IPLUGINOPTIONSSOURCE_H

#include <QList>
#include <QString>
#include <QVariantMap>

#include <functional>

#include "PluginSettingsSchema.h"

struct PluginOptionsResult final {
    bool succeeded = false;
    QList<PluginSettingOption> options;
    /// User-facing cause of a failure; never contains credentials.
    QString safeMessage;
};

/// Optional part of a plugin whose schema has remote fields: loads their options from the service.
class IPluginOptionsSource {
public:
    virtual ~IPluginOptionsSource() = default;

    /// `values` are the ones on screen, saved or not: users depend on the server being chosen.
    virtual void LoadOptions(const QString &key, const QVariantMap &values,
                             std::function<void(const PluginOptionsResult &)> completion) = 0;
};

#endif // HAIKENANIME_IPLUGINOPTIONSSOURCE_H
