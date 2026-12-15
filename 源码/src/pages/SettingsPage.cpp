#include "pages/SettingsPage.h"

#include "Chrome.h"
#include "Settings.h"
#include "Theme.h"
#include "Version.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFocusEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <functional>

namespace {

struct HotkeyDef {
    const char *id;
    const char *name;
    const char *def;
};

const HotkeyDef kHotkeys[] = {
    {"fullscreen", "全屏", "Alt+P"},
    {"mute", "手机静音", "Alt+O"},
    {"flip", "镜像", "Alt+M"},
    {"focus", "沉浸", "Alt+I"},
    {"rail", "收起面板", "Alt+U"},
    {"stop", "停止投屏", "Alt+X"},
};

// 点一下进入录制，按下组合键即写回设置
class RecorderButton : public QToolButton
{
public:
    RecorderButton(const QString &text, std::function<void(const QString &)> onCapture,
                   std::function<void()> onDone, QWidget *parent = nullptr)
        : QToolButton(parent)
        , m_onCapture(std::move(onCapture))
        , m_onDone(std::move(onDone))
        , m_text(text)
    {
        setObjectName("KeyBlock");
        setText(text);
        setCursor(Qt::PointingHandCursor);
        setMinimumWidth(96);
        setMinimumHeight(26);
        setFocusPolicy(Qt::StrongFocus);
        connect(this, &QToolButton::clicked, this, [this]() {
            m_recording = true;
            setText(QStringLiteral("按下新组合…"));
            setFocus();
        });
    }

protected:
    void keyPressEvent(QKeyEvent *e) override
    {
        if (!m_recording) {
            QToolButton::keyPressEvent(e);
            return;
        }
        const int key = e->key();
        if (key == Qt::Key_Escape) {
            cancel();
            return;
        }
        if (key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta)
            return;

        const QKeySequence seq(e->modifiers() | key);
        m_recording = false;
        setText(seq.toString(QKeySequence::PortableText));
        if (m_onCapture)
            m_onCapture(seq.toString(QKeySequence::PortableText));
        if (m_onDone)
            m_onDone();
    }

    void focusOutEvent(QFocusEvent *e) override
    {
        if (m_recording)
            cancel();
        QToolButton::focusOutEvent(e);
    }

private:
    void cancel()
    {
        m_recording = false;
        setText(m_text);
        if (m_onDone)
            m_onDone();
    }

    std::function<void(const QString &)> m_onCapture;
    std::function<void()> m_onDone;
    QString m_text;
    bool m_recording = false;
};

// 皮肤色板：一个圆点 + 名字，选中描边用该皮肤的强调色
class Swatch : public QToolButton
{
public:
    Swatch(const QString &id, QWidget *parent = nullptr)
        : QToolButton(parent)
        , m_id(id)
    {
        setObjectName("Swatch");
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setMinimumHeight(44);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    QString id() const { return m_id; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QColor accent = Theme::presetAccent(m_id);
        QRectF r = rect().adjusted(1, 1, -1, -1);
        p.setBrush(QColor(255, 255, 255, 10));
        p.setPen(isChecked() ? QPen(accent, 1.4) : QPen(Theme::border(), 1));
        p.drawRoundedRect(r, 8, 8);

        p.setBrush(accent);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(15, height() / 2.0), 5.5, 5.5);

        QFont f = font();
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(isChecked() ? Theme::ink() : Theme::muted());
        p.drawText(QRectF(26, 0, width() - 30, height()), Qt::AlignLeft | Qt::AlignVCenter,
                   Theme::skinName(m_id));
    }

private:
    QString m_id;
};

} // namespace

SettingsPage::SettingsPage(QWidget *parent)
    : QWidget(parent)
{
    buildUi();
}

void SettingsPage::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    root->addWidget(Ui::kicker(QStringLiteral("皮肤预设"), QString(), true));
    root->addWidget(buildSkins());

    root->addWidget(Ui::kicker(QStringLiteral("自定义")));
    root->addWidget(buildCustom());

    root->addWidget(Ui::kicker(QStringLiteral("侧栏位置")));
    root->addWidget(buildSidebar());

    root->addWidget(Ui::kicker(QStringLiteral("快捷键"), QStringLiteral("点按键块可重设")));
    root->addWidget(buildHotkeys());

    root->addWidget(Ui::kicker(QStringLiteral("版本更新")));
    root->addWidget(buildUpdate());
    root->addStretch();
}

