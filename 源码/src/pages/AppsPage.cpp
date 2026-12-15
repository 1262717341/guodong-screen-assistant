#include "pages/AppsPage.h"

#include "AdbManager.h"
#include "AppMeta.h"
#include "ApkRes.h"
#include "DetailPopup.h"
#include "Icons.h"
#include "RubberBandList.h"
#include "Theme.h"
#include "UiText.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QCursor>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <algorithm>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QProcess>
#include <QTimer>
#include <memory>
#include <QRegularExpression>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <functional>

namespace {

// 版本号按数字段比较：1.10 要排在 1.9 后面，不能按字符串比
QList<int> versionNumbers(const QString &v)
{
    QList<int> out;
    static const QRegularExpression re(QStringLiteral("\\d+"));
    auto it = re.globalMatch(v);
    while (it.hasNext())
        out << it.next().captured(0).toInt();
    return out;
}

int compareVersion(const QString &a, const QString &b)
{
    if (a == b)
        return 0;
    if (a.isEmpty())
        return -1;
    if (b.isEmpty())
        return 1;
    const QList<int> x = versionNumbers(a);
    const QList<int> y = versionNumbers(b);
    const int n = qMin(x.size(), y.size());
    for (int i = 0; i < n; ++i) {
        if (x.at(i) != y.at(i))
            return x.at(i) < y.at(i) ? -1 : 1;
    }
    if (x.size() != y.size())
        return x.size() < y.size() ? -1 : 1;
    return QString::compare(a, b, Qt::CaseSensitive);
}

// 文字超出宽度时自动来回滚动的标签（用于右侧面板的长应用名 / 包名）
class MarqueeLabel : public QLabel
{
public:
    explicit MarqueeLabel(QWidget *parent = nullptr)
        : QLabel(parent)
    {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_timer.setInterval(40);
        connect(&m_timer, &QTimer::timeout, this, [this]() {
            const int tw = fontMetrics().horizontalAdvance(m_text);
            m_offset += 1;
            if (m_offset > tw + 24)
                m_offset = 0;
            update();
        });
    }
    void setScrollText(const QString &t)
    {
        m_text = t;
        m_offset = 0;
        setToolTip(t);
        updateScroll();
        update();
    }

protected:
    void resizeEvent(QResizeEvent *e) override
    {
        QLabel::resizeEvent(e);
        updateScroll();
    }
    void showEvent(QShowEvent *e) override
    {
        QLabel::showEvent(e);
        updateScroll();
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setPen(palette().color(QPalette::WindowText));
        p.setFont(font());
        const QFontMetrics fm(font());
        const int tw = fm.horizontalAdvance(m_text);
        const int y = (height() + fm.ascent() - fm.descent()) / 2;
        if (tw <= width()) {
            p.drawText((width() - tw) / 2, y, m_text);
        } else {
            p.setClipRect(rect());
            p.drawText(-m_offset, y, m_text);
        }
    }

private:
    void updateScroll()
    {
        const bool need = width() > 0 && fontMetrics().horizontalAdvance(m_text) > width();
        if (need) {
            if (!m_timer.isActive())
                m_timer.start();
        } else {
            m_timer.stop();
            m_offset = 0;
        }
        update();
    }
    QTimer m_timer;
    QString m_text;
    int m_offset = 0;
};

} // namespace

AppsPage::AppsPage(AdbManager *adb, QWidget *parent)
    : QWidget(parent)
    , m_adb(adb)
{
    buildUi();

    // 4 个并行通道同时抓图标（每个通道串行处理自己的那一份），比单通道串行快 3 倍左右
    for (int i = 0; i < 4; ++i) {
        auto *f = new AppIconFetcher(adb, this);
        m_iconPool.append(f);
        connect(f, &AppIconFetcher::iconReady, this, [this](const QString &pkg) {
            m_iconPending.remove(pkg);
            refreshRowIcon(pkg);
        });
        connect(f, &AppIconFetcher::labelReady, this, [this](const QString &pkg, const QString &) {
            refreshRowLabel(pkg);
        });
        connect(f, &AppIconFetcher::oneDone, this, [this](const QString &pkg, bool ok) {
            if (ok)
                m_iconPending.remove(pkg);
            ++m_iconDoneCount;
            if (m_status && m_iconTotal > 0)
                m_status->setText(QStringLiteral("抓取图标 %1/%2").arg(m_iconDoneCount).arg(m_iconTotal));
        });
        connect(f, &AppIconFetcher::finished, this, [this](int, int) {
            if (m_iconActiveWorkers > 0)
                --m_iconActiveWorkers;
            if (m_iconActiveWorkers > 0)
                return;
            for (const QString &p : std::as_const(m_iconPending))
                m_noIcon.insert(p);
            m_iconPending.clear();
            m_iconTotal = 0;
            m_iconDoneCount = 0;
            if (m_status)
                m_status->setText(QStringLiteral("%1 个应用").arg(m_packages.size()));
            // 图标通道里顺带读了一部分应用名称，剩下的（以前已有图标缓存的包）再单独补
            QTimer::singleShot(0, this, &AppsPage::fetchLabels);
        });
    }
    m_icons = m_iconPool.first();

    // 4 个通道并行从手机 APK 里读应用中文名（只补内置表里没有的包，读到的写进 labels.json）
    for (int i = 0; i < 4; ++i) {
        auto *lf = new AppLabelFetcher(adb, this);
        m_labelPool.append(lf);
        connect(lf, &AppLabelFetcher::labelReady, this, [this](const QString &pkg, const QString &) {
            refreshRowLabel(pkg);
        });
        connect(lf, &AppLabelFetcher::finished, this, [this]() {
            if (m_labelActive > 0)
                --m_labelActive;
        });
    }
}

