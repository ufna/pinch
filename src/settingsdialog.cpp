#include "settingsdialog.h"

#include "appicon.h"
#include "output.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QSystemTrayIcon>
#include <QVBoxLayout>

namespace {
class SettingsDialog : public QDialog {
public:
    explicit SettingsDialog(const Settings& settings)
        : m_previous(settings)
    {
        setWindowTitle(qtTrId("settings.title"));
        setMinimumWidth(580);

        auto* layout = new QVBoxLayout(this);
        auto* content = new QHBoxLayout;
        layout->addLayout(content, 1);
        auto* sections = new QListWidget(this);
        sections->setIconSize(QSize(22, 22));
        sections->setUniformItemSizes(true);
        sections->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        sections->addItem(new QListWidgetItem(QIcon::fromTheme(QStringLiteral("preferences-system")),
                                              qtTrId("settings.general_group")));
        sections->addItem(new QListWidgetItem(QIcon::fromTheme(QStringLiteral("document-save")),
                                              qtTrId("settings.saving_group")));
        sections->addItem(new QListWidgetItem(QIcon::fromTheme(QStringLiteral("draw-freehand")),
                                              qtTrId("settings.annotations_group")));
        sections->addItem(new QListWidgetItem(QIcon::fromTheme(QStringLiteral("help-about")),
                                              qtTrId("settings.about_group")));
        sections->setFixedWidth(qMax(148, sections->sizeHintForColumn(0) + 20));
        content->addWidget(sections);

        auto* pages = new QStackedWidget(this);
        content->addWidget(pages, 1);
        auto* general = new QWidget(pages);
        auto* generalLayout = new QVBoxLayout(general);
        m_showTrayIcon = new QCheckBox(qtTrId("settings.show_tray_icon"), general);
        generalLayout->addWidget(m_showTrayIcon);
        generalLayout->addStretch();
        pages->addWidget(general);

        auto* saving = new QWidget(pages);
        auto* savingForm = new QFormLayout(saving);
        pages->addWidget(saving);
        auto* folderRow = new QHBoxLayout;
        m_directory = new QLineEdit(saving);
        m_directory->setReadOnly(true);
        m_directory->setFocusPolicy(Qt::ClickFocus);
        m_directory->setPlaceholderText(screenshotsDir());
        auto* browse = new QPushButton(qtTrId("settings.browse"), saving);
        folderRow->addWidget(m_directory, 1);
        folderRow->addWidget(browse);
        savingForm->addRow(qtTrId("settings.folder"), folderRow);

        m_filenameTemplate = new QLineEdit(saving);
        const QString help = qtTrId("settings.filename_help")
            .arg(QStringLiteral("<yyyy>, <yy>, <MM>, <dd>, <HH>, <hh>, <mm>, <ss>"),
                 QStringLiteral("<#>"), QStringLiteral("<###>"));
        m_filenameTemplate->setToolTip(QStringLiteral("<p>%1</p>").arg(help.toHtmlEscaped()));
        savingForm->addRow(qtTrId("settings.filename"), m_filenameTemplate);
        auto* preview = new QLabel(saving);
        preview->setTextFormat(Qt::PlainText);
        preview->setWordWrap(true);
        savingForm->addRow(qtTrId("settings.filename_preview"), preview);
        connect(m_filenameTemplate, &QLineEdit::textChanged, preview, [preview](const QString& pattern) {
            preview->setText(isValidFilenameTemplate(pattern)
                ? suggestedScreenshotName(pattern, {}, QDateTime::currentDateTime())
                : qtTrId("settings.filename_invalid"));
        });

        auto* annotations = new QWidget(pages);
        auto* annotationForm = new QFormLayout(annotations);
        pages->addWidget(annotations);
        m_colorButton = new QPushButton(annotations);
        m_colorButton->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        annotationForm->addRow(qtTrId("settings.color"), m_colorButton);
        m_thickness = new QSpinBox(annotations);
        m_thickness->setRange(1, 40);
        m_thickness->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        annotationForm->addRow(qtTrId("settings.thickness"), m_thickness);

        auto* about = new QWidget(pages);
        auto* aboutLayout = new QVBoxLayout(about);
        auto* identity = new QHBoxLayout;
        auto* icon = new QLabel(about);
        icon->setPixmap(appIcon().pixmap(QSize(48, 48)));
        identity->addWidget(icon, 0, Qt::AlignTop);
        auto* details = new QVBoxLayout;
        auto* version = new QLabel(QStringLiteral("Pinch %1").arg(QCoreApplication::applicationVersion()), about);
        QFont versionFont = version->font();
        versionFont.setBold(true);
        version->setFont(versionFont);
        details->addWidget(version);
        auto* repository = new QLabel(QStringLiteral("<a href=\"https://github.com/ufna/pinch\">github.com/ufna/pinch</a>"), about);
        repository->setTextFormat(Qt::RichText);
        repository->setTextInteractionFlags(Qt::TextBrowserInteraction);
        repository->setOpenExternalLinks(true);
        details->addWidget(repository, 0, Qt::AlignLeft);
        identity->addLayout(details, 1);
        aboutLayout->addLayout(identity);
        aboutLayout->addStretch();
        pages->addWidget(about);

        connect(sections, &QListWidget::currentRowChanged, pages, &QStackedWidget::setCurrentIndex);
        sections->setCurrentRow(0);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel
                                                | QDialogButtonBox::RestoreDefaults, this);
        layout->addWidget(buttons);
        setValues(m_previous);
        resize(QSize(680, qMax(250, sizeHint().height())).expandedTo(minimumSizeHint()));