QWidget *SettingsPage::buildSkins()
{
    auto *grid = new QWidget;
    auto *g = new QGridLayout(grid);
    g->setContentsMargins(0, 0, 0, 0);
    g->setHorizontalSpacing(7);
    g->setVerticalSpacing(7);

    auto *group = new QButtonGroup(this);
    group->setExclusive(true);
    int idx = 0;
    for (const QString &id : Theme::skinIds()) {
        auto *s = new Swatch(id, grid);
        s->setChecked(id == Settings::theme());
        group->addButton(s);
        connect(s, &QToolButton::clicked, this, [this, id]() {
            Settings::setTheme(id);
            Settings::setCustomAccent(QString());
            Settings::setCustomBg(QString());
            applyAndEmit();
        });
        g->addWidget(s, idx / 2, idx % 2);
        ++idx;
    }
    return grid;
}

QWidget *SettingsPage::buildCustom()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(7);

    m_accentBtn = new QToolButton;
    m_accentBtn->setObjectName("Mini");
    m_accentBtn->setText(QStringLiteral("强调色"));
    m_accentBtn->setMinimumHeight(29);
    m_accentBtn->setCursor(Qt::PointingHandCursor);
    m_accentLabel = new QLabel(Settings::customAccent().isEmpty() ? Theme::accent().name()
                                                                : Settings::customAccent());
    m_accentLabel->setObjectName("HexLabel");

    m_bgBtn = new QToolButton;
    m_bgBtn->setObjectName("Mini");
    m_bgBtn->setText(QStringLiteral("背景色"));
    m_bgBtn->setMinimumHeight(29);
    m_bgBtn->setCursor(Qt::PointingHandCursor);
    m_bgLabel = new QLabel(Settings::customBg().isEmpty() ? Theme::bg().name() : Settings::customBg());
    m_bgLabel->setObjectName("HexLabel");

    auto *row1 = new QHBoxLayout;
    row1->setSpacing(7);
    row1->addWidget(m_accentBtn, 1);
    row1->addWidget(m_accentLabel);
    v->addLayout(row1);

    auto *row2 = new QHBoxLayout;
    row2->setSpacing(7);
    row2->addWidget(m_bgBtn, 1);
    row2->addWidget(m_bgLabel);
    v->addLayout(row2);

    connect(m_accentBtn, &QToolButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(Theme::accent(), this, QStringLiteral("选择强调色"));
        if (!c.isValid())
            return;
        Settings::setCustomAccent(c.name());
        applyAndEmit();
    });
    connect(m_bgBtn, &QToolButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(Theme::bg(), this, QStringLiteral("选择背景色"));
        if (!c.isValid())
            return;
        Settings::setCustomBg(c.name());
        applyAndEmit();
    });

    auto *reset = new QToolButton;
    reset->setObjectName("GhostBlock");
    reset->setText(QStringLiteral("恢复默认外观"));
    reset->setMinimumHeight(31);
    reset->setCursor(Qt::PointingHandCursor);
    connect(reset, &QToolButton::clicked, this, [this]() {
        Settings::setCustomAccent(QString());
        Settings::setCustomBg(QString());
        Settings::setTheme(QStringLiteral("warm"));
        applyAndEmit();
    });
    v->addWidget(reset);
    return w;
}

QWidget *SettingsPage::buildSidebar()
{
    auto *w = new QWidget;
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(7);

    m_leftBtn = Ui::segButton(QStringLiteral("左侧"));
    m_rightBtn = Ui::segButton(QStringLiteral("右侧"));
    m_leftBtn->setChecked(!Settings::sidebarRight());
    m_rightBtn->setChecked(Settings::sidebarRight());
    h->addWidget(m_leftBtn, 1);
    h->addWidget(m_rightBtn, 1);

    auto pick = [this](bool right) {
        Settings::setSidebarRight(right);
        m_leftBtn->setChecked(!right);
        m_rightBtn->setChecked(right);
        emit logVisibilityChanged(!right);   // 复用「界面需要重排」的信号
    };
    connect(m_leftBtn, &QToolButton::clicked, this, [pick]() { pick(false); });
    connect(m_rightBtn, &QToolButton::clicked, this, [pick]() { pick(true); });

    // 拖动不想用无边框那套时，可以换回 Windows 原生标题栏（拖动手感、吸附、Alt+Space 菜单都归系统）
    auto *box = new QVBoxLayout;
    box->setContentsMargins(0, 8, 0, 0);
    box->setSpacing(6);
    auto *frameRow = Ui::switchRow(QStringLiteral("用系统标题栏"),
                                   QStringLiteral("改用 Windows 原生标题栏，拖动/边缘吸附最稳；切换后重启生效"),
                                   Settings::useSystemFrame(), &m_systemFrame);
    if (m_systemFrame) {
        connect(m_systemFrame, &QCheckBox::toggled, this, [this](bool on) {
            Settings::setUseSystemFrame(on);
            emit logVisibilityChanged(!Settings::sidebarRight());   // 借这个信号让主窗口给个提示
        });
    }
    box->addWidget(frameRow);

    auto *holder = new QWidget;
    auto *hv = new QVBoxLayout(holder);
    hv->setContentsMargins(0, 0, 0, 0);
    hv->setSpacing(0);
    hv->addWidget(w);
    hv->addLayout(box);
    return holder;
}