void AppsPage::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(8);

    // 搜索 + 三段过滤（安装/刷新按钮已上提到抽屉标题行，状态并进这一行）
    auto *bar = new QHBoxLayout;
    m_status = new QLabel(QStringLiteral("未连接设备"));
    m_status->setObjectName("PillErr");
    bar->addWidget(m_status);
    m_search = new QLineEdit;
    m_search->setPlaceholderText(QStringLiteral("搜索应用名或包名…"));
    connect(m_search, &QLineEdit::textChanged, this, [this]() { fillTable(); });
    bar->addWidget(m_search, 1);

    auto *tabs = new QWidget;
    auto *tl = new QHBoxLayout(tabs);
    tl->setContentsMargins(0, 0, 0, 0);
    tl->setSpacing(0);
    auto *tabGroup = new QButtonGroup(this);
    tabGroup->setExclusive(true);
    const QStringList tabNames = {QStringLiteral("全部"), QStringLiteral("第三方"), QStringLiteral("系统")};
    for (int i = 0; i < tabNames.size(); ++i) {
        auto *t = new QToolButton;
        t->setObjectName("Seg");
        t->setText(tabNames.at(i));
        t->setCheckable(true);
        t->setCursor(Qt::PointingHandCursor);
        t->setMinimumHeight(26);
        t->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        tabGroup->addButton(t, i);
        tl->addWidget(t);
        if (i == 0) {
            t->setChecked(true);
            m_tabAll = t;
        } else if (i == 1) {
            m_tabThird = t;
        } else {
            m_tabSystem = t;
        }
        connect(t, &QToolButton::clicked, this, [this, i]() {
            m_filter = i;
            fillTable();
        });
    }
    bar->addWidget(tabs);
    root->addLayout(bar);

    // 批处理条（有勾选才出现）
    m_batchBar = new QWidget;
    m_batchBar->setObjectName("BatchBar");
    auto *bl = new QHBoxLayout(m_batchBar);
    bl->setContentsMargins(12, 6, 12, 6);
    bl->setSpacing(8);
    m_batchInfo = new QLabel;
    m_batchInfo->setObjectName("Version");
    bl->addWidget(m_batchInfo);
    bl->addStretch();

    auto mkBatch = [this, bl](const QString &text, const QString &tip, auto fn) {
        auto *b = new QPushButton(text);
        b->setObjectName("Ghost");
        b->setToolTip(tip);
        b->setMinimumHeight(26);
        connect(b, &QPushButton::clicked, this, fn);
        bl->addWidget(b);
    };
    mkBatch(QStringLiteral("强行停止"), QStringLiteral("am force-stop"),
            [this]() { batchAction(QStringLiteral("am force-stop %1"), QStringLiteral("强行停止")); });
    mkBatch(QStringLiteral("停用"), QStringLiteral("pm disable-user"),
            [this]() { batchAction(QStringLiteral("pm disable-user --user 0 %1"), QStringLiteral("停用")); });
    mkBatch(QStringLiteral("启用"), QStringLiteral("pm enable"),
            [this]() { batchAction(QStringLiteral("pm enable %1"), QStringLiteral("启用")); });
    mkBatch(QStringLiteral("清除数据"), QStringLiteral("pm clear"),
            [this]() { batchAction(QStringLiteral("pm clear %1"), QStringLiteral("清除数据")); });
    mkBatch(QStringLiteral("卸载"), QStringLiteral("pm uninstall --user 0"),
            [this]() { batchAction(QStringLiteral("pm uninstall --user 0 %1"), QStringLiteral("卸载")); });
    mkBatch(QStringLiteral("完成"), QStringLiteral("取消所有勾选"), [this]() {
        m_checked.clear();
        if (m_grid)
            m_grid->clearSelection();
        fillTable();
        updateBatchBar();
    });
    m_batchBar->setVisible(false);
    root->addWidget(m_batchBar);

    m_table = new QTableWidget(0, 4);
    m_table->setHorizontalHeaderLabels({QString(), QStringLiteral("应用"), QStringLiteral("版本"),
                                        QStringLiteral("来源")});
    m_table->setIconSize(QSize(20, 20));
    m_table->setProperty("compactIcons", true);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_table->horizontalHeader()->resizeSection(0, 34);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->setVisible(false);
    m_table->setAlternatingRowColors(true);
    m_table->setWordWrap(false);
    connect(m_table, &QTableWidget::itemDoubleClicked, this, [this](QTableWidgetItem *) {
        const QString pkg = selectedPackage();
        if (pkg.isEmpty())
            return;
        runAction(QStringLiteral("启动"),
                  {"shell", QStringLiteral("monkey -p %1 -c android.intent.category.LAUNCHER 1").arg(pkg)}, false);
    });
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (!item || item->column() != 0)
            return;
        // 勾选一行就把焦点/属性面板同步到这一行，否则右侧还停在上一行（表现为第三方应用卸载按钮仍是灰的）
        if (item->checkState() == Qt::Checked) {
            m_table->blockSignals(true);
            m_table->setCurrentCell(item->row(), 1);
            m_table->blockSignals(false);
        }
        updateBatchBar();
        updateDetail();
    });
    connect(m_table, &QTableWidget::currentCellChanged, this, [this](int, int, int, int) {
        updateDetail();
    });

    // 右键菜单（方案三：Win 资源管理器式）
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &QTableWidget::customContextMenuRequested, this, &AppsPage::showContextMenu);

    // 大图标网格（与文件管理同款外观）
    m_grid = new RubberBandListWidget;
    m_grid->setObjectName(QStringLiteral("FileGrid"));
    m_grid->setViewMode(QListView::IconMode);
    m_grid->setResizeMode(QListView::Adjust);
    m_grid->setMovement(QListView::Static);
    m_grid->setWrapping(true);
    m_grid->setUniformItemSizes(true);
    m_grid->setIconSize(QSize(44, 44));
    m_grid->setGridSize(QSize(116, 96));
    m_grid->setSpacing(4);
    m_grid->setWordWrap(true);
    m_grid->setSelectionMode(QAbstractItemView::ExtendedSelection);   // 支持框选/多选
    m_grid->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_grid->setFrameShape(QFrame::NoFrame);
    m_grid->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_grid->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_grid, &QListWidget::itemSelectionChanged, this, [this]() {
        updateBatchBar();
    });
    connect(m_grid, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (item)
            startPkg(item->data(Qt::UserRole).toString());
    });
    connect(m_grid, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *cur, QListWidgetItem *) {
        if (!cur || !m_table)
            return;
        const QString pkg = cur->data(Qt::UserRole).toString();
        for (int r = 0; r < m_table->rowCount(); ++r) {
            auto *it = m_table->item(r, 1);
            if (it && it->data(Qt::UserRole).toString() == pkg) {
                m_table->blockSignals(true);
                m_table->setCurrentCell(r, 1);
                m_table->blockSignals(false);
                break;
            }
        }
        updateDetail();
    });
    connect(m_grid, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *item = m_grid->itemAt(pos);
        if (!item)
            return;
        m_grid->setCurrentItem(item);
        showContextFor(item->data(Qt::UserRole).toString(), m_grid->viewport()->mapToGlobal(pos));
    });

    // ── 左右分栏：左列表/大图标 + 右常驻属性面板 ──
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_table);
    m_stack->addWidget(m_grid);
    auto *body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(10);
    body->addWidget(m_stack, 1);
    body->addWidget(buildDetailPanel(), 0);
    root->addLayout(body, 1);

    // 底部操作提示条（常驻）
    auto *hint = new QLabel(QStringLiteral(
        "操作提示：双击启动应用 · 右键更多操作 · 空白处按住左键拖动可框选多个应用 · "
        "列表模式勾选左侧复选框可批量操作（强行停止 / 停用 / 清除数据 / 卸载）"));
    hint->setObjectName(QStringLiteral("HintBar"));
    hint->setWordWrap(true);
    root->addWidget(hint);

    updateDetail();
}

