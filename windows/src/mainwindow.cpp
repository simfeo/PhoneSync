#include "mainwindow.h"

#include "widgets.h"
#include "wifiserver.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateEdit>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QGraphicsDropShadowEffect>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QStyle>
#include <QSysInfo>
#include <QSystemTrayIcon>
#include <QThread>
#include <QTime>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

#include <windows.h>
#include <dwmapi.h>

namespace
{
    QFrame* makeCard(QWidget* parent)
    {
        auto* card = new QFrame(parent);
        card->setObjectName(QStringLiteral("card"));
        auto* shadow = new QGraphicsDropShadowEffect(card);
        shadow->setBlurRadius(36);
        shadow->setOffset(0, 10);
        shadow->setColor(QColor(0, 0, 0, 110));
        card->setGraphicsEffect(shadow);
        return card;
    }

    QLabel* makeLabel(const QString& text, const char* objectName, QWidget* parent)
    {
        auto* label = new QLabel(text, parent);
        label->setObjectName(QLatin1String(objectName));
        return label;
    }

    QString shortDate(const QDate& date)
    {
        return QLocale().toString(date, QStringLiteral("d MMM yyyy"));
    }

    // Returns the chosen folder relative to the archive root when it lies inside it, else as
    // an absolute path (the sync joins it with the root, which keeps an absolute path as is).
    QString pickDeviceFolder(QWidget* parent, const QString& root, const QString& current)
    {
        const QString start = current.isEmpty() ? root : QDir(root).filePath(current);
        const QString dir = QFileDialog::getExistingDirectory(parent, QCoreApplication::translate("MainWindow", "Device folder"), start);
        if (dir.isEmpty())
            return {};
        const QString relative = QDir(root).relativeFilePath(dir);
        if (relative.startsWith(QStringLiteral("..")) || QDir::isAbsolutePath(relative))
            return QDir::toNativeSeparators(dir);
        return QDir::toNativeSeparators(relative);
    }

    QWidget* folderRow(QLineEdit* edit, QPushButton* browse, QWidget* parent)
    {
        auto* row = new QWidget(parent);
        auto* lay = new QHBoxLayout(row);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(6);
        edit->setParent(row);
        browse->setParent(row);
        browse->setText(QStringLiteral("..."));
        browse->setObjectName(QStringLiteral("iconButton"));
        browse->setCursor(Qt::PointingHandCursor);
        browse->setFixedWidth(40);
        lay->addWidget(edit, 1);
        lay->addWidget(browse);
        return row;
    }
}

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("PhoneSync"));
    {
        SyncOrb iconOrb;
        iconOrb.setAttribute(Qt::WA_TranslucentBackground);
        iconOrb.resize(256, 256);
        iconOrb.setColor(theme::kAccent);
        setWindowIcon(QIcon(iconOrb.grab()));
    }
    resize(1080, 660);
    setMinimumSize(960, 600);

    auto* backdrop = new Backdrop(this);
    setCentralWidget(backdrop);
    auto* root = new QVBoxLayout(backdrop);
    root->setContentsMargins(28, 22, 28, 22);
    root->setSpacing(18);

    auto* header = new QHBoxLayout;
    auto* titles = new QVBoxLayout;
    titles->setSpacing(0);
    titles->addWidget(makeLabel(QStringLiteral("PhoneSync"), "appTitle", backdrop));
    titles->addWidget(makeLabel(tr("Camera roll to photo archive"), "appSubtitle", backdrop));
    header->addLayout(titles);
    header->addStretch();
    m_pill = new StatusPill(backdrop);
    header->addWidget(m_pill, 0, Qt::AlignVCenter);
    header->addSpacing(8);
    auto* about = new QPushButton(tr("About"), backdrop);
    about->setObjectName(QStringLiteral("linkButton"));
    about->setCursor(Qt::PointingHandCursor);
    connect(about, &QPushButton::clicked, this, &MainWindow::showAboutDialog);
    header->addWidget(about, 0, Qt::AlignVCenter);
    auto* quit = new QPushButton(tr("Quit"), backdrop);
    quit->setObjectName(QStringLiteral("linkButton"));
    quit->setCursor(Qt::PointingHandCursor);
    quit->setToolTip(tr("Exit PhoneSync; phones cannot sync until it runs again"));
    connect(quit, &QPushButton::clicked, this, &MainWindow::quitApp);
    header->addWidget(quit, 0, Qt::AlignVCenter);
    root->addLayout(header);

    auto* body = new QHBoxLayout;
    body->setSpacing(20);
    body->addWidget(buildDeviceCard(), 3);
    body->addWidget(buildCenter(), 4);
    body->addWidget(buildSettingsCard(), 4);
    root->addLayout(body, 1);
    root->addWidget(buildFooter());

    m_poll = new QTimer(this);
    m_poll->setInterval(3000);
    connect(m_poll, &QTimer::timeout, this, &MainWindow::refreshDevices);
    m_scanDebounce = new QTimer(this);
    m_scanDebounce->setSingleShot(true);
    m_scanDebounce->setInterval(450);
    connect(m_scanDebounce, &QTimer::timeout, this, [this] { startJob(true); });

    setState(State::NoDevice);
    refreshDevices();
    m_poll->start();
    setupWifi();
    setupTray();
    // Logoff, shutdown and an installer updating the app (Restart Manager) all ask through
    // WM_QUERYENDSESSION; hiding to the tray then would block them, so quit for real.
    connect(qApp, &QGuiApplication::commitDataRequest, this, [this] { m_quitting = true; });
}

MainWindow::~MainWindow()
{
    if (m_thread)
    {
        m_engine->cancel();
        m_thread->wait();
    }
}

