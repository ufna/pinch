#include "portalcapture.h"
#include "dumpable.h"

#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDeadlineTimer>
#include <QDateTime>
#include <QEventLoop>
#include <QFile>
#include <QImage>
#include <QRandomGenerator>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>

#include <sys/stat.h>
#include <unistd.h>

namespace {

const QString PORTAL_SERVICE = QStringLiteral("org.freedesktop.portal.Desktop");
const QString PORTAL_PATH = QStringLiteral("/org/freedesktop/portal/desktop");

// Получает сигнал Response и будит цикл ожидания.
class ResponseWaiter : public QObject {
    Q_OBJECT
public:
    bool done = false;
    uint response = 1;
    QVariantMap results;
    QEventLoop loop;

public slots:
    void onResponse(uint code, const QVariantMap& map)
    {
        if (done)
            return;
        done = true;
        response = code;
        results = map;
        loop.quit();
    }
};

// Закрывает запросы портала (org.freedesktop.portal.Request.Close): pinch больше не ждёт ответа, и портал не должен
// потом сохранить снимок в файл, который уже никто не прочитает и не удалит. Ошибки (запроса уже нет) не важны.
void closeRequests(QDBusConnection& bus, const QStringList& paths)
{
    for (const QString& path : paths) {
        QDBusMessage close = QDBusMessage::createMethodCall(PORTAL_SERVICE, path, QStringLiteral("org.freedesktop.portal.Request"),
                                                            QStringLiteral("Close"));
        bus.call(close, QDBus::Block, 1000);
    }
}

// /proc/self/cgroup — одна-две короткие строки; пустой массив, если прочитать не удалось.
QByteArray readSelfCgroup()
{
    QFile file(QStringLiteral("/proc/self/cgroup"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Unbuffered))
        return {};
    return file.read(4096);
}

} // namespace

bool awaitingLauncherScope(const QByteArray& procSelfCgroup)
{
    for (const QByteArray& line : procSelfCgroup.split('\n')) {
        if (!line.startsWith("0::"))
            continue; // строки cgroup v1 не важны: юнит systemd виден в иерархии v2
        const QByteArray path = line.mid(3);
        const QByteArray leaf = path.mid(path.lastIndexOf('/') + 1);
        return leaf == "org.gnome.SettingsDaemon.MediaKeys.service" || leaf == "org.gnome.Shell@wayland.service"
            || leaf == "org.gnome.Shell@x11.service";
    }
    return false;
}

bool shouldDeletePortalFile(const QString& path, qint64 requestStartSecs)
{
    struct stat st;
    // lstat не следует за симлинками: симлинк сам по себе не обычный файл.
    if (::lstat(QFile::encodeName(path).constData(), &st) != 0)
        return false;
    return S_ISREG(st.st_mode) && st.st_uid == ::getuid() && static_cast<qint64>(st.st_mtime) >= requestStartSecs - 2;
}

QString portalRequestPath(const QString& uniqueName, const QString& token)
{
    QString sender = uniqueName;
    sender.remove(QLatin1Char(':'));
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));
    return QStringLiteral("/org/freedesktop/portal/desktop/request/") + sender + QLatin1Char('/') + token;
}

