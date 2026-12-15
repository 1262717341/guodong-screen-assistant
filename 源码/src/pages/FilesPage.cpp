#include "pages/FilesPage.h"

#include "AdbManager.h"
#include "DetailPopup.h"
#include "Icons.h"
#include "RubberBandList.h"
#include "Theme.h"
#include "UiText.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QCoreApplication>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {
// 大小字符串来自 ls -l，通常是纯字节数；带单位（1.2M）时换算成字节
double fileSizeBytes(const QString &s)
{
    const QString t = s.trimmed();
    if (t.isEmpty())
        return 0.0;
    bool ok = false;
    const double v = t.toDouble(&ok);
    if (ok)
        return v;
    double number = 0.0;
    for (int i = 0; i < t.size(); ++i) {
        const QChar ch = t.at(i);
        if (ch.isDigit() || ch == QChar('.')) {
            QString digits;
            int j = i;
            while (j < t.size() && (t.at(j).isDigit() || t.at(j) == QChar('.')))
                digits.append(t.at(j++));
            number = digits.toDouble();
            i = j;
            if (j < t.size()) {
                const QChar unit = t.at(j).toUpper();
                if (unit == QChar('K'))
                    number *= 1024.0;
                else if (unit == QChar('M'))
                    number *= 1024.0 * 1024.0;
                else if (unit == QChar('G'))
                    number *= 1024.0 * 1024.0 * 1024.0;
                else if (unit == QChar('T'))
                    number *= 1024.0 * 1024.0 * 1024.0 * 1024.0;
            }
            break;
        }
    }
    return number;
}

// 按扩展名挑文件图标
int fileKindOf(const QString &name, bool dir)
{
    if (dir)
        return 0;
    const QString ext = QFileInfo(name).suffix().toLower();
    static const QStringList img = {"png", "jpg", "jpeg", "webp", "gif", "bmp", "heic", "svg"};
    static const QStringList vid = {"mp4", "mkv", "mov", "avi", "webm", "3gp", "ts", "flv"};
    static const QStringList aud = {"mp3", "wav", "flac", "ogg", "m4a", "aac", "amr", "opus"};
    static const QStringList doc = {"pdf", "doc", "docx", "txt", "md", "xls", "xlsx", "ppt", "pptx", "csv"};
    static const QStringList zip = {"zip", "rar", "7z", "tar", "gz", "bz2", "xz"};
    if (img.contains(ext)) return 1;
    if (vid.contains(ext)) return 2;
    if (aud.contains(ext)) return 3;
    if (doc.contains(ext)) return 4;
    if (zip.contains(ext)) return 5;
    if (ext == QLatin1String("apk") || ext == QLatin1String("xapk")) return 6;
    return 7;
}

QString humanBytes(double bytes)
{
    if (bytes >= 1024.0 * 1024.0 * 1024.0)
        return QStringLiteral("%1 GB").arg(bytes / 1024.0 / 1024.0 / 1024.0, 0, 'f', 2);
    if (bytes >= 1024.0 * 1024.0)
        return QStringLiteral("%1 MB").arg(bytes / 1024.0 / 1024.0, 0, 'f', 1);
    if (bytes >= 1024.0)
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 字节").arg(qint64(bytes));
}

QString permText(const QString &p)
{
    if (p.size() < 10)
        return p;
    auto trip = [](const QString &t) {
        QStringList out;
        if (t.size() > 0 && t.at(0) == QChar('r')) out << QStringLiteral("读");
        if (t.size() > 1 && t.at(1) == QChar('w')) out << QStringLiteral("写");
        if (t.size() > 2 && (t.at(2) == QChar('x') || t.at(2) == QChar('s') || t.at(2) == QChar('t')))
            out << QStringLiteral("执行");
        return out.isEmpty() ? QStringLiteral("无") : out.join(QStringLiteral("、"));
    };
    return QStringLiteral("所有者%1 / 同组%2 / 其他%3")
        .arg(trip(p.mid(1, 3)), trip(p.mid(4, 3)), trip(p.mid(7, 3)));
}

QString kindColor(int kind)
{
    switch (kind) {
    case 0: return QStringLiteral("#f2c14e");
    case 1: return QStringLiteral("#5fc9a8");
    case 2: return QStringLiteral("#8b9cf7");
    case 3: return QStringLiteral("#f08fb0");
    case 4: return QStringLiteral("#6fb6f2");
    case 5: return QStringLiteral("#e0a458");
    case 6: return QStringLiteral("#74d18a");
    default: return QStringLiteral("#9fb0c8");
    }
}

// 包成 shell 单引号参数：文件名里有 ' 时按 '\'' 转义，避免拼出第二条命令
QString shq(const QString &text)
{
    QString out = text;
    out.replace(QLatin1Char('\''), QLatin1String("'\\''"));
    return QLatin1Char('\'') + out + QLatin1Char('\'');
}

// 只允许内部存储：解析 . 与 ..，把 /storage/emulated/0 归一成 /sdcard，越界返回空
QString safeRemotePath(const QString &raw)
{
    QString p = raw.trimmed();
    if (p.isEmpty())
        return QStringLiteral("/sdcard");
    p.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (!p.startsWith(QLatin1Char('/')))
        return {};

    QStringList parts;
    const QStringList segments = p.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &seg : segments) {
        if (seg == QLatin1String("."))
            continue;
        if (seg == QLatin1String("..")) {
            if (!parts.isEmpty())
                parts.removeLast();
            continue;
        }
        parts << seg;
    }

    QString norm = QLatin1Char('/') + parts.join(QLatin1Char('/'));
    if (norm == QLatin1String("/storage/emulated/0"))
        norm = QStringLiteral("/sdcard");
    else if (norm.startsWith(QLatin1String("/storage/emulated/0/")))
        norm = QStringLiteral("/sdcard") + norm.mid(19);

    if (norm == QLatin1String("/sdcard") || norm.startsWith(QLatin1String("/sdcard/")))
        return norm;
    return {};
}

} // namespace

