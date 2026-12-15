#include "pages/ConnectionsPage.h"

#include "AdbManager.h"
#include "Chrome.h"
#include "Icons.h"
#include "Settings.h"
#include "Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QNetworkInterface>
#include <QRegularExpression>
#include <QStyle>
#include <QTcpSocket>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <functional>

namespace {

// 旧版 .mode-card：图标 + 名称 + 一行说明，点击即切换
class ModeCard : public QFrame
{
public:
    ModeCard(int icon, const QString &name, const QString &desc,
             std::function<void()> onClick, QWidget *parent = nullptr)
        : QFrame(parent)
        , m_onClick(std::move(onClick))
        , m_iconIndex(icon)
    {
        setObjectName("ModeCard");
        setCursor(Qt::PointingHandCursor);
        setProperty("active", false);
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(11, 8, 11, 9);
        v->setSpacing(2);

        m_iconLabel = new QLabel;
        m_iconLabel->setFixedSize(16, 16);
        v->addWidget(m_iconLabel);

        auto *n = new QLabel(name);
        n->setObjectName("ModeName");
        v->addWidget(n);

        auto *d = new QLabel(desc);
        d->setObjectName("ModeDesc");
        d->setWordWrap(true);
        v->addWidget(d);

        refreshIcon(false);
    }

    void setActive(bool on)
    {
        setProperty("active", on);
        style()->unpolish(this);
        style()->polish(this);
        refreshIcon(on);
        update();
    }

protected:
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton && rect().contains(e->pos()) && m_onClick)
            m_onClick();
        QFrame::mouseReleaseEvent(e);
    }

private:
    void refreshIcon(bool active)
    {
        const QColor c = active ? Theme::accent() : Theme::muted();
        m_iconLabel->setPixmap(Icons::nav(m_iconIndex, c, Theme::accent()).pixmap(18, 18));
    }

    std::function<void()> m_onClick;
    QLabel *m_iconLabel = nullptr;
    int m_iconIndex = 0;
};

} // namespace

ConnectionsPage::ConnectionsPage(AdbManager *adb, QWidget *parent)
    : QWidget(parent)
    , m_adb(adb)
{
    buildUi();
    refreshDevices();
}

void ConnectionsPage::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    root->addWidget(Ui::kicker(QStringLiteral("连接方式"), QString(), true));
    root->addWidget(buildModeCards());
    root->addSpacing(6);

    m_usbSteps = buildUsbSteps();
    m_wifiSteps = buildWifiSteps();
    root->addWidget(m_usbSteps);
    root->addWidget(m_wifiSteps);
    m_wifiSteps->hide();
    root->addSpacing(8);

    m_usbZone = buildUsbZone();
    m_wifiZone = buildWifiZone();
    root->addWidget(m_usbZone);
    root->addWidget(m_wifiZone);
    m_wifiZone->hide();

    root->addWidget(buildSharedZone());

    root->addWidget(Ui::kicker(QStringLiteral("画面参数"), QStringLiteral("自动保存")));
    root->addWidget(buildParams());

    // 声音输出（与老版网页版一致的三态选择）
    root->addWidget(Ui::kicker(QStringLiteral("声音输出")));
    {
        auto *audioBox = new QWidget;
        auto *av = new QVBoxLayout(audioBox);
        av->setContentsMargins(0, 0, 0, 6);
        av->setSpacing(4);
        m_audioModeBox = new QComboBox;
        m_audioModeBox->addItem(QStringLiteral("手机 + 电脑（推荐）"), QStringLiteral("both"));
        m_audioModeBox->addItem(QStringLiteral("仅手机（电脑无声）"), QStringLiteral("phone"));
        m_audioModeBox->addItem(QStringLiteral("仅电脑（手机静音）"), QStringLiteral("pc"));
        const int ai = m_audioModeBox->findData(Settings::audioMode());
        m_audioModeBox->setCurrentIndex(ai >= 0 ? ai : 0);
        connect(m_audioModeBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
            if (m_audioModeBox)
                Settings::setAudioMode(m_audioModeBox->currentData().toString());
            emit optionsChanged();
        });
        av->addWidget(m_audioModeBox);
        auto *audioHint = new QLabel(QStringLiteral(
            "手机 + 电脑：电脑出声并保留手机外放（需 Android 13+）；仅手机：电脑不转发声音；"
            "仅电脑：投屏期间手机静音，电脑出声。修改后重新开始投屏生效。"));
        audioHint->setObjectName("Hint");
        audioHint->setWordWrap(true);
        av->addWidget(audioHint);
        root->addWidget(audioBox);
    }

    root->addWidget(Ui::kicker(QStringLiteral("附加设置")));
    root->addWidget(buildOptions());
    root->addStretch();

    // 「开始投屏」条常驻抽屉底部：只有按钮 + 一行小字，高度压到最小
    m_footer = buildFooterBar();
}

