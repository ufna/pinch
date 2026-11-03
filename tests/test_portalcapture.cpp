#include <QtTest>

#include "dbustestbus.h"
#include "i18n.h"
#include "portalcapture.h"
#include "testtracer.h"

#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

class TestPortalCapture : public QObject {
    Q_OBJECT
private slots:
    // Язык зафиксирован, чтобы текст ошибок проверялся по ключам и не зависел от LANG.
    void initTestCase() { installTranslations(*QCoreApplication::instance(), QLocale(QStringLiteral("en_US"))); }
    void cleanup() { prctl(PR_SET_DUMPABLE, 1, 0, 0, 0); } // тесты ниже делают процесс недампируемым, как pinch

    void requestPath()
    {
        QCOMPARE(portalRequestPath(QStringLiteral(":1.42"), QStringLiteral("pinch7")),
                 QStringLiteral("/org/freedesktop/portal/desktop/request/1_42/pinch7"));
    }

    // Лаунчеры GNOME: процесс ещё в их юните — ждём переноса в app-scope.
    void launcherScopeDetected()
    {
        const QByteArray base("0::/user.slice/user-1000.slice/user@1000.service/session.slice/");
        QVERIFY(awaitingLauncherScope(base + "org.gnome.SettingsDaemon.MediaKeys.service\n"));
        QVERIFY(awaitingLauncherScope(base + "org.gnome.SettingsDaemon.MediaKeys.service")); // без перевода строки
        QVERIFY(awaitingLauncherScope(base + "org.gnome.Shell@wayland.service\n"));
        QVERIFY(awaitingLauncherScope(base + "org.gnome.Shell@x11.service\n"));
        // Гибридный режим: строки v1 рядом со строкой v2.
        QVERIFY(awaitingLauncherScope("12:cpu,cpuacct:/user.slice\n1:name=systemd:/user.slice\n" + base
                                      + "org.gnome.SettingsDaemon.MediaKeys.service\n"));
    }

    void otherScopesNotAwaited()
    {
        const QByteArray app("0::/user.slice/user-1000.slice/user@1000.service/app.slice/");
        QVERIFY(!awaitingLauncherScope(app + "app-gnome-pinch-123.scope\n"));
        QVERIFY(!awaitingLauncherScope(app + "app-gnome-io.github.ufna.pinch-123.scope\n"));
        QVERIFY(!awaitingLauncherScope(app + "vte-spawn-0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1f0.scope\n"));
        // Имя лишь как подстрока последнего компонента или как промежуточный компонент.
        QVERIFY(!awaitingLauncherScope(app + "foo-org.gnome.SettingsDaemon.MediaKeys.service\n"));
        QVERIFY(!awaitingLauncherScope(app + "org.gnome.Shell@wayland.service.bak\n"));
        QVERIFY(!awaitingLauncherScope(app + "org.gnome.Shell@wayland.service/child.scope\n"));
        // Только cgroup v1 (нет строки «0::»), даже если юнит лаунчера виден в name=systemd.
        QVERIFY(!awaitingLauncherScope(
            "1:name=systemd:/user.slice/user@1000.service/session.slice/org.gnome.SettingsDaemon.MediaKeys.service\n"));
        QVERIFY(!awaitingLauncherScope("0::/\n"));
        QVERIFY(!awaitingLauncherScope(QByteArray()));
    }

    void safeDeleteFreshOwnFile()
    {
        QTemporaryDir dir;
        const QString p = dir.filePath(QStringLiteral("shot.png"));
        QFile f(p);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        QVERIFY(shouldDeletePortalFile(p, QDateTime::currentSecsSinceEpoch()));
    }

    void safeDeleteRejectsOldFile()
    {
        QTemporaryDir dir;
        const QString p = dir.filePath(QStringLiteral("old.png"));
        QFile f(p);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        struct utimbuf t {1000, 1000};
        QCOMPARE(::utime(QFile::encodeName(p).constData(), &t), 0);
        QVERIFY(!shouldDeletePortalFile(p, QDateTime::currentSecsSinceEpoch()));
    }

