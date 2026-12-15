#include "pages/WirelessPage.h"

#include "AdbManager.h"

#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

WirelessPage::WirelessPage(AdbManager *adb, QWidget *parent)
    : QWidget(parent)
    , m_adb(adb)
{
    buildUi();
}

void WirelessPage::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 14, 18, 16);
    root->setSpacing(12);

    auto *title = new QLabel(QStringLiteral("无线连接"));
    title->setObjectName("PageTitle");
    root->addWidget(title);

    auto *hint = new QLabel(QStringLiteral("手机与电脑需在同一 Wi-Fi。首次请先用 USB 连接并授权调试，"
                                           "再点「开启无线调试」，随后拔掉数据线用 IP 连接。"));
    hint->setObjectName("Muted");
    hint->setWordWrap(true);
    root->addWidget(hint);

    auto *infoCard = new QFrame;
    infoCard->setObjectName("Card");
    auto *infoLay = new QGridLayout(infoCard);
    infoLay->setContentsMargins(16, 14, 16, 14);
    infoLay->setHorizontalSpacing(12);
    infoLay->setVerticalSpacing(8);

    infoLay->addWidget(new QLabel(QStringLiteral("USB 设备")), 0, 0);
    m_usbLabel = new QLabel(QStringLiteral("未连接"));
    m_usbLabel->setObjectName("Muted");
    infoLay->addWidget(m_usbLabel, 0, 1);

    infoLay->addWidget(new QLabel(QStringLiteral("手机 IP")), 1, 0);
    m_ipLabel = new QLabel(QStringLiteral("—"));
    m_ipLabel->setObjectName("Muted");
    infoLay->addWidget(m_ipLabel, 1, 1);

    auto *ipBtn = new QPushButton(QStringLiteral("刷新 IP"));
    connect(ipBtn, &QPushButton::clicked, this, &WirelessPage::refreshIp);
    infoLay->addWidget(ipBtn, 1, 2);

    auto *tcpipBtn = new QPushButton(QStringLiteral("开启无线调试（tcpip 5555）"));
    tcpipBtn->setObjectName("Primary");
    connect(tcpipBtn, &QPushButton::clicked, this, &WirelessPage::enableTcpip);
    infoLay->addWidget(tcpipBtn, 0, 2);

    root->addWidget(infoCard);

    // 连接
    auto *connCard = new QFrame;
    connCard->setObjectName("Card");
    auto *connLay = new QHBoxLayout(connCard);
    connLay->setContentsMargins(16, 14, 16, 14);
    connLay->setSpacing(10);
    connLay->addWidget(new QLabel(QStringLiteral("连接地址")));
    m_addrEdit = new QLineEdit;
    m_addrEdit->setPlaceholderText(QStringLiteral("例如 192.168.1.23:5555"));
    connLay->addWidget(m_addrEdit, 1);

    auto *connectBtn = new QPushButton(QStringLiteral("连接"));
    connectBtn->setObjectName("Primary");
    connect(connectBtn, &QPushButton::clicked, this, &WirelessPage::connectDevice);
    connLay->addWidget(connectBtn);

    auto *disconnectBtn = new QPushButton(QStringLiteral("断开"));
    connect(disconnectBtn, &QPushButton::clicked, this, &WirelessPage::disconnectDevice);
    connLay->addWidget(disconnectBtn);
    root->addWidget(connCard);

    // 配对（Android 11+）
    auto *pairCard = new QFrame;
    pairCard->setObjectName("Card");
    auto *pairLay = new QHBoxLayout(pairCard);
    pairLay->setContentsMargins(16, 14, 16, 14);
    pairLay->setSpacing(10);
    pairLay->addWidget(new QLabel(QStringLiteral("无线调试配对")));
    m_pairEdit = new QLineEdit;
    m_pairEdit->setPlaceholderText(QStringLiteral("配对地址 IP:端口"));
    pairLay->addWidget(m_pairEdit, 1);
    m_codeEdit = new QLineEdit;
    m_codeEdit->setPlaceholderText(QStringLiteral("6 位配对码"));
    m_codeEdit->setMaximumWidth(140);
    pairLay->addWidget(m_codeEdit);
    auto *pairBtn = new QPushButton(QStringLiteral("配对"));
    connect(pairBtn, &QPushButton::clicked, this, &WirelessPage::pairDevice);
    pairLay->addWidget(pairBtn);
    root->addWidget(pairCard);

    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(500);
    root->addWidget(m_log, 1);
}