QWidget *SettingsPage::buildHotkeys()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);

    for (const HotkeyDef &h : kHotkeys) {
        auto *row = new QWidget;
        auto *rh = new QHBoxLayout(row);
        rh->setContentsMargins(0, 0, 0, 0);
        rh->setSpacing(8);
        auto *name = new QLabel(QString::fromUtf8(h.name));
        name->setObjectName("HotkeyName");
        rh->addWidget(name, 1);

        const QString id = QString::fromLatin1(h.id);
        const QString def = QString::fromLatin1(h.def);
        auto *btn = new RecorderButton(Settings::hotkey(id, def),
                                       [this, id](const QString &key) {
                                           Settings::setHotkey(id, key);
                                           emit hotkeysChanged();
                                       },
                                       [this]() { reloadHotkeys(); }, row);
        btn->setProperty("hotkeyId", id);
        rh->addWidget(btn);
        v->addWidget(row);
    }

    auto *reset = new QToolButton;
    reset->setObjectName("GhostBlock");
    reset->setText(QStringLiteral("恢复默认快捷键"));
    reset->setMinimumHeight(31);
    reset->setCursor(Qt::PointingHandCursor);
    connect(reset, &QToolButton::clicked, this, [this]() {
        Settings::resetHotkeys();
        reloadHotkeys();
        emit hotkeysChanged();
    });
    v->addWidget(reset);
    return w;
}

