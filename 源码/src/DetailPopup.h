#pragma once

#include <QFrame>
#include <QPoint>
#include <QString>

class QLabel;
class QMouseEvent;
class QToolButton;

// 轻量「属性」弹窗：Qt::Popup 无边框浮层，显示在主窗口正中间。
// 点击弹窗外任意位置、按 Esc 或点右上角 × 都会自动关闭（不会再像模态对话框那样卡住）。
// 按住标题栏（或弹窗空白处）拖动可以把它挪到任意位置。
class DetailPopup : public QFrame
{
    Q_OBJECT
public:
    explicit DetailPopup(QWidget *parent = nullptr);
    void showCentered(QWidget *host, const QString &title, const QString &text);

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;

private:
    QLabel *m_title = nullptr;
    QLabel *m_body = nullptr;
    QToolButton *m_close = nullptr;
    bool m_dragging = false;
    QPoint m_dragOffset;   // 鼠标全局坐标 → 弹窗左上角的偏移
};

// 便捷入口：在 context 所在的主窗口正中间弹出一个属性浮层
void showDetailPopup(QWidget *context, const QString &title, const QString &text);