// 拖进来的（资源管理器）本地文件路径提取；不是本地文件时返回 false
bool localFileUrls(const QMimeData *md, QStringList *out)
{
    if (!md || !md->hasUrls())
        return false;
    QStringList list;
    const QList<QUrl> urls = md->urls();
    for (const QUrl &u : urls) {
        if (u.isLocalFile()) {
            const QString local = u.toLocalFile();
            if (!local.isEmpty())
                list << local;
        }
    }
    if (list.isEmpty())
        return false;
    if (out)
        *out = list;
    return true;
}

// 列表/图标区：只在这一块区域里生效的拖拽——
//   · 从 Windows 资源管理器把文件拖进来 → 上传到当前目录
//   · 在条目上按住左键拖出足够距离 → 把该文件拖到资源管理器（下载）
// 不再启用 Qt 自带的 startDrag（拖一下就开始同步 adb pull 会卡住界面，连点击/双击都用不了）。
class FileGridWidget : public RubberBandListWidget
{
public:
    std::function<void(const QStringList &)> onDropLocal;
    std::function<void(const QString &)> onDragOut;

    explicit FileGridWidget(QWidget *parent = nullptr)
        : RubberBandListWidget(parent)
    {
        setDragDropMode(QAbstractItemView::NoDragDrop);   // 关掉内部拖拽/自动 startDrag
        setDragEnabled(false);
        setDropIndicatorShown(false);
        setAcceptDrops(true);
        viewport()->setAcceptDrops(true);
    }

protected:
    void dragEnterEvent(QDragEnterEvent *e) override
    {
        if (localFileUrls(e->mimeData(), nullptr)) {
            m_dropHover = true;
            viewport()->update();
            e->setDropAction(Qt::CopyAction);
            e->accept();
            return;
        }
        e->ignore();
    }

    void dragMoveEvent(QDragMoveEvent *e) override
    {
        if (localFileUrls(e->mimeData(), nullptr)) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
        } else {
            e->ignore();
        }
    }

    void dragLeaveEvent(QDragLeaveEvent *e) override
    {
        m_dropHover = false;
        viewport()->update();
        QListWidget::dragLeaveEvent(e);
    }

    void dropEvent(QDropEvent *e) override
    {
        m_dropHover = false;
        viewport()->update();
        QStringList locals;
        if (!localFileUrls(e->mimeData(), &locals)) {
            e->ignore();
            return;
        }
        e->setDropAction(Qt::CopyAction);
        e->accept();
        if (onDropLocal)
            onDropLocal(locals);
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton) {
            m_pressPos = e->position().toPoint();
            m_pressIndex = indexAt(m_pressPos);
            // Ctrl 点选 / 列表模式的复选框：不当作准备拖拽
            if (e->modifiers().testFlag(Qt::ControlModifier))
                m_pressIndex = QModelIndex();
            // 列表模式最左侧是复选框，点它不该算是准备拖拽
            if (m_pressIndex.isValid() && viewMode() == QListView::ListMode) {
                const QRect r = visualRect(m_pressIndex);
                if (m_pressPos.x() < r.left() + 24)
                    m_pressIndex = QModelIndex();
            }
        }
        RubberBandListWidget::mousePressEvent(e);
    }

    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (!banding() && (e->buttons() & Qt::LeftButton) && m_pressIndex.isValid()) {
            const QPoint pos = e->position().toPoint();
            const int th = qMax(20, QApplication::startDragDistance() + 10);
            if ((pos - m_pressPos).manhattanLength() >= th) {
                QListWidgetItem *it = itemFromIndex(m_pressIndex);
                m_pressIndex = QModelIndex();
                if (it && onDragOut)
                    onDragOut(it->text());
                return;   // 拖出期间不再转发，避免列表内部误处理成拖动
            }
        }
        RubberBandListWidget::mouseMoveEvent(e);
    }

    void mouseReleaseEvent(QMouseEvent *e) override
    {
        m_pressIndex = QModelIndex();
        RubberBandListWidget::mouseReleaseEvent(e);
    }

    void paintEvent(QPaintEvent *e) override
    {
        RubberBandListWidget::paintEvent(e);
        if (!m_dropHover)
            return;
        QPainter p(viewport());
        const QRect r = viewport()->rect().adjusted(1, 1, -2, -2);
        p.fillRect(r, QColor(24, 36, 60, 150));
        p.setPen(QPen(QColor(79, 140, 255), 2, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r);
        p.setPen(QColor(220, 232, 255));
        QFont f = p.font();
        f.setPointSizeF(f.pointSizeF() + 3);
        f.setBold(true);
        p.setFont(f);
        p.drawText(r, Qt::AlignCenter, QStringLiteral("松开即可上传到当前目录"));
    }

private:
    bool m_dropHover = false;
    QPoint m_pressPos;
    QModelIndex m_pressIndex;
};

FilesPage::FilesPage(AdbManager *adb, QWidget *parent)
    : QWidget(parent)
    , m_adb(adb)
{
    setAcceptDrops(true);
    buildUi();
}

void FilesPage::dragEnterEvent(QDragEnterEvent *e)
{
    if (localFileUrls(e->mimeData(), nullptr)) {
        e->setDropAction(Qt::CopyAction);
        e->accept();
        return;
    }
    QWidget::dragEnterEvent(e);
}

void FilesPage::dragMoveEvent(QDragMoveEvent *e)
{
    if (localFileUrls(e->mimeData(), nullptr)) {
        e->setDropAction(Qt::CopyAction);
        e->accept();
        return;
    }
    QWidget::dragMoveEvent(e);
}

void FilesPage::dropEvent(QDropEvent *e)
{
    QStringList locals;
    if (!localFileUrls(e->mimeData(), &locals)) {
        e->ignore();
        return;
    }
    e->setDropAction(Qt::CopyAction);
    e->accept();
    uploadLocals(locals);
}