QWidget *SettingsPage::buildUpdate()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);

    auto *verRow = new QHBoxLayout;
    verRow->setSpacing(8);
    m_curVer = new QLabel(QStringLiteral("当前版本 v%1").arg(AppInfo::kVersion));
    m_curVer->setObjectName("Hint");
    m_newVer = new QLabel(QStringLiteral("最新版本 —"));
    m_newVer->setObjectName("Hint");
    verRow->addWidget(m_curVer);
    verRow->addWidget(m_newVer, 1);
    v->addLayout(verRow);

    m_updateNote = new QLabel(QStringLiteral("点「检测更新」向 GitHub 查询最新发行版。"));
    m_updateNote->setObjectName("Hint");
    m_updateNote->setWordWrap(true);
    v->addWidget(m_updateNote);

    auto *btns = new QGridLayout;
    btns->setSpacing(7);
    m_updateBtn = new QToolButton;
    m_updateBtn->setObjectName("PrimaryBlock");
    m_updateBtn->setText(QStringLiteral("检测更新"));
    m_updateBtn->setMinimumHeight(31);
    m_updateBtn->setCursor(Qt::PointingHandCursor);
    connect(m_updateBtn, &QToolButton::clicked, this, &SettingsPage::checkUpdate);
    btns->addWidget(m_updateBtn, 0, 0);

    m_downloadBtn = new QToolButton;
    m_downloadBtn->setObjectName("PrimaryBlock");
    m_downloadBtn->setText(QStringLiteral("下载便携版"));
    m_downloadBtn->setMinimumHeight(31);
    m_downloadBtn->setCursor(Qt::PointingHandCursor);
    m_downloadBtn->setVisible(false);
    connect(m_downloadBtn, &QToolButton::clicked, this, [this]() {
        if (!m_downloadUrl.isEmpty())
            startDownload(m_downloadUrl, m_downloadName, m_downloadBtn,
                          QStringLiteral("下载便携版"));
        else if (!m_latestUrl.isEmpty())
            QDesktopServices::openUrl(QUrl(m_latestUrl));
    });
    btns->addWidget(m_downloadBtn, 1, 0);

    m_downloadExeBtn = new QToolButton;
    m_downloadExeBtn->setObjectName("PrimaryBlock");
    m_downloadExeBtn->setText(QStringLiteral("下载程序"));
    m_downloadExeBtn->setMinimumHeight(31);
    m_downloadExeBtn->setCursor(Qt::PointingHandCursor);
    m_downloadExeBtn->setVisible(false);
    connect(m_downloadExeBtn, &QToolButton::clicked, this, [this]() {
        if (!m_exeUrl.isEmpty())
            startDownload(m_exeUrl, m_exeName, m_downloadExeBtn,
                          QStringLiteral("下载程序"));
        else if (!m_latestUrl.isEmpty())
            QDesktopServices::openUrl(QUrl(m_latestUrl));
    });
    btns->addWidget(m_downloadExeBtn, 1, 1);

    auto *open = new QToolButton;
    open->setObjectName("Mini");
    open->setText(QStringLiteral("打开发布页"));
    open->setMinimumHeight(31);
    open->setCursor(Qt::PointingHandCursor);
    connect(open, &QToolButton::clicked, this, [this]() {
        const QString url = m_latestUrl.isEmpty()
                                ? QStringLiteral("https://github.com/1262717341/guodong-screen-assistant/releases")
                                : m_latestUrl;
        QDesktopServices::openUrl(QUrl(url));
    });
    btns->addWidget(open, 0, 1);
    btns->setColumnStretch(0, 1);
    btns->setColumnStretch(1, 1);
    v->addLayout(btns);

    auto *ghHint = new QLabel(QStringLiteral(
        "提示：更新包托管在 GitHub，国内网络下载可能较慢或失败；如无法下载，请先开启加速器/代理，或点「打开发布页」用浏览器手动下载。"));
    ghHint->setObjectName("Hint");
    ghHint->setWordWrap(true);
    v->addWidget(ghHint);

    auto *about = new QLabel(QStringLiteral("原生版 · Qt %1 · scrcpy-server %2 · 纯 adb 传输，不依赖浏览器")
                                 .arg(QStringLiteral(QT_VERSION_STR),
                                      QString::fromLatin1(AppInfo::kServerVersion)));
    about->setObjectName("Hint");
    about->setWordWrap(true);
    v->addWidget(about);
    return w;
}

void SettingsPage::applyAndEmit()
{
    Theme::apply(Settings::theme());
    if (m_accentLabel)
        m_accentLabel->setText(Settings::customAccent().isEmpty() ? Theme::accent().name()
                                                                  : Settings::customAccent());
    if (m_bgLabel)
        m_bgLabel->setText(Settings::customBg().isEmpty() ? Theme::bg().name() : Settings::customBg());
    emit themeChanged(Settings::theme());
}

void SettingsPage::reloadHotkeys()
{
    for (auto *b : findChildren<QToolButton *>()) {
        const QVariant id = b->property("hotkeyId");
        if (!id.isValid())
            continue;
        for (const HotkeyDef &h : kHotkeys) {
            if (QString::fromLatin1(h.id) == id.toString())
                b->setText(Settings::hotkey(id.toString(), QString::fromLatin1(h.def)));
        }
    }
}