QWidget *ConnectionsPage::buildFooterBar()
{
    auto *bar = new QFrame;
    bar->setObjectName("ConnectFooter");
    auto *v = new QVBoxLayout(bar);
    v->setContentsMargins(14, 2, 14, 6);
    v->setSpacing(4);

    m_startBtn = new QToolButton;
    m_startBtn->setObjectName("PrimaryBlock");
    m_startBtn->setCursor(Qt::PointingHandCursor);
    m_startBtn->setMinimumHeight(39);
    m_startBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(m_startBtn, &QToolButton::clicked, this, [this]() {
        if (m_mode == 1) {
            startWirelessMirror();
            return;
        }
        const QString serial = currentSerial();
        if (serial.isEmpty()) {
            refreshDevices();
            emit message(QStringLiteral("没有可用设备：请检查 USB 调试授权"), true);
            return;
        }
        saveSettings();
        emit startMirrorRequested(serial);
    });
    v->addWidget(m_startBtn);

    m_footerHint = new QLabel;
    m_footerHint->setObjectName("Hint");
    m_footerHint->setAlignment(Qt::AlignCenter);
    m_footerHint->setWordWrap(true);
    v->addWidget(m_footerHint);

    updateStartButton();
    return bar;
}


void ConnectionsPage::updateStartButton()
{
    if (!m_startBtn)
        return;
    const bool wireless = (m_mode == 1);
    m_startBtn->setText(wireless ? QStringLiteral("▶   开始无线投屏")
                                 : QStringLiteral("▶   开始 USB 投屏"));
    if (wireless) {
        m_startBtn->setEnabled(true);
        if (m_footerHint)
            m_footerHint->setText(QStringLiteral("Wi-Fi 无线 · 手机与电脑需在同一网络"));
    } else {
        const bool hasDevice = m_deviceBox && m_deviceBox->count() > 0;
        m_startBtn->setEnabled(hasDevice);
        if (m_footerHint)
            m_footerHint->setText(hasDevice
                                      ? QStringLiteral("USB 数据线 · 延迟最低、画质最稳")
                                      : QStringLiteral("未检测到设备 · 插好线并在手机上允许 USB 调试"));
    }
}

QWidget *ConnectionsPage::buildModeCards()
{
    auto *w = new QWidget;
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);

    m_usbCard = new ModeCard(7, QStringLiteral("USB 投屏"), QStringLiteral("最稳定 · 先接线再投屏"),
                             [this]() { selectMode(0); }, w);
    m_wifiCard = new ModeCard(4, QStringLiteral("无线投屏"), QStringLiteral("同一 Wi-Fi · 免数据线"),
                              [this]() { selectMode(1); }, w);
    static_cast<ModeCard *>(m_usbCard)->setActive(true);
    h->addWidget(m_usbCard, 1);
    h->addWidget(m_wifiCard, 1);
    return w;
}

QWidget *ConnectionsPage::buildUsbSteps()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(5);
    v->addWidget(Ui::stepRow(1, QStringLiteral("手机开启「开发者选项 → USB 调试」")));
    v->addWidget(Ui::stepRow(2, QStringLiteral("连接后手机上点「允许」授权")));
    v->addWidget(Ui::stepRow(3, QStringLiteral("出画面即可触控操作")));
    return w;
}

QWidget *ConnectionsPage::buildWifiSteps()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(5);
    v->addWidget(Ui::stepRow(1, QStringLiteral("手机与电脑连同一个 Wi-Fi")));
    v->addWidget(Ui::stepRow(2, QStringLiteral("先插 USB 点「开启无线调试」")));
    v->addWidget(Ui::stepRow(3, QStringLiteral("拔线后填 IP:端口，点「连接」")));
    return w;
}