void MainWindow::showEvent(QShowEvent* event)
{
    QMainWindow::showEvent(event);
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(winId()), 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    // Closing hides to the tray so phones can still sync; Quit lives in the tray menu.
    if (m_tray && !m_quitting)
    {
        hide();
        event->ignore();
        static bool told = false;
        if (!told)
        {
            told = true;
            m_tray->showMessage(QStringLiteral("PhoneSync"), tr("Still listening for your phone. Quit from the tray icon."));
        }
        return;
    }
    if (m_thread)
    {
        m_engine->cancel();
        // A WPD call blocked on an unresponsive phone cannot be interrupted; never leave a
        // windowless process behind holding the exe and the device.
        if (!m_thread->wait(3000))
            TerminateProcess(GetCurrentProcess(), 0);
    }
    event->accept();
}

QWidget* MainWindow::buildDeviceCard()
{
    auto* card = makeCard(this);
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(22, 22, 22, 22);
    lay->setSpacing(10);

    lay->addWidget(makeLabel(tr("DEVICE"), "sectionTitle", card));
    m_phone = new PhoneGlyph(card);
    m_phone->setMinimumHeight(120);
    lay->addWidget(m_phone, 0, Qt::AlignHCenter);

    m_deviceCombo = new QComboBox(card);
    m_deviceCombo->setObjectName(QStringLiteral("deviceCombo"));
    connect(m_deviceCombo, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_loading)
            onDeviceChanged();
    });
    lay->addWidget(m_deviceCombo);
    m_deviceHint = makeLabel(QString(), "muted", card);
    m_deviceHint->setWordWrap(true);
    lay->addWidget(m_deviceHint);

    lay->addSpacing(8);
    auto* sep = new QFrame(card);
    sep->setObjectName(QStringLiteral("separator"));
    sep->setFixedHeight(1);
    lay->addWidget(sep);
    lay->addSpacing(4);

    lay->addWidget(makeLabel(tr("LAST SYNC"), "sectionTitle", card));
    m_lastSync = makeLabel(QStringLiteral("-"), "statValue", card);
    lay->addWidget(m_lastSync);
    m_lastSyncFiles = makeLabel(QString(), "muted", card);
    lay->addWidget(m_lastSyncFiles);
    lay->addStretch();

    auto* phones = new QPushButton(tr("Wi-Fi phones"), card);
    phones->setObjectName(QStringLiteral("ghostButton"));
    phones->setCursor(Qt::PointingHandCursor);
    connect(phones, &QPushButton::clicked, this, &MainWindow::showPhonesDialog);
    lay->addWidget(phones);

    auto* openFolder = new QPushButton(tr("Open archive folder"), card);
    openFolder->setObjectName(QStringLiteral("ghostButton"));
    openFolder->setCursor(Qt::PointingHandCursor);
    connect(openFolder, &QPushButton::clicked, this, [this] {
        const QString dir = SyncEngine::deviceDir(currentOptions(true));
        QDesktopServices::openUrl(QUrl::fromLocalFile(QDir(dir).exists() ? dir : m_root->text()));
    });
    lay->addWidget(openFolder);
    return card;
}

QWidget* MainWindow::buildCenter()
{
    auto* panel = new QWidget(this);
    auto* lay = new QVBoxLayout(panel);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);
    lay->addStretch();

    m_orb = new SyncOrb(panel);
    m_orb->setMinimumSize(240, 240);
    lay->addWidget(m_orb, 0, Qt::AlignHCenter);
    lay->addSpacing(6);

    m_headline = makeLabel(QString(), "headline", panel);
    m_headline->setAlignment(Qt::AlignCenter);
    lay->addWidget(m_headline);
    m_detail = makeLabel(QString(), "detail", panel);
    m_detail->setAlignment(Qt::AlignCenter);
    m_detail->setWordWrap(true);
    lay->addWidget(m_detail);
    lay->addSpacing(14);

    m_syncButton = new QPushButton(tr("Sync now"), panel);
    m_syncButton->setObjectName(QStringLiteral("primaryButton"));
    m_syncButton->setCursor(Qt::PointingHandCursor);
    m_syncButton->setMinimumSize(220, 50);
    connect(m_syncButton, &QPushButton::clicked, this, [this] {
        if (m_state == State::Syncing || m_state == State::Scanning)
        {
            if (m_engine)
                m_engine->cancel();
            return;
        }
        startJob(false);
    });
    lay->addWidget(m_syncButton, 0, Qt::AlignHCenter);

    m_rescanButton = new QPushButton(tr("Rescan"), panel);
    m_rescanButton->setObjectName(QStringLiteral("linkButton"));
    m_rescanButton->setCursor(Qt::PointingHandCursor);
    connect(m_rescanButton, &QPushButton::clicked, this, [this] { startJob(true); });
    lay->addWidget(m_rescanButton, 0, Qt::AlignHCenter);
    lay->addStretch();
    return panel;
}