void SettingsPage::checkUpdate()
{
    if (m_updateBtn) {
        m_updateBtn->setEnabled(false);
        m_updateBtn->setText(QStringLiteral("正在查询…"));
    }
    if (m_updateNote)
        m_updateNote->setText(QStringLiteral("正在向 GitHub 查询…"));

    auto *nam = new QNetworkAccessManager(this);
    QNetworkRequest req(QUrl(QStringLiteral(
        "https://api.github.com/repos/1262717341/guodong-screen-assistant/releases?per_page=50")));
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("ScrcpyNative/%1").arg(AppInfo::kVersion));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    m_downloadUrl.clear();
    m_downloadName.clear();
    m_exeUrl.clear();
    m_exeName.clear();
    if (m_downloadBtn) {
        m_downloadBtn->setVisible(false);
        m_downloadBtn->setEnabled(true);
        m_downloadBtn->setText(QStringLiteral("下载便携版"));
    }
    if (m_downloadExeBtn) {
        m_downloadExeBtn->setVisible(false);
        m_downloadExeBtn->setEnabled(true);
        m_downloadExeBtn->setText(QStringLiteral("下载程序"));
    }
    auto *reply = nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, nam]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        reply->deleteLater();
        nam->deleteLater();

        QString tag;
        QString html;
        QJsonObject obj;
        if (code == 200) {
            // 不依赖 /releases/latest：老版本补传/归档发布会被 GitHub 标成 latest，
            // 所以在发布列表里自己挑版本号最高的正式版（跳过 legacy 等带后缀的归档标签）
            const QJsonArray list = QJsonDocument::fromJson(body).array();
            auto parseVer = [](const QString &raw) {
                QString s = raw.trimmed();
                if (!s.startsWith(QLatin1Char('v'), Qt::CaseInsensitive))
                    return QList<int>{};
                s.remove(0, 1);
                const QStringList parts = s.split(QLatin1Char('.'));
                if (parts.size() < 2 || parts.size() > 4)
                    return QList<int>{};
                QList<int> out;
                for (const QString &p : parts) {
                    bool ok = false;
                    const int n = p.toInt(&ok);
                    if (!ok)
                        return QList<int>{};
                    out << n;
                }
                while (out.size() < 4)
                    out << 0;
                return out;
            };
            QList<int> bestVer;
            for (const QJsonValue &rv : list) {
                const QJsonObject ro = rv.toObject();
                if (ro.value(QStringLiteral("draft")).toBool()
                    || ro.value(QStringLiteral("prerelease")).toBool())
                    continue;
                const QString t = ro.value(QStringLiteral("tag_name")).toString();
                const QList<int> v = parseVer(t);
                if (v.isEmpty())
                    continue;
                bool greater = bestVer.isEmpty();
                for (int i = 0; !greater && i < 4; ++i) {
                    if (v.at(i) != bestVer.at(i)) {
                        greater = v.at(i) > bestVer.at(i);
                        break;
                    }
                }
                if (greater) {
                    bestVer = v;
                    obj = ro;
                    tag = t;
                }
            }
            if (tag.isEmpty()) {
                if (m_updateBtn) {
                    m_updateBtn->setEnabled(true);
                    m_updateBtn->setText(QStringLiteral("检测更新"));
                }
                if (m_newVer)
                    m_newVer->setText(QStringLiteral("最新版本 —"));
                if (m_updateNote)
                    m_updateNote->setText(QStringLiteral("未找到可用的正式发布版本。"));
                return;
            }
            m_latestUrl = obj.value(QStringLiteral("html_url")).toString();
            html = obj.value(QStringLiteral("body")).toString();
            // 分别选：便携版 zip（优先带 portable）与安装版 exe（优先带 setup）
            QString bestZipUrl, bestZipName;
            int zipScore = -1;
            QString bestExeUrl, bestExeName;
            int exeScore = -1;
            const QJsonArray assets = obj.value(QStringLiteral("assets")).toArray();
            for (const QJsonValue &av : assets) {
                const QJsonObject ao = av.toObject();
                const QString name = ao.value(QStringLiteral("name")).toString();
                const QString url = ao.value(QStringLiteral("browser_download_url")).toString();
                if (url.isEmpty())
                    continue;
                const QString lower = name.toLower();
                if (lower.endsWith(".zip")) {
                    const int score = lower.contains("portable") ? 3 : 1;
                    if (score > zipScore) {
                        zipScore = score;
                        bestZipName = name;
                        bestZipUrl = url;
                    }
                } else if (lower.endsWith(".exe")) {
                    const int score = lower.contains("setup") ? 3 : 1;
                    if (score > exeScore) {
                        exeScore = score;
                        bestExeName = name;
                        bestExeUrl = url;
                    }
                }
            }
            if (zipScore > 0) {
                m_downloadUrl = bestZipUrl;
                m_downloadName = bestZipName;
            }
            if (exeScore > 0) {
                m_exeUrl = bestExeUrl;
                m_exeName = bestExeName;
            }
        }
        if (m_updateBtn) {
            m_updateBtn->setEnabled(true);
            m_updateBtn->setText(QStringLiteral("检测更新"));
        }
        if (code != 200 || tag.isEmpty()) {
            if (m_newVer)
                m_newVer->setText(QStringLiteral("最新版本 —"));
            if (m_updateNote)
                m_updateNote->setText(QStringLiteral("查询失败（HTTP %1）。").arg(code));
            return;
        }
        if (m_newVer)
            m_newVer->setText(QStringLiteral("最新版本 %1").arg(tag));
        auto verNum = [](QString s) {
            s.remove(QLatin1Char('v')).remove(QLatin1Char('V'));
            const QStringList parts = s.split(QLatin1Char('.'), Qt::SkipEmptyParts);
            QList<int> out;
            for (const QString &p : parts) {
                bool ok = false;
                const int n = p.toInt(&ok);
                out << (ok ? n : 0);
            }
            while (out.size() < 4) out << 0;
            return out;
        };
        const QList<int> latest = verNum(tag);
        const QList<int> current = verNum(QString::fromLatin1(AppInfo::kVersion));
        bool newer = false, older = false;
        for (int i = 0; i < 4; ++i) {
            if (latest.at(i) != current.at(i)) {
                newer = latest.at(i) > current.at(i);
                older = !newer;
                break;
            }
        }
        if (m_downloadBtn) {
            const bool hasFile = !m_downloadUrl.isEmpty();
            m_downloadBtn->setVisible(hasFile);
            if (hasFile)
                m_downloadBtn->setToolTip(QStringLiteral("下载 %1 到电脑「下载」文件夹").arg(m_downloadName));
        }
        if (m_downloadExeBtn) {
            const bool hasFile = !m_exeUrl.isEmpty();
            m_downloadExeBtn->setVisible(hasFile);
            if (hasFile)
                m_downloadExeBtn->setToolTip(QStringLiteral("下载 %1 到电脑「下载」文件夹").arg(m_exeName));
        }
        if (m_updateNote) {
            const QString first = html.section(QLatin1Char('\n'), 0, 0).left(110);
            m_updateNote->setText(newer ? QStringLiteral("有更新：%1  %2").arg(tag, first)
                                        : (older ? QStringLiteral("当前版本已高于最新发行版。")
                                                 : QStringLiteral("已是最新版本。")));
        }
    });
}