void WirelessPage::appendLog(const QString &text, bool error)
{
    const QString ts = QDateTime::currentDateTime().toString("HH:mm:ss");
    m_log->appendHtml(QStringLiteral("<span style='color:%1'>[%2] %3</span>")
                          .arg(error ? "#ff7b8a" : "#6f7c92", ts, text.toHtmlEscaped()));
}

void WirelessPage::setSerial(const QString &serial)
{
    m_serial = serial;
    m_usbLabel->setText(serial.isEmpty() ? QStringLiteral("未连接") : serial);
    if (!serial.isEmpty())
        refreshIp();
}

void WirelessPage::refreshIp()
{
    if (m_serial.isEmpty())
        return;
    m_adb->shell(m_serial, QStringLiteral("ip -4 addr show wlan0 2>/dev/null | grep inet"),
                 [this](bool ok, const QByteArray &out, const QByteArray &) {
                     if (!ok || out.isEmpty()) {
                         m_ipLabel->setText(QStringLiteral("未获取到 Wi-Fi IP"));
                         return;
                     }
                     const QString line = QString::fromUtf8(out).trimmed();
                     const QStringList parts = line.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
                     for (int i = 0; i + 1 < parts.size(); ++i) {
                         if (parts.at(i) == "inet") {
                             const QString ip = parts.at(i + 1).section('/', 0, 0);
                             m_ipLabel->setText(ip);
                             if (m_addrEdit->text().isEmpty())
                                 m_addrEdit->setText(ip + ":5555");
                             return;
                         }
                     }
                     m_ipLabel->setText(line);
                 }, 8000);
}

void WirelessPage::enableTcpip()
{
    if (m_serial.isEmpty()) {
        appendLog(QStringLiteral("请先用 USB 连接设备"), true);
        return;
    }
    appendLog(QStringLiteral("正在切换 adb 到 TCP 模式…"));
    m_adb->run({"-s", m_serial, "tcpip", "5555"}, [this](bool ok, const QByteArray &out, const QByteArray &err) {
        if (!ok) {
            appendLog(QStringLiteral("切换失败：%1").arg(QString::fromUtf8(err).trimmed()), true);
            return;
        }
        appendLog(QString::fromUtf8(out).trimmed());
        refreshIp();
        appendLog(QStringLiteral("现在可以拔掉数据线，用上面的 IP:5555 连接"));
    }, 15000);
}

void WirelessPage::connectDevice()
{
    const QString addr = m_addrEdit->text().trimmed();
    if (addr.isEmpty()) {
        appendLog(QStringLiteral("请输入 IP:端口"), true);
        return;
    }
    appendLog(QStringLiteral("adbd connect %1 …").arg(addr));
    m_adb->run({"connect", addr}, [this, addr](bool ok, const QByteArray &out, const QByteArray &err) {
        const QString text = QString::fromUtf8(ok ? out : err).trimmed();
        appendLog(text, !ok && !text.contains("connected to"));
        emit devicesChanged();
    }, 20000);
}

void WirelessPage::disconnectDevice()
{
    const QString addr = m_addrEdit->text().trimmed();
    if (addr.isEmpty())
        return;
    m_adb->run({"disconnect", addr}, [this](bool ok, const QByteArray &out, const QByteArray &err) {
        appendLog(QString::fromUtf8(ok ? out : err).trimmed(), !ok);
        emit devicesChanged();
    }, 15000);
}

void WirelessPage::pairDevice()
{
    const QString addr = m_pairEdit->text().trimmed();
    const QString code = m_codeEdit->text().trimmed();
    if (addr.isEmpty() || code.isEmpty()) {
        appendLog(QStringLiteral("请填写配对地址与配对码"), true);
        return;
    }
    m_adb->run({"pair", addr, code}, [this](bool ok, const QByteArray &out, const QByteArray &err) {
        appendLog(QString::fromUtf8(ok ? out : err).trimmed(), !ok);
        emit devicesChanged();
    }, 30000);
}