QWidget* MainWindow::buildSettingsCard()
{
    auto* card = makeCard(this);
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(22, 22, 22, 22);
    lay->setSpacing(8);
    lay->addWidget(makeLabel(tr("ARCHIVE"), "sectionTitle", card));

    auto addField = [&](const QString& caption, QWidget* field) {
        lay->addSpacing(4);
        lay->addWidget(makeLabel(caption, "fieldLabel", card));
        lay->addWidget(field);
    };

    auto* rootRow = new QWidget(card);
    auto* rootLay = new QHBoxLayout(rootRow);
    rootLay->setContentsMargins(0, 0, 0, 0);
    rootLay->setSpacing(6);
    m_root = new QLineEdit(m_settings.archiveRoot(), rootRow);
    auto* browse = new QPushButton(QStringLiteral("..."), rootRow);
    browse->setObjectName(QStringLiteral("iconButton"));
    browse->setCursor(Qt::PointingHandCursor);
    browse->setFixedWidth(40);
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Archive root"), m_root->text());
        if (!dir.isEmpty())
        {
            m_root->setText(QDir::toNativeSeparators(dir));
            onSettingsEdited();
        }
    });
    rootLay->addWidget(m_root, 1);
    rootLay->addWidget(browse);
    addField(tr("Archive root"), rootRow);

    m_folder = new QLineEdit(card);
    m_folder->setPlaceholderText(tr("e.g. DCIMS22"));
    auto* browseFolder = new QPushButton(card);
    connect(browseFolder, &QPushButton::clicked, this, [this] {
        const QString picked = pickDeviceFolder(this, m_root->text().trimmed(), m_folder->text().trimmed());
        if (!picked.isEmpty())
        {
            m_folder->setText(picked);
            onSettingsEdited();
        }
    });
    addField(tr("Device folder"), folderRow(m_folder, browseFolder, card));

    auto* dateRow = new QWidget(card);
    auto* dateLay = new QHBoxLayout(dateRow);
    dateLay->setContentsMargins(0, 0, 0, 0);
    dateLay->setSpacing(6);
    m_date = new QDateEdit(QDate::currentDate(), dateRow);
    m_date->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
    m_date->setCalendarPopup(true);
    m_autoChip = new QPushButton(tr("Auto"), dateRow);
    m_autoChip->setCheckable(true);
    m_autoChip->setChecked(true);
    m_autoChip->setToolTip(tr("Name the folder after the newest new photo or video"));
    auto* today = new QPushButton(tr("Today"), dateRow);
    auto* yesterday = new QPushButton(tr("Yesterday"), dateRow);
    for (QPushButton* chip : { m_autoChip, today, yesterday })
    {
        chip->setObjectName(QStringLiteral("chip"));
        chip->setCursor(Qt::PointingHandCursor);
    }
    connect(m_autoChip, &QPushButton::clicked, this, [this](bool on) { setAutoDate(on); });
    connect(today, &QPushButton::clicked, this, [this] { setDateManually(QDate::currentDate()); });
    connect(yesterday, &QPushButton::clicked, this, [this] { setDateManually(QDate::currentDate().addDays(-1)); });
    connect(m_date, &QDateEdit::userDateChanged, this, [this] {
        if (!m_loading)
            setAutoDate(false);
    });
    dateLay->addWidget(m_date, 1);
    dateLay->addWidget(m_autoChip);
    dateLay->addWidget(today);
    dateLay->addWidget(yesterday);
    addField(tr("Sync folder date"), dateRow);

    m_sources = new QLineEdit(m_settings.sources().join(QStringLiteral("; ")), card);
    m_sources->setPlaceholderText(QStringLiteral("DCIM/Camera"));
    addField(tr("Phone folders (separate with ;)"), m_sources);

    lay->addSpacing(6);
    m_includeOlder = new QCheckBox(tr("Also copy older files missing from the archive"), card);
    lay->addWidget(m_includeOlder);

    lay->addStretch();
    lay->addWidget(makeLabel(tr("SAVE NEW FILES TO"), "sectionTitle", card));
    m_destPreview = makeLabel(QString(), "destPath", card);
    m_destPreview->setWordWrap(true);
    m_destPreview->setTextFormat(Qt::RichText);
    m_destPreview->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::TextSelectableByMouse);
    m_destPreview->setToolTip(tr("Open in Explorer (the closest existing folder if it is not created yet)"));
    connect(m_destPreview, &QLabel::linkActivated, this, [](const QString& link) {
        QDir dir(link);
        while (!dir.exists() && dir.cdUp())
        {
        }
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir.absolutePath()));
    });
    lay->addWidget(m_destPreview);

    for (QLineEdit* edit : { m_root, m_folder, m_sources })
        connect(edit, &QLineEdit::editingFinished, this, &MainWindow::onSettingsEdited);
    connect(m_folder, &QLineEdit::textChanged, this, [this] { updateLastSync(); });
    connect(m_date, &QDateEdit::dateChanged, this, [this] { updateLastSync(); });
    connect(m_includeOlder, &QCheckBox::toggled, this, &MainWindow::scheduleScan);
    return card;
}

QWidget* MainWindow::buildFooter()
{
    auto* card = makeCard(this);
    card->setObjectName(QStringLiteral("footer"));
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(18, 12, 18, 12);
    lay->setSpacing(8);

    auto* top = new QHBoxLayout;
    m_progressLabel = makeLabel(tr("Idle"), "muted", card);
    top->addWidget(m_progressLabel, 1);
    auto* toggle = new QPushButton(tr("Show log"), card);
    toggle->setObjectName(QStringLiteral("linkButton"));
    toggle->setCursor(Qt::PointingHandCursor);
    top->addWidget(toggle);
    lay->addLayout(top);

    m_progress = new QProgressBar(card);
    m_progress->setTextVisible(false);
    m_progress->setFixedHeight(6);
    m_progress->setRange(0, 1000);
    m_progress->setValue(0);
    lay->addWidget(m_progress);

    m_log = new QPlainTextEdit(card);
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(2000);
    m_log->setFixedHeight(120);
    m_log->setVisible(false);
    lay->addWidget(m_log);
    connect(toggle, &QPushButton::clicked, this, [this, toggle] {
        m_log->setVisible(!m_log->isVisible());
        toggle->setText(m_log->isVisible() ? tr("Hide log") : tr("Show log"));
    });
    return card;
}

DeviceInfo MainWindow::currentDevice() const
{
    const int index = m_deviceCombo->currentIndex();
    return index >= 0 && index < m_devices.size() ? m_devices[index] : DeviceInfo{};
}

SyncOptions MainWindow::currentOptions(bool dryRun) const
{
    SyncOptions options;
    const DeviceInfo device = currentDevice();
    options.deviceId = device.id;
    options.deviceName = device.name;
    options.archiveRoot = m_root->text().trimmed();
    options.deviceFolder = m_folder->text().trimmed();
    if (!m_autoDate)
        options.syncDate = m_date->date();
    for (const QString& s : m_sources->text().split(QLatin1Char(';'), Qt::SkipEmptyParts))
    {
        if (!s.trimmed().isEmpty())
            options.sources << s.trimmed();
    }
    if (options.sources.isEmpty())
        options.sources << QStringLiteral("DCIM/Camera");
    options.includeOlder = m_includeOlder->isChecked();
    options.dryRun = dryRun;
    return options;
}