QWidget *AppsPage::buildDetailPanel()
{
    auto *panel = new QFrame;
    panel->setObjectName(QStringLiteral("AppDetail"));
    m_detail = panel;
    panel->setFixedWidth(238);
    auto *v = new QVBoxLayout(panel);
    v->setContentsMargins(12, 12, 12, 12);
    v->setSpacing(8);

    m_dtIcon = new QLabel;
    m_dtIcon->setAlignment(Qt::AlignCenter);
    m_dtIcon->setFixedHeight(68);
    v->addWidget(m_dtIcon);

    m_dtName = new MarqueeLabel;
    m_dtName->setObjectName(QStringLiteral("DtName"));
    m_dtName->setFixedHeight(26);
    v->addWidget(m_dtName);

    m_dtPkg = new MarqueeLabel;
    m_dtPkg->setObjectName(QStringLiteral("DtPkg"));
    m_dtPkg->setFixedHeight(18);
    v->addWidget(m_dtPkg);

    auto *line = new QFrame;
    line->setObjectName(QStringLiteral("DtLine"));
    line->setFixedHeight(1);
    v->addWidget(line);

    auto mkRow = [this, v](const QString &label, QLabel *&value) {
        auto *row = new QHBoxLayout;
        row->setSpacing(6);
        auto *l = new QLabel(label);
        l->setObjectName(QStringLiteral("DtKey"));
        l->setFixedWidth(56);
        value = new QLabel(QStringLiteral("—"));
        value->setObjectName(QStringLiteral("DtVal"));
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        row->addWidget(l);
        row->addWidget(value, 1);
        v->addLayout(row);
    };
    mkRow(QStringLiteral("版本"), m_dtVer);
    mkRow(QStringLiteral("来源"), m_dtSrc);
    mkRow(QStringLiteral("占用空间"), m_dtSize);

    v->addSpacing(4);
    auto mkBtn = [this, v](const QString &text, const QString &tip, QPushButton *&out) {
        auto *b = new QPushButton(text);
        b->setObjectName(QStringLiteral("DtBtn"));
        b->setToolTip(tip);
        b->setMinimumHeight(30);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        v->addWidget(b);
        out = b;
    };
    mkBtn(QStringLiteral("打开应用"), QStringLiteral("通过 monkey 启动该应用"), m_dtOpen);
    mkBtn(QStringLiteral("强制停止"), QStringLiteral("am force-stop"), m_dtStop);
    mkBtn(QStringLiteral("清除数据"), QStringLiteral("pm clear（会清空数据）"), m_dtClear);
    mkBtn(QStringLiteral("卸载"), QStringLiteral("pm uninstall --user 0"), m_dtUninstall);
    mkBtn(QStringLiteral("导出 APK"), QStringLiteral("从手机拉取安装包到电脑「下载」文件夹"), m_dtExport);
    mkBtn(QStringLiteral("应用详情"), QStringLiteral("查看 dumpsys package 摘要"), m_dtMore);
    v->addStretch();

    auto *copyBtn = new QPushButton(QStringLiteral("复制包名"));
    copyBtn->setObjectName(QStringLiteral("DtBtn"));
    copyBtn->setMinimumHeight(28);
    connect(copyBtn, &QPushButton::clicked, this, [this]() {
        const QString pkg = selectedPackage();
        if (!pkg.isEmpty()) {
            QApplication::clipboard()->setText(pkg);
            emit message(QStringLiteral("已复制 %1").arg(pkg), false);
        }
    });
    v->addWidget(copyBtn);

    connect(m_dtOpen, &QPushButton::clicked, this, [this]() { startPkg(selectedPackage()); });
    connect(m_dtStop, &QPushButton::clicked, this, [this]() { stopPkg(selectedPackage()); });
    connect(m_dtClear, &QPushButton::clicked, this, [this]() { clearPkg(selectedPackage()); });
    connect(m_dtUninstall, &QPushButton::clicked, this, [this]() { uninstallPkg(selectedPackage()); });
    connect(m_dtExport, &QPushButton::clicked, this, [this]() { exportApk(selectedPackage()); });
    connect(m_dtMore, &QPushButton::clicked, this, [this]() { showPkgDetail(selectedPackage()); });

    return panel;
}