    void safeDeleteRejectsSymlink()
    {
        QTemporaryDir dir;
        const QString target = dir.filePath(QStringLiteral("t.png"));
        QFile f(target);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        const QString link = dir.filePath(QStringLiteral("l.png"));
        QCOMPARE(::symlink(QFile::encodeName(target).constData(), QFile::encodeName(link).constData()), 0);
        QVERIFY(!shouldDeletePortalFile(link, QDateTime::currentSecsSinceEpoch()));
        QVERIFY(!shouldDeletePortalFile(dir.filePath(QStringLiteral("missing.png")), 0));
    }

    void capturesAndDeletesFile()
    {
        QTemporaryDir dir;
        const QString img = dir.filePath(QStringLiteral("portal.png"));
        DBusTestBus bus;
        QVERIFY(bus.start());
        QProcess fake;
        QVERIFY(bus.startService(fake, QStringLiteral(FAKE_PORTAL_PATH), {QStringLiteral("ok"), img},
                                 QStringLiteral("org.freedesktop.portal.Desktop")));
        QString error;
        const auto cap = captureWithPortal(bus.connect(QStringLiteral("p-ok")), {QRect(0, 0, 4, 2)}, &error);
        QVERIFY2(cap.has_value(), qPrintable(error));
        QCOMPARE(cap->image.pixel(0, 0), qRgb(0, 0, 0xff));
        QVERIFY(!QFile::exists(img)); // свежий свой файл удалён
        fake.terminate();
        fake.waitForFinished(3000);
    }

    // Как в capturebackend: снимок на своём именованном соединении, которое закрывается после снимка. Response
    // приходит через локальный цикл и на таком соединении; после disconnectFromBus то же имя даёт новое соединение
    // (новое уникальное имя), так что для портала Register снова первый вызов на соединении.
    void capturesOnOwnNamedConnection()
    {
        QTemporaryDir dir;
        const QString img = dir.filePath(QStringLiteral("portal.png"));
        DBusTestBus bus;
        QVERIFY(bus.start());
        QProcess fake;
        QVERIFY(bus.startService(fake, QStringLiteral(FAKE_PORTAL_PATH), {QStringLiteral("ok"), img},
                                 QStringLiteral("org.freedesktop.portal.Desktop")));
        const QString name = QStringLiteral("pinch-portal-test");
        QStringList uniqueNames;
        for (int i = 0; i < 2; ++i) {
            QString error;
            std::optional<Capture> cap;
            {
                const QDBusConnection conn = QDBusConnection::connectToBus(bus.address(), name);
                uniqueNames << conn.baseService();
                cap = captureWithPortal(conn, {QRect(0, 0, 4, 2)}, &error);
            }
            QDBusConnection::disconnectFromBus(name);
            QVERIFY2(cap.has_value(), qPrintable(error));
            QCOMPARE(cap->image.pixel(0, 0), qRgb(0, 0, 0xff));
        }
        QVERIFY(!uniqueNames[0].isEmpty());
        QVERIFY(uniqueNames[0] != uniqueNames[1]);
        fake.terminate();
        fake.waitForFinished(3000);
    }

    // Поддельный портал, как настоящий, открывает /proc/<pid>/root вызывающего: недампируемому процессу — отказ.
    void fakeRejectsNonDumpableCaller()
    {
        QTemporaryDir dir;
        DBusTestBus bus;
        QVERIFY(bus.start());
        QProcess fake;
        QVERIFY(bus.startService(fake, QStringLiteral(FAKE_PORTAL_PATH), {QStringLiteral("ok"), dir.filePath(QStringLiteral("x.png"))},
                                 QStringLiteral("org.freedesktop.portal.Desktop")));
        QDBusMessage msg = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.portal.Desktop"),
                                                          QStringLiteral("/org/freedesktop/portal/desktop"),
                                                          QStringLiteral("org.freedesktop.portal.Screenshot"),
                                                          QStringLiteral("Screenshot"));
        msg << QString() << QVariantMap{{QStringLiteral("handle_token"), QStringLiteral("raw")}};
        QDBusConnection c = bus.connect(QStringLiteral("p-raw"));
        QCOMPARE(prctl(PR_SET_DUMPABLE, 0, 0, 0, 0), 0);
        const QDBusMessage reply = c.call(msg, QDBus::Block, 5000);
        QCOMPARE(reply.type(), QDBusMessage::ErrorMessage);
        QCOMPARE(reply.errorName(), QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"));
        fake.terminate();
        fake.waitForFinished(3000);
    }