void MainWindow::updatePill()
{
    const DeviceInfo device = currentDevice();
    if (device.id.isEmpty())
        m_pill->setStatus(tr("Not connected"), theme::kIdle);
    else if (device.wifi)
        m_pill->setStatus(tr("Wi-Fi: %1").arg(device.name), theme::kAccent);
    else
        m_pill->setStatus(tr("Connected"), theme::kAccent);
}

void MainWindow::refreshDevices()
{
    QVector<DeviceInfo> devices = wpd::listDevices();
    if (m_wifi)
    {
        for (const DeviceInfo& phone : m_wifi->onlinePhones())
        {
            const QString phoneId = phone.id.mid(int(qstrlen("wifi:")));
            if (!m_settings.phoneToken(phoneId).isEmpty())
                devices << phone;
        }
    }
    bool same = devices.size() == m_devices.size();
    for (int i = 0; same && i < devices.size(); ++i)
        same = devices[i].id == m_devices[i].id;
    if (same && !m_firstRefresh)
        return;
    m_firstRefresh = false;

    const QString previous = currentDevice().id;
    m_loading = true;
    QVector<DeviceInfo> known = m_devices;
    m_devices = devices;
    for (DeviceInfo& device : m_devices)
    {
        auto it = std::find_if(known.cbegin(), known.cend(), [&](const DeviceInfo& k) { return k.id == device.id; });
        if (!device.wifi)
            device.serial = it != known.cend() ? it->serial : wpd::readSerial(device.id);
    }
    m_deviceCombo->clear();
    int select = 0;
    for (int i = 0; i < m_devices.size(); ++i)
    {
        m_deviceCombo->addItem(m_devices[i].wifi ? tr("%1 (Wi-Fi)").arg(m_devices[i].name) : m_devices[i].name);
        if (m_devices[i].id == previous)
            select = i;
    }
    if (!m_devices.isEmpty())
        m_deviceCombo->setCurrentIndex(select);
    m_loading = false;

    if (m_devices.isEmpty() || previous != currentDevice().id)
        onDeviceChanged();
}

void MainWindow::onDeviceChanged()
{
    const DeviceInfo device = currentDevice();
    const bool connected = !device.id.isEmpty();
    m_phone->setConnected(connected);
    m_deviceCombo->setEnabled(m_devices.size() > 1);
    if (!connected)
    {
        m_deviceHint->setText(tr("Plug in the phone with a USB cable, unlock it and choose \"File transfer\"."));
        updatePill();
        if (m_state != State::Syncing && m_state != State::WifiReceiving)
            setState(State::NoDevice);
        // Keep the archive card from describing a phone that is gone.
        m_folder->clear();
        updateLastSync();
        return;
    }

    m_folder->setText(m_settings.folderForDevice(device));
    updatePill();
    if (device.wifi)
    {
        m_deviceHint->setText(tr("Connected over Wi-Fi"));
        if (m_state != State::WifiReceiving && m_state != State::Syncing)
            setState(State::WifiWaiting, tr("%1 is on Wi-Fi").arg(device.name),
                     tr("Tap \"Sync now\" on the phone to send new photos."));
        updateLastSync();
        return;
    }

    log(tr("Connected: %1").arg(device.name));
    m_deviceHint->setText(tr("Connected over USB (MTP)"));
    updateLastSync();
    scheduleScan();
}

void MainWindow::onSettingsEdited()
{
    m_settings.setArchiveRoot(m_root->text().trimmed());
    m_settings.setSources(currentOptions(true).sources);
    const DeviceInfo device = currentDevice();
    if (!device.id.isEmpty() && !m_folder->text().trimmed().isEmpty())
        m_settings.setFolderForDevice(device, m_folder->text().trimmed());
    updateLastSync();
    scheduleScan();
}

void MainWindow::scheduleScan()
{
    if (currentDevice().id.isEmpty() || currentDevice().wifi)
        return;
    if (m_thread)
    {
        m_pendingScan = true;
        return;
    }
    m_scanDebounce->start();
}

void MainWindow::updateLastSync()
{
    const SyncOptions options = currentOptions(true);
    if (options.deviceFolder.isEmpty())
    {
        m_lastSync->setText(QStringLiteral("-"));
        m_lastSyncFiles->clear();
        m_destPreview->setText(QStringLiteral("-"));
        return;
    }
    const LastSync last = SyncEngine::lastSync(SyncEngine::deviceDir(options));
    if (last.date.isValid())
    {
        const qint64 days = last.date.daysTo(QDate::currentDate());
        const QString when = days == 0 ? tr("today") : days == 1 ? tr("yesterday") : tr("%1 days ago").arg(days);
        m_lastSync->setText(shortDate(last.date));
        m_lastSyncFiles->setText(tr("Files: %1, %2").arg(last.files).arg(when));
    }
    else
    {
        m_lastSync->setText(tr("Never"));
        m_lastSyncFiles->setText(tr("No dated folders yet"));
    }
    const QString dest = QDir(SyncEngine::deviceDir(options)).filePath(m_date->date().toString(Qt::ISODate));
    m_destPreview->setText(QStringLiteral("<a href=\"%1\" style=\"color:#34d399; text-decoration:none;\">%2 &#8599;</a>")
        .arg(dest.toHtmlEscaped(), QDir::toNativeSeparators(dest).toHtmlEscaped()));
}