void FilesPage::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(8);

    // ── 面包屑地址栏（操作按钮已上提到抽屉标题行）──
    auto *crumbRow = new QHBoxLayout;
    crumbRow->setSpacing(8);
    m_status = new QLabel(QStringLiteral("未连接设备"));
    m_status->setObjectName(QStringLiteral("PillErr"));
    crumbRow->addWidget(m_status);

    auto *crumbBar = new QFrame;
    crumbBar->setObjectName(QStringLiteral("CrumbBar"));
    m_crumbLay = new QHBoxLayout(crumbBar);
    m_crumbLay->setContentsMargins(8, 4, 8, 4);
    m_crumbLay->setSpacing(2);
    m_crumbLay->addStretch();
    m_crumbs = crumbBar;
    crumbRow->addWidget(crumbBar, 1);
    root->addLayout(crumbRow);

    // 列表模式的批量操作条（有勾选才出现）
    m_batchBar = new QWidget;
    m_batchBar->setObjectName(QStringLiteral("BatchBar"));
    auto *bl = new QHBoxLayout(m_batchBar);
    bl->setContentsMargins(12, 5, 12, 5);
    bl->setSpacing(8);
    m_batchInfo = new QLabel;
    m_batchInfo->setObjectName(QStringLiteral("Version"));
    bl->addWidget(m_batchInfo);
    bl->addStretch();
    auto mkBatch = [this, bl](const QString &text, const QString &tip, auto fn) {
        auto *b = new QPushButton(text);
        b->setObjectName(QStringLiteral("Ghost"));
        b->setToolTip(tip);
        b->setMinimumHeight(26);
        connect(b, &QPushButton::clicked, this, fn);
        bl->addWidget(b);
    };
    mkBatch(QStringLiteral("下载到电脑"), QStringLiteral("把勾选的条目拉到电脑「下载」文件夹"), [this]() {
        downloadEntries(checkedNames());
    });
    mkBatch(QStringLiteral("复制"), QStringLiteral("记下勾选的条目，进入目标目录后右键粘贴"), [this]() {
        copySelected();
    });
    mkBatch(QStringLiteral("删除"), QStringLiteral("删除勾选的条目"), [this]() { removeSelected(); });
    mkBatch(QStringLiteral("取消勾选"), QStringLiteral("清空所有勾选"), [this]() { clearChecks(); });
    m_batchBar->setVisible(false);
    root->addWidget(m_batchBar);

    // ── 图标平铺区（方案二：大图标 + 名称，像资源管理器）──
    m_list = new FileGridWidget;
    m_list->setObjectName(QStringLiteral("FileGrid"));
    m_list->setToolTip(QStringLiteral("从资源管理器拖文件到这里即可上传；按住条目拖到资源管理器即可下载"));
    m_list->onDropLocal = [this](const QStringList &locals) { uploadLocals(locals); };
    m_list->onDragOut = [this](const QString &name) { startDragOut(name); };
    m_list->setViewMode(QListView::IconMode);
    m_list->setResizeMode(QListView::Adjust);
    m_list->setMovement(QListView::Static);
    m_list->setWrapping(true);
    m_list->setUniformItemSizes(true);
    m_list->setIconSize(QSize(52, 52));
    m_list->setGridSize(QSize(116, 96));
    m_list->setSpacing(4);
    m_list->setWordWrap(true);
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(m_list, &QListWidget::customContextMenuRequested, this, &FilesPage::showContextMenu);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (item)
            openEntry(item->text());
    });
    // 按下条目就顺手把文件预拉到临时目录，这样紧接着拖出去是瞬间开始的，不用等
    connect(m_list, &QListWidget::itemPressed, this, [this](QListWidgetItem *item) {
        if (item)
            prefetchDragFile(item->text());
    });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (item)
            prefetchDragFile(item->text());
    });
    // 大图标模式框选/多选后，底部批量操作条跟着变化
    connect(m_list, &QListWidget::itemSelectionChanged, this, [this]() {
        if (!m_filling)
            updateBatchBar();
    });
    connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
        if (m_filling || !item)
            return;
        const int idx = entryIndex(item->text());
        if (idx >= 0)
            m_entries[idx].checked = item->checkState() == Qt::Checked;
        updateBatchBar();
    });
    root->addWidget(m_list, 1);

    // 底部操作提示条（常驻）
    auto *hint = new QLabel(QStringLiteral(
        "操作提示：双击打开 · 右键更多操作 · 空白处按住左键拖动可框选多个条目 · "
        "从资源管理器拖入窗口内即可上传到当前目录 · 按住文件拖到资源管理器即可下载 · 列表模式勾选左侧复选框可批量操作"));
    hint->setObjectName(QStringLiteral("HintBar"));
    hint->setWordWrap(true);
    root->addWidget(hint);

    rebuildCrumbs();
}

void FilesPage::rebuildCrumbs()
{
    if (!m_crumbLay)
        return;
    while (QLayoutItem *it = m_crumbLay->takeAt(0)) {
        if (QWidget *w = it->widget())
            w->deleteLater();
        delete it;
    }
    auto addCrumb = [this](const QString &text, const QString &path) {
        if (m_crumbLay->count() > 0) {
            auto *sep = new QLabel(QStringLiteral("›"));
            sep->setObjectName(QStringLiteral("CrumbSep"));
            m_crumbLay->addWidget(sep);
        }
        auto *b = new QToolButton;
        b->setObjectName(QStringLiteral("Crumb"));
        b->setText(text);
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(path);
        connect(b, &QToolButton::clicked, this, [this, path]() { navigate(path); });
        m_crumbLay->addWidget(b);
    };

    // 根：「此电脑 › 内部存储」
    auto *pc = new QLabel(QStringLiteral("此电脑"));
    pc->setObjectName(QStringLiteral("CrumbRoot"));
    m_crumbLay->addWidget(pc);
    addCrumb(QStringLiteral("内部存储"), QStringLiteral("/sdcard"));

    const QString sub = m_path == QLatin1String("/sdcard")
                            ? QString()
                            : m_path.mid(QStringLiteral("/sdcard/").size());
    if (!sub.isEmpty()) {
        const QStringList segs = sub.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        QString acc = QStringLiteral("/sdcard");
        for (const QString &s : segs) {
            acc += QLatin1Char('/') + s;
            addCrumb(s, acc);
        }
    }
    m_crumbLay->addStretch();
}

