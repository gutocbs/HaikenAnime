#include "PluginSettingsController.h"

#include <QPointer>

#include <utility>

namespace {
QString StateName(const PluginAccountState state) {
    switch (state) {
    case PluginAccountState::Disconnected: return QStringLiteral("disconnected");
    case PluginAccountState::Connecting: return QStringLiteral("connecting");
    case PluginAccountState::Connected: return QStringLiteral("connected");
    case PluginAccountState::NeedsLogin: return QStringLiteral("needsLogin");
    case PluginAccountState::Unavailable: return QStringLiteral("unavailable");
    }
    return QStringLiteral("disconnected");
}

QString StateName(const PluginStatusKind kind) {
    switch (kind) {
    case PluginStatusKind::Ready: return QStringLiteral("ready");
    case PluginStatusKind::Connecting: return QStringLiteral("connecting");
    case PluginStatusKind::ActionNeeded: return QStringLiteral("actionNeeded");
    case PluginStatusKind::Unavailable: return QStringLiteral("unavailable");
    }
    return QStringLiteral("unavailable");
}

QVariantMap Item(const QString &id, const QString &name, const bool selected, const bool available) {
    return {{QStringLiteral("id"), id},
            {QStringLiteral("name"), name},
            {QStringLiteral("selected"), selected},
            {QStringLiteral("available"), available}};
}
}

PluginSettingsController::PluginSettingsController(PluginSettingsService &settings, PluginRegistry &registry,
                                                   const QString &rulesSchemaId,
                                                   std::function<void(const QString &)> settingsApplied,
                                                   std::function<void(const QString &)> warning, QObject *parent)
    : QObject(parent), settings_(settings), registry_(registry), settingsApplied_(std::move(settingsApplied)),
      warning_(std::move(warning)),
      page_(new PluginSettingsForm(settings, [this](const QString &id) { OnPageSaved(id); }, this)),
      rules_(new PluginSettingsForm(settings, settingsApplied_, this)) {
    rules_->SetSchema(rulesSchemaId);
    connect(page_, &PluginSettingsForm::changed, this, &PluginSettingsController::changed);
    connect(page_, &PluginSettingsForm::valueChanged, this, &PluginSettingsController::OnValueChanged);
    registry_.SetStatusChangedCallback([this](const QString &pluginId) { OnPluginChanged(pluginId); });
}

PluginSettingsController::~PluginSettingsController() {
    registry_.SetStatusChangedCallback({});
}

QVariantList PluginSettingsController::plugins() const {
    QVariantList result;
    for (const auto *plugin : registry_.plugins()) result.append(Describe(*plugin));
    return result;
}

QVariantMap PluginSettingsController::openPlugin() const {
    auto *plugin = Open();
    if (plugin == nullptr) return {};
    auto result = Describe(*plugin);
    const auto schema = plugin->SettingsSchema();
    const auto *field = schema.field(PluginEnabledKey);
    result.insert(QStringLiteral("hasAccount"), plugin->Account() != nullptr);
    result.insert(QStringLiteral("enabledLabel"), field ? field->label : QString());
    result.insert(QStringLiteral("enabledDescription"), field ? field->description : QString());
    return result;
}

QString PluginSettingsController::accountState() const {
    const auto *account = OpenAccount();
    return StateName(account ? account->State() : PluginAccountState::Disconnected);
}

QString PluginSettingsController::accountName() const {
    const auto *account = OpenAccount();
    return account ? account->DisplayName() : QString();
}

QString PluginSettingsController::accountMessage() const {
    const auto *account = OpenAccount();
    return account ? account->SafeMessage() : QString();
}