QWidget *ConnectionsPage::buildUsbZone()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);

    v->addWidget(Ui::fieldLabel(QStringLiteral("已授权设备")));
    auto *row = new QHBoxLayout;
    row->setSpacing(6);
    m_deviceBox = new QComboBox;
    m_deviceBox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    row->addWidget(m_deviceBox, 1);
    auto *refresh = Ui::miniButton(QStringLiteral("刷新"), QStringLiteral("重新读取已授权设备列表"));
    connect(refresh, &QToolButton::clicked, this, &ConnectionsPage::refreshDevices);
    row->addWidget(refresh);
    auto *add = Ui::miniButton(QStringLiteral("添加"), QStringLiteral("授权新设备"));
    connect(add, &QToolButton::clicked, this, &ConnectionsPage::addDevice);
    row->addWidget(add);
    v->addLayout(row);

    auto *hint = new QLabel(QStringLiteral("一条数据线搞定，延迟最低、画质最稳。"));
    hint->setObjectName("Hint");
    hint->setWordWrap(true);
    v->addWidget(hint);
    return w;
}

QWidget *ConnectionsPage::buildWifiZone()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);

    v->addWidget(Ui::fieldLabel(QStringLiteral("设备地址")));
    m_hostEdit = new QLineEdit;
    m_hostEdit->setPlaceholderText(QStringLiteral("192.168.1.100:5555"));
    m_hostEdit->setText(Settings::lastWirelessHost());
    v->addWidget(m_hostEdit);

    auto *btns = new QHBoxLayout;
    btns->setSpacing(6);
    m_wifiConnectBtn = new QToolButton;
    m_wifiConnectBtn->setObjectName("PrimaryBlock");
    m_wifiConnectBtn->setText(QStringLiteral("连接"));
    m_wifiConnectBtn->setCursor(Qt::PointingHandCursor);
    m_wifiConnectBtn->setMinimumHeight(33);
    connect(m_wifiConnectBtn, &QToolButton::clicked, this, &ConnectionsPage::connectWireless);
    btns->addWidget(m_wifiConnectBtn, 1);

    m_scanBtn = Ui::miniButton(QStringLiteral("自动搜索"));
    m_scanBtn->setMinimumHeight(33);
    m_scanBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(m_scanBtn, &QToolButton::clicked, this, &ConnectionsPage::scanLan);
    btns->addWidget(m_scanBtn, 1);

    m_wifiDisconnectBtn = Ui::miniButton(QStringLiteral("断开"));
    m_wifiDisconnectBtn->setMinimumHeight(33);
    m_wifiDisconnectBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(m_wifiDisconnectBtn, &QToolButton::clicked, this, &ConnectionsPage::disconnectWireless);
    btns->addWidget(m_wifiDisconnectBtn, 1);
    v->addLayout(btns);

    // 「开始无线投屏」已经挪到面板最底部的常驻条（footerBar），这里不再重复放一颗

    m_scanList = new QListWidget;
    m_scanList->setObjectName("ScanList");
    m_scanList->setMaximumHeight(112);
    m_scanList->setVisible(false);
    connect(m_scanList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (item && m_hostEdit)
            m_hostEdit->setText(item->text());
        if (m_scanList)
            m_scanList->setCurrentItem(item);
    });
    v->addWidget(m_scanList);

    m_scanStatus = new QLabel(QStringLiteral("点「自动搜索」发现同一 Wi-Fi 下的无线设备。"));
    m_scanStatus->setObjectName("Hint");
    m_scanStatus->setWordWrap(true);
    v->addWidget(m_scanStatus);
    return w;
}

QWidget *ConnectionsPage::buildSharedZone()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 12, 0, 4);
    v->setSpacing(6);

    auto *line = new QFrame;
    line->setObjectName("DashedSep");
    line->setFixedHeight(1);
    v->addWidget(line);

    auto *enable = new QToolButton;
    enable->setObjectName("GhostBlock");
    enable->setText(QStringLiteral("开启无线调试"));
    enable->setCursor(Qt::PointingHandCursor);
    enable->setMinimumHeight(33);
    enable->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(enable, &QToolButton::clicked, this, &ConnectionsPage::enableWireless);
    v->addWidget(enable);

    auto *hint = new QLabel(QStringLiteral("首次开启无线调试需先用 USB 连一次手机（会自动跳到无线模式）。"));
    hint->setObjectName("Hint");
    hint->setWordWrap(true);
    v->addWidget(hint);
    return w;
}