std::optional<Capture> captureWithPortal(QDBusConnection bus, const QVector<QRect>& screens, QString* error,
                                         int timeoutMs)
{
    auto fail = [error](const QString& text) -> std::optional<Capture> {
        if (error)
            *error = text;
        return std::nullopt;
    };
    if (screens.isEmpty())
        return fail(qtTrId("error.capture.portal.no_screens"));
    if (!bus.isConnected())
        return fail(qtTrId("error.capture.portal.call_failed").arg(bus.lastError().message()));

    // 0. Портал 1.18 (без Registry) берёт идентификатор приложения из юнита systemd процесса. Лаунчеры GNOME
    // переносят запущенный процесс в app-gnome-<id>-<pid>.scope асинхронно, через несколько мс. До переноса
    // идентификатор пустой: GNOME тогда показывает общий диалог, и согласие в нём разрешает снимки ВСЕМ процессам
    // без app-scope. Поэтому недолго ждём переноса, чтобы портал видел стабильный идентификатор; затем — как есть.
    {
        const QDeadlineTimer scopeDeadline(300);
        while (awaitingLauncherScope(readSelfCgroup()) && !scopeDeadline.hasExpired())
            QThread::msleep(5);
    }

    // 1. Регистрация приложения: интерфейс org.freedesktop.host.portal.Registry у самого портала (xdg-desktop-portal
    // ≥ 1.19). Идентификатор (имя .desktop) нужен окружению, чтобы хранить разрешение на снимки. Должна быть первым
    // вызовом портала на этом соединении. Старый портал ответит ошибкой «нет интерфейса» — она не важна.
    {
        QDBusMessage reg = QDBusMessage::createMethodCall(PORTAL_SERVICE, PORTAL_PATH,
                                                          QStringLiteral("org.freedesktop.host.portal.Registry"),
                                                          QStringLiteral("Register"));
        reg << QStringLiteral(PINCH_APP_ID) << QVariantMap();
        // Портал опознаёт вызывающего по /proc/<pid>/root: на время вызова процесс дампируемый (см. dumpable.h).
        ScopedDumpable dumpable;
        bus.call(reg, QDBus::Block, 2000);
        if (!dumpable.restore())
            return fail(qtTrId("error.capture.tracer_attached"));
    }

    // 2. Подписка на Response до вызова, иначе быстрый ответ потеряется.
    const QString token = QStringLiteral("pinch") + QString::number(QRandomGenerator::global()->generate());
    const QString path = portalRequestPath(bus.baseService(), token);
    ResponseWaiter waiter;
    if (!bus.connect(QString(), path, QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"),
                     &waiter, SLOT(onResponse(uint, QVariantMap))))
        return fail(qtTrId("error.capture.portal.call_failed").arg(bus.lastError().message()));
    QStringList subscribed{path};
    struct Unsubscribe {
        QDBusConnection& bus;
        const QStringList& paths;
        ResponseWaiter& waiter;
        ~Unsubscribe()
        {
            for (const QString& p : paths)
                bus.disconnect(QString(), p, QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"),
                               &waiter, SLOT(onResponse(uint, QVariantMap)));
        }
    } unsubscribe{bus, subscribed, waiter};

    // 3. Вызов Screenshot (неинтерактивный).
    // Общий предел ожидания: вызов и ожидание сигнала вместе не дольше timeoutMs.
    const QDeadlineTimer deadline(timeoutMs);
    const qint64 requestStart = QDateTime::currentSecsSinceEpoch();
    QDBusMessage msg = QDBusMessage::createMethodCall(PORTAL_SERVICE, PORTAL_PATH,
                                                      QStringLiteral("org.freedesktop.portal.Screenshot"),
                                                      QStringLiteral("Screenshot"));
    const QVariantMap options{{QStringLiteral("handle_token"), token}, {QStringLiteral("interactive"), false}};
    msg << QString() << options;
    QDBusMessage reply;
    bool traced = false;
    {
        ScopedDumpable dumpable; // как и для Register: портал читает /proc/<pid>/root
        reply = bus.call(msg, QDBus::Block, static_cast<int>(qMax<qint64>(1, deadline.remainingTime())));
        traced = !dumpable.restore();
    }
    QStringList requests{path}; // пути запроса, которые закрываем, если сдаёмся раньше ответа

    // Старые порталы (< 0.9) возвращают путь запроса, отличный от вычисленного: подписываемся и на него.
    if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()
        && reply.arguments().first().canConvert<QDBusObjectPath>()) {
        const QString returned = reply.arguments().first().value<QDBusObjectPath>().path();
        if (!returned.isEmpty() && returned != path) {
            requests << returned;
            if (bus.connect(QString(), returned, QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"),
                            &waiter, SLOT(onResponse(uint, QVariantMap))))
                subscribed << returned;
        }
    }
    if (traced) {
        closeRequests(bus, requests);
        return fail(qtTrId("error.capture.tracer_attached"));
    }
    if (reply.type() == QDBusMessage::ErrorMessage) {
        // Вызов не дождался ответа: портал мог всё же создать запрос.
        if (reply.errorName() == QLatin1String("org.freedesktop.DBus.Error.NoReply"))
            closeRequests(bus, requests);
        QString text = reply.errorMessage();
        if (text.isEmpty())
            text = reply.errorName();
        return fail(qtTrId("error.capture.portal.call_failed").arg(text));
    }
    if (reply.type() != QDBusMessage::ReplyMessage)
        return fail(qtTrId("error.capture.portal.call_failed").arg(bus.lastError().message()));

    // 4. Ожидание ответа с пределом по времени.
    if (!waiter.done && !deadline.hasExpired()) {
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &waiter.loop, &QEventLoop::quit);
        timer.start(static_cast<int>(qMax<qint64>(1, deadline.remainingTime())));
        waiter.loop.exec();
    }
    if (!waiter.done) {
        closeRequests(bus, requests);
        return fail(qtTrId("error.capture.portal.timeout"));
    }

    // 5. Отказ.
    if (waiter.response != 0)
        return fail(qtTrId("error.capture.portal.denied"));

    // 6. Только file://; содержимое читается как изображение.
    const QString uri = waiter.results.value(QStringLiteral("uri")).toString();
    const QUrl url(uri);
    if (!uri.startsWith(QLatin1String("file://")) || !url.isLocalFile()
        || (!url.host().isEmpty() && url.host() != QLatin1String("localhost")))
        return fail(qtTrId("error.capture.portal.bad_uri"));
    const QString localPath = url.toLocalFile();
    // Путь недоверенный: FIFO или устройство заблокировали бы чтение навсегда. stat следует за симлинками (это допустимо).
    struct stat st;
    if (::stat(QFile::encodeName(localPath).constData(), &st) != 0 || !S_ISREG(st.st_mode))
        return fail(qtTrId("error.capture.portal.not_regular_file"));
    const QImage image(localPath);

    // 7. Файл удаляется, только если он явно наш и свежий; иначе остаётся.
    if (shouldDeletePortalFile(localPath, requestStart))
        ::unlink(QFile::encodeName(localPath).constData());
    else
        qWarning().noquote() << qtTrId("warning.capture.portal.file_kept").arg(localPath);

    if (image.isNull())
        return fail(qtTrId("error.capture.portal.bad_image"));
    return captureFromWorkspaceImage(image, screens);
}

#include "portalcapture.moc"
