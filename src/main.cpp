#include "appicon.h"
#include "capture.h"
#include "capturebackend.h"
#include "i18n.h"
#include "instancelock.h"
#include "output.h"
#include "overlaycontroller.h"
#include "overlaysession.h"
#include "savednotification.h"
#include "settings.h"
#include "settingsdialog.h"
#include "tray.h"

#include <QApplication>
#include <QClipboard>
#include <QCommandLineParser>
#include <QDialog>
#include <QDir>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QTimer>

#include <algorithm>
#include <memory>
#include <sys/prctl.h>

namespace {
void saveStyle(const OverlayController& controller, const Settings& previous)
{
    Settings settings = previous;
    settings.color = controller.style().color;
    settings.thickness = controller.style().thickness;
    settings.saveChanges(previous);
}
}

int main(int argc, char** argv)
{
    const bool trayRequested = std::any_of(argv + 1, argv + argc, [](const char* arg) {
        return qstrcmp(arg, "--tray") == 0;
    });
    // Снимок в памяти не должен попасть в core-дамп или читаться через ptrace другими процессами пользователя.
    // Исключение — только сами вызовы D-Bus к KWin и порталу: они опознают вызывающего через /proc/<pid>, и на время
    // вызова процесс становится дампируемым (ScopedDumpable, src/dumpable.h).
    // PINCH_ALLOW_TRACE=1 (ровно «1») — осознанное исключение пользователя для запуска под strace (иначе strace не читает строки).
    // Предупреждение выводим позже: до установки переводов qtTrId ещё не умеет находить текст.
    const bool dumpableFailed = qgetenv("PINCH_ALLOW_TRACE") != "1" && prctl(PR_SET_DUMPABLE, 0, 0, 0, 0) != 0;
    if (!trayRequested) {
        // Оверлею не нужны платформенная тема, менеджер сессии X11 и мост AT-SPI.
        QApplication::setDesktopSettingsAware(false);
        qunsetenv("SESSION_MANAGER");
        qputenv("NO_AT_BRIDGE", "1");
    }

    QApplication app(argc, argv);
    // Язык — по системной локали (английский — запасной); до разбора командной строки, чтобы --help был переведён.
    installTranslations(app, QLocale::system());
    if (dumpableFailed)
        qWarning("%s", qPrintable(qtTrId("log.dumpable")));
    QApplication::setApplicationName(QStringLiteral("pinch"));
    // Имя .desktop (без расширения): под Wayland это app_id окон, по нему окружение находит иконку и название.
    QGuiApplication::setDesktopFileName(QStringLiteral(PINCH_APP_ID));
    QApplication::setApplicationVersion(QStringLiteral(PINCH_VERSION));
    // Иконка окна по умолчанию: её получают и стандартные диалоги (Сохранить как, сообщения).
    QApplication::setWindowIcon(appIcon());
    // После Ctrl+C окно закрыто, но процесс должен жить, пока владеет буфером обмена.
    QApplication::setQuitOnLastWindowClosed(false);

    QCommandLineParser parser;
    parser.setApplicationDescription(qtTrId("app.description"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption trayOption(QStringLiteral("tray"), qtTrId("app.option.tray"));
    parser.addOption(trayOption);
    parser.process(app);

    const bool trayMode = parser.isSet(trayOption);
    InstanceLock lock;
    const QString lockPath = trayMode ? defaultLockPath(u"pinch-tray.lock") : defaultLockPath();
    if (lockPath.isEmpty()) {
        qWarning("%s", qPrintable(qtTrId("log.no_runtime_dir")));
    } else {
        switch (lock.tryAcquire(lockPath)) {
        case InstanceLock::Result::Acquired:
            break;
        case InstanceLock::Result::Busy:
            return 0;
        case InstanceLock::Result::Error:
            qWarning("%s", qPrintable(qtTrId("log.lock_failed").arg(lockPath)));
            break;
        }
    }

    if (trayMode) {
        QGuiApplication::setDesktopFileName(QStringLiteral(PINCH_APP_ID ".Tray"));
        return runTray();
    }

    const CaptureEnvironment environment = detectEnvironment();
    if (xwaylandFallback(environment))
        qWarning("%s", qPrintable(qtTrId("warning.capture.xwayland")));
    QStringList captureErrors;
    CaptureMethod method = CaptureMethod::X11;
    std::optional<Capture> capture = captureScreens(environment, &captureErrors, &method);
    if (!capture) {
        const QString text = qtTrId("error.capture.failed") + QLatin1Char('\n') + captureErrors.join(QLatin1Char('\n'));
        qCritical("%s", qPrintable(text));
        // Диалог может открыться без фокуса и остаться незамеченным — следующий хоткей должен работать.
        lock.release();
        QMessageBox::critical(nullptr, qtTrId("error.capture.title"), text);
        return 1;
    }
    // Какой способ сработал — для ручной проверки (README) и отчётов об ошибках.
    qInfo("%s", qPrintable(qtTrId("log.capture.method").arg(captureMethodName(method))));

    Settings settings = Settings::load();
    const QString saveDir = settings.saveDirectory.isEmpty() ? screenshotsDir() : settings.saveDirectory;
    QDir().mkpath(saveDir);
    auto* controller = new OverlayController(std::move(*capture), settings, saveDir);
    auto* session = new OverlaySession(controller);
    QObject::connect(controller, &OverlayController::settingsRequested, &app, [controller, session, &settings] {
        const Settings previous = Settings::load();
        const std::unique_ptr<QDialog> dialog(createSettingsDialog(previous));
        session->hide();
        if (dialog->exec() == QDialog::Accepted) {
            const Settings current = Settings::load();
            controller->applySettings(previous, current);
            if (current.color != previous.color)
                settings.color = current.color;
            if (current.thickness != previous.thickness)
                settings.thickness = current.thickness;
        }
        session->show();
    });

    SavedNotification notification;
    QClipboard* clipboard = QGuiApplication::clipboard();
    const auto quitWhenIdle = [&notification, clipboard] {
        if (!clipboard->ownsClipboard() && !notification.isActive())
            QApplication::quit();
    };
    const auto finishCapture = [controller, session, &lock, &settings] {
        saveStyle(*controller, settings);
        lock.release();
        // После захвата остаётся только буфер обмена или уведомление, а не снимок всего рабочего стола.
        session->deleteLater();
        controller->deleteLater();
    };
    QObject::connect(controller, &OverlayController::saved, &notification, &SavedNotification::show);
    QObject::connect(&notification, &SavedNotification::dismissed, &app, quitWhenIdle);
    QObject::connect(controller, &OverlayController::finished, &app, [finishCapture, quitWhenIdle] {
        finishCapture();
        quitWhenIdle();
    });
    QObject::connect(controller, &OverlayController::copyRequested, &app,
                     [&app, clipboard, finishCapture, quitWhenIdle](const QImage& image) {
        copyToClipboard(image);
        finishCapture();
        QObject::connect(clipboard, &QClipboard::changed, &app, [quitWhenIdle](QClipboard::Mode mode) {
            if (mode == QClipboard::Clipboard)
                quitWhenIdle();
        });
        // Enter может ещё отправить уведомление после копирования и скрытия оверлея.
        QTimer::singleShot(0, &app, quitWhenIdle);
    });

    QPointer<OverlaySession> sessionGuard(session);
    QPointer<OverlayController> controllerGuard(controller);
    session->show();
    const int rc = app.exec();
    // При выходе вне обычного завершения сначала удаляем сессию, чьи окна обращаются к контроллеру.
    delete sessionGuard.data();
    delete controllerGuard.data();
    return rc;
}
