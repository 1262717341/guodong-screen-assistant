#include "RubberBandList.h"

#include <QMouseEvent>
#include <QPainter>
#include <QSet>

RubberBandListWidget::RubberBandListWidget(QWidget *parent)
    : QListWidget(parent)
{
    setSelectionMode(QAbstractItemView::ExtendedSelection);
}

void RubberBandListWidget::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && viewMode() == QListView::IconMode) {
        const QPoint pos = e->position().toPoint();
        const QModelIndex hit = indexAt(pos);
        // Ctrl + 左键点条目：把它加入或移出多选（不进系统默认流程，避免和拖出、框选互相干扰）
        if (hit.isValid() && e->modifiers().testFlag(Qt::ControlModifier)) {
            if (QListWidgetItem *it = itemFromIndex(hit)) {
                it->setSelected(!it->isSelected());
                setCurrentItem(it, QItemSelectionModel::NoUpdate);
                setFocus();
                e->accept();
                return;
            }
        }
        // 按在空白处（没压到条目）才开始框选；列表模式留给复选框/普通点选
        if (!hit.isValid()) {
            m_banding = true;
            m_origin = pos;
            m_band = QRect();
            const Qt::KeyboardModifiers mods = e->modifiers();
            m_addMode = mods.testFlag(Qt::ControlModifier) || mods.testFlag(Qt::ShiftModifier);
            m_baseRows.clear();
            if (m_addMode) {
                const QModelIndexList sel = selectionModel()->selectedIndexes();
                for (const QModelIndex &i : sel)
                    m_baseRows << i.row();
            } else {
                clearSelection();
            }
            setFocus();
            viewport()->update();
            e->accept();
            return;
        }
    }
    QListWidget::mousePressEvent(e);
}

void RubberBandListWidget::mouseMoveEvent(QMouseEvent *e)
{
    if (m_banding) {
        const QPoint cur = e->position().toPoint();
        QRect r(m_origin, cur);
        r = r.normalized().intersected(viewport()->rect());
        m_band = r;
        applyBand(r);
        viewport()->update();
        e->accept();
        return;
    }
    QListWidget::mouseMoveEvent(e);
}

void RubberBandListWidget::mouseReleaseEvent(QMouseEvent *e)
{
    if (m_banding && e->button() == Qt::LeftButton) {
        const QRect last = m_band;
        m_banding = false;
        m_band = QRect();
        if (last.width() < 3 && last.height() < 3) {
            // 只是在空白处点了一下：没按 Ctrl 就取消选择
            if (!m_addMode)
                clearSelection();
        }
        // 让「当前项」跟着选中项走，右侧属性面板/当前项高亮才会更新
        const QList<QListWidgetItem *> sel = selectedItems();
        if (!sel.isEmpty())
            setCurrentItem(sel.first(), QItemSelectionModel::NoUpdate);
        m_baseRows.clear();
        viewport()->update();
        e->accept();
        return;
    }
    QListWidget::mouseReleaseEvent(e);
}

void RubberBandListWidget::applyBand(const QRect &rect)
{
    const QSet<int> base(m_baseRows.begin(), m_baseRows.end());
    const int n = count();
    for (int row = 0; row < n; ++row) {
        QListWidgetItem *it = item(row);
        if (!it)
            continue;
        const QRect ir = visualRect(indexFromItem(it));
        const bool hit = rect.intersects(ir);
        const bool on = hit || (m_addMode && base.contains(row));
        if (it->isSelected() != on)
            it->setSelected(on);
    }
}

void RubberBandListWidget::paintEvent(QPaintEvent *e)
{
    QListWidget::paintEvent(e);
    if (!m_banding || m_band.isEmpty())
        return;
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing, false);
    p.fillRect(m_band, QColor(79, 140, 255, 46));
    p.setPen(QPen(QColor(79, 140, 255), 1, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawRect(m_band.adjusted(0, 0, -1, -1));
}