void SettingsPage::startDownload(const QString &url, const QString &fileName,
                                 QToolButton *btn, const QString &idleText)
{
    if (url.isEmpty() || !btn)
        return;
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dir.isEmpty())
        dir = QDir::homePath();
    QDir().mkpath(dir);
    QString name = QFileInfo(fileName).fileName();
    if (name.isEmpty())
        name = QStringLiteral("guodong-update.zip");
    QString path = QDir(dir).filePath(name);
    // 已存在同名文件就加序号，避免覆盖用户已有文件
    int n = 1;
    const QFileInfo fi(path);
    const QString base = fi.completeBaseName();
    const QString ext = fi.suffix();
    while (QFile::exists(path)) {
        path = QDir(dir).filePath(QStringLiteral("%1 (%2).%3").arg(base).arg(n++).arg(ext));
    }

    btn->setEnabled(false);
    btn->setText(QStringLiteral("下载中…"));
    if (m_updateNote)
        m_updateNote->setText(QStringLiteral("正在下载 %1 …").arg(name));

    auto *nam = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("ScrcpyNative/%1").arg(AppInfo::kVersion));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    auto *reply = nam->get(req);
    auto *file = new QSaveFile(path, this);
    if (!file->open(QIODevice::WriteOnly)) {
        file->deleteLater();
        btn->setEnabled(true);
        btn->setText(idleText);
        if (m_updateNote)
            m_updateNote->setText(QStringLiteral("无法写入下载目录：%1").arg(dir));
        nam->deleteLater();
        return;
    }
    connect(reply, &QNetworkReply::readyRead, this, [reply, file]() {
        file->write(reply->readAll());
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [btn](qint64 got, qint64 total) {
        if (total > 0)
            btn->setText(QStringLiteral("下载中 %1%").arg(int(got * 100 / total)));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, nam, path, dir, btn, idleText]() {
        file->write(reply->readAll());
        const bool ok = reply->error() == QNetworkReply::NoError && file->commit();
        const QString err = reply->errorString();
        if (!ok)
            file->cancelWriting();
        file->deleteLater();
        reply->deleteLater();
        nam->deleteLater();
        btn->setEnabled(true);
        if (ok) {
            btn->setText(QStringLiteral("下载完成"));
            if (m_updateNote)
                m_updateNote->setText(QStringLiteral("下载完成，已保存到：%1").arg(path));
            QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
        } else {
            btn->setText(idleText);
            if (m_updateNote)
                m_updateNote->setText(QStringLiteral("下载失败：%1").arg(err));
        }
    });
}

