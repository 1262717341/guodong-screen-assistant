#include "pages/StatusPage.h"

#include "AdbManager.h"
#include "Chrome.h"
#include "ScrcpySession.h"
#include "Settings.h"

#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QShowEvent>
#include <QStringList>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

QWidget *statCell(const QString &title, QLabel **out)
{
    auto *card = new QFrame;
    card->setObjectName("Stat");
    auto *v = new QVBoxLayout(card);
    v->setContentsMargins(10, 8, 10, 9);
    v->setSpacing(2);
    auto *t = new QLabel(title);
    t->setObjectName("StatTitle");
    v->addWidget(t);
    auto *val = new QLabel(QStringLiteral("—"));
    val->setObjectName("StatValue");
    val->setWordWrap(true);
    v->addWidget(val);
    *out = val;
    return card;
}

QWidget *chip(const QString &name, QLabel **out)
{
    auto *box = new QFrame;
    box->setObjectName("DevChip");
    auto *h = new QHBoxLayout(box);
    h->setContentsMargins(8, 4, 8, 4);
    h->setSpacing(5);
    auto *n = new QLabel(name);
    n->setObjectName("DevChipName");
    h->addWidget(n);
    auto *v = new QLabel(QStringLiteral("—"));
    v->setObjectName("DevChipValue");
    h->addWidget(v);
    *out = v;
    return box;
}

} // namespace

StatusPage::StatusPage(AdbManager *adb, ScrcpySession *session, QWidget *parent)
    : QWidget(parent)
    , m_adb(adb)
    , m_session(session)
{
    buildUi();

    connect(m_session, &ScrcpySession::log, this,
            [this](const QString &line, bool error) { appendLog(line, error); });
    connect(m_session, &ScrcpySession::started, this, [this]() {
        appendLog(QStringLiteral("投屏已建立"));
        tick();
    });
    connect(m_session, &ScrcpySession::stopped, this, [this]() {
        appendLog(QStringLiteral("投屏已停止"));
        tick();
    });
    connect(m_session, &ScrcpySession::failed, this, [this](const QString &reason) {
        appendLog(QStringLiteral("投屏失败：%1").arg(reason), true);
    });

    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &StatusPage::tick);
    m_timer->start();
}

void StatusPage::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(8);

    // 设备条：设备名称 + 序列号
    auto *banner = new QWidget;
    auto *bh = new QHBoxLayout(banner);
    bh->setContentsMargins(0, 0, 0, 0);
    bh->setSpacing(6);
    bh->addWidget(chip(QStringLiteral("设备"), &m_devName));
    bh->addWidget(chip(QStringLiteral("序列号"), &m_serialLabel));
    bh->addStretch();
    root->addWidget(banner);

    root->addWidget(Ui::kicker(QStringLiteral("实时指标"), QString(), true));
    auto *grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(7);
    grid->setVerticalSpacing(7);
    grid->addWidget(statCell(QStringLiteral("帧率"), &m_fps), 0, 0);
    grid->addWidget(statCell(QStringLiteral("分辨率"), &m_res), 0, 1);
    grid->addWidget(statCell(QStringLiteral("丢帧"), &m_drops), 1, 0);
    grid->addWidget(statCell(QStringLiteral("帧数"), &m_frames), 1, 1);
    grid->addWidget(statCell(QStringLiteral("视频"), &m_codec), 2, 0);
    grid->addWidget(statCell(QStringLiteral("码率"), &m_bitrate), 2, 1);
    grid->addWidget(statCell(QStringLiteral("声音"), &m_sound), 3, 0);
    grid->addWidget(statCell(QStringLiteral("视图"), &m_view), 3, 1);
    root->addLayout(grid);

    // 实时日志
    auto *logHead = new QHBoxLayout;
    logHead->setContentsMargins(2, 8, 0, 0);
    auto *lt = new QLabel(QStringLiteral("实时日志"));
    lt->setObjectName("Kicker");
    logHead->addWidget(lt);
    logHead->addStretch();
    auto *clear = Ui::miniButton(QStringLiteral("清空"));
    connect(clear, &QToolButton::clicked, this, [this]() { m_log->clear(); });
    logHead->addWidget(clear);
    root->addLayout(logHead);

    m_log = new QPlainTextEdit;
    m_log->setObjectName("LogBox");
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(3000);
    root->addWidget(m_log, 1);
}

