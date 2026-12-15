#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

// 导航图标：不用外部资源，按当前皮肤颜色现画，换皮肤自动跟着变。
class Icons
{
public:
    static QIcon nav(int index, const QColor &normal, const QColor &active);

    // 控制页/全屏浮动条的小图标（16 起是动作类图标）
    static QPixmap glyph(int index, const QColor &color, int size = 18);

    // 文件管理行图标：0 文件夹 1 图片 2 视频 3 音频 4 文档 5 压缩包 6 安装包 7 其它
    static QPixmap fileIcon(int kind, const QColor &color, int size = 20);

    // 应用管理行图标：圆角方块 + 首字母（拿不到 APK 真实图标，用色块区分）
    static QPixmap appTile(const QString &label, const QColor &bg, const QColor &fg, int size = 20);
};