void AppsPage::updateDetail()
{
    if (!m_detail)
        return;
    const QString pkg = selectedPackage();
    m_detailPkg = pkg;
    const bool has = !pkg.isEmpty();
    for (QPushButton *b : {m_dtOpen, m_dtStop, m_dtClear, m_dtUninstall, m_dtExport, m_dtMore})
        if (b)
            b->setEnabled(has);
    if (!has) {
        m_dtIcon->clear();
        static_cast<MarqueeLabel *>(m_dtName)->setScrollText(QStringLiteral("未选择应用"));
        static_cast<MarqueeLabel *>(m_dtPkg)->setScrollText(QStringLiteral("在左侧点击一个应用查看属性"));
        m_dtVer->setText(QStringLiteral("—"));
        m_dtSrc->setText(QStringLiteral("—"));
        m_dtSize->setText(QStringLiteral("—"));
        if (m_dtUninstall)
            m_dtUninstall->setEnabled(false);
        return;
    }
    const QString disp = appName(pkg);
    static_cast<MarqueeLabel *>(m_dtName)->setScrollText(disp.isEmpty() ? pkg : disp);
    static_cast<MarqueeLabel *>(m_dtPkg)->setScrollText(pkg);
    const QString ver = m_versions.value(pkg);
    m_dtVer->setText(ver.isEmpty() ? QStringLiteral("—") : ver);
    const bool isSys = m_systemFlag.value(pkg);
    m_dtSrc->setText(isSys ? QStringLiteral("系统应用") : QStringLiteral("第三方应用"));
    // 写死规则：系统应用一律不可卸载；第三方应用选中即允许卸载
    m_dtUninstall->setEnabled(!isSys);
    m_dtUninstall->setToolTip(isSys ? QStringLiteral("系统应用不支持卸载")
                                    : QStringLiteral("卸载该第三方应用（pm uninstall --user 0）"));

    const QImage real = AppMeta::cachedIconFor(pkg, m_pkgSig.value(pkg));
    if (!real.isNull()) {
        m_dtIcon->setPixmap(QPixmap::fromImage(real.scaled(60, 60, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    } else {
        const QString tail = pkg.section(QLatin1Char('.'), -1, -1);
        QColor tileBg = Theme::accent();
        tileBg.setAlpha(46);
        m_dtIcon->setPixmap(Icons::appTile(tail, tileBg, Theme::accent(), 56));
    }

    if (m_dtSize)
        m_dtSize->setText(QStringLiteral("…"));
    if (m_pluginImported)
        ensureIconForSelected(pkg);
    if (m_serial.isEmpty())
        return;
    m_adb->shell(m_serial,
                 QStringLiteral("stat -c %s $(pm path %1 | head -1 | cut -d: -f2) 2>/dev/null").arg(pkg),
                 [this, pkg](bool ok, const QByteArray &out, const QByteArray &) {
                     if (m_detailPkg != pkg || !m_dtSize)
                         return;
                     if (!ok) {
                         m_dtSize->setText(QStringLiteral("—"));
                         return;
                     }
                     bool numOk = false;
                     const double bytes = QString::fromUtf8(out).trimmed().toDouble(&numOk);
                     if (!numOk) {
                         m_dtSize->setText(QStringLiteral("—"));
                         return;
                     }
                     if (bytes >= 1024.0 * 1024.0 * 1024.0)
                         m_dtSize->setText(QStringLiteral("%1 GB").arg(bytes / 1024.0 / 1024.0 / 1024.0, 0, 'f', 2));
                     else if (bytes >= 1024.0 * 1024.0)
                         m_dtSize->setText(QStringLiteral("%1 MB").arg(bytes / 1024.0 / 1024.0, 0, 'f', 1));
                     else
                         m_dtSize->setText(QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1));
                 },
                 15000);
}

void AppsPage::showContextMenu(const QPoint &pos)
{
    const QModelIndex idx = m_table->indexAt(pos);
    if (!idx.isValid())
        return;
    m_table->setCurrentCell(idx.row(), 1);
    showContextFor(selectedPackage(), m_table->viewport()->mapToGlobal(pos));
}

void AppsPage::showContextFor(const QString &pkg, const QPoint &globalPos)
{
    if (pkg.isEmpty())
        return;

    QMenu menu(this);
    menu.addAction(QStringLiteral("打开应用"), this, [this, pkg]() { startPkg(pkg); });
    menu.addAction(QStringLiteral("强制停止"), this, [this, pkg]() { stopPkg(pkg); });
    menu.addSeparator();
    menu.addAction(QStringLiteral("清除数据"), this, [this, pkg]() { clearPkg(pkg); });
    QAction *un = menu.addAction(QStringLiteral("卸载"), this, [this, pkg]() { uninstallPkg(pkg); });
    if (m_systemFlag.value(pkg))
        un->setEnabled(false);
    menu.addAction(QStringLiteral("导出 APK 到电脑"), this, [this, pkg]() { exportApk(pkg); });
    menu.addSeparator();
    menu.addAction(QStringLiteral("复制包名"), this, [pkg]() {
        QApplication::clipboard()->setText(pkg);
    });
    menu.addAction(QStringLiteral("应用详情"), this, [this, pkg]() { showPkgDetail(pkg); });
    menu.exec(globalPos);
}

void AppsPage::startPkg(const QString &pkg)
{
    if (pkg.isEmpty())
        return;
    runAction(QStringLiteral("启动"),
              {"shell", QStringLiteral("monkey -p %1 -c android.intent.category.LAUNCHER 1").arg(pkg)}, false);
}

void AppsPage::stopPkg(const QString &pkg)
{
    if (pkg.isEmpty())
        return;
    runAction(QStringLiteral("停止"), {"shell", QStringLiteral("am force-stop %1").arg(pkg)}, false);
}

void AppsPage::clearPkg(const QString &pkg)
{
    if (pkg.isEmpty())
        return;
    if (!UiText::askQuestion(this, QStringLiteral("清除数据"),
                             QStringLiteral("确定清除 %1 的全部数据？").arg(pkg), QStringLiteral("清除")))
        return;
    runAction(QStringLiteral("清除数据"), {"shell", QStringLiteral("pm clear %1").arg(pkg)}, false);
}

void AppsPage::uninstallPkg(const QString &pkg)
{
    if (pkg.isEmpty())
        return;
    if (m_systemFlag.value(pkg)) {
        emit message(QStringLiteral("系统应用不提供卸载（%1）").arg(pkg), true);
        return;
    }
    if (!UiText::askQuestion(this, QStringLiteral("卸载"), QStringLiteral("确定卸载 %1 ？").arg(pkg),
                             QStringLiteral("卸载")))
        return;
    runAction(QStringLiteral("卸载"), {"shell", QStringLiteral("pm uninstall --user 0 %1").arg(pkg)});
}

void AppsPage::exportApk(const QString &pkg)
{
    if (pkg.isEmpty() || m_serial.isEmpty())
        return;
    m_adb->shell(m_serial, QStringLiteral("pm path %1").arg(pkg),
                 [this, pkg](bool ok, const QByteArray &out, const QByteArray &err) {
                     if (!ok) {
                         emit message(QStringLiteral("获取 APK 路径失败：%1").arg(QString::fromUtf8(err).trimmed()), true);
                         return;
                     }
                     QString remote;
                     const QStringList lines = QString::fromUtf8(out).split('\n', Qt::SkipEmptyParts);
                     for (const QString &raw : lines) {
                         QString line = raw.trimmed();
                         if (line.startsWith(QLatin1String("package:")))
                             line = line.mid(8);
                         if (line.endsWith(QLatin1String("base.apk"), Qt::CaseInsensitive)) {
                             remote = line;
                             break;
                         }
                         if (remote.isEmpty())
                             remote = line;
                     }
                     if (remote.isEmpty()) {
                         emit message(QStringLiteral("未找到 %1 的安装包路径").arg(pkg), true);
                         return;
                     }
                     QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
                     if (dir.isEmpty())
                         dir = QDir::homePath();
                     const QString local = dir + "/" + pkg + ".apk";
                     m_adb->run({"-s", m_serial, "pull", remote, local},
                                [this, local](bool ok2, const QByteArray &, const QByteArray &err2) {
                                    if (!ok2)
                                        emit message(QStringLiteral("导出失败：%1").arg(QString::fromUtf8(err2).trimmed()), true);
                                    else
                                        emit message(QStringLiteral("APK 已导出到 %1").arg(local), false);
                                },
                                120000);
                 },
                 15000);
}

void AppsPage::showPkgDetail(const QString &pkg)
{
    if (pkg.isEmpty() || m_serial.isEmpty())
        return;
    const QString cmd = QStringLiteral(
        "dumpsys package %1 | grep -E 'versionName=|versionCode=|firstInstallTime=|lastUpdateTime=|"
        "codePath=|dataDir=|minSdk=|targetSdk=|primaryCpuAbi=' | head -30").arg(pkg);
    m_adb->shell(m_serial, cmd,
                 [this, pkg](bool ok, const QByteArray &out, const QByteArray &err) {
                     const QString raw = QString::fromUtf8(ok ? out : err).trimmed();
                     QHash<QString, QString> kv;
                     static const QRegularExpression re(QStringLiteral("(\\w+)=([^\\s]+)"));
                     auto it = re.globalMatch(raw);
                     while (it.hasNext()) {
                         const auto m = it.next();
                         if (!kv.contains(m.captured(1)))
                             kv.insert(m.captured(1), m.captured(2));
                     }
                     const QString disp = appName(pkg);
                     auto val = [&kv](const QString &k) {
                         const QString v = kv.value(k);
                         return v.isEmpty() ? QStringLiteral("—") : v;
                     };
                     const QString sizeText = (m_detailPkg == pkg && m_dtSize) ? m_dtSize->text() : QStringLiteral("—");
                     const QString text =
                         QStringLiteral("应用名称：%1\n"
                                        "包名：%2\n"
                                        "类型：%3\n"
                                        "版本：%4（版本号 %5）\n"
                                        "占用空间：%6\n"
                                        "安装时间：%7\n"
                                        "更新时间：%8\n"
                                        "最低系统要求：Android %9\n"
                                        "目标系统版本：Android %10\n"
                                        "处理器架构：%11\n"
                                        "安装位置：%12\n"
                                        "数据目录：%13")
                             .arg(disp.isEmpty() ? pkg : disp,
                                  pkg,
                                  m_systemFlag.value(pkg) ? QStringLiteral("系统应用") : QStringLiteral("第三方应用"),
                                  m_versions.value(pkg).isEmpty() ? val(QStringLiteral("versionName")) : m_versions.value(pkg),
                                  val(QStringLiteral("versionCode")),
                                  sizeText,
                                  val(QStringLiteral("firstInstallTime")),
                                  val(QStringLiteral("lastUpdateTime")),
                                  val(QStringLiteral("minSdk")),
                                  val(QStringLiteral("targetSdk")),
                                  val(QStringLiteral("primaryCpuAbi")),
                                  val(QStringLiteral("codePath")),
                                  val(QStringLiteral("dataDir")));
                     const QString title = QStringLiteral("应用详情 - %1").arg(disp.isEmpty() ? pkg : disp);
                     const QString body = ok ? text : text + QStringLiteral("\n\n原始信息：\n") + raw;
                     showDetailPopup(this, title, body);
                 },
                 20000);
}

void AppsPage::setSerial(const QString &serial)
{
    m_serial = serial;
    m_devKey = serial;
    m_noIcon.clear();
    m_pkgSig.clear();
    m_sigLoaded = false;
    if (m_pluginProc && m_pluginProc->state() != QProcess::NotRunning)
        m_pluginProc->kill();
    m_pluginTrying = false;
    m_pluginTried = false;
    m_pluginImported = false;
    for (AppIconFetcher *f : std::as_const(m_iconPool))
        if (f && f->busy())
            f->cancel();
    m_iconActiveWorkers = 0;
    m_iconTotal = 0;
    m_iconDoneCount = 0;
    for (AppLabelFetcher *f : std::as_const(m_labelPool))
        if (f && f->busy())
            f->cancel();
    m_labelActive = 0;
    if (m_iconBtn)
        m_iconBtn->setText(QStringLiteral("抓取图标"));
    if (serial.isEmpty()) {
        m_status->setText(QStringLiteral("未连接设备"));
        m_status->setObjectName(QStringLiteral("PillErr"));
        m_status->style()->unpolish(m_status);
        m_status->style()->polish(m_status);
        m_table->setRowCount(0);
        if (m_grid)
            m_grid->clear();
        return;
    }
    m_status->setText(serial);
    m_status->setObjectName(QStringLiteral("Pill"));
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);
    refresh();
    // 设备自身序列号：USB / 无线连接方式不同但同一台手机，用它找旧版按设备存的图标缓存做迁移
    const QString serialCopy = serial;
    m_adb->shell(serial, QStringLiteral("getprop ro.serialno"),
                 [this, serialCopy](bool ok, const QByteArray &out, const QByteArray &) {
                     if (m_serial != serialCopy)
                         return;
                     const QString id = QString::fromUtf8(out).trimmed();
                     if (ok && !id.isEmpty())
                         m_devKey = id;
                 },
                 8000);
}

void AppsPage::refresh()
{
    if (m_serial.isEmpty())
        return;
    m_status->setText(QStringLiteral("读取应用列表…"));
    m_sigLoaded = false;
    if (m_pluginProc && m_pluginProc->state() != QProcess::NotRunning)
        m_pluginProc->kill();
    m_pluginTrying = false;
    m_pluginTried = false;
    m_pluginImported = false;

    // 一次取全量，再单独取系统包标记（三段过滤才能切得准）
    m_adb->shell(m_serial, QStringLiteral("pm list packages"),
                 [this](bool ok, const QByteArray &out, const QByteArray &err) {
                     if (!ok) {
                         m_status->setText(QStringLiteral("读取失败"));
                         emit message(QString::fromUtf8(err).trimmed(), true);
                         return;
                     }
                     m_packages.clear();
                     m_versions.clear();
                     m_systemFlag.clear();
                     m_checked.clear();
                     m_pkgSig.clear();

                     const QStringList lines = QString::fromUtf8(out).split('\n', Qt::SkipEmptyParts);
                     for (const QString &line : lines) {
                         QString pkg = line.trimmed();
                         if (pkg.startsWith("package:"))
                             pkg = pkg.mid(8);
                         if (!pkg.isEmpty())
                             m_packages << pkg;
                     }
                     m_packages.removeDuplicates();
                     m_packages.sort(Qt::CaseInsensitive);
                     m_status->setText(QStringLiteral("%1 个应用").arg(m_packages.size()));
                     fillTable();
                     // 图标改为自动后台抓取（不再需要手动点按钮）
                     QTimer::singleShot(0, this, &AppsPage::fetchIcons);

                     // 系统包标记
                     m_adb->shell(m_serial, QStringLiteral("pm list packages -s"),
                                  [this](bool ok3, const QByteArray &o3, const QByteArray &) {
                                      if (!ok3)
                                          return;
                                      const QStringList sys = QString::fromUtf8(o3).split('\n', Qt::SkipEmptyParts);
                                      for (const QString &line : sys) {
                                          QString pkg = line.trimmed();
                                          if (pkg.startsWith("package:"))
                                              pkg = pkg.mid(8);
                                          if (!pkg.isEmpty())
                                              m_systemFlag.insert(pkg, true);
                                      }
                                      fillTable();
                                  },
                                  20000);

                     // 应用签名：一次 dumpsys 全量取回，在手机端只 grep 出版本相关几行（约 2 秒补完 500 多个包）。
                     // 版本名 + 版本代码 拼成签名，和本地全局图标库对比：签名一致直接用缓存图标，不联网抓。
                     m_adb->shell(m_serial,
                                  QStringLiteral("dumpsys package | grep -E 'Package \\[|versionName=|versionCode='"),
                                  [this](bool okV, const QByteArray &oV, const QByteArray &) {
                                      if (!okV) {
                                          m_sigLoaded = true;
                                          fillTable();
                                          QTimer::singleShot(0, this, &AppsPage::fetchIcons);
                                          return;
                                      }
                                      static const QRegularExpression rePkg(
                                          QStringLiteral("^\\s*Package \\[(.+)\\] "));
                                      static const QRegularExpression reVer(
                                          QStringLiteral("^\\s*versionName=(.*)$"));
                                      static const QRegularExpression reCode(
                                          QStringLiteral("^\\s*versionCode=(\\d+)"));
                                      QString current, ver, code;
                                      auto flush = [this, &current, &ver, &code]() {
                                          if (current.isEmpty())
                                              return;
                                          if (!ver.isEmpty() && !m_versions.contains(current))
                                              m_versions.insert(current, ver);
                                          if (!ver.isEmpty() || !code.isEmpty())
                                              m_pkgSig.insert(current, ver + QLatin1Char('|') + code);
                                          current.clear();
                                          ver.clear();
                                          code.clear();
                                      };
                                      const QStringList lines = QString::fromUtf8(oV).split('\n');
                                      for (const QString &raw : lines) {
                                          const auto mp = rePkg.match(raw);
                                          if (mp.hasMatch()) {
                                              flush();
                                              current = mp.captured(1).trimmed();
                                              continue;
                                          }
                                          const auto mv = reVer.match(raw);
                                          if (mv.hasMatch() && !current.isEmpty() && ver.isEmpty()) {
                                              ver = mv.captured(1).trimmed();
                                              continue;
                                          }
                                          const auto mc = reCode.match(raw);
                                          if (mc.hasMatch() && !current.isEmpty() && code.isEmpty())
                                              code = mc.captured(1);
                                      }
                                      flush();
                                      m_sigLoaded = true;
                                      fillTable();
                                      QTimer::singleShot(0, this, &AppsPage::fetchIcons);
                                  },
                                  30000);
                 },
                 30000);
}

void AppsPage::toggleAll(bool on)
{
    Q_UNUSED(on)
    fillTable();
}

void AppsPage::setSortKey(int key, bool asc)
{
    m_sortKey = key;
    m_sortAsc = asc;
    fillTable();
}

void AppsPage::setViewMode(int mode)
{
    m_viewMode = mode ? 1 : 0;
    if (m_stack)
        m_stack->setCurrentIndex(m_viewMode == 1 ? 1 : 0);
    fillTable();
}

void AppsPage::fillTable()
{
    const QString key = m_search ? m_search->text().trimmed() : QString();
    QStringList filtered;
    filtered.reserve(m_packages.size());
    for (const QString &pkg : std::as_const(m_packages)) {
        const bool isSys = m_systemFlag.value(pkg);
        if (m_filter == 1 && isSys)
            continue;
        if (m_filter == 2 && !isSys)
            continue;
        if (!key.isEmpty()) {
            const QString disp = appName(pkg);
            if (!pkg.contains(key, Qt::CaseInsensitive)
                && !disp.contains(key, Qt::CaseInsensitive))
                continue;
        }
        filtered << pkg;
    }

    // 排序：名称（中文名优先）/ 版本（按数字段比）/ 来源（系统优先）
    {
        const int k = m_sortKey;
        const bool asc = m_sortAsc;
        std::sort(filtered.begin(), filtered.end(), [this, k, asc](const QString &a, const QString &b) {
            if (k == 1) {
                const QString va = m_versions.value(a), vb = m_versions.value(b);
                const int c = compareVersion(va, vb);
                if (c != 0)
                    return asc ? c < 0 : c > 0;
            } else if (k == 2) {
                const bool sa = m_systemFlag.value(a), sb = m_systemFlag.value(b);
                if (sa != sb)
                    return asc ? (!sa && sb) : (sa && !sb);
            }
            const QString na = appName(a).isEmpty() ? a : appName(a);
            const QString nb = appName(b).isEmpty() ? b : appName(b);
            int cmp = QString::localeAwareCompare(na, nb);
            if (cmp == 0)
                cmp = QString::compare(a, b, Qt::CaseInsensitive);
            return asc ? cmp < 0 : cmp > 0;
        });
    }

    // 批量填充：先关排序、自动列宽与重绘，避免几百行时卡界面
    auto *hdr = m_table->horizontalHeader();
    m_table->setSortingEnabled(false);
    m_table->setUpdatesEnabled(false);
    hdr->setMinimumSectionSize(24);
    m_table->verticalHeader()->setDefaultSectionSize(m_viewMode == 1 ? 64 : 42);
    hdr->setSectionResizeMode(0, QHeaderView::Fixed);
    hdr->resizeSection(0, 30);
    hdr->setSectionResizeMode(1, QHeaderView::Stretch);
    hdr->setSectionResizeMode(2, QHeaderView::Fixed);
    hdr->resizeSection(2, 96);
    hdr->setSectionResizeMode(3, QHeaderView::Fixed);
    hdr->resizeSection(3, 92);
    m_table->setRowCount(filtered.size());
    for (int i = 0; i < filtered.size(); ++i) {
        const QString &pkg = filtered.at(i);
        auto *chk = new QTableWidgetItem;
        chk->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
        chk->setCheckState(m_checked.value(pkg) ? Qt::Checked : Qt::Unchecked);
        m_table->setItem(i, 0, chk);

        const QString disp = appName(pkg);
        auto *nameItem = new QTableWidgetItem(disp.isEmpty() ? pkg : disp);
        nameItem->setData(Qt::UserRole, pkg);
        nameItem->setToolTip(disp.isEmpty() ? pkg
                                            : QStringLiteral("%1\n%2").arg(disp, pkg));
        {
            const int px = m_viewMode == 1 ? 40 : 20;
            const QImage real = AppMeta::cachedIconFor(pkg, m_pkgSig.value(pkg));
            if (!real.isNull()) {
                nameItem->setIcon(QIcon(QPixmap::fromImage(
                    real.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation))));
            } else {
                const QString tail = pkg.section(QLatin1Char('.'), -1, -1);
                QColor tileBg = Theme::accent();
                tileBg.setAlpha(46);
                nameItem->setIcon(QIcon(Icons::appTile(tail, tileBg, Theme::accent(),
                                                       m_viewMode == 1 ? 44 : 26)));
            }
        }
        m_table->setItem(i, 1, nameItem);
        m_table->setItem(i, 2, new QTableWidgetItem(m_versions.value(pkg)));
        m_table->setItem(i, 3, new QTableWidgetItem(m_systemFlag.value(pkg) ? QStringLiteral("系统")
                                                                          : QStringLiteral("第三方")));
    }

    m_table->setUpdatesEnabled(true);
    m_table->viewport()->update();

    // 大图标网格（与文件管理同款）
    if (m_grid) {
        m_grid->setUpdatesEnabled(false);
        m_grid->clear();
        for (const QString &pkg : std::as_const(filtered)) {
            const QString disp = appName(pkg);
            auto *item = new QListWidgetItem;
            item->setText(disp.isEmpty() ? pkg : disp);
            item->setData(Qt::UserRole, pkg);
            item->setToolTip(disp.isEmpty() ? pkg : QStringLiteral("%1\n%2").arg(disp, pkg));
            const QImage real = AppMeta::cachedIconFor(pkg, m_pkgSig.value(pkg));
            if (!real.isNull()) {
                item->setIcon(QIcon(QPixmap::fromImage(
                    real.scaled(44, 44, Qt::KeepAspectRatio, Qt::SmoothTransformation))));
            } else {
                const QString tail = pkg.section(QLatin1Char('.'), -1, -1);
                QColor tileBg = Theme::accent();
                tileBg.setAlpha(46);
                item->setIcon(QIcon(Icons::appTile(tail, tileBg, Theme::accent(), 44)));
            }
            item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
            item->setSizeHint(QSize(112, 92));
            m_grid->addItem(item);
        }
        m_grid->setUpdatesEnabled(true);
        m_grid->viewport()->update();
    }

    updateBatchBar();
}