void MainWindow::setupWifi()
{
    auto options = [this](const DeviceInfo& phone) {
        SyncOptions o = currentOptions(true);
        o.deviceId = phone.id;
        o.deviceName = phone.name;
        o.deviceFolder = m_settings.folderForDevice(phone);
        o.dryRun = false;
        return o;
    };
    m_wifi = new WifiServer(m_settings, options, [this] { return m_state == State::Syncing; }, this);
    QString error;
    if (!m_wifi->start(&error))
    {
        log(tr("Wi-Fi sync unavailable: %1").arg(error));
        return;
    }
    log(tr("Waiting for phones on Wi-Fi, port %1").arg(kHttpPort));

    connect(m_wifi, &WifiServer::log, this, &MainWindow::log);
    connect(m_wifi, &WifiServer::onlineChanged, this, &MainWindow::refreshDevices);
    connect(m_wifi, &WifiServer::phonesChanged, this, &MainWindow::refreshDevices);
    connect(m_wifi, &WifiServer::sessionStarted, this,
            [this](const QString& deviceId, const QString& phone, int files, quint64 bytes, const QString& dest) {
        // Show the sending phone, so the archive card and last sync are about it, not the previous one.
        refreshDevices();
        for (int i = 0; i < m_devices.size(); ++i)
        {
            if (m_devices[i].id == deviceId)
                m_deviceCombo->setCurrentIndex(i);
        }
        m_progress->setValue(0);
        m_orb->setProgress(0);
        m_orb->setCenterText(QStringLiteral("0/%1").arg(files), tr("receiving"));
        m_pill->setStatus(tr("Wi-Fi: %1").arg(phone), theme::kAccent);
        m_destPreview->setText(QDir::toNativeSeparators(dest));
        setState(State::WifiReceiving, tr("Receiving from %1").arg(phone),
                 tr("Files: %1, %2 over Wi-Fi").arg(files).arg(SyncEngine::formatBytes(bytes)));
        if (m_tray && !isVisible())
            m_tray->showMessage(QStringLiteral("PhoneSync"), tr("Receiving new files from %1").arg(phone));
    });
    connect(m_wifi, &WifiServer::fileStarted, this, [this](int index, int total, const QString& name) {
        m_progressLabel->setText(tr("Receiving %1 of %2: %3").arg(index).arg(total).arg(name));
        m_orb->setCenterText(QStringLiteral("%1/%2").arg(index).arg(total), tr("receiving"));
    });
    connect(m_wifi, &WifiServer::bytesProgress, this, [this](quint64 done, quint64 total) {
        const double fraction = total ? double(done) / double(total) : 1.0;
        m_progress->setValue(int(fraction * 1000));
        m_orb->setProgress(fraction);
    });
    connect(m_wifi, &WifiServer::sessionFinished, this,
            [this](const QString& phone, int copied, int failed, quint64 bytes, const QString&) {
        m_orb->setProgress(-1);
        m_orb->setCenterText(QString::number(copied), tr("copied"));
        m_progress->setValue(1000);
        const QString summary = tr("Files: %1, %2").arg(copied).arg(SyncEngine::formatBytes(bytes));
        log(tr("Wi-Fi sync from %1: %2, failed: %3").arg(phone, summary).arg(failed));
        if (failed)
            setState(State::Error, tr("Failed files: %1").arg(failed), tr("From %1. The phone will retry next time.").arg(phone));
        else
            setState(State::Done, tr("Synced from %1").arg(phone), summary);
        if (m_tray && !isVisible())
            m_tray->showMessage(QStringLiteral("PhoneSync"), tr("Synced from %1. %2").arg(phone, summary));
        updatePill();
        updateLastSync();
    });
}

void MainWindow::showPairingDialog()
{
    if (!m_wifi)
        return;
    bringToFront();
    const QString code = m_wifi->startPairing();

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Pair a phone"));
    dialog.setMinimumWidth(380);
    auto* lay = new QVBoxLayout(&dialog);
    lay->setContentsMargins(28, 24, 28, 22);
    lay->setSpacing(10);
    auto* intro = makeLabel(tr("On the phone open PhoneSync, tap \"Find PCs\", choose this PC (%1) and enter this code:")
                                .arg(QSysInfo::machineHostName()), "detail", &dialog);
    intro->setWordWrap(true);
    lay->addWidget(intro);
    auto* codeLabel = makeLabel(code.left(3) + QLatin1Char(' ') + code.mid(3), "pairCode", &dialog);
    codeLabel->setAlignment(Qt::AlignCenter);
    lay->addWidget(codeLabel);
    auto* expires = makeLabel(QString(), "muted", &dialog);
    expires->setAlignment(Qt::AlignCenter);
    lay->addWidget(expires);
    auto* cancel = new QPushButton(tr("Cancel"), &dialog);
    cancel->setObjectName(QStringLiteral("ghostButton"));
    lay->addWidget(cancel, 0, Qt::AlignCenter);
    connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);

    const QDateTime deadline = QDateTime::currentDateTime().addSecs(300);
    QTimer tick;
    auto update = [&] {
        const qint64 left = qMax<qint64>(0, QDateTime::currentDateTime().secsTo(deadline));
        expires->setText(tr("Expires in %1").arg(QStringLiteral("%1:%2").arg(left / 60).arg(left % 60, 2, 10, QLatin1Char('0'))));
        if (left == 0)
            dialog.reject();
    };
    update();
    connect(&tick, &QTimer::timeout, &dialog, update);
    tick.start(1000);
    connect(m_wifi, &WifiServer::paired, &dialog, [&](const QString& phone) {
        dialog.accept();
        setState(State::Done, tr("Paired with %1").arg(phone), tr("Tap \"Sync now\" on the phone to send new photos."));
    });
    if (dialog.exec() != QDialog::Accepted)
        m_wifi->cancelPairing();
}