        connect(browse, &QPushButton::clicked, this, [this] {
            const QString current = m_directory->text();
            const QString directory = QFileDialog::getExistingDirectory(this, qtTrId("settings.folder"),
                                                                      current.isEmpty() ? screenshotsDir() : current);
            if (!directory.isEmpty())
                m_directory->setText(directory);
        });
        connect(m_colorButton, &QPushButton::clicked, this, [this] {
            const QColor color = QColorDialog::getColor(m_color, this, qtTrId("settings.color"));
            if (color.isValid())
                setColor(color);
        });
        connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked,
                this, [this] { setValues(Settings{}); });
        connect(buttons, &QDialogButtonBox::accepted, this, [this, sections] {
            const QString pattern = m_filenameTemplate->text().trimmed();
            if (!isValidFilenameTemplate(pattern)) {
                sections->setCurrentRow(1);
                m_filenameTemplate->setFocus();
                return;
            }
            const Settings settings{m_color, m_thickness->value(), m_directory->text(), pattern,
                                    m_showTrayIcon->isChecked()};
            if (!settings.saveChanges(m_previous)) {
                QMessageBox::warning(this, windowTitle(), qtTrId("settings.save_failed"));
                return;
            }
            if (settings.showTrayIcon && !m_previous.showTrayIcon && QSystemTrayIcon::isSystemTrayAvailable())
                QProcess::startDetached(QCoreApplication::applicationFilePath(), {QStringLiteral("--tray")});
            accept();
        });
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    }

private:
    void setValues(const Settings& settings)
    {
        m_directory->setText(settings.saveDirectory);
        m_filenameTemplate->setText(settings.filenameTemplate);
        setColor(settings.color);
        m_thickness->setValue(settings.thickness);
        m_showTrayIcon->setChecked(settings.showTrayIcon);
    }

    void setColor(const QColor& color)
    {
        m_color = color;
        QPixmap swatch(16, 16);
        swatch.fill(color);
        m_colorButton->setIcon(QIcon(swatch));
        m_colorButton->setText(color.name());
    }

    const Settings m_previous;
    QLineEdit* m_directory;
    QLineEdit* m_filenameTemplate;
    QPushButton* m_colorButton;
    QSpinBox* m_thickness;
    QCheckBox* m_showTrayIcon;
    QColor m_color;
};
}

QDialog* createSettingsDialog(const Settings& settings)
{
    return new SettingsDialog(settings);
}