QStringList AppsPage::checkedPackages() const
{
    // 大图标模式：框选/点选中的条目就是批量操作的对象
    if (m_viewMode == 1 && m_grid) {
        QStringList out;
        const QList<QListWidgetItem *> sel = m_grid->selectedItems();
        for (QListWidgetItem *it : sel)
            out << it->data(Qt::UserRole).toString();
        return out;
    }
    QStringList out;
    for (int i = 0; i < m_table->rowCount(); ++i) {
        auto *chk = m_table->item(i, 0);
        auto *name = m_table->item(i, 1);
        if (!chk || !name)
            continue;
        if (chk->checkState() == Qt::Checked)
            out << name->data(Qt::UserRole).toString();
    }
    return out;
}

QString AppsPage::selectedPackage() const
{
    if (m_viewMode == 1 && m_grid) {
        auto *it = m_grid->currentItem();
        return it ? it->data(Qt::UserRole).toString() : QString();
    }
    const int row = m_table->currentRow();
    if (row < 0) {
        // 没有当前行时，若只勾选了一项，就用它
        const QStringList chk = checkedPackages();
        return chk.size() == 1 ? chk.first() : QString();
    }
    auto *item = m_table->item(row, 1);
    return item ? item->data(Qt::UserRole).toString() : QString();
}