void FilesPage::setSerial(const QString &serial)
{
    m_serial = serial;
    if (serial.isEmpty()) {
        m_status->setText(QStringLiteral("未连接设备"));
        m_status->setObjectName(QStringLiteral("PillErr"));
        m_status->style()->unpolish(m_status);
        m_status->style()->polish(m_status);
        m_entries.clear();
        fillTable();
        return;
    }
    m_status->setText(serial);
    m_status->setObjectName(QStringLiteral("Pill"));
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);
    refresh();
}

QString FilesPage::remotePath(const QString &name) const
{
    return (m_path.endsWith('/') ? m_path : m_path + "/") + name;
}

int FilesPage::entryIndex(const QString &name) const
{
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).name == name)
            return i;
    }
    return -1;
}

void FilesPage::navigate(const QString &path)
{
    const QString wanted = path.trimmed().isEmpty() ? QStringLiteral("/sdcard") : path.trimmed();
    const QString safe = safeRemotePath(wanted);
    if (safe.isEmpty()) {
        emit message(QStringLiteral("只能访问内部存储（/sdcard）"), true);
        return;
    }
    m_path = safe;
    ++m_thumbGen;          // 丢弃上一目录还在路上的缩略图回调
    m_thumbQueue.clear();
    m_dragReady.clear();
    m_dragPrefetching.clear();
    rebuildCrumbs();
    refresh();
}

void FilesPage::goUp()
{
    if (m_path == QLatin1String("/sdcard") || m_path.size() <= 7) {
        navigate(QStringLiteral("/sdcard"));
        return;
    }
    QString p = m_path;
    while (p.endsWith('/') && p.size() > 1)
        p.chop(1);
    const int idx = p.lastIndexOf('/');
    if (idx <= 0 || p.left(idx) == QLatin1String("/sdcard"))
        navigate(QStringLiteral("/sdcard"));
    else
        navigate(p.left(idx));
}

void FilesPage::refresh()
{
    if (m_serial.isEmpty())
        return;
    QString target = m_path;
    if (!target.endsWith('/'))
        target += '/';   // 末尾加斜杠，/sdcard 这类符号链接才会列出目录内容
    m_adb->shell(m_serial, QStringLiteral("ls -la %1").arg(shq(target)),
                 [this, target](bool ok, const QByteArray &out, const QByteArray &err) {
                     Q_UNUSED(err)
                     if (m_path + QStringLiteral("/") != target)
                         return;
                     m_entries.clear();
                     if (!ok) {
                         fillTable();
                         m_status->setText(QStringLiteral("读取目录失败"));
                         m_status->setObjectName(QStringLiteral("PillErr"));
                         m_status->style()->unpolish(m_status);
                         m_status->style()->polish(m_status);
                         return;
                     }
                     const QStringList lines = QString::fromUtf8(out).split('\n', Qt::SkipEmptyParts);
                     static const QRegularExpression re(
                         QStringLiteral("^([dlrwxsStT-]{10})\\s+\\d+\\s+(\\S+)\\s+(\\S+)\\s+(\\d+)\\s+(\\S+)\\s+(\\S+)\\s+(.+)$"));
                     for (const QString &line : lines) {
                         const QString t = line.trimmed();
                         if (t.startsWith("total "))
                             continue;
                         const auto m = re.match(t);
                         if (!m.hasMatch())
                             continue;
                         const QString perms = m.captured(1);
                         const QString name = m.captured(7);
                         if (name == "." || name == "..")
                             continue;
                         Entry e;
                         e.name = name;
                         e.size = m.captured(4);
                         e.owner = m.captured(2);
                         e.mtime = m.captured(5) + QLatin1Char(' ') + m.captured(6);
                         e.perms = perms;
                         e.dir = perms.startsWith('d');
                         e.type = e.dir ? QStringLiteral("文件夹") : QStringLiteral("文件");
                         m_entries << e;
                     }
                     fillTable();
                     m_status->setText(QStringLiteral("%1 项").arg(m_entries.size()));
                     m_status->setObjectName(QStringLiteral("Pill"));
                     m_status->style()->unpolish(m_status);
                     m_status->style()->polish(m_status);
                 },
                 20000);
}

void FilesPage::setSortKey(int key, bool asc)
{
    m_sortKey = key;
    m_sortAsc = asc;
    fillTable();
}

void FilesPage::setViewMode(int mode)
{
    m_viewMode = mode ? 1 : 0;
    if (m_list) {
        if (m_viewMode == 1) {
            // 详细列表：小图标 + 名称
            m_list->setViewMode(QListView::ListMode);
            m_list->setFlow(QListView::TopToBottom);
            m_list->setIconSize(QSize(22, 22));
            m_list->setGridSize(QSize());
            m_list->setSpacing(2);
            m_list->setWordWrap(false);
            m_list->setUniformItemSizes(false);
            m_list->setWrapping(false);
            m_list->setSelectionMode(QAbstractItemView::SingleSelection);
        } else {
            // 大图标平铺
            m_list->setViewMode(QListView::IconMode);
            m_list->setFlow(QListView::LeftToRight);
            m_list->setWrapping(true);
            m_list->setIconSize(QSize(52, 52));
            m_list->setGridSize(QSize(116, 96));
            m_list->setSpacing(4);
            m_list->setWordWrap(true);
            m_list->setUniformItemSizes(true);
            m_list->setMovement(QListView::Static);
            m_list->setResizeMode(QListView::Adjust);
            m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);   // 支持框选/多选
        }
    }
    fillTable();
}

