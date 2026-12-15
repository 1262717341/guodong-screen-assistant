#pragma once

#include <QString>

class QWidget;

// 统一的确认/输入/提示弹窗：外观与「属性」浮层一致（深色圆角卡片 + 中文按钮），
// 不再使用系统标题栏和 Yes / No / OK 英文按钮。
namespace UiText {

bool askQuestion(QWidget *parent, const QString &title, const QString &text,
                 const QString &yesText = QStringLiteral("确定"),
                 const QString &noText = QStringLiteral("取消"));

void showInfo(QWidget *parent, const QString &title, const QString &text);

void showWarning(QWidget *parent, const QString &title, const QString &text);

// 单行文本输入（新建文件夹 / 重命名）：返回 true 表示点了确定，结果写入 out
bool getText(QWidget *parent, const QString &title, const QString &label,
             const QString &initial, const QString &okText, QString *out);

} // namespace UiText