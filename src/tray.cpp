#include "tray.h"

#include "appicon.h"
#include "settingsdialog.h"

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QSystemTrayIcon>

#ifdef PINCH_HAVE_KSTATUSNOTIFIERITEM
#include <KStatusNotifierItem>
#endif

#include <memory>

int runTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        if (!Settings::load().showTrayIcon)
            return 0;
        QMessageBox::warning(nullptr, QCoreApplication::applicationName(), qtTrId("tray.unavailable"));
        return 1;
    }

    // Захват в отдельном процессе сохраняет свой оверлей и владение буфером обмена.
    const auto capture = [] {
        if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), {}))
            QMessageBox::warning(nullptr, QCoreApplication::applicationName(), qtTrId("tray.launch_failed"));
    };
    const QString title = QStringLiteral("Pinch %1").arg(QCoreApplication::applicationVersion());
    const QString subtitle = qtTrId("tray.tooltip");
    QPointer<QDialog> settings;
    std::unique_ptr<QMenu> menu;
#ifdef PINCH_HAVE_KSTATUSNOTIFIERITEM
    std::unique_ptr<KStatusNotifierItem> tray;
#else
    std::unique_ptr<QSystemTrayIcon> tray;
#endif

    const auto updateTray = [&] {
        if (!Settings::load().showTrayIcon) {
            tray.reset();
            menu.reset();
            return;
        }
        if (tray)
            return;

        menu = std::make_unique<QMenu>();
        QObject::connect(menu->addAction(qtTrId("tray.capture")), &QAction::triggered, menu.get(), capture);
        QObject::connect(menu->addAction(qtTrId("tray.settings")), &QAction::triggered, menu.get(), [&settings] {
            if (!settings) {
                settings = createSettingsDialog(Settings::load());
                settings->setAttribute(Qt::WA_DeleteOnClose);
            }
            settings->show();
            settings->raise();
            settings->activateWindow();
        });
        menu->addSeparator();
        QObject::connect(menu->addAction(qtTrId("tray.quit")), &QAction::triggered, menu.get(), &QCoreApplication::quit);

#ifdef PINCH_HAVE_KSTATUSNOTIFIERITEM
        tray = std::make_unique<KStatusNotifierItem>(QStringLiteral("pinch"));
        tray->setTitle(QStringLiteral("Pinch"));
        tray->setIconByPixmap(appIcon());
        tray->setToolTipTitle(title);
        tray->setToolTipSubTitle(subtitle);
        tray->setStandardActionsEnabled(false);
        tray->setContextMenu(menu.release());
        QObject::connect(tray.get(), &KStatusNotifierItem::activateRequested, tray.get(), capture);
        tray->setStatus(KStatusNotifierItem::Active);
#else
        tray = std::make_unique<QSystemTrayIcon>(appIcon());
        tray->setToolTip(title + QLatin1Char('\n') + subtitle);
        tray->setContextMenu(menu.get());
        QObject::connect(tray.get(), &QSystemTrayIcon::activated, tray.get(), [capture](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger)
                capture();
        });
        tray->show();
#endif
    };

    // QSettings заменяет файл при сохранении: наблюдаем за каталогом.
    const QString configDir = QFileInfo(Settings::fileName()).absolutePath();
    QDir().mkpath(configDir);
    QFileSystemWatcher watcher({configDir});
    QObject::connect(&watcher, &QFileSystemWatcher::directoryChanged, &watcher, updateTray);
    updateTray();
    const int result = QApplication::exec();
    delete settings.data();
    return result;
}
