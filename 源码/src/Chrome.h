#pragma once

#include <QFrame>
#include <QWidget>

class QBoxLayout;
class QCheckBox;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QToolButton;
class QVBoxLayout;
class MirrorView;

// ---------- 通用小控件（对应旧版网页的样式类） ----------
namespace Ui {

// 「section-kicker」：小号灰字分区标题，右侧可带说明
QWidget *kicker(const QString &text, const QString &note = QString(), bool first = false);
// 面板卡片（旧版 --panel-2 圆角块）
QFrame *card();
// 圆形序号 + 说明文字（旧版 .step）
QWidget *stepRow(int number, const QString &text);
// 开关行（旧版 .switch：胶囊底 + 圆钮）
QWidget *switchRow(const QString &text, const QString &tip, bool checked, QCheckBox **out);
// 小号 ghost 按钮
QToolButton *miniButton(const QString &text, const QString &tip = QString());
// 分段按钮（全部显示 / 第三方 / 系统）
QToolButton *segButton(const QString &text);
// 字段标签
QLabel *fieldLabel(const QString &text);

} // namespace Ui

// ---------- 工具轨按钮：图标在上、小字在下 ----------
class RailButton : public QWidget
{
    Q_OBJECT
public:
    RailButton(int iconIndex, const QString &text, QWidget *parent = nullptr);

    void setChecked(bool on);
    bool isChecked() const { return m_checked; }
    void setLabel(const QString &text);
    void setSubLabel(const QString &text); // 第二行小字（如录屏计时）
    void setAccentLook(bool on);
    void setDangerLook(bool on);
    void setDim(bool dim);   // 不可用（比如没投屏时的「停止投屏」）
    void setCompact(bool on);  // 窗口不够高时压扁，避免按钮被挤到重叠
    void setIconOnly(bool on); // 窗口极矮时只留图标
    void setRowHeight(int h);  // 由工具轨按可用高度等分下发

    QSize sizeHint() const override { return QSize(56, m_rowH > 0 ? m_rowH : (m_compact ? 38 : 50)); }

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    int m_icon;
    QString m_text;
    QString m_sub;
    bool m_hover = false;
    bool m_checked = false;
    bool m_accent = false;
    bool m_danger = false;
    bool m_pressed = false;
    bool m_dim = false;
    bool m_compact = false;
    bool m_iconOnly = false;
    int m_rowH = 0;
};

// ---------- 左侧工具轨（整条卡片） ----------
class RailBar : public QFrame
{
    Q_OBJECT
public:
    explicit RailBar(const QString &version, QWidget *parent = nullptr);

    // kind: 0 = 未连接（灰）, 1 = 有线, 2 = 无线
    void setState(const QString &text, int kind);
    void setStopEnabled(bool on);
    void setActiveDrawer(const QString &id);   // 空 = 都没开
    void setImmersiveChecked(bool on);
    void setCollapseChecked(bool on);
    void setFullscreenChecked(bool on);
    void setActionLabel(const QString &id, const QString &label, bool accent = false);
    void setActionSubLabel(const QString &id, const QString &text);
    void refreshIcons();
    void setCollapseMirror(bool mirrored);     // 侧栏在右侧时折叠图标镜像

signals:
    void drawerRequested(const QString &id);
    void action(const QString &act);           // mute/shot/focus/collapse/fullscreen/guide/settings/stop/stopserver

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void applyCompact(bool on);
    void applyNarrow(bool on);

    QLabel *m_stateDot = nullptr;
    QLabel *m_stateText = nullptr;
    QWidget *m_stateRow = nullptr;
    QLabel *m_verLabel = nullptr;
    RailButton *m_stopBtn = nullptr;
    QList<RailButton *> m_drawerButtons;
    QList<RailButton *> m_allButtons;
    QHash<QString, RailButton *> m_actionButtons;
    bool m_compact = false;
    bool m_narrow = false;
};

// ---------- 悬浮抽屉卡片 ----------
class DrawerCard : public QFrame
{
    Q_OBJECT
public:
    DrawerCard(const QString &index, const QString &title, QWidget *parent = nullptr);

    QHBoxLayout *tools();          // 标题栏右侧放按钮
    QVBoxLayout *body();           // 内容区（不滚动）
    QScrollArea *scrollBody();     // 让内容区可滚动
    void setTopBar(QWidget *bar);  // 标题栏上方的常驻条（应用/文件的批量条）
    void setBottomBar(QWidget *bar);
    void setHeadRightInset(int px);  // 宽页时给右上角窗口按钮让位

private:
    QVBoxLayout *m_root = nullptr;
    QHBoxLayout *m_tools = nullptr;
    QHBoxLayout *m_headLay = nullptr;
    int m_headInset = 0;
    QWidget *m_topSlot = nullptr;
    QWidget *m_body = nullptr;
    QVBoxLayout *m_bodyLay = nullptr;
    QScrollArea *m_scroll = nullptr;
};

// ---------- 工具轨底部读数条 ----------
class HudDock : public QFrame
{
    Q_OBJECT
public:
    explicit HudDock(QWidget *parent = nullptr);
    void setInfo(const QString &live, const QString &fps, const QString &res,
                 const QString &serial, const QString &sound, const QString &view);
    void setLive(const QString &text, bool on);

private:
    QLabel *m_live = nullptr;
    QLabel *m_info = nullptr;
};

// ---------- 舞台（画面 + 待机占位 + 断线遮罩 + 氛围背景） ----------
class StageArea : public QWidget
{
    Q_OBJECT
public:
    explicit StageArea(QWidget *parent = nullptr);

    MirrorView *view() const { return m_view; }
    void setIdle(bool idle);          // true = 显示待机占位
    void setConnecting(bool on);      // 占位里换成「正在连接手机…」
    void setOffline(bool on);         // 占位里换成「连接已断开」态（不再浮遮罩卡片）
    void setOfflineText(const QString &text);
    // 待机占位里的「开始投屏」按钮跟连接面板的模式同步：无线模式下不该还写 USB
    void setStartMode(bool wireless);

signals:
    void startRequested();
    void reconnectRequested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void refreshPlaceholder();

    MirrorView *m_view = nullptr;
    QWidget *m_placeholder = nullptr;
    QLabel *m_phKicker = nullptr;
    QLabel *m_phTitle = nullptr;
    QLabel *m_phSub = nullptr;
    QPushButton *m_phStart = nullptr;
    QLabel *m_phHint = nullptr;
    bool m_offlineMode = false;
    bool m_connecting = false;
    bool m_wireless = false;
    QString m_offlineText;
};

// ---------- 右上角提示（toast） ----------
class ToastHost : public QWidget
{
    Q_OBJECT
public:
    explicit ToastHost(QWidget *parent = nullptr);
    void showToast(const QString &title, const QString &desc = QString(), bool error = false);
    void relayout();

private:
    QVBoxLayout *m_lay = nullptr;
    QList<QWidget *> m_items;
};

// ---------- 使用指南 ----------
class GuideDialog : public QFrame
{
    Q_OBJECT
public:
    explicit GuideDialog(QWidget *parent = nullptr);
    void showCentered(QWidget *host);
};



