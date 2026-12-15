#include "pages/SnapshotPage.h"

#include "AdbManager.h"
#include "UiText.h"

#include <QCheckBox>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QStyle>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

SnapshotPage::SnapshotPage(AdbManager *adb, QWidget *parent)
    : QWidget(parent)
    , m_adb(adb)
{
    buildUi();

    auto *timer = new QTimer(this);
    timer->setInterval(3000);
    connect(timer, &QTimer::timeout, this, [this]() {
        if (m_auto->isChecked() && isVisible())
            refresh();
    });
    timer->start();
}

void SnapshotPage::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 14, 18, 16);
    root->setSpacing(12);

    auto *titleRow = new QHBoxLayout;
    auto *title = new QLabel(QStringLiteral("截图"));
    title->setObjectName("PageTitle");
    titleRow->addWidget(title);
    m_status = new QLabel(QStringLiteral("未连接设备"));
    m_status->setObjectName("PillErr");
    titleRow->addWidget(m_status);
    titleRow->addStretch();

    auto *refreshBtn = new QPushButton(QStringLiteral("立即截图"));
    refreshBtn->setObjectName("Primary");
    connect(refreshBtn, &QPushButton::clicked, this, &SnapshotPage::refresh);
    titleRow->addWidget(refreshBtn);

    m_auto = new QCheckBox(QStringLiteral("每 3 秒自动刷新"));
    titleRow->addWidget(m_auto);

    m_saveBtn = new QPushButton(QStringLiteral("保存为 PNG"));
    connect(m_saveBtn, &QPushButton::clicked, this, &SnapshotPage::saveAs);
    titleRow->addWidget(m_saveBtn);
    root->addLayout(titleRow);

    m_preview = new QLabel;
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setStyleSheet("background:#0d1117;border:1px solid #232b38;border-radius:12px;color:#6f7c92;");
    m_preview->setText(QStringLiteral("点击「立即截图」抓取手机当前画面"));
    m_preview->setMinimumSize(360, 300);
    root->addWidget(m_preview, 1);
}

void SnapshotPage::setSerial(const QString &serial)
{
    const bool changed = (serial != m_serial);
    m_serial = serial;
    if (serial.isEmpty()) {
        m_status->setObjectName("PillErr");
        m_status->style()->unpolish(m_status);
        m_status->style()->polish(m_status);
        m_status->setText(QStringLiteral("未连接设备"));
        m_pixmap = QPixmap();
        m_preview->setPixmap(QPixmap());
        m_preview->setText(QStringLiteral("未连接设备"));
    } else {
        m_status->setObjectName("Pill");
        m_status->style()->unpolish(m_status);
        m_status->style()->polish(m_status);
        // 只在设备号变化或还没有图时才抓一次，避免定时轮询把状态刷回去
        if (changed || m_pixmap.isNull())
            refresh();
    }
}

void SnapshotPage::setStatusText(const QString &text, bool ok)
{
    m_status->setText(text);
    m_status->setObjectName(ok ? QStringLiteral("Pill") : QStringLiteral("PillErr"));
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);
}

void SnapshotPage::refresh()
{
    if (m_serial.isEmpty() || m_busy)
        return;
    m_busy = true;
    setStatusText(QStringLiteral("截图中…"), true);

    // 不用 exec-out：Windows 上 adb 会把 `[Warning] Multiple displays...` 之类的
    // 提示混进 stdout，PNG 头前面多出几百字节垃圾，怎么解析都是失败。
    // 改成「手机端存盘 + pull 回来」这条稳路。
    const QString remote = QStringLiteral("/sdcard/.scrcpy_snapshot.png");
    m_adb->shell(m_serial, QStringLiteral("screencap -p %1").arg(remote),
                 [this, remote](bool ok, const QByteArray &, const QByteArray &err) {
                     if (ok) {
                         pullSnapshot(remote);
                         return;
                     }
                     // 某些机型要求显式指定 display
                     m_adb->shell(m_serial,
                                  QStringLiteral("screencap -p --display-id 0 %1").arg(remote),
                                  [this, remote, err](bool ok2, const QByteArray &, const QByteArray &e2) {
                                      if (ok2) {
                                          pullSnapshot(remote);
                                          return;
                                      }
                                      m_busy = false;
                                      QString msg = QString::fromUtf8(e2).trimmed();
                                      if (msg.isEmpty())
                                          msg = QString::fromUtf8(err).trimmed();
                                      setStatusText(QStringLiteral("截图失败：%1").arg(msg.left(36)), false);
                                  },
                                  15000);
                 },
                 15000);
}

void SnapshotPage::pullSnapshot(const QString &remote)
{
    const QString local = QDir::temp().filePath(
        QStringLiteral("scrcpy_snapshot_%1.png").arg(m_serial.isEmpty() ? QStringLiteral("dev") : m_serial));
    m_adb->run({"-s", m_serial, "pull", remote, local},
               [this, local, remote](bool ok, const QByteArray &, const QByteArray &err) {
                   m_busy = false;
                   if (!ok) {
                       setStatusText(QStringLiteral("拉取截图失败"), false);
                       Q_UNUSED(err)
                       return;
                   }
                   QPixmap pm;
                   if (!pm.load(local, "PNG")) {
                       QFile::remove(local);
                       setStatusText(QStringLiteral("PNG 解析失败"), false);
                       return;
                   }
                   QFile::remove(local);
                   m_adb->shell(m_serial, QStringLiteral("rm -f %1").arg(remote), nullptr, 8000);
                   m_pixmap = pm;
                   showPixmap();
                   setStatusText(QStringLiteral("%1 × %2").arg(pm.width()).arg(pm.height()), true);
               },
               25000);
}

void SnapshotPage::showPixmap()
{
    if (m_pixmap.isNull()) {
        m_preview->setText(QStringLiteral("暂无画面"));
        return;
    }
    m_preview->setText(QString());
    m_preview->setPixmap(m_pixmap.scaled(m_preview->size() - QSize(16, 16), Qt::KeepAspectRatio,
                                         Qt::SmoothTransformation));
}

void SnapshotPage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    showPixmap();
}

void SnapshotPage::saveAs()
{
    if (m_pixmap.isNull()) {
        UiText::showInfo(this, QStringLiteral("保存"), QStringLiteral("还没有截图"));
        return;
    }
    QString dir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (dir.isEmpty())
        dir = QDir::homePath();
    dir += QStringLiteral("/scrcpy截图");
    QDir().mkpath(dir);
    const QString suggested = QStringLiteral("%1/scrcpy_%2.png")
                                  .arg(dir, QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"));
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("保存截图"), suggested,
                                                      QStringLiteral("PNG 图片 (*.png)"));
    if (path.isEmpty())
        return;
    if (!m_pixmap.save(path, "PNG"))
        UiText::showWarning(this, QStringLiteral("保存失败"), path);
    else
        m_status->setText(QStringLiteral("已保存：%1").arg(path));
}