QVariantMap PluginSettingsController::remoteOptions() const {
    QVariantMap result;
    for (const auto &field : RemoteFields()) {
        const auto remote = remote_.value(field.key);
        QVariantList items;
        if (remote.state == QStringLiteral("ready")) {
            auto missing = SelectedIds(field);
            for (const auto &option : remote.options) {
                items.append(Item(option.value, option.label, missing.removeAll(option.value) > 0, true));
            }
            // A saved choice the service no longer lists stays visible until the person changes it.
            for (const auto &id : missing) items.append(Item(id, id, true, false));
        }
        result.insert(field.key, QVariantMap{{QStringLiteral("state"), remote.state},
                                             {QStringLiteral("message"), remote.message},
                                             {QStringLiteral("items"), items}});
    }
    return result;
}

void PluginSettingsController::OpenPlugin(const QString &pluginId) {
    if (registry_.plugin(pluginId) != nullptr) ShowPage(pluginId);
}

void PluginSettingsController::ClosePlugin() {
    ShowPage({});
}

void PluginSettingsController::ShowPage(const QString &pluginId) {
    openId_ = pluginId;
    switchErrors_.clear();
    remote_.clear();
    ++test_;
    busy_ = false;
    accountUsable_ = IsAccountUsable();
    LoadAllOptions();
    page_->SetSchema(pluginId);
}

bool PluginSettingsController::SetEnabled(const QString &pluginId, const bool enabled) {
    QString error;
    const bool saved = settings_.SetEnabled(pluginId, enabled, error);
    if (saved) {
        switchErrors_.remove(pluginId);
        if (settingsApplied_) settingsApplied_(pluginId);
    } else {
        switchErrors_.insert(pluginId, tr("The change could not be saved. Try again."));
        if (warning_) warning_(QStringLiteral("The switch of '%1' could not be saved: %2").arg(pluginId, error));
    }
    emit changed();
    return saved;
}

void PluginSettingsController::OnPageSaved(const QString &pluginId) {
    switchErrors_.remove(pluginId);
    if (settingsApplied_) settingsApplied_(pluginId);
}

void PluginSettingsController::Connect() {
    if (auto *account = OpenAccount()) {
        page_->ShowMessages({}, {});
        account->ConnectAccount();
    }
}

void PluginSettingsController::CancelConnect() {
    if (auto *account = OpenAccount()) account->CancelConnect();
}

void PluginSettingsController::Disconnect() {
    auto *account = OpenAccount();
    if (account == nullptr) return;
    QString error;
    const bool disconnected = account->DisconnectAccount(error);
    page_->ShowMessages(disconnected ? QString() : error, disconnected ? tr("Account disconnected.") : QString());
}

void PluginSettingsController::TestConnection() {
    auto *plugin = Open();
    if (plugin == nullptr) return;
    busy_ = true;
    page_->ShowMessages({}, {});
    plugin->TestConnection([controller = QPointer(this), test = ++test_](const ConnectionTestResult &result) {
        if (!controller || controller->test_ != test) return;
        controller->busy_ = false;
        controller->page_->ShowMessages(result.succeeded ? QString() : result.safeMessage,
                                        result.succeeded ? result.safeMessage : QString());
    });
}

void PluginSettingsController::LoadOptions(const QString &key) {
    for (const auto &field : RemoteFields()) {
        if (field.key == key) Load(field);
    }
    emit changed();
}

void PluginSettingsController::SetOptionSelected(const QString &key, const QString &optionId, const bool selected) {
    for (const auto &field : RemoteFields()) {
        if (field.key != key) continue;
        auto ids = field.type == PluginSettingType::RemoteMultiSelection ? SelectedIds(field) : QStringList();
        if (!selected) {
            ids.removeAll(optionId);
        } else if (!ids.contains(optionId)) {
            ids.append(optionId);
        }
        page_->SetValue(key, ids.join(QLatin1Char(',')));
        return;
    }
}

void PluginSettingsController::OnPluginChanged(const QString &pluginId) {
    // An account that starts or stops working changes what can be listed; other changes keep the lists.
    if (const bool usable = IsAccountUsable(); pluginId == openId_ && usable != accountUsable_) {
        accountUsable_ = usable;
        LoadAllOptions();
    }
    emit changed();
}