QWidget *ConnectionsPage::buildParams()
{
    auto *holder = new QWidget;
    auto *grid = new QGridLayout(holder);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(9);
    grid->setVerticalSpacing(6);

    auto addField = [grid](int row, int col, const QString &label, QWidget *w, bool wide) {
        auto *box = new QWidget;
        auto *v = new QVBoxLayout(box);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(4);
        v->addWidget(Ui::fieldLabel(label));
        v->addWidget(w);
        if (wide)
            grid->addWidget(box, row, 0, 1, 2);
        else
            grid->addWidget(box, row, col);
    };

    m_sizeBox = new QComboBox;
    m_sizeBox->addItem(QStringLiteral("原始（高负载，不缩放）"), 0);
    for (int v : {1920, 1600, 1280, 1024, 800})
        m_sizeBox->addItem(QString::number(v), v);

    m_fpsBox = new QComboBox;
    for (int v : {120, 60, 30, 15})
        m_fpsBox->addItem(QString::number(v), v);

    // 旧的"不限帧率"（0）在 120Hz 屏上会满帧推流，直接把解码和渲染打满，
    // 这里把历史值迁移成 60，避免升级后继续卡。
    if (Settings::maxFps() <= 0)
        Settings::setMaxFps(60);

    m_bitrateBox = new QComboBox;
    for (int v : {32, 16, 8, 4, 2})
        m_bitrateBox->addItem(QString::number(v), v);

    m_sourceBox = new QComboBox;
    m_sourceBox->addItem(QStringLiteral("屏幕镜像"), QStringLiteral("display"));
    m_sourceBox->addItem(QStringLiteral("前摄像头"), QStringLiteral("camera_front"));
    m_sourceBox->addItem(QStringLiteral("后摄像头"), QStringLiteral("camera_back"));

    const int si = m_sizeBox->findData(Settings::maxSize());
    m_sizeBox->setCurrentIndex(si >= 0 ? si : 3);
    const int fi = m_fpsBox->findData(Settings::maxFps());
    m_fpsBox->setCurrentIndex(fi >= 0 ? fi : 2);
    const int bi = m_bitrateBox->findData(Settings::bitRate() / 1000000);
    m_bitrateBox->setCurrentIndex(bi >= 0 ? bi : 2);
    const int oi = m_sourceBox->findData(Settings::videoSource());
    m_sourceBox->setCurrentIndex(oi >= 0 ? oi : 0);

    addField(0, 0, QStringLiteral("分辨率"), m_sizeBox, false);
    addField(0, 1, QStringLiteral("帧率"), m_fpsBox, false);
    addField(1, 0, QStringLiteral("码率 Mbps"), m_bitrateBox, false);
    addField(1, 1, QStringLiteral("视频源"), m_sourceBox, false);

    // 负载提示：分辨率原始 + 高码率 + 高帧率三项叠加时，解码和 USB 都会顶到上限，
    // 表现为"能用但发涩、点一下要等一下"。这里直接把它指出来并给一键推荐。
    auto *tipRow = new QWidget;
    auto *tipLayout = new QHBoxLayout(tipRow);
    tipLayout->setContentsMargins(0, 0, 0, 0);
    tipLayout->setSpacing(8);
    m_perfHint = new QLabel;
    m_perfHint->setObjectName("Hint");
    m_perfHint->setWordWrap(true);
    m_perfFix = new QToolButton;
    m_perfFix->setText(QStringLiteral("用推荐设置"));
    m_perfFix->setCursor(Qt::PointingHandCursor);
    m_perfFix->setObjectName("Mini");
    m_perfFix->setToolTip(QStringLiteral("1280 长边 / 60fps / 8 Mbps：绝大多数场景够清晰，且不卡"));
    connect(m_perfFix, &QToolButton::clicked, this, [this]() { applyRecommendedQuality(); });
    tipLayout->addWidget(m_perfHint, 1);
    tipLayout->addWidget(m_perfFix, 0);
    grid->addWidget(tipRow, 2, 0, 1, 2);

    auto save = [this]() {
        saveSettings();
        // 正在投屏时这些值不会自己生效，得重建一次会话；交给主窗口去防抖 + 重连
        emit optionsChanged();
    };
    connect(m_sizeBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, save);
    connect(m_fpsBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, save);
    connect(m_bitrateBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, save);
    connect(m_sourceBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, save);
    connect(m_sizeBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this]() { updatePerfHint(); });
    connect(m_bitrateBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this]() { updatePerfHint(); });
    connect(m_fpsBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this]() { updatePerfHint(); });
    updatePerfHint();
    return holder;
}