void FilesPage::fillTable()
{
    {
        // 文件夹永远排前面；同组按 名称 / 大小 / 类型 排序
        const int k = m_sortKey;
        const bool asc = m_sortAsc;
        std::sort(m_entries.begin(), m_entries.end(), [k, asc](const Entry &a, const Entry &b) {
            if (a.dir != b.dir)
                return a.dir;
            int cmp = 0;
            if (k == 1) {
                const double sa = fileSizeBytes(a.size), sb = fileSizeBytes(b.size);
                cmp = (sa < sb) ? -1 : (sa > sb ? 1 : 0);
            } else if (k == 2) {
                cmp = QString::compare(a.type, b.type, Qt::CaseInsensitive);
            }
            if (cmp == 0)
                cmp = QString::compare(a.name, b.name, Qt::CaseInsensitive);
            return asc ? cmp < 0 : cmp > 0;
        });
    }

    if (!m_list)
        return;
    const QString keep = selectedName();
    m_filling = true;
    m_list->setUpdatesEnabled(false);
    m_list->clear();
    const int px = m_viewMode == 1 ? 22 : 52;
    for (const Entry &e : std::as_const(m_entries)) {
        const int kind = fileKindOf(e.name, e.dir);
        auto *item = new QListWidgetItem;
        item->setText(e.name);
        const QIcon cached = m_thumbs.value(remotePath(e.name));
        if (!cached.isNull()) {
            item->setIcon(QIcon(cached.pixmap(px, px)));
        } else {
            item->setIcon(QIcon(Icons::fileIcon(kind, QColor(kindColor(kind)), px)));
        }
        item->setToolTip(e.dir ? QStringLiteral("%1\n文件夹").arg(e.name)
                               : QStringLiteral("%1\n%2 字节 · %3").arg(e.name, e.size, e.type));
        if (m_viewMode == 1) {
            // 列表模式：每项前带复选框，方便勾选多项做批量操作
            item->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            item->setCheckState(e.checked ? Qt::Checked : Qt::Unchecked);
            item->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        } else {
            item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
            item->setSizeHint(QSize(112, 92));
        }
        m_list->addItem(item);
    }
    if (!keep.isEmpty()) {
        const auto found = m_list->findItems(keep, Qt::MatchExactly);
        if (!found.isEmpty())
            m_list->setCurrentItem(found.first());
    }
    m_list->setUpdatesEnabled(true);
    m_filling = false;
    m_list->doItemsLayout();
    m_list->viewport()->update();
    updateBatchBar();
    startThumbs();
}

void FilesPage::startThumbs()
{
    if (m_serial.isEmpty() || !m_list || m_entries.isEmpty())
        return;
    if (m_thumbQueue.isEmpty() && !m_thumbBusy) {
        // 只为当前目录里的图片排队，每次最多 240 张，避免相机目录几千张时把 adb 占满
        for (const Entry &e : std::as_const(m_entries)) {
            if (e.dir || fileKindOf(e.name, false) != 1)
                continue;
            const QString path = remotePath(e.name);
            if (m_thumbs.contains(path) || m_thumbTried.contains(path))
                continue;
            if (fileSizeBytes(e.size) > 60.0 * 1024.0 * 1024.0)
                continue;
            m_thumbQueue << path;
            if (m_thumbQueue.size() >= 240)
                break;
        }
    }
    if (!m_thumbBusy && !m_thumbQueue.isEmpty())
        pumpThumb();
}