void StatusPage::setSerial(const QString &serial)
{
    m_serial = serial;
    if (m_serialLabel)
        m_serialLabel->setText(serial.isEmpty() ? QStringLiteral("—") : serial);
    if (m_devName && !serial.isEmpty() && m_adb) {
        m_adb->shell(serial, QStringLiteral("getprop ro.product.model"),
                     [this](bool ok, const QByteArray &out, const QByteArray &) {
                         const QString model = QString::fromUtf8(out).trimmed();
                         if (ok && !model.isEmpty() && m_devName)
                             m_devName->setText(model);
                     });
    }
}

void StatusPage::setMirrorStatus(bool soundOff, bool mirrored, int rotation)
{
    if (m_soundOff == soundOff && m_mirrored == mirrored && m_rotation == rotation)
        return;
    m_soundOff = soundOff;
    m_mirrored = mirrored;
    m_rotation = rotation;
    if (isVisible())
        tick();
}

void StatusPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    tick();
    if (m_log && !m_pendingLogs.isEmpty()) {
        for (const QString &html : m_pendingLogs)
            m_log->appendHtml(html);
        m_pendingLogs.clear();
        if (m_log->verticalScrollBar())
            m_log->verticalScrollBar()->setValue(m_log->verticalScrollBar()->maximum());
    }
}

void StatusPage::tick()
{
    if (!m_session || !isVisible())
        return;
    // 值没变就不 setText：QLabel 每次 setText 都会重排/重绘，1 秒一次也会造成可见的周期性卡顿
    auto setVal = [](QLabel *l, const QString &text) {
        if (l && l->text() != text)
            l->setText(text);
    };
    if (m_sound) {
        const QString mode = Settings::audioMode();
        QString text;
        if (mode == QLatin1String("phone"))
            text = QStringLiteral("仅手机（电脑无声）");
        else if (mode == QLatin1String("pc"))
            text = QStringLiteral("仅电脑（手机静音）");
        else
            text = QStringLiteral("手机 + 电脑");
        if (m_session && m_session->isStreaming() && mode != QLatin1String("phone")) {
            text += m_session->isAudioPlaying()
                        ? QStringLiteral(" · 已收 %1 KB").arg(m_session->audioBytes() / 1024)
                        : QStringLiteral(" · 等待音频…");
        }
        setVal(m_sound, text);
    }
    if (m_view)
        setVal(m_view, m_rotation == 0
                           ? (m_mirrored ? QStringLiteral("镜像") : QStringLiteral("正视图"))
                           : QStringLiteral("旋转 %1°").arg(m_rotation));
    const bool running = m_session->isStreaming();
    const qint64 frames = m_session->frameCount();

    if (running) {
        m_currentFps = int(qMax<qint64>(0, frames - m_lastFrames));
        setVal(m_fps, QStringLiteral("%1").arg(m_currentFps));
        setVal(m_res, m_session->videoWidth() > 0
                          ? QStringLiteral("%1 × %2").arg(m_session->videoWidth()).arg(m_session->videoHeight())
                          : QStringLiteral("—"));
        setVal(m_frames, QString::number(frames));
        setVal(m_codec, QStringLiteral("H.264"));
        setVal(m_bitrate, QStringLiteral("%1 Mbps").arg(Settings::bitRate() / 1000000));
        setVal(m_drops, QString::number(m_session->droppedFrames()));
    } else {
        setVal(m_fps, QStringLiteral("—"));
        setVal(m_res, QStringLiteral("—"));
        setVal(m_frames, QStringLiteral("0"));
        setVal(m_codec, QStringLiteral("H.264"));
        setVal(m_bitrate, QStringLiteral("%1 Mbps").arg(Settings::bitRate() / 1000000));
        setVal(m_drops, QStringLiteral("0"));
    }
    m_lastFrames = frames;
}

void StatusPage::appendLog(const QString &line, bool error)
{
    if (!m_log)
        return;
    const QString ts = QDateTime::currentDateTime().toString("HH:mm:ss");
    const QString html = error
        ? QStringLiteral("<span style='color:#ee6b6e'>[%1] %2</span>").arg(ts, line.toHtmlEscaped())
        : QStringLiteral("<span style='color:#8b8f96'>[%1]</span> %2").arg(ts, line.toHtmlEscaped());
    if (!isVisible()) {
        m_pendingLogs << html;
        while (m_pendingLogs.size() > 500)
            m_pendingLogs.removeFirst();
        return;
    }
    m_log->appendHtml(html);
    if (m_log->verticalScrollBar())
        m_log->verticalScrollBar()->setValue(m_log->verticalScrollBar()->maximum());
}