void ConnectionsPage::updatePerfHint()
{
    if (!m_perfHint || !m_perfFix)
        return;
    const int size = m_sizeBox->currentData().toInt();
    const int fps = m_fpsBox->currentData().toInt();
    const int mbps = m_bitrateBox->currentData().toInt();
    // 原始分辨率 + 120fps + 高码率叠在一起时，解码线程会顶到上限（实测 5.1.3 起
    // 原始分辨率 60fps / 32Mbps 仍可流畅，所以这里只在 120fps 或超高码率时提醒）
    const bool heavy = (size == 0 && fps >= 120) || (size == 0 && mbps >= 32) || mbps >= 48;
    if (heavy) {
        m_perfHint->setText(QStringLiteral(
            "当前组合偏重：原始分辨率 + %1 Mbps%2。一般够用，若出现发涩或跟手变差，"
            "可降到 1280 / 60 / 16。").arg(mbps).arg(fps >= 120 ? QStringLiteral(" / 120fps")
                                                                : QString()));
        m_perfHint->setVisible(true);
        m_perfFix->setVisible(true);
    } else {
        m_perfHint->clear();
        m_perfHint->setVisible(false);
        m_perfFix->setVisible(false);
    }
}

void ConnectionsPage::applyRecommendedQuality()
{
    const int si = m_sizeBox->findData(1280);
    if (si >= 0)
        m_sizeBox->setCurrentIndex(si);
    const int fi = m_fpsBox->findData(60);
    if (fi >= 0)
        m_fpsBox->setCurrentIndex(fi);
    const int bi = m_bitrateBox->findData(8);
    if (bi >= 0)
        m_bitrateBox->setCurrentIndex(bi);
    saveSettings();
    updatePerfHint();
    emit optionsChanged();
    emit message(QStringLiteral("已改用推荐画质：1280 / 60fps / 8 Mbps（重新开始投屏后生效）"), false);
}

QWidget *ConnectionsPage::buildOptions()
{
    auto *w = new QWidget;
    auto *grid = new QGridLayout(w);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(5);

    grid->addWidget(Ui::switchRow(QStringLiteral("保持唤醒"),
                                  QStringLiteral("投屏期间强制屏幕常亮；停止时恢复原来的息屏时间"),
                                  Settings::stayAwake(), &m_stayAwake), 0, 0);
    grid->addWidget(Ui::switchRow(QStringLiteral("启动时关闭屏幕"),
                                  QStringLiteral("连接成功后立刻让手机熄屏，画面仍然照常投"),
                                  Settings::turnScreenOff(), &m_screenOffStart), 0, 1);
    grid->addWidget(Ui::switchRow(QStringLiteral("关闭投屏时熄屏"),
                                  QStringLiteral("停止投屏时顺手把手机锁屏"),
                                  Settings::screenOffOnClose(), &m_screenOffClose), 1, 0);
    grid->addWidget(Ui::switchRow(QStringLiteral("显示触摸点"),
                                  QStringLiteral("在手机上显示触控落点，演示和录屏时看得清"),
                                  Settings::showTouches(), &m_showTouches), 1, 1);

    auto save = [this]() {
        saveSettings();
        emit optionsChanged();
    };
    if (m_stayAwake)
        connect(m_stayAwake, &QCheckBox::toggled, this, save);
    if (m_screenOffStart)
        connect(m_screenOffStart, &QCheckBox::toggled, this, save);
    if (m_screenOffClose)
        connect(m_screenOffClose, &QCheckBox::toggled, this, save);
    if (m_showTouches)
        connect(m_showTouches, &QCheckBox::toggled, this, save);
    return w;
}

void ConnectionsPage::selectMode(int index)
{
    m_mode = index;
    static_cast<ModeCard *>(m_usbCard)->setActive(index == 0);
    static_cast<ModeCard *>(m_wifiCard)->setActive(index == 1);
    emit modeChanged(index);
    m_usbSteps->setVisible(index == 0);
    m_wifiSteps->setVisible(index == 1);
    m_usbZone->setVisible(index == 0);
    m_wifiZone->setVisible(index == 1);
    updateStartButton();

    if (index == 1) {
        // 切到无线时，尽量把地址填好：优先用上次保存的，其次从设备列表里挑一个 ip:5555
        if (m_hostEdit && m_hostEdit->text().trimmed().isEmpty() && m_deviceBox) {
            for (int i = 0; i < m_deviceBox->count(); ++i) {
                const QString s = m_deviceBox->itemData(i).toString();
                if (s.contains(QLatin1Char(':'))) {
                    m_hostEdit->setText(s);
                    break;
                }
            }
        }
        if (m_hostEdit && m_hostEdit->text().trimmed().isEmpty()) {
            const QString last = Settings::lastWirelessHost();
            if (!last.isEmpty())
                m_hostEdit->setText(last);
        }
        refreshDevices();
    }
}

