#pragma once

#include <QColor>
#include <QString>
#include <QStringList>

// 皮肤：暖钨 / 薄荷 / 钴蓝 / 石墨（与旧版网页版一一对应），可选自定义强调色与背景色。
class Theme
{
public:
    static void apply(const QString &name);
    static QString current();
    static QStringList skinIds();
    static QString skinName(const QString &id);
    // 预设强调色（皮肤色板里的那一个），用于「恢复默认外观」与色板展示
    static QColor presetAccent(const QString &id);

    static QColor accent();
    static QColor muted();
    static QColor bg();
    static QColor panel();
    static QColor panel2();
    static QColor border();
    static QColor ink();
    static QColor danger();
    static bool isDark();
};