QStringList AppsPage::visiblePackages() const
{
    QStringList out;
    for (int i = 0; i < m_table->rowCount(); ++i) {
        if (auto *item = m_table->item(i, 1))
            out << item->data(Qt::UserRole).toString();
    }
    return out;
}

void AppsPage::tryPluginImport()
{
    if (m_serial.isEmpty() || m_pluginTrying)
        return;
    m_pluginTrying = true;
    auto *proc = new QProcess(this);
    m_pluginProc = proc;
    const QString serial = m_serial;
    auto done = std::make_shared<bool>(false);
    auto finish = [this, proc, done, serial](bool ok) {
        if (*done)
            return;
        *done = true;
        if (m_pluginProc == proc)
            m_pluginProc = nullptr;
        proc->deleteLater();
        m_pluginTrying = false;
        m_pluginTried = true;
        int imported = 0;
        if (ok) {
            const QByteArray bundle = proc->readAllStandardOutput();
            if (bundle.size() > 2000 && bundle.startsWith("PK")) {
                const QList<ApkRes::ZipEntry> entries = ApkRes::listZip(bundle);
                QString tsv;
                QHash<QString, QString> sigOf;
                for (const ApkRes::ZipEntry &e : entries) {
                    if (e.name == QLatin1String("apps.tsv")) {
                        int m = 0;
                        QByteArray raw = ApkRes::rawPayload(bundle.mid(int(e.local)), e, &m);
                        if (m == 8)
                            raw = ApkRes::inflateRaw(raw, int(e.usize));
                        tsv = QString::fromUtf8(raw);
                    }
                }
                const QStringList lines = tsv.split('\n', Qt::SkipEmptyParts);
                for (const QString &line : lines) {
                    const QStringList f = line.split('\t');
                    if (f.size() < 4)
                        continue;
                    const QString pkg = f.at(0).trimmed();
                    const QString label = f.at(1);
                    const QString sig = f.at(2) + QLatin1Char('|') + f.at(3);
                    if (pkg.isEmpty())
                        continue;
                    sigOf.insert(pkg, sig);
                    if (!label.trimmed().isEmpty() && AppMeta::displayName(pkg).isEmpty()
                        && AppMeta::cachedLabel(pkg).isEmpty()) {
                        AppMeta::saveLabel(pkg, label.trimmed());
                    }
                }
                for (const ApkRes::ZipEntry &e : entries) {
                    if (!e.name.startsWith(QLatin1String("icons/")) || !e.name.endsWith(QLatin1String(".png")))
                        continue;
                    const QString pkg = e.name.mid(6, e.name.size() - 10);
                    const QString sig = sigOf.value(pkg, m_pkgSig.value(pkg));
                    if (sig.isEmpty() || AppMeta::hasIconFor(pkg, sig))
                        continue;
                    int m = 0;
                    QByteArray raw = ApkRes::rawPayload(bundle.mid(int(e.local)), e, &m);
                    if (m == 8)
                        raw = ApkRes::inflateRaw(raw, int(e.usize));
                    const QImage img = QImage::fromData(raw, "PNG");
                    if (!img.isNull() && !AppMeta::saveIconFor(pkg, sig, img).isEmpty())
                        imported++;
                }
            }
        }
        if (imported > 0) {
            m_pluginImported = true;
            emit message(QStringLiteral("已从手机插件导入 %1 个应用图标和中文名").arg(imported), false);
        }
        if (m_serial == serial) {
            fillTable();
            QTimer::singleShot(0, this, &AppsPage::fetchIcons);
        }
    };
    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, [finish](int code, QProcess::ExitStatus st) {
                finish(code == 0 && st == QProcess::NormalExit);
            });
    connect(proc, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError) {
        finish(false);
    });
    QTimer::singleShot(25000, proc, [proc] {
        if (proc->state() != QProcess::NotRunning)
            proc->kill();
    });
    proc->start(AdbManager::adbPath(),
                {QStringLiteral("-s"), m_serial, QStringLiteral("exec-out"),
                 QStringLiteral("content"), QStringLiteral("read"), QStringLiteral("--uri"),
                 QStringLiteral("content://com.scrcpy.imeassistant.apps/bundle")});
}

