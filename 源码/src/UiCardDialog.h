#pragma once

#include <QDialog>
#include <QPoint>
#include <QString>

class QFrame;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;

// 统一的卡片式弹窗：无系统标题栏、圆角深色卡片，外观与「属性」浮层完全一致。
// 顶部标题 + 右上角 ×，中间内容自己塞，底部右侧中文按钮；按住标题可拖动，Esc 取消。
class UiCardDialog : public QDialog
{
    Q_OBJECT
public:
    explicit UiCardDialog(QWidget *parent, const QString &title);
    QVBoxLayout *contentLayout() const { return m_content; }
    QPushButton *addButton(const QString &text, bool primary);
    int exec() override;

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    QFrame *m_card = nullptr;
    QLabel *m_title = nullptr;
    QVBoxLayout *m_content = nullptr;
    QHBoxLayout *m_btnRow = nullptr;
    bool m_drag = false;
    QPoint m_dragOffset;
};