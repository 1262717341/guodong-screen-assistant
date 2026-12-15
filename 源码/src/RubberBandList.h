#pragma once

#include <QList>
#include <QListWidget>
#include <QPoint>
#include <QRect>

// 大图标（IconMode）网格：在空白处按住左键拖动画出选框，框到的条目全部选中（支持 Ctrl/Shift 叠加）。
// 条目上的按下/拖动不在这里处理，留给上层（文件管理用来做拖出下载）。
class RubberBandListWidget : public QListWidget
{
    Q_OBJECT
public:
    explicit RubberBandListWidget(QWidget *parent = nullptr);
    bool banding() const { return m_banding; }

protected:
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void paintEvent(QPaintEvent *e) override;

private:
    void applyBand(const QRect &rect);

    bool m_banding = false;
    QPoint m_origin;
    QRect m_band;
    bool m_addMode = false;
    QList<int> m_baseRows;   // 框选开始前已选中的行（Ctrl/Shift 叠加时保留）
};