void AppsPage::ensureIconForSelected(const QString &pkg)
{
    if (pkg.isEmpty() || m_serial.isEmpty() || m_iconPool.isEmpty())
        return;
    if (m_iconPending.contains(pkg) || m_noIcon.contains(pkg))
        return;
    const QString sig = m_pkgSig.value(pkg);
    if (AppMeta::hasIconFor(pkg, sig) || AppMeta::isIconKnown(pkg, sig))
        return;
    if (!AppMeta::cachedIconFor(pkg, sig).isNull())
        return;
    AppIconFetcher *idle = nullptr;
    for (AppIconFetcher *f : std::as_const(m_iconPool)) {
        if (f && !f->busy()) {
            idle = f;
            break;
        }
    }
    if (!idle)
        return;
    m_iconPending.insert(pkg);
    idle->start(m_serial, QStringList{pkg}, m_pkgSig);
}

void AppsPage::fetchIcons()
{
    if (m_serial.isEmpty()) {
        emit message(QStringLiteral("先连接设备"), true);
        return;
    }
    if (!m_icons)
        return;
    for (AppIconFetcher *f : std::as_const(m_iconPool))
        if (f && f->busy())
            return;
    if (!m_sigLoaded)
        return;   // 等手机端版本信息读完再判断，避免误抓
    // 优先让手机端「投屏输入助手」插件一次性导出图标+中文名；未安装或失败再走电脑端抓取
    if (!m_pluginTried) {
        if (!m_pluginTrying)
            tryPluginImport();
        return;
    }
    // 插件导出成功后不再批量抓系统应用，避免读 APK 抢投屏带宽；用户点选哪个应用再单个按需抓
    if (m_pluginImported) {
        fillTable();
        if (m_status)
            m_status->setText(QStringLiteral("%1 个应用").arg(m_packages.size()));
        return;
    }
    QStringList pkgs;
    const QStringList visible = visiblePackages();
    for (const QString &p : visible) {
        if (m_noIcon.contains(p))
            continue;
        const QString sig = m_pkgSig.value(p);
        // 1) 本地图标库里已有这个版本的图标（不管是哪台手机、USB 还是无线抓的）→ 直接用
        if (AppMeta::hasIconFor(p, sig))
            continue;
        // 2) 这个版本之前确认过提取不到图标（7 天内）→ 不再反复联网试
        if (AppMeta::isIconKnown(p, sig))
            continue;
        const QImage any = AppMeta::cachedIconFor(p, sig);
        if (any.isNull()) {
            // 2) 旧版按设备存的缓存：尝试搬进全局图标库（同版本直接复用，不再联网）
            QImage legacy = AppMeta::legacyCachedIcon(m_serial, p);
            if (legacy.isNull())
                legacy = AppMeta::legacyCachedIcon(m_devKey, p);
            if (!legacy.isNull()) {
                AppMeta::saveIconFor(p, sig, legacy);
                continue;
            }
        }
        // 3) 应用刚更新（版本签名变了）或本地完全没有 → 才需要从手机重新抓
        pkgs << p;
    }
    if (pkgs.isEmpty()) {
        fillTable();
        QTimer::singleShot(0, this, &AppsPage::fetchLabels);
        return;
    }
    m_iconPending = QSet<QString>(pkgs.begin(), pkgs.end());
    m_iconTotal = pkgs.size();
    m_iconDoneCount = 0;
    const int lanes = qMax(1, int(m_iconPool.size()));
    m_iconActiveWorkers = 0;
    for (int lane = 0; lane < lanes; ++lane) {
        QStringList sub;
        for (int i = lane; i < pkgs.size(); i += lanes)
            sub << pkgs.at(i);
        if (sub.isEmpty())
            continue;
        ++m_iconActiveWorkers;
        m_iconPool.at(lane)->start(m_serial, sub, m_pkgSig);
    }
}