void ConnectionsPage::saveSettings()
{
    if (m_sizeBox)
        Settings::setMaxSize(m_sizeBox->currentData().toInt());
    if (m_fpsBox)
        Settings::setMaxFps(m_fpsBox->currentData().toInt());
    if (m_bitrateBox)
        Settings::setBitRate(m_bitrateBox->currentData().toInt() * 1000000);
    if (m_sourceBox)
        Settings::setVideoSource(m_sourceBox->currentData().toString());
    if (m_audioModeBox)
        Settings::setAudioMode(m_audioModeBox->currentData().toString());
    if (m_stayAwake)
        Settings::setStayAwake(m_stayAwake->isChecked());
    if (m_screenOffStart)
        Settings::setTurnScreenOff(m_screenOffStart->isChecked());
    if (m_screenOffClose)
        Settings::setScreenOffOnClose(m_screenOffClose->isChecked());
    if (m_showTouches)
        Settings::setShowTouches(m_showTouches->isChecked());
    if (m_hostEdit)
        Settings::setLastWirelessHost(m_hostEdit->text().trimmed());
}

void ConnectionsPage::setSerial(const QString &serial)
{
    m_serial = serial;
}

QString ConnectionsPage::currentSerial() const
{
    return m_deviceBox ? m_deviceBox->currentData().toString() : QString();
}

void ConnectionsPage::refreshDevices()
{
    if (!m_adb || !m_deviceBox)
        return;
    m_adb->listDevices([this](const QList<AdbManager::Device> &devices, bool ok, const QString &) {
        const QString keep = m_deviceBox->currentData().toString();
        m_deviceBox->clear();
        int usable = 0;
        for (const AdbManager::Device &d : devices) {
            if (d.state != QLatin1String("device"))
                continue;
            const QString label = d.model.isEmpty() ? d.serial
                                                    : QStringLiteral("%1 (%2)").arg(d.serial, d.model);
            m_deviceBox->addItem(label, d.serial);
            ++usable;
        }
        if (!keep.isEmpty() && m_deviceBox->findData(keep) >= 0)
            m_deviceBox->setCurrentIndex(m_deviceBox->findData(keep));
        else if (!m_serial.isEmpty() && m_deviceBox->findData(m_serial) >= 0)
            m_deviceBox->setCurrentIndex(m_deviceBox->findData(m_serial));

        if (m_startBtn) {
            // 下拉框里可能是 192.168.x.x:5555 这种无线条目，按钮文字跟随实际选择，
            // 免得选了无线还写着「开始 USB 投屏」。
            updateStartButton();
        }
        if (!ok)
            emit message(QStringLiteral("adb 执行失败"), true);
    });
}

void ConnectionsPage::addDevice()
{
    if (!m_adb)
        return;
    m_adb->run({QStringLiteral("devices")}, [this](bool ok, const QByteArray &out, const QByteArray &err) {
        const QString text = QString::fromUtf8(ok ? out : err).trimmed();
        if (text.contains(QStringLiteral("unauthorized")))
            emit message(QStringLiteral("设备未授权：请在手机上点「允许 USB 调试」"), true);
        else
            emit message(QStringLiteral("已重新读取设备列表"), false);
        refreshDevices();
    });
}