void MainWindow::showPhonesDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Wi-Fi phones"));
    dialog.setMinimumWidth(620);
    auto* lay = new QVBoxLayout(&dialog);
    lay->setContentsMargins(24, 20, 24, 20);
    lay->setSpacing(12);
    lay->addWidget(makeLabel(tr("PAIRED PHONES"), "sectionTitle", &dialog));

    auto* list = new QWidget(&dialog);
    auto* listLay = new QVBoxLayout(list);
    listLay->setContentsMargins(0, 0, 0, 0);
    listLay->setSpacing(10);
    lay->addWidget(list);

    std::function<void()> rebuild;
    rebuild = [&, this] {
        while (QLayoutItem* item = listLay->takeAt(0))
        {
            delete item->widget();
            delete item;
        }
        const auto phones = m_settings.pairedPhones();
        if (phones.isEmpty())
            listLay->addWidget(makeLabel(tr("No phones paired yet."), "muted", list));

        for (const AppSettings::PairedPhone& phone : phones)
        {
            auto* row = new QFrame(list);
            row->setObjectName(QStringLiteral("phoneRow"));
            auto* rowLay = new QHBoxLayout(row);
            rowLay->setContentsMargins(14, 10, 8, 10);
            rowLay->setSpacing(10);

            auto* info = new QVBoxLayout;
            info->setSpacing(2);
            info->addWidget(makeLabel(phone.name, "phoneName", row));
            const QString lastSync = phone.lastSync.isValid()
                ? tr("Last sync %1").arg(QLocale().toString(phone.lastSync, QLocale::ShortFormat))
                : tr("Not synced yet");
            const QVector<DeviceInfo> onlinePhones = m_wifi ? m_wifi->onlinePhones() : QVector<DeviceInfo>{};
            const bool online = std::any_of(onlinePhones.cbegin(), onlinePhones.cend(),
                [&](const DeviceInfo& d) { return d.id == AppSettings::wifiDevice(phone.id, phone.name).id; });
            info->addWidget(makeLabel((online ? tr("App open now") : tr("App not open")) + QStringLiteral(", ") + lastSync,
                                      "muted", row));
            rowLay->addLayout(info, 1);

            const DeviceInfo device = AppSettings::wifiDevice(phone.id, phone.name);
            auto* folder = new QLineEdit(m_settings.folderForDevice(device), row);
            folder->setToolTip(tr("Folder under the archive root"));
            connect(folder, &QLineEdit::editingFinished, this, [this, folder, device] {
                if (!folder->text().trimmed().isEmpty())
                    m_settings.setFolderForDevice(device, folder->text().trimmed());
            });
            auto* browse = new QPushButton(row);
            connect(browse, &QPushButton::clicked, this, [this, &dialog, folder, device] {
                const QString picked = pickDeviceFolder(&dialog, m_settings.archiveRoot(), folder->text().trimmed());
                if (picked.isEmpty())
                    return;
                folder->setText(picked);
                m_settings.setFolderForDevice(device, picked);
            });
            auto* folderBox = folderRow(folder, browse, row);
            folderBox->setFixedWidth(220);
            rowLay->addWidget(folderBox);

            auto* toggle = new QPushButton(phone.connected ? tr("Connected") : tr("Disconnected"), row);
            toggle->setObjectName(QStringLiteral("chip"));
            toggle->setCheckable(true);
            toggle->setChecked(phone.connected);
            toggle->setCursor(Qt::PointingHandCursor);
            toggle->setToolTip(tr("Disconnected phones stay paired but cannot sync"));
            toggle->setMinimumWidth(120);
            connect(toggle, &QPushButton::toggled, this, [this, toggle, id = phone.id, name = phone.name](bool on) {
                m_settings.setPhoneConnected(id, on);
                toggle->setText(on ? tr("Connected") : tr("Disconnected"));
                log(on ? tr("%1 connected").arg(name) : tr("%1 disconnected").arg(name));
            });
            rowLay->addWidget(toggle);

            auto* more = new QToolButton(row);
            more->setObjectName(QStringLiteral("moreButton"));
            more->setText(QString(QChar(0x22EE)));
            more->setCursor(Qt::PointingHandCursor);
            more->setPopupMode(QToolButton::InstantPopup);
            auto* menu = new QMenu(more);
            menu->addAction(tr("Remove from this PC..."), this, [&, this, id = phone.id, name = phone.name] {
                const auto answer = QMessageBox::question(&dialog, tr("Remove phone"),
                    tr("Remove %1 from this PC? It will have to pair again to sync. "
                       "Photos already in the archive stay.").arg(name));
                if (answer != QMessageBox::Yes)
                    return;
                m_settings.removePhone(id);
                log(tr("Removed %1").arg(name));
                QTimer::singleShot(0, &dialog, rebuild);
            });
            more->setMenu(menu);
            rowLay->addWidget(more);
            listLay->addWidget(row);
        }
    };
    rebuild();
    if (m_wifi)
    {
        connect(m_wifi, &WifiServer::phonesChanged, &dialog, [&] { QTimer::singleShot(0, &dialog, rebuild); });
        connect(m_wifi, &WifiServer::onlineChanged, &dialog, [&] { QTimer::singleShot(0, &dialog, rebuild); });
    }

    auto* buttons = new QHBoxLayout;
    auto* pair = new QPushButton(tr("Pair a new phone"), &dialog);
    pair->setObjectName(QStringLiteral("ghostButton"));
    pair->setCursor(Qt::PointingHandCursor);
    connect(pair, &QPushButton::clicked, this, &MainWindow::showPairingDialog);
    auto* close = new QPushButton(tr("Close"), &dialog);
    close->setObjectName(QStringLiteral("ghostButton"));
    close->setCursor(Qt::PointingHandCursor);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    buttons->addWidget(pair);
    buttons->addStretch();
    buttons->addWidget(close);
    lay->addSpacing(6);
    lay->addLayout(buttons);
    dialog.exec();
}

