#include "savednotification.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDesktopServices>
#include <QFileInfo>
#include <QUrl>

namespace {
const QString service = QStringLiteral("org.freedesktop.Notifications");
const QString objectPath = QStringLiteral("/org/freedesktop/Notifications");
}

void SavedNotification::show(const QString& filePath)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;

    if (!bus.connect(service, objectPath, service, QStringLiteral("ActionInvoked"),
                     this, SLOT(actionInvoked(uint,QString)))
        || !bus.connect(service, objectPath, service, QStringLiteral("NotificationClosed"),
                        this, SLOT(notificationClosed(uint,uint))))
        return;
    auto* serviceWatcher = new QDBusServiceWatcher(service, bus, QDBusServiceWatcher::WatchForUnregistration, this);
    connect(serviceWatcher, &QDBusServiceWatcher::serviceUnregistered, this, &SavedNotification::finish);

    const QFileInfo file(filePath);
    m_filePath = file.absoluteFilePath();
    const QString fileUrl = QUrl::fromLocalFile(m_filePath).toString(QUrl::FullyEncoded);
    const QString body = file.fileName().toHtmlEscaped() + QLatin1Char('\n') + file.absolutePath().toHtmlEscaped();
    const QStringList actions{QStringLiteral("open"), qtTrId("notification.open")};
    // Plasma builds its file preview from the URL, as it does for Spectacle.
    const QVariantMap hints{{QStringLiteral("desktop-entry"), QStringLiteral(PINCH_APP_ID)},
                            {QStringLiteral("x-kde-urls"), QStringList{fileUrl}}};
    QDBusMessage request = QDBusMessage::createMethodCall(service, objectPath, service, QStringLiteral("Notify"));
    request << QStringLiteral("Pinch") << uint(0) << QStringLiteral("pinch") << qtTrId("notification.saved")
            << body << actions << hints << -1;

    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(request, 2000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* call) {
        const QDBusPendingReply<uint> reply = *call;
        call->deleteLater();
        if (!isActive())
            return;
        if (reply.isError() || reply.value() == 0)
            finish();
        else
            m_id = reply.value();
    });
}

void SavedNotification::actionInvoked(uint id, const QString& action)
{
    if (!isActive() || id == 0 || id != m_id || action != QLatin1String("open"))
        return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_filePath));
    finish();
}

void SavedNotification::notificationClosed(uint id, uint /*reason*/)
{
    if (id != 0 && id == m_id)
        finish();
}

void SavedNotification::finish()
{
    if (!isActive())
        return;
    m_filePath.clear();
    m_id = 0;
    emit dismissed();
}