void FilesPage::pumpThumb()
{
    if (m_thumbBusy)
        return;
    if (m_thumbQueue.isEmpty())
        return;
    const QString path = m_thumbQueue.takeFirst();
    m_thumbTried.insert(path);
    const int gen = m_thumbGen;
    m_thumbBusy = true;
    m_adb->run({"-s", m_serial, "exec-out", "cat", path},
               [this, path, gen](bool ok, const QByteArray &out, const QByteArray &) {
                   m_thumbBusy = false;
                   if (gen == m_thumbGen && ok && !out.isEmpty()) {
                       QImage img;
                       if (img.loadFromData(out)) {
                           const QPixmap pm = QPixmap::fromImage(
                               img.scaled(104, 104, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                           if (!pm.isNull()) {
                               m_thumbs.insert(path, QIcon(pm));
                               const QString name = QFileInfo(path).fileName();
                               if (m_list) {
                                   const int px = m_viewMode == 1 ? 22 : 52;
                                   const auto found = m_list->findItems(name, Qt::MatchExactly);
                                   if (!found.isEmpty())
                                       found.first()->setIcon(QIcon(pm.scaled(px, px, Qt::KeepAspectRatio,
                                                                              Qt::SmoothTransformation)));
                               }
                           }
                       }
                   }
                   if (gen == m_thumbGen)
                       QTimer::singleShot(0, this, &FilesPage::pumpThumb);
               },
               20000);
}

void FilesPage::uploadLocals(const QStringList &locals)
{
    if (m_serial.isEmpty()) {
        emit message(QStringLiteral("先连接设备"), true);
        return;
    }
    if (locals.isEmpty())
        return;
    for (const QString &local : locals) {
        const QString remote = remotePath(QFileInfo(local).fileName());
        m_status->setText(QStringLiteral("上传中…"));
        m_adb->run({"-s", m_serial, "push", local, remote},
                   [this, local, remote](bool ok, const QByteArray &, const QByteArray &err) {
                       if (!ok)
                           emit message(QStringLiteral("上传失败：%1").arg(QString::fromUtf8(err).trimmed()), true);
                       else
                           emit message(QStringLiteral("已上传 %1 到 %2").arg(QFileInfo(local).fileName(), remote), false);
                       refresh();
                   },
                   300000);
    }
}

QString FilesPage::dragLocalPath(const QString &name) const
{
    return QDir::tempPath() + QStringLiteral("/ScrcpyNative_drag/") + name;
}

void FilesPage::prefetchDragFile(const QString &name)
{
    if (m_serial.isEmpty() || name.isEmpty())
        return;
    const int idx = entryIndex(name);
    if (idx < 0 || m_entries.at(idx).dir)
        return;
    const QString local = dragLocalPath(name);
    const qint64 want = qint64(fileSizeBytes(m_entries.at(idx).size));
    const qint64 have = QFileInfo(local).size();
    if (m_dragReady.contains(name) && have > 0 && (want <= 0 || have == want))
        return;
    if (m_dragPrefetching.contains(name))
        return;
    QDir().mkpath(QFileInfo(local).absolutePath());
    m_dragPrefetching.insert(name);
    m_adb->run({"-s", m_serial, "pull", remotePath(name), local},
               [this, name, local](bool ok, const QByteArray &, const QByteArray &) {
                   m_dragPrefetching.remove(name);
                   if (ok && QFileInfo::exists(local) && QFileInfo(local).size() > 0)
                       m_dragReady.insert(name);
               },
               300000);
}

QMimeData *FilesPage::makeDragMime(const QStringList &names)
{
    if (m_serial.isEmpty() || names.isEmpty())
        return nullptr;
    // 拖出到资源管理器：先把文件拉到临时目录（单击选中时已预拉，多数情况直接命中），再把本地路径交给系统
    QStringList urls;
    for (const QString &n : names) {
        const int idx = entryIndex(n);
        if (idx < 0 || m_entries.at(idx).dir)
            continue;
        const QString local = dragLocalPath(n);
        const qint64 want = qint64(fileSizeBytes(m_entries.at(idx).size));
        const qint64 have = QFileInfo(local).size();
        const bool cached = have > 0 && (want <= 0 || have == want);
        if (!cached) {
            QDir().mkpath(QFileInfo(local).absolutePath());
            const QString oldStatus = m_status->text();
            m_status->setText(QStringLiteral("准备拖出 %1…").arg(n));
            QApplication::setOverrideCursor(Qt::BusyCursor);
            QProcess p;
            p.start(AdbManager::adbPath(),
                    {"-s", m_serial, "pull", remotePath(n), local});
            QElapsedTimer et;
            et.start();
            while (!p.waitForFinished(40)) {
                if (et.elapsed() > 60000) {
                    p.kill();
                    p.waitForFinished(200);
                    break;
                }
                QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            }
            QApplication::restoreOverrideCursor();
            m_status->setText(oldStatus);
            if (p.exitCode() != 0 || !QFileInfo::exists(local))
                continue;
        }
        m_dragReady.insert(n);
        urls << QUrl::fromLocalFile(local).toString();
    }
    if (urls.isEmpty()) {
        emit message(QStringLiteral("没有可拖出的文件（文件夹需先进入后再拖）"), true);
        return nullptr;
    }
    auto *mime = new QMimeData;
    QList<QUrl> list;
    for (const QString &u : urls)
        list << QUrl(u);
    mime->setUrls(list);
    return mime;
}

void FilesPage::startDragOut(const QString &name)
{
    if (m_serial.isEmpty() || name.isEmpty())
        return;
    const int idx = entryIndex(name);
    if (idx < 0 || m_entries.at(idx).dir)
        return;   // 只有文件能拖出去，文件夹双击进入即可
    // 大图标模式下如果框选了多个文件，就把选中的文件一起拖出去
    QStringList names{name};
    if (m_viewMode != 1 && m_list) {
        const QList<QListWidgetItem *> sel = m_list->selectedItems();
        if (sel.size() > 1) {
            QStringList picked;
            for (QListWidgetItem *it : sel)
                picked << it->text();
            if (picked.contains(name))
                names = picked;
        }
    }
    QMimeData *mime = makeDragMime(names);
    if (!mime)
        return;
    QDrag drag(m_list);
    drag.setMimeData(mime);
    if (m_list->currentItem()) {
        const QPixmap pm = m_list->currentItem()->icon().pixmap(48, 48);
        if (!pm.isNull()) {
            drag.setPixmap(pm);
            drag.setHotSpot(QPoint(pm.width() / 2, pm.height() / 2));
        }
    }
    const Qt::DropAction act = drag.exec(Qt::CopyAction);
    if (act == Qt::CopyAction)
        emit message(names.size() > 1 ? QStringLiteral("已把 %1 个文件交给资源管理器").arg(names.size())
                                      : QStringLiteral("已把 %1 交给资源管理器").arg(name),
                     false);
}

QStringList FilesPage::checkedNames() const
{
    QStringList out;
    if (m_viewMode == 1) {
        // 列表模式：看每行左侧的复选框
        for (const Entry &e : m_entries) {
            if (e.checked)
                out << e.name;
        }
        return out;
    }
    // 大图标模式：框选/点选中的条目就是批量操作的对象
    if (m_list) {
        const QList<QListWidgetItem *> sel = m_list->selectedItems();
        for (QListWidgetItem *it : sel)
            out << it->text();
    }
    return out;
}

void FilesPage::updateBatchBar()
{
    if (!m_batchBar)
        return;
    const int n = checkedNames().size();
    m_batchBar->setVisible(n > 0);
    if (m_batchInfo)
        m_batchInfo->setText(QStringLiteral("已选 %1 项").arg(n));
}

void FilesPage::clearChecks()
{
    bool hadChecks = false;
    for (Entry &e : m_entries) {
        if (e.checked)
            hadChecks = true;
        e.checked = false;
    }
    if (m_viewMode != 1 && m_list) {
        m_list->clearSelection();
        updateBatchBar();
        if (hadChecks) {
            fillTable();
            return;
        }
        return;
    }
    fillTable();
}

QString FilesPage::selectedName() const
{
    if (!m_list)
        return QString();
    auto *item = m_list->currentItem();
    return item ? item->text() : QString();
}

bool FilesPage::selectedIsDir() const
{
    const int idx = entryIndex(selectedName());
    return idx >= 0 && m_entries.at(idx).dir;
}

void FilesPage::openEntry(const QString &name)
{
    const int idx = entryIndex(name);
    if (idx < 0)
        return;
    if (m_entries.at(idx).dir)
        navigate(remotePath(name));
    else
        downloadEntry(name);
}

void FilesPage::showContextMenu(const QPoint &pos)
{
    QListWidgetItem *item = m_list->itemAt(pos);
    QMenu menu(this);
    if (item) {
        const QString name = item->text();
        const QStringList checked = checkedNames();
        const bool multi = checked.size() > 1 && checked.contains(name);
        if (!multi) {
            // 右键的是没在多选里的单个条目：只选中它
            m_list->clearSelection();
            item->setSelected(true);
        }
        m_list->setCurrentItem(item, QItemSelectionModel::NoUpdate);
        const int idx = entryIndex(name);
        const bool isDir = idx >= 0 && m_entries.at(idx).dir;
        const int n = multi ? checked.size() : 1;

        if (multi) {
            menu.addAction(QStringLiteral("下载到电脑（%1 项）").arg(n), this,
                           [this, checked]() { downloadEntries(checked); });
            menu.addAction(QStringLiteral("复制（%1 项）").arg(n), this, [this, checked]() {
                m_clipboard.clear();
                for (const QString &cn : checked)
                    m_clipboard << remotePath(cn);
                emit message(QStringLiteral("已复制 %1 项，进入目标目录后右键粘贴").arg(m_clipboard.size()), false);
            });
            menu.addAction(QStringLiteral("删除（%1 项）").arg(n), this,
                           [this, checked]() { removeEntries(checked); });
            menu.addSeparator();
        }
        if (isDir) {
            menu.addAction(QStringLiteral("打开"), this, [this, name]() { openEntry(name); });
            menu.addAction(QStringLiteral("粘贴到此处"), this, &FilesPage::pasteHere);
        } else if (!multi) {
            menu.addAction(QStringLiteral("下载到电脑"), this, [this, name]() { downloadEntry(name); });
        }
        menu.addSeparator();
        menu.addAction(QStringLiteral("复制"), this, [this, name]() { copyName(name); });
        menu.addAction(QStringLiteral("重命名"), this, [this, name]() { renameEntry(name); });
        menu.addAction(QStringLiteral("删除"), this, [this, name]() { removeEntry(name); });
        menu.addSeparator();
        menu.addAction(QStringLiteral("复制路径"), this, [this, name]() {
            QApplication::clipboard()->setText(remotePath(name));
            emit message(QStringLiteral("已复制路径"), false);
        });
        menu.addAction(QStringLiteral("属性"), this, [this, name]() { showDetailOf(name); });
    } else {
        menu.addAction(QStringLiteral("新建文件夹"), this, &FilesPage::makeDir);
        menu.addAction(QStringLiteral("上传文件"), this, &FilesPage::upload);
        menu.addAction(QStringLiteral("粘贴"), this, &FilesPage::pasteHere);
        menu.addSeparator();
        menu.addAction(QStringLiteral("刷新"), this, &FilesPage::refresh);
    }
    menu.exec(m_list->viewport()->mapToGlobal(pos));
}

void FilesPage::upload()
{
    if (m_serial.isEmpty()) {
        emit message(QStringLiteral("先连接设备"), true);
        return;
    }
    const QStringList locals = QFileDialog::getOpenFileNames(this, QStringLiteral("选择要上传的文件"));
    if (locals.isEmpty())
        return;
    uploadLocals(locals);
}

void FilesPage::download()
{
    downloadEntry(selectedName());
}

void FilesPage::downloadEntry(const QString &name)
{
    const int idx = entryIndex(name);
    if (m_serial.isEmpty() || idx < 0 || m_entries.at(idx).dir)
        return;
    const QString remote = remotePath(name);
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dir.isEmpty())
        dir = QDir::homePath();
    const QString local = QFileDialog::getSaveFileName(this, QStringLiteral("保存到"), dir + "/" + name);
    if (local.isEmpty())
        return;
    m_status->setText(QStringLiteral("下载中…"));
    m_adb->run({"-s", m_serial, "pull", remote, local},
               [this, local](bool ok, const QByteArray &, const QByteArray &err) {
                   if (!ok)
                       emit message(QStringLiteral("下载失败：%1").arg(QString::fromUtf8(err).trimmed()), true);
                   else {
                       emit message(QStringLiteral("已保存到 %1").arg(local), false);
                       QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(local).absolutePath()));
                   }
               },
               300000);
}

