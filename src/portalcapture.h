#pragma once

#include "capture.h"

#include <QByteArray>
#include <QDBusConnection>
#include <QRect>
#include <QString>
#include <QVector>

#include <optional>

// Чистое правило: можно ли удалить файл, который вернул портал. true только если lstat успешен,
// это обычный файл (не симлинк), владелец — getuid(), и mtime >= requestStartSecs - 2.
bool shouldDeletePortalFile(const QString& path, qint64 requestStartSecs);

// Путь объекта запроса по правилам портала: /org/freedesktop/portal/desktop/request/<sender>/<token>,
// где sender — уникальное имя соединения без ':' и с '.' -> '_'.
QString portalRequestPath(const QString& uniqueName, const QString& token);

// Чистое правило по содержимому /proc/self/cgroup: процесс ещё в юните лаунчера GNOME (ярлык — gsd-media-keys,
// сетка приложений — gnome-shell), который вот-вот перенесёт его в app-gnome-<id>-<pid>.scope.
// Смотрит только строку cgroup v2 «0::<путь>»: true, если последний компонент пути — ровно один из
// org.gnome.SettingsDaemon.MediaKeys.service, org.gnome.Shell@wayland.service, org.gnome.Shell@x11.service.
bool awaitingLauncherScope(const QByteArray& procSelfCgroup);

// Снимок через org.freedesktop.portal.Screenshot (без диалога). Ответ портала и файл недоверенные.
// screens — логические геометрии мониторов (QScreen::geometry()); timeoutMs — предел ожидания ответа.
std::optional<Capture> captureWithPortal(QDBusConnection bus, const QVector<QRect>& screens, QString* error,
                                         int timeoutMs = 15000);