void MainWindow::showAboutDialog()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("About PhoneSync"));
    dialog.setMinimumWidth(460);
    auto* lay = new QVBoxLayout(&dialog);
    lay->setContentsMargins(28, 24, 28, 22);
    lay->setSpacing(8);

    lay->addWidget(makeLabel(QStringLiteral("PhoneSync"), "appTitle", &dialog));
    lay->addWidget(makeLabel(tr("Version %1").arg(QApplication::applicationVersion()), "phoneName", &dialog));
    lay->addWidget(makeLabel(QStringLiteral("Copyright 2026 simfeo"), "muted", &dialog));
    lay->addSpacing(8);

    lay->addWidget(makeLabel(tr("Language"), "fieldLabel", &dialog));
    auto* language = new QComboBox(&dialog);
    language->addItem(tr("Same as Windows"), QString());
    // Native names, so a user stuck in a language they cannot read still finds their own.
    const std::pair<const char*, const char16_t*> languages[] = {
        { "en", u"English" }, { "de", u"Deutsch" }, { "es", u"Espa\u00f1ol" }, { "fr", u"Fran\u00e7ais" },
        { "it", u"Italiano" }, { "pt", u"Portugu\u00eas" },
        { "uk", u"\u0423\u043a\u0440\u0430\u0457\u043d\u0441\u044c\u043a\u0430" },
        { "ja", u"\u65e5\u672c\u8a9e" }, { "ko", u"\ud55c\uad6d\uc5b4" }, { "zh_CN", u"\u7b80\u4f53\u4e2d\u6587" },
    };
    for (const auto& [code, name] : languages)
        language->addItem(QString::fromUtf16(name), QString::fromLatin1(code));
    language->setCurrentIndex(qMax(0, language->findData(m_settings.language())));
    connect(language, &QComboBox::activated, &dialog, [this, &dialog, language] {
        const QString code = language->currentData().toString();
        if (code == m_settings.language())
            return;
        m_settings.setLanguage(code);
        const auto answer = QMessageBox::question(&dialog, tr("Language"),
            tr("The new language applies after PhoneSync restarts. Restart now?"));
        if (answer != QMessageBox::Yes)
            return;
        qApp->setProperty("restartRequested", true);
        dialog.accept();
        QTimer::singleShot(0, this, &MainWindow::quitApp);
    });
    lay->addWidget(language);
    lay->addSpacing(8);

    auto* legal = makeLabel(
        tr("Free for non-commercial use under the PolyForm Noncommercial License 1.0.0.") + QStringLiteral("<br><br>") +
        tr("Built with Qt %1, licensed under the GNU LGPL version 3, and FancyArgumentParser, licensed under the MIT License.")
            .arg(QString::fromLatin1(qVersion())) +
        QStringLiteral("<br><br><a href=\"https://github.com/simfeo/PhoneSync\" style=\"color:#34d399;\">"
                       "github.com/simfeo/PhoneSync</a>"),
        "detail", &dialog);
    legal->setWordWrap(true);
    legal->setTextFormat(Qt::RichText);
    legal->setOpenExternalLinks(true);
    lay->addWidget(legal);

    auto* close = new QPushButton(tr("Close"), &dialog);
    close->setObjectName(QStringLiteral("ghostButton"));
    close->setCursor(Qt::PointingHandCursor);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    lay->addSpacing(8);
    lay->addWidget(close, 0, Qt::AlignRight);
    dialog.exec();
}

void MainWindow::setupTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;
    m_tray = new QSystemTrayIcon(windowIcon(), this);
    m_tray->setToolTip(tr("PhoneSync - waiting for your phone"));
    auto* menu = new QMenu(this);
    menu->addAction(tr("Open PhoneSync"), this, &MainWindow::bringToFront);
    menu->addAction(tr("Wi-Fi phones..."), this, &MainWindow::showPhonesDialog);
    menu->addSeparator();
    menu->addAction(tr("Quit"), this, &MainWindow::quitApp);
    m_tray->setContextMenu(menu);
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            bringToFront();
    });
    m_tray->show();
}

void MainWindow::quitApp()
{
    m_quitting = true;
    close();
    QApplication::quit();
}

void MainWindow::bringToFront()
{
    showNormal();
    raise();
    activateWindow();
}

void MainWindow::setDateManually(const QDate& date)
{
    m_loading = true;
    m_date->setDate(date);
    m_loading = false;
    setAutoDate(false);
}

void MainWindow::setAutoDate(bool automatic)
{
    m_autoDate = automatic;
    m_autoChip->setChecked(automatic);
    updateLastSync();
    if (automatic)
        scheduleScan();
}

void MainWindow::startJob(bool dryRun)
{
    if (m_thread || currentDevice().id.isEmpty() || currentDevice().wifi || (m_wifi && m_wifi->sessionActive()))
        return;
    const SyncOptions options = currentOptions(dryRun);
    if (options.deviceFolder.isEmpty() || options.archiveRoot.isEmpty())
    {
        setState(State::Error, tr("Destination missing"), tr("Set the archive root and the device folder."));
        return;
    }

    m_pendingScan = false;
    m_engine = new SyncEngine;
    m_progress->setValue(0);
    m_orb->setProgress(dryRun ? -1 : 0);
    setState(dryRun ? State::Scanning : State::Syncing);
    log(dryRun ? tr("Scanning %1").arg(options.sources.join(QStringLiteral(", ")))
               : tr("Syncing to %1").arg(QDir::toNativeSeparators(SyncEngine::deviceDir(options))));

    connect(m_engine, &SyncEngine::stage, this, [this](const QString& text) {
        m_progressLabel->setText(text + QStringLiteral("..."));
        log(text);
    });
    connect(m_engine, &SyncEngine::message, this, &MainWindow::log);
    connect(m_engine, &SyncEngine::fileStarted, this, [this](int index, int total, const QString& name) {
        m_progressLabel->setText(tr("Copying %1 of %2: %3").arg(index).arg(total).arg(name));
        m_orb->setCenterText(QStringLiteral("%1/%2").arg(index).arg(total), tr("copying"));
    });
    connect(m_engine, &SyncEngine::bytesProgress, this, [this](quint64 done, quint64 total) {
        const double fraction = total ? double(done) / double(total) : 1.0;
        m_progress->setValue(int(fraction * 1000));
        m_orb->setProgress(fraction);
    });

    auto result = std::make_shared<SyncReport>();
    SyncEngine* engine = m_engine;
    m_thread = QThread::create([engine, options, result] { *result = engine->run(options); });
    connect(m_thread, &QThread::finished, this, [this, result, dryRun] {
        m_thread->deleteLater();
        m_thread = nullptr;
        m_engine->deleteLater();
        m_engine = nullptr;
        onJobFinished(*result, dryRun);
    });
    m_thread->start();
}