    // pinch недампируемый (main): на время вызовов портала ScopedDumpable открывает окно, затем закрывает.
    void capturesWhenNotDumpable()
    {
        QTemporaryDir dir;
        const QString img = dir.filePath(QStringLiteral("portal.png"));
        DBusTestBus bus;
        QVERIFY(bus.start());
        QProcess fake;
        QVERIFY(bus.startService(fake, QStringLiteral(FAKE_PORTAL_PATH), {QStringLiteral("ok"), img},
                                 QStringLiteral("org.freedesktop.portal.Desktop")));
        QCOMPARE(prctl(PR_SET_DUMPABLE, 0, 0, 0, 0), 0);
        QString error;
        const auto cap = captureWithPortal(bus.connect(QStringLiteral("p-nodump")), {QRect(0, 0, 4, 2)}, &error);
        QCOMPARE(prctl(PR_GET_DUMPABLE, 0, 0, 0, 0), 0); // окно закрыто
        QVERIFY2(cap.has_value(), qPrintable(error));
        QCOMPARE(cap->image.pixel(0, 0), qRgb(0, 0, 0xff));
        fake.terminate();
        fake.waitForFinished(3000);
    }

    // Трассировщик подключился ещё до PR_SET_DUMPABLE=0: окно не открывается, снимок прерывается с понятной ошибкой.
    void abortsWhenTraced()
    {
        QTemporaryDir dir;
        DBusTestBus bus;
        QVERIFY(bus.start());
        QProcess fake;
        QVERIFY(bus.startService(fake, QStringLiteral(FAKE_PORTAL_PATH), {QStringLiteral("ok"), dir.filePath(QStringLiteral("x.png"))},
                                 QStringLiteral("org.freedesktop.portal.Desktop")));
        TestTracer tracer;
        if (!tracer.attach(::getpid()))
            QSKIP("ptrace is not permitted in this environment", "");
        QCOMPARE(prctl(PR_SET_DUMPABLE, 0, 0, 0, 0), 0);
        QString error;
        const bool captured = captureWithPortal(bus.connect(QStringLiteral("p-traced")), {QRect(0, 0, 4, 2)}, &error).has_value();
        tracer.release();
        QVERIFY(!captured);
        QCOMPARE(error, qtTrId("error.capture.tracer_attached"));
        fake.terminate();
        fake.waitForFinished(3000);
    }

    // Старый портал (< 1.19) без org.freedesktop.host.portal.Registry: ошибка регистрации не мешает снимку.
    void capturesWithoutRegistry()
    {
        QTemporaryDir dir;
        const QString img = dir.filePath(QStringLiteral("portal.png"));
        DBusTestBus bus;
        QVERIFY(bus.start());
        QProcess fake;
        QVERIFY(bus.startService(fake, QStringLiteral(FAKE_PORTAL_PATH), {QStringLiteral("noregistry"), img},
                                 QStringLiteral("org.freedesktop.portal.Desktop")));
        QString error;
        const auto cap = captureWithPortal(bus.connect(QStringLiteral("p-noreg")), {QRect(0, 0, 4, 2)}, &error);
        QVERIFY2(cap.has_value(), qPrintable(error));
        QCOMPARE(cap->image.pixel(0, 0), qRgb(0, 0, 0xff));
        fake.terminate();
        fake.waitForFinished(3000);
    }