// 单个图标取回后只刷新那一行，不重建整张表
void AppsPage::refreshRowIcon(const QString &pkg)
{
    const QImage img = AppMeta::cachedIconFor(pkg, m_pkgSig.value(pkg));
    if (img.isNull())
        return;
    const int px = m_viewMode == 1 ? 40 : 20;
    for (int i = 0; i < m_table->rowCount(); ++i) {
        auto *item = m_table->item(i, 1);
        if (!item || item->data(Qt::UserRole).toString() != pkg)
            continue;
        item->setIcon(QIcon(QPixmap::fromImage(
            img.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation))));
        break;
    }
    if (m_grid) {
        for (int i = 0; i < m_grid->count(); ++i) {
            auto *gi = m_grid->item(i);
            if (!gi || gi->data(Qt::UserRole).toString() != pkg)
                continue;
            gi->setIcon(QIcon(QPixmap::fromImage(
                img.scaled(44, 44, Qt::KeepAspectRatio, Qt::SmoothTransformation))));
            break;
        }
    }
    if (pkg == m_detailPkg)
        updateDetail();
}

void AppsPage::updateBatchBar()
{
    // 每次显示前把勾选状态与表格同步（手动点复选框也要更新计数）
    for (int i = 0; i < m_table->rowCount(); ++i) {
        auto *chk = m_table->item(i, 0);
        auto *name = m_table->item(i, 1);
        if (!chk || !name)
            continue;
        const bool on = chk->checkState() == Qt::Checked;
        m_checked[name->data(Qt::UserRole).toString()] = on;
    }
    int count = 0;
    if (m_viewMode == 1 && m_grid) {
        count = m_grid->selectedItems().size();
    } else {
        for (auto it = m_checked.cbegin(); it != m_checked.cend(); ++it) {
            if (it.value())
                ++count;
        }
    }
    m_batchBar->setVisible(count > 0);
    m_batchInfo->setText(QStringLiteral("已选 %1 项").arg(count));
}

void AppsPage::batchAction(const QString &cmdTemplate, const QString &title)
{
    QStringList pkgs = checkedPackages();
    if (pkgs.isEmpty()) {
        emit message(QStringLiteral("先勾选应用"), true);
        return;
    }
    // 系统应用不提供卸载：和指南里写的一致，别让用户误删系统组件
    if (title == QStringLiteral("卸载")) {
        QStringList keep;
        int skipped = 0;
        for (const QString &p : std::as_const(pkgs)) {
            if (m_systemFlag.value(p))
                ++skipped;
            else
                keep << p;
        }
        if (skipped > 0)
            emit message(QStringLiteral("系统应用不提供卸载，已跳过 %1 个").arg(skipped), false);
        pkgs = keep;
        if (pkgs.isEmpty())
            return;
    }
    if (title != QStringLiteral("强行停止")) {
        if (!UiText::askQuestion(this, title,
                                 QStringLiteral("对选中的 %1 个应用执行「%2」？").arg(pkgs.size()).arg(title),
                                 QStringLiteral("确定")))
            return;
    }
    if (m_serial.isEmpty())
        return;

    // 串行执行，避免一批 adb 进程互相抢
    auto *queue = new QStringList(pkgs);
    auto *step = new std::function<void()>;
    auto *okCount = new int(0);
    *step = [this, queue, step, okCount, cmdTemplate]() {
        if (queue->isEmpty()) {
            const int n = *okCount;
            delete queue;
            delete okCount;
            delete step;
            emit message(QStringLiteral("批量操作完成：成功 %1 项").arg(n), false);
            refresh();
            return;
        }
        const QString pkg = queue->takeFirst();
        m_adb->run({"-s", m_serial, "shell", cmdTemplate.arg(pkg)},
                   [this, step, okCount](bool ok, const QByteArray &, const QByteArray &) {
                       if (ok)
                           ++(*okCount);
                       QTimer::singleShot(0, this, [step]() { (*step)(); });
                   },
                   20000);
    };
    (*step)();
}

void AppsPage::installApk()
{
    if (m_serial.isEmpty()) {
        emit message(QStringLiteral("先连接设备"), true);
        return;
    }
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("选择 APK"), QString(),
                                                      QStringLiteral("Android 安装包 (*.apk)"));
    if (path.isEmpty())
        return;
    m_status->setText(QStringLiteral("正在安装…"));
    m_adb->run({"-s", m_serial, "install", "-r", path},
               [this, path](bool ok, const QByteArray &out, const QByteArray &err) {
                   const QString text = QString::fromUtf8(ok ? out : err).trimmed();
                   emit message(ok ? QStringLiteral("安装完成：%1").arg(text)
                                   : QStringLiteral("安装失败：%1").arg(text),
                                !ok);
                   refresh();
               },
               180000);
}

void AppsPage::runAction(const QString &title, const QStringList &args, bool refreshAfter)
{
    if (m_serial.isEmpty())
        return;
    QStringList full = {"-s", m_serial};
    full += args;
    m_adb->run(full,
               [this, title, refreshAfter](bool ok, const QByteArray &out, const QByteArray &err) {
                   Q_UNUSED(title)
                   Q_UNUSED(out)
                   if (!ok)
                       UiText::showWarning(this, QStringLiteral("操作失败"), QString::fromUtf8(err).trimmed());
                   if (refreshAfter)
                       refresh();
               },
               30000);
}









// 应用显示名：内置对照表优先；没有就去 labels.json 里找从手机读到的真实名称（中文）；都没有才显示包名
QString AppsPage::appName(const QString &pkg) const
{
    const QString d = AppMeta::displayName(pkg);
    if (!d.isEmpty())
        return d;
    const QString l = AppMeta::cachedLabel(pkg);
    return l.isEmpty() ? pkg : l;
}

void AppsPage::fetchLabels()
{
    if (m_pluginImported)
        return;   // 插件模式下不批量补名称，点选单个应用时随图标一起读取
    if (!m_serial.isEmpty() && m_labelActive > 0)
        return;
    if (m_serial.isEmpty())
        return;
    QStringList pkgs;
    const QStringList visible = visiblePackages();
    for (const QString &p : visible) {
        if (!AppMeta::displayName(p).isEmpty())
            continue;
        if (AppMeta::hasLabelEntry(p))
            continue;
        pkgs << p;
    }
    if (pkgs.isEmpty())
        return;
    const int lanes = qMax(1, int(m_labelPool.size()));
    m_labelActive = 0;
    for (int lane = 0; lane < lanes; ++lane) {
        QStringList sub;
        for (int i = lane; i < pkgs.size(); i += lanes)
            sub << pkgs.at(i);
        if (sub.isEmpty())
            continue;
        ++m_labelActive;
        m_labelPool.at(lane)->start(m_serial, sub);
    }
}

void AppsPage::refreshRowLabel(const QString &pkg)
{
    const QString disp = appName(pkg);
    for (int i = 0; i < m_table->rowCount(); ++i) {
        auto *item = m_table->item(i, 1);
        if (!item || item->data(Qt::UserRole).toString() != pkg)
            continue;
        item->setText(disp);
        item->setToolTip(disp == pkg ? pkg : QStringLiteral("%1\n%2").arg(disp, pkg));
        break;
    }
    if (m_grid) {
        for (int i = 0; i < m_grid->count(); ++i) {
            auto *gi = m_grid->item(i);
            if (!gi || gi->data(Qt::UserRole).toString() != pkg)
                continue;
            gi->setText(disp);
            gi->setToolTip(disp == pkg ? pkg : QStringLiteral("%1\n%2").arg(disp, pkg));
            break;
        }
    }
    if (pkg == m_detailPkg)
        updateDetail();
}