void ConnectionsPage::enableWireless()
{
    const QString serial = currentSerial();
    if (serial.isEmpty()) {
        emit message(QStringLiteral("请先用 USB 连接手机"), true);
        return;
    }
    emit message(QStringLiteral("正在切换 adb 到 TCP 模式…"), false);
    m_adb->run({QStringLiteral("-s"), serial, QStringLiteral("tcpip"), QStringLiteral("5555")},
               [this, serial](bool ok, const QByteArray &out, const QByteArray &err) {
                   if (!ok) {
                       emit message(QStringLiteral("切换失败：%1").arg(QString::fromUtf8(err).trimmed()), true);
                       return;
                   }
                   emit message(QString::fromUtf8(out).trimmed(), false);
                   m_adb->shell(serial, QStringLiteral("ip -4 addr show wlan0 2>/dev/null | grep inet"),
                                [this](bool ok2, const QByteArray &out2, const QByteArray &) {
                                    if (!ok2 || out2.isEmpty()) {
                                        selectMode(1);
                                        emit message(QStringLiteral("TCP 模式已开启，但读不到 Wi-Fi 地址"
                                                                    "（手机没连 Wi-Fi？）"), true);
                                        return;
                                    }
                                    const QString line = QString::fromUtf8(out2).trimmed();
                                    const QStringList parts = line.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
                                    QString ip;
                                    for (int i = 0; i + 1 < parts.size(); ++i) {
                                        if (parts.at(i) == "inet") {
                                            ip = parts.at(i + 1).section('/', 0, 0);
                                            break;
                                        }
                                    }
                                    if (ip.isEmpty()) {
                                        selectMode(1);
                                        emit message(QStringLiteral("TCP 模式已开启，但读不到 Wi-Fi 地址"), true);
                                        return;
                                    }
                                    // tcpip 只是让手机的 adbd 开始监听 5555，真正走网络还得 connect 一次；
                                    // 以前这里停在这一步，用户切回「USB 投屏」点开始，用的仍是 USB 序列号。
                                    const QString addr = ip + QStringLiteral(":5555");
                                    if (m_hostEdit)
                                        m_hostEdit->setText(addr);
                                    saveSettings();
                                    selectMode(1);
                                    emit message(QStringLiteral("正在连接 %1 …").arg(addr), false);
                                    m_adb->run({QStringLiteral("connect"), addr},
                                               [this, addr](bool ok3, const QByteArray &out3,
                                                            const QByteArray &err3) {
                                                   const QString text = QString::fromUtf8(ok3 ? out3 : err3).trimmed();
                                                   const bool good = text.contains(QStringLiteral("connected to"));
                                                   if (good) {
                                                       m_serial = addr;
                                                       if (m_hostEdit)
                                                           m_hostEdit->setText(addr);
                                                       saveSettings();
                                                       refreshDevices();
                                                       emit message(QStringLiteral(
                                                           "已切到无线（%1）。现在可以拔线，"
                                                           "然后点「开始无线投屏」").arg(addr), false);
                                                   } else {
                                                       emit message(QStringLiteral(
                                                           "TCP 模式已开启（%1），但自动连接失败：%2。"
                                                           "请确认手机与电脑在同一 Wi-Fi，再点「开始无线投屏」").arg(addr, text), true);
                                                   }
                                               }, 20000);
                                }, 8000);
               }, 15000);
}

void ConnectionsPage::connectWireless()
{
    QString addr = m_hostEdit ? m_hostEdit->text().trimmed() : QString();
    if (addr.isEmpty()) {
        emit message(QStringLiteral("请输入 IP:端口"), true);
        return;
    }
    if (!addr.contains(QLatin1Char(':')))
        addr += QStringLiteral(":5555");
    saveSettings();
    emit message(QStringLiteral("正在连接 %1 …").arg(addr), false);
    m_adb->run({QStringLiteral("connect"), addr}, [this, addr](bool ok, const QByteArray &out, const QByteArray &err) {
        const QString text = QString::fromUtf8(ok ? out : err).trimmed();
        const bool good = text.contains(QStringLiteral("connected to"));
        emit message(good ? QStringLiteral("已连接 %1，点「开始无线投屏」").arg(addr) : text, !good);
        if (good) {
            m_serial = addr;
            if (m_hostEdit)
                m_hostEdit->setText(addr);
            refreshDevices();
        }
    }, 20000);
}