void MainWindow::onJobFinished(const SyncReport& report, bool dryRun)
{
    m_orb->setProgress(-1);
    if (m_autoDate && dryRun && report.folderDate.isValid())
    {
        m_loading = true;
        m_date->setDate(report.folderDate);
        m_loading = false;
        updateLastSync();
    }
    if (!report.error.isEmpty())
    {
        log(tr("Error: %1").arg(report.error));
        setState(State::Error, tr("Could not read the phone"), report.error);
    }
    else if (report.cancelled)
    {
        log(tr("Cancelled"));
        setState(State::Error, tr("Cancelled"),
                 report.copied ? tr("Copied before stopping: %1").arg(report.copied) : QString());
    }
    else if (dryRun)
    {
        log(tr("On phone: %1, new: %2").arg(report.onPhone).arg(report.planned));
        if (report.planned == 0)
            setState(State::UpToDate);
        else
        {
            m_orb->setCenterText(QString::number(report.planned), tr("new"));
            setState(State::Ready, tr("Photos: %1, videos: %2").arg(report.photos).arg(report.videos),
                     tr("%1 ready to copy").arg(SyncEngine::formatBytes(report.plannedBytes)));
        }
    }
    else
    {
        log(tr("Copied: %1 (%2), failed: %3").arg(report.copied)
                .arg(SyncEngine::formatBytes(report.copiedBytes)).arg(report.failed));
        m_progress->setValue(1000);
        m_orb->setCenterText(QString::number(report.copied), tr("copied"));
        if (report.failed)
            setState(State::Error, tr("Failed files: %1").arg(report.failed),
                     tr("Copied: %1. See the log for details.").arg(report.copied));
        else
            setState(State::Done, tr("Sync complete"),
                     tr("Files: %1, %2").arg(report.copied).arg(SyncEngine::formatBytes(report.copiedBytes)));
        updateLastSync();
    }

    if (m_pendingScan)
        scheduleScan();
}

void MainWindow::setState(State state, const QString& headline, const QString& detail)
{
    m_state = state;
    const bool busy = state == State::Scanning || state == State::Syncing || state == State::WifiReceiving;
    m_orb->setSpinning(busy);
    m_rescanButton->setVisible(!busy && state != State::NoDevice);
    m_syncButton->setEnabled(state != State::NoDevice && state != State::UpToDate);
    m_syncButton->setText(busy ? tr("Cancel") : tr("Sync now"));
    m_syncButton->setProperty("busy", busy);
    m_syncButton->style()->unpolish(m_syncButton);
    m_syncButton->style()->polish(m_syncButton);

    switch (state)
    {
    case State::NoDevice:
        m_orb->setColor(theme::kIdle);
        m_orb->setCenterText(QString(), QString());
        m_headline->setText(tr("Waiting for your phone"));
        m_detail->setText(tr("Connect it over USB and allow file transfer."));
        m_progressLabel->setText(tr("Idle"));
        break;
    case State::WifiWaiting:
        m_orb->setColor(theme::kAccent);
        m_orb->setCenterText(QString(), QString());
        m_headline->setText(headline);
        m_detail->setText(detail);
        m_syncButton->setEnabled(false);
        m_rescanButton->setVisible(false);
        m_progressLabel->setText(tr("Idle"));
        break;
    case State::WifiReceiving:
        m_orb->setColor(theme::kAccent);
        m_headline->setText(headline);
        m_detail->setText(detail);
        m_syncButton->setEnabled(false);
        m_syncButton->setText(tr("Receiving..."));
        m_rescanButton->setVisible(false);
        break;
    case State::Scanning:
        m_orb->setColor(theme::kAccent);
        m_orb->setCenterText(QString(), QString());
        m_headline->setText(tr("Looking for new photos"));
        m_detail->setText(tr("Comparing the camera roll with the archive"));
        break;
    case State::Syncing:
        m_orb->setColor(theme::kAccent);
        m_headline->setText(tr("Syncing"));
        m_detail->setText(tr("Keep the phone connected"));
        break;
    case State::Ready:
        m_orb->setColor(theme::kAccent);
        m_headline->setText(headline);
        m_detail->setText(detail);
        m_progressLabel->setText(tr("Ready"));
        break;
    case State::UpToDate:
        m_orb->setColor(theme::kAccent);
        m_orb->setCenterText(QStringLiteral("0"), tr("new"));
        m_headline->setText(tr("Nothing new to copy"));
        m_detail->setText(tr("Every camera file is already in the archive"));
        m_progressLabel->setText(tr("Up to date"));
        break;
    case State::Done:
        m_orb->setColor(theme::kAccent);
        m_headline->setText(headline);
        m_detail->setText(detail);
        m_progressLabel->setText(tr("Done"));
        break;
    case State::Error:
        m_orb->setColor(theme::kWarn);
        m_headline->setText(headline);
        m_detail->setText(detail);
        m_progressLabel->setText(headline);
        break;
    }
}

void MainWindow::log(const QString& text)
{
    m_log->appendPlainText(QTime::currentTime().toString(QStringLiteral("HH:mm:ss  ")) + text);
}