void PluginSettingsController::OnValueChanged(const QString &key) {
    for (const auto &field : RemoteFields()) {
        if (field.dependsOn == key) Load(field);
    }
    emit changed();
}

void PluginSettingsController::LoadAllOptions() {
    for (const auto &field : RemoteFields()) Load(field);
}

void PluginSettingsController::Load(const PluginSettingField &field) {
    const auto request = ++requests_;
    if (const auto missing = MissingFor(field); !missing.isEmpty()) {
        remote_.insert(field.key, {.state = QStringLiteral("waiting"), .message = missing, .request = request});
        return;
    }
    remote_.insert(field.key, {.state = QStringLiteral("loading"), .request = request});
    Open()->OptionsSource()->LoadOptions(
        field.key, settings_.values(openId_),
        [controller = QPointer(this), key = field.key, request](const PluginOptionsResult &result) {
            if (!controller || controller->remote_.value(key).request != request) return;
            controller->remote_.insert(key, {.state = result.succeeded ? QStringLiteral("ready") : QStringLiteral("failed"),
                                             .message = result.safeMessage,
                                             .options = result.options,
                                             .request = request});
            emit controller->changed();
        });
}

QString PluginSettingsController::MissingFor(const PluginSettingField &field) const {
    if (!IsAccountUsable()) return tr("Connect the account to see the options.");
    if (field.dependsOn.isEmpty()) return {};
    const auto schema = Open()->SettingsSchema();
    const auto *parent = schema.field(field.dependsOn);
    if (parent == nullptr || !settings_.values(openId_).value(parent->key).toString().isEmpty()) return {};
    return tr("Choose first: %1").arg(parent->label);
}

bool PluginSettingsController::IsAccountUsable() const {
    const auto *account = OpenAccount();
    return account == nullptr || account->State() == PluginAccountState::Connected
        || account->State() == PluginAccountState::Unavailable;
}

QVariantMap PluginSettingsController::Describe(const IPlaybackPlugin &plugin) const {
    const auto id = plugin.Id();
    const bool readable = settings_.IsReadable(id);
    const bool enabled = plugin.IsEnabled();
    const auto status = plugin.Status();
    return {{QStringLiteral("id"), id},
            {QStringLiteral("displayName"), plugin.DisplayName()},
            {QStringLiteral("enabled"), enabled},
            {QStringLiteral("readable"), readable},
            {QStringLiteral("state"), enabled ? StateName(status.kind) : QStringLiteral("off")},
            {QStringLiteral("statusText"), !readable ? tr("The settings could not be read.")
                                           : enabled ? status.safeMessage
                                                     : tr("Off")},
            {QStringLiteral("unsaved"), settings_.hasUnsavedChanges(id)},
            {QStringLiteral("error"), switchErrors_.value(id)}};
}

IPluginAccount *PluginSettingsController::OpenAccount() const {
    auto *plugin = Open();
    return plugin ? plugin->Account() : nullptr;
}

QList<PluginSettingField> PluginSettingsController::RemoteFields() const {
    auto *plugin = Open();
    if (plugin == nullptr || plugin->OptionsSource() == nullptr || !settings_.IsReadable(openId_)) return {};
    auto fields = plugin->SettingsSchema().fields;
    fields.removeIf([](const PluginSettingField &field) {
        return field.type != PluginSettingType::RemoteSelection && field.type != PluginSettingType::RemoteMultiSelection;
    });
    return fields;
}

QStringList PluginSettingsController::SelectedIds(const PluginSettingField &field) const {
    const auto value = settings_.values(openId_).value(field.key).toString();
    if (value.isEmpty()) return {};
    return field.type == PluginSettingType::RemoteMultiSelection ? value.split(QLatin1Char(','), Qt::SkipEmptyParts)
                                                                 : QStringList{value};
}