void ConnectionsPage::startWirelessMirror()
{
    QString addr = m_hostEdit ? m_hostEdit->text().trimmed() : QString();
    if (addr.isEmpty()) {
        emit message(QStringLiteral("请先填手机地址（IP:端口），或点「自动搜索」"), true);
        return;
    }
    if (!addr.contains(QLatin1Char(':')))
        addr += QStringLiteral(":5555");
    saveSettings();
    emit message(QStringLiteral("正在连接 %1 …").arg(addr), false);
    // connect 是幂等的（已连过的会回 already connected），所以这里每次都连一次再投屏，
    // 避免「先 connect、再切回 USB 卡点开始」那个把会话又拉回 USB 的老问题。
    m_adb->run({QStringLiteral("connect"), addr}, [this, addr](bool ok, const QByteArray &out, const QByteArray &err) {
        const QString text = QString::fromUtf8(ok ? out : err).trimmed();
        if (!text.contains(QStringLiteral("connected to"))) {
            emit message(text.isEmpty() ? QStringLiteral("连接失败，检查 IP 与同一 Wi-Fi") : text, true);
            return;
        }
        m_serial = addr;
        if (m_hostEdit)
            m_hostEdit->setText(addr);
        saveSettings();
        refreshDevices();
        emit startMirrorRequested(addr);
    }, 20000);
}

void ConnectionsPage::disconnectWireless()
{
    QString addr = m_hostEdit ? m_hostEdit->text().trimmed() : QString();
    if (addr.isEmpty())
        return;
    m_adb->run({QStringLiteral("disconnect"), addr}, [this](bool ok, const QByteArray &out, const QByteArray &err) {
        emit message(QString::fromUtf8(ok ? out : err).trimmed(), !ok);
        refreshDevices();
    }, 15000);
}

void ConnectionsPage::scanLan()
{
    if (m_scanRunning)
        return;
    m_scanRunning = true;
    if (m_scanBtn)
        m_scanBtn->setEnabled(false);
    if (m_scanStatus)
        m_scanStatus->setText(QStringLiteral("正在搜索本地无线设备…"));
    if (m_scanList) {
        m_scanList->clear();
        m_scanList->setVisible(false);
    }
    m_scanFound.clear();
    qDeleteAll(m_probes);
    m_probes.clear();

    QString local;
    for (const QHostAddress &a : QNetworkInterface::allAddresses()) {
        if (a.protocol() != QAbstractSocket::IPv4Protocol || a.isLoopback())
            continue;
        const QString s = a.toString();
        if (s.startsWith(QLatin1String("192.168.")) || s.startsWith(QLatin1String("10.")) ||
            s.startsWith(QLatin1String("172."))) {
            local = s;
            break;
        }
    }
    if (local.isEmpty()) {
        if (m_scanStatus)
            m_scanStatus->setText(QStringLiteral("未找到本机局域网地址，无法搜索"));
        m_scanRunning = false;
        if (m_scanBtn)
            m_scanBtn->setEnabled(true);
        return;
    }

    const QString prefix = local.section(QLatin1Char('.'), 0, 2);
    m_scanPending = 254;
    for (int i = 1; i <= 254; ++i) {
        const QString ip = QStringLiteral("%1.%2").arg(prefix).arg(i);
        if (ip == local) {
            --m_scanPending;
            continue;
        }
        auto *sock = new QTcpSocket(this);
        m_probes << sock;
        connect(sock, &QTcpSocket::connected, this, [this, sock, ip]() {
            addScanResult(ip);
            sock->abort();
            sock->deleteLater();
            m_probes.removeAll(sock);
            if (--m_scanPending <= 0 && m_scanRunning)
                finishScan();
        });
        connect(sock, &QTcpSocket::errorOccurred, this, [this, sock]() {
            sock->deleteLater();
            m_probes.removeAll(sock);
            if (--m_scanPending <= 0 && m_scanRunning)
                finishScan();
        });
        sock->connectToHost(ip, 5555);
    }

    QTimer::singleShot(2500, this, [this]() { finishScan(); });
}

void ConnectionsPage::addScanResult(const QString &ip)
{
    if (m_scanFound.contains(ip))
        return;
    m_scanFound << ip;
    if (m_scanList) {
        m_scanList->setVisible(true);
        m_scanList->addItem(ip + QStringLiteral(":5555"));
    }
}

void ConnectionsPage::finishScan()
{
    if (!m_scanRunning)
        return;
    m_scanRunning = false;
    for (auto *s : m_probes)
        s->abort();
    qDeleteAll(m_probes);
    m_probes.clear();
    if (m_scanBtn)
        m_scanBtn->setEnabled(true);
    if (m_scanStatus) {
        m_scanStatus->setText(m_scanFound.isEmpty()
                                  ? QStringLiteral("未发现设备：确认手机已开启无线调试、和电脑同一 Wi-Fi")
                                  : QStringLiteral("发现 %1 台设备，点一下即可填入地址").arg(m_scanFound.size()));
    }
}