void FilesPage::removeEntry(const QString &name)
{
    if (m_serial.isEmpty() || name.isEmpty())
        return;
    const QString path = remotePath(name);
    if (!path.startsWith(QLatin1String("/sdcard/")))
        return;
    const int idx = entryIndex(name);
    const bool isDir = idx >= 0 && m_entries.at(idx).dir;
    if (!UiText::askQuestion(this, QStringLiteral("删除"),
                             QStringLiteral("确定删除「%1」%2？").arg(name, isDir ? QStringLiteral(" 及其内容") : QString()),
                             QStringLiteral("删除")))
        return;
    m_adb->shell(m_serial, QStringLiteral("rm -rf %1").arg(shq(path)),
                 [this](bool ok, const QByteArray &, const QByteArray &err) {
                     if (!ok)
                         emit message(QStringLiteral("删除失败：%1").arg(QString::fromUtf8(err).trimmed()), true);
                     else
                         emit message(QStringLiteral("已删除"), false);
                     refresh();
                 },
                 30000);
}

void FilesPage::downloadEntries(const QStringList &names)
{
    if (names.isEmpty())
        return;
    if (names.size() == 1) {
        downloadEntry(names.first());
        return;
    }
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dir.isEmpty())
        dir = QDir::homePath();
    QStringList files;
    for (const QString &n : names) {
        const int idx = entryIndex(n);
        if (idx >= 0 && !m_entries.at(idx).dir)
            files << n;
    }
    if (files.isEmpty()) {
        emit message(QStringLiteral("勾选的文件夹不会下载，请先进入后再选里面的文件"), true);
        return;
    }
    m_status->setText(QStringLiteral("下载中…"));
    // 串行逐个拉取，全部跑完再汇总提示
    auto *queue = new QStringList(files);
    auto *okCount = new int(0);
    auto *failCount = new int(0);
    auto *step = new std::function<void()>;
    *step = [this, queue, step, okCount, failCount, dir]() {
        if (queue->isEmpty()) {
            const int okN = *okCount, failN = *failCount;
            delete queue; delete okCount; delete failCount; delete step;
            emit message(QStringLiteral("下载完成：成功 %1 个，失败 %2 个 · 保存在 %3").arg(okN).arg(failN).arg(dir),
                         failN > 0);
            refresh();
            return;
        }
        const QString n = queue->takeFirst();
        m_adb->run({"-s", m_serial, "pull", remotePath(n), dir + "/" + n},
                   [this, step, okCount, failCount](bool ok, const QByteArray &, const QByteArray &) {
                       if (ok)
                           ++(*okCount);
                       else
                           ++(*failCount);
                       QTimer::singleShot(0, this, [step]() { (*step)(); });
                   },
                   300000);
    };
    (*step)();
}

