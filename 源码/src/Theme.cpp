#include "Theme.h"

#include "Settings.h"

#include <QApplication>
#include <QFile>
#include <QHash>
#include <QPalette>

namespace {
QString g_current = QStringLiteral("warm");
QColor gAccent, gBg, gPanel, gPanel2, gBorder, gInk, gMuted;
bool gDark = true;

// 皮肤色板与旧版网页版一一对应：暖钨 / 薄荷 / 钴蓝 / 石墨。
struct Skin {
    const char *id;
    const char *name;
    const char *bg;
    const char *panel;
    const char *panel2;
    const char *border;
    const char *text;
    const char *muted;
    const char *accent;
    bool dark;
};

const Skin kSkins[] = {
    {"warm", "暖钨", "#080a0c", "#0d1014", "#161a20", "#24282f", "#ece9e3", "#a39f97",
     "#d8b37a", true},
    {"mint", "薄荷", "#06100e", "#0b1613", "#131f1b", "#213030", "#e2ece8", "#86a49c",
     "#79c9b6", true},
    {"cobalt", "钴蓝", "#080c16", "#0d1220", "#151b2b", "#232a3c", "#e5eaf7", "#8b96ad",
     "#82aaff", true},
    {"graphite", "石墨", "#0a0b0d", "#0f1115", "#171a1f", "#25282e", "#eceef2", "#8f949c",
     "#d0d4dc", true},
};

const Skin *findSkin(const QString &name)
{
    for (const Skin &s : kSkins) {
        if (name == QLatin1String(s.id))
            return &s;
    }
    return &kSkins[0];
}

QColor mix(const QColor &a, const QColor &b, double t)
{
    return QColor(int(a.red() * (1 - t) + b.red() * t),
                  int(a.green() * (1 - t) + b.green() * t),
                  int(a.blue() * (1 - t) + b.blue() * t));
}
} // namespace

void Theme::apply(const QString &name)
{
    const Skin *skin = findSkin(name);
    g_current = QString::fromLatin1(skin->id);
    gDark = skin->dark;

    QColor bg(skin->bg);
    // 自定义背景色优先；面板与描边从背景色推出来，保证整体仍然顺眼
    const QString customBg = Settings::customBg();
    if (!customBg.isEmpty() && QColor::isValidColorName(customBg))
        bg = QColor(customBg);

    gBg = bg;
    gPanel = mix(bg, QColor(255, 255, 255), 0.055);
    gPanel2 = mix(bg, QColor(255, 255, 255), 0.095);
    gBorder = mix(bg, QColor(255, 255, 255), 0.15);
    gInk = QColor(skin->text);
    gMuted = QColor(skin->muted);

    QColor accent(skin->accent);
    const QString customAccent = Settings::customAccent();
    if (!customAccent.isEmpty() && QColor::isValidColorName(customAccent))
        accent = QColor(customAccent);
    gAccent = accent;

    const QColor accentHover = mix(accent, QColor(255, 255, 255), 0.18);
    const QColor accentSoft = mix(accent, bg, 0.86);

    QFile f(QStringLiteral(":/style/app.qss"));
    // 调试用：设置 SCRCPY_QSS 指向外部样式文件即可免重编调样式
    const QString ext = qEnvironmentVariable("SCRCPY_QSS");
    if (!ext.isEmpty())
        f.setFileName(ext);
    f.open(QIODevice::ReadOnly);
    QString qss = QString::fromUtf8(f.readAll());

    QHash<QString, QString> tokens = {
        {"@@BG@@", bg.name(QColor::HexRgb)},
        {"@@PANEL@@", gPanel.name(QColor::HexRgb)},
        {"@@PANEL2@@", gPanel2.name(QColor::HexRgb)},
        {"@@BORDER@@", gBorder.name(QColor::HexRgb)},
        {"@@TEXT@@", gInk.name(QColor::HexRgb)},
        {"@@MUTED@@", gMuted.name(QColor::HexRgb)},
        {"@@ACCENT@@", accent.name(QColor::HexRgb)},
        {"@@ACCENT_HOVER@@", accentHover.name(QColor::HexRgb)},
        {"@@ACCENT_SOFT@@", accentSoft.name(QColor::HexRgb)},
        {"@@ACCENT_INK@@", gDark ? "#251b0e" : "#ffffff"},
        {"@@HOVER@@", mix(bg, QColor(255, 255, 255), 0.07).name(QColor::HexRgb)},
        {"@@LOGBG@@", mix(bg, QColor(0, 0, 0), 0.45).name(QColor::HexRgb)},
        {"@@LOGTEXT@@", mix(gInk, bg, 0.28).name(QColor::HexRgb)},
        {"@@ERRTEXT@@", "#ff7b8a"},
        {"@@DANGER@@", "#ee6b6e"},
        {"@@INFO@@", "#83aec9"},
    };

    QPalette pal = qApp->palette();
    pal.setColor(QPalette::Window, bg);
    pal.setColor(QPalette::WindowText, gInk);
    pal.setColor(QPalette::Base, gPanel2);
    pal.setColor(QPalette::Text, gInk);
    pal.setColor(QPalette::Highlight, accent);
    pal.setColor(QPalette::HighlightedText, gDark ? "#251b0e" : "#ffffff");
    qApp->setPalette(pal);

    for (auto it = tokens.constBegin(); it != tokens.constEnd(); ++it)
        qss.replace(it.key(), it.value());
    qApp->setStyleSheet(qss);
}

QString Theme::current()
{
    return g_current;
}

QStringList Theme::skinIds()
{
    QStringList ids;
    for (const Skin &s : kSkins)
        ids << QString::fromLatin1(s.id);
    return ids;
}

QString Theme::skinName(const QString &id)
{
    return QString::fromUtf8(findSkin(id)->name);
}

QColor Theme::presetAccent(const QString &id)
{
    return QColor(findSkin(id)->accent);
}

QColor Theme::accent() { return gAccent.isValid() ? gAccent : QColor("#d8b37a"); }
QColor Theme::muted() { return gMuted.isValid() ? gMuted : QColor("#a39f97"); }
QColor Theme::bg() { return gBg.isValid() ? gBg : QColor("#080a0c"); }
QColor Theme::panel() { return gPanel.isValid() ? gPanel : QColor("#0d1014"); }
QColor Theme::panel2() { return gPanel2.isValid() ? gPanel2 : QColor("#161a20"); }
QColor Theme::border() { return gBorder.isValid() ? gBorder : QColor("#24282f"); }
QColor Theme::ink() { return gInk.isValid() ? gInk : QColor("#ece9e3"); }
QColor Theme::danger() { return QColor("#ee6b6e"); }
bool Theme::isDark() { return gDark; }