    void deniedIsExplained()
    {
        expectError(QStringLiteral("deny"), qtTrId("error.capture.portal.denied"));
    }

    void timeoutIsReported()
    {
        expectError(QStringLiteral("silent"), qtTrId("error.capture.portal.timeout"), 500);
    }

    // Тайм-аут: pinch закрывает запрос (Request.Close), и портал потом не пишет файл со снимком, который никто не удалит.
    void timeoutClosesRequest()
    {
        QTemporaryDir dir;
        const QString img = dir.filePath(QStringLiteral("portal.png"));
        DBusTestBus bus;
        QVERIFY(bus.start());
        QProcess fake;
        QVERIFY(bus.startService(fake, QStringLiteral(FAKE_PORTAL_PATH), {QStringLiteral("late"), img},
                                 QStringLiteral("org.freedesktop.portal.Desktop")));
        QString error;
        QVERIFY(!captureWithPortal(bus.connect(QStringLiteral("p-late")), {QRect(0, 0, 4, 2)}, &error, 300).has_value());
        QVERIFY2(error.contains(qtTrId("error.capture.portal.timeout")), qPrintable(error));
        QVERIFY(QFile::exists(img + QStringLiteral(".closed"))); // Close — блокирующий вызов: метка уже есть
        QTest::qWait(1200);                                       // позже, чем «портал» ответил бы без Close
        QVERIFY(!QFile::exists(img));
        fake.terminate();
        fake.waitForFinished(3000);
    }

    void fifoIsRejectedWithoutHang()
    {
        QElapsedTimer t;
        t.start();
        expectError(QStringLiteral("fifo"), qtTrId("error.capture.portal.not_regular_file"));
        QVERIFY(t.elapsed() < 10000);
    }

    void foreignHostIsRejected()
    {
        expectError(QStringLiteral("host"), qtTrId("error.capture.portal.bad_uri"));
    }

    void nonFileSchemeIsRejected()
    {
        expectError(QStringLiteral("http"), qtTrId("error.capture.portal.bad_uri"));
    }

    void symlinkNotDeleted()
    {
        QTemporaryDir dir;
        const QString img = dir.filePath(QStringLiteral("portal.png"));
        DBusTestBus bus;
        QVERIFY(bus.start());
        QProcess fake;
        QVERIFY(bus.startService(fake, QStringLiteral(FAKE_PORTAL_PATH), {QStringLiteral("symlink"), img},
                                 QStringLiteral("org.freedesktop.portal.Desktop")));
        QString error;
        QTest::ignoreMessage(QtWarningMsg, qPrintable(qtTrId("warning.capture.portal.file_kept").arg(img)));
        QVERIFY2(captureWithPortal(bus.connect(QStringLiteral("p-l")), {QRect(0, 0, 4, 2)}, &error).has_value(), qPrintable(error));
        QVERIFY(QFileInfo(img).isSymLink()); // симлинк не тронут
        fake.terminate();
        fake.waitForFinished(3000);
    }

private:
    void expectError(const QString& mode, const QString& mustContain, int timeoutMs = 15000)
    {
        QTemporaryDir dir;
        DBusTestBus bus;
        QVERIFY(bus.start());
        QProcess fake;
        QVERIFY(bus.startService(fake, QStringLiteral(FAKE_PORTAL_PATH), {mode, dir.filePath(QStringLiteral("x.png"))},
                                 QStringLiteral("org.freedesktop.portal.Desktop")));
        QString error;
        QVERIFY(!captureWithPortal(bus.connect(QStringLiteral("p-") + mode), {QRect(0, 0, 4, 2)}, &error, timeoutMs).has_value());
        QVERIFY2(error.contains(mustContain), qPrintable(error));
        fake.terminate();
        fake.waitForFinished(3000);
    }
};

QTEST_GUILESS_MAIN(TestPortalCapture)
#include "test_portalcapture.moc"