void FilesPage::removeEntries(const QStringList &names)
{
    if (m_serial.isEmpty() || names.isEmpty())
        return;
    if (names.size() == 1) {
        removeEntry(names.first());
        return;
    }
    QStringList quoted;
    for (const QString &n : names) {
        const QString path = remotePath(n);
        if (path.startsWith(QLatin1String("/sdcard/")))
            quoted << shq(path);
    }
    if (quoted.isEmpty())
        return;
    if (!UiText::askQuestion(this, QStringLiteral("删除"),
                             QStringLiteral("确定删除勾选的 %1 项？\n%2").arg(quoted.size()).arg(m_path),
                             QStringLiteral("删除")))
        return;
    m_adb->shell(m_serial, QStringLiteral("rm -rf %1").arg(quoted.join(' ')),
                 [this](bool ok, const QByteArray &, const QByteArray &err) {
                     if (!ok)
                         emit message(QStringLiteral("删除失败：%1").arg(QString::fromUtf8(err).trimmed()), true);
                     else
                         emit message(QStringLiteral("已删除"), false);
                     refresh();
                 },
                 30000);
}

void FilesPage::removeSelected()
{
    const QStringList checked = checkedNames();
    if (!checked.isEmpty()) {
        removeEntries(checked);
        return;
    }
    removeEntry(selectedName());
}

void FilesPage::makeDir()
{
    if (m_serial.isEmpty()) {
        emit message(QStringLiteral("没有可用设备"), true);
        return;
    }
    QString name;
    if (!UiText::getText(this, QStringLiteral("新建文件夹"), QStringLiteral("名称"),
                         QString(), QStringLiteral("新建"), &name))
        return;
    const QString clean = name.trimmed();
    if (clean.isEmpty())
        return;
    if (clean.contains(QLatin1Char('/')) || clean == QLatin1String(".") || clean == QLatin1String("..")) {
        emit message(QStringLiteral("文件夹名不能包含 / 或写成 . / .."), true);
        return;
    }
    m_adb->shell(m_serial, QStringLiteral("mkdir -p %1").arg(shq(remotePath(clean))),
                 [this](bool, const QByteArray &, const QByteArray &) { refresh(); }, 15000);
}

void FilesPage::renameEntry(const QString &name)
{
    if (m_serial.isEmpty() || name.isEmpty())
        return;
    QString newName;
    if (!UiText::getText(this, QStringLiteral("重命名"), QStringLiteral("新名称"),
                         name, QStringLiteral("确定"), &newName))
        return;
    const QString clean = newName.trimmed();
    if (clean.isEmpty() || clean == name)
        return;
    if (clean.contains(QLatin1Char('/')) || clean == QLatin1String(".") || clean == QLatin1String("..")) {
        emit message(QStringLiteral("名称不能包含 / 或写成 . / .."), true);
        return;
    }
    const QString src = remotePath(name), dst = remotePath(clean);
    if (!src.startsWith(QLatin1String("/sdcard/")) || !dst.startsWith(QLatin1String("/sdcard/")))
        return;
    m_adb->shell(m_serial, QStringLiteral("mv %1 %2").arg(shq(src), shq(dst)),
                 [this](bool ok2, const QByteArray &, const QByteArray &err) {
                     if (!ok2)
                         emit message(QStringLiteral("重命名失败：%1").arg(QString::fromUtf8(err).trimmed()), true);
                     else
                         emit message(QStringLiteral("已重命名"), false);
                     refresh();
                 }, 20000);
}

void FilesPage::showDetail()
{
    showDetailOf(selectedName());
}

void FilesPage::showDetailOf(const QString &name)
{
    if (name.isEmpty())
        return;
    const int idx = entryIndex(name);
    if (idx < 0)
        return;
    const Entry &e = m_entries.at(idx);
    QString kind = e.dir ? QStringLiteral("文件夹") : QStringLiteral("文件");
    if (!e.dir) {
        const QString ext = QFileInfo(e.name).suffix().toLower();
        if (!ext.isEmpty())
            kind += QStringLiteral("（.%1）").arg(ext);
    }
    const QString sizeLine = e.dir ? QStringLiteral("—")
                                   : QStringLiteral("%1（%2 字节）").arg(humanBytes(fileSizeBytes(e.size)), e.size);
    const QString text = QStringLiteral("名称：%1\n类型：%2\n位置：%3\n大小：%4\n修改时间：%5\n所有者：%6\n权限：%7\n\n权限说明：%8")
                             .arg(e.name,
                                  kind,
                                  m_path,
                                  sizeLine,
                                  e.mtime.isEmpty() ? QStringLiteral("—") : e.mtime,
                                  e.owner.isEmpty() ? QStringLiteral("—") : e.owner,
                                  e.perms.isEmpty() ? QStringLiteral("—") : e.perms,
                                  permText(e.perms));
    showDetailPopup(this, QStringLiteral("属性 - %1").arg(e.name), text);
}

void FilesPage::copySelected()
{
    const QStringList checked = checkedNames();
    if (!checked.isEmpty()) {
        m_clipboard.clear();
        for (const QString &n : checked)
            m_clipboard << remotePath(n);
        emit message(QStringLiteral("已复制 %1 项，进入目标目录后右键粘贴").arg(m_clipboard.size()), false);
        return;
    }
    copyName(selectedName());
}

void FilesPage::copyName(const QString &name)
{
    if (name.isEmpty())
        return;
    m_clipboard.clear();
    m_clipboard << remotePath(name);
    emit message(QStringLiteral("已复制「%1」，进入目标目录后右键粘贴").arg(name), false);
}

void FilesPage::pasteHere()
{
    if (m_serial.isEmpty())
        return;
    if (m_clipboard.isEmpty()) {
        emit message(QStringLiteral("还没复制任何东西"), true);
        return;
    }
    QStringList args;
    for (const QString &src : std::as_const(m_clipboard))
        args << shq(src);
    const QString cmd = QStringLiteral("cp -r %1 %2/").arg(args.join(' '), shq(m_path));
    m_adb->shell(m_serial, cmd, [this](bool ok, const QByteArray &, const QByteArray &err) {
        if (!ok)
            emit message(QStringLiteral("粘贴失败：%1").arg(QString::fromUtf8(err).trimmed()), true);
        else
            emit message(QStringLiteral("已粘贴到当前目录"), false);
        refresh();
    }, 60000);
}