#pragma once

#include <QHash>
#include <QList>
#include <QSet>
#include <QWidget>

class AdbManager;
class AppIconFetcher;
class AppLabelFetcher;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QToolButton;
class QHeaderView;
class QStackedWidget;
class QProcess;
class RubberBandListWidget;

// 「应用管理」方案三：左侧应用列表 + 右侧常驻属性/操作面板 + 右键菜单
class AppsPage : public QWidget
{
    Q_OBJECT
public:
    explicit AppsPage(AdbManager *adb, QWidget *parent = nullptr);
    void setSerial(const QString &serial);
    void refresh();
    void installApk();
    void setSortKey(int key, bool asc);   // 0 名称 / 1 版本 / 2 来源
    void setViewMode(int mode);           // 0 列表（42px）/ 1 大图标（64px）

signals:
    void message(const QString &text, bool error);

private:
    void buildUi();
    QWidget *buildDetailPanel();
    void fillTable();
    void updateBatchBar();
    void updateDetail();
    void toggleAll(bool on);
    QStringList checkedPackages() const;
    QString selectedPackage() const;
    QStringList visiblePackages() const;
    void runAction(const QString &title, const QStringList &args, bool refreshAfter = true);
    void batchAction(const QString &cmdTemplate, const QString &title);
    void fetchIcons();
    void tryPluginImport();   // 优先通过手机端「投屏输入助手」插件导出应用名/图标；失败再走电脑端抓取
    void ensureIconForSelected(const QString &pkg);   // 插件已接管时，仅对用户点选的应用按需补图标/名称
    void fetchLabels();
    void refreshRowIcon(const QString &pkg);
    void refreshRowLabel(const QString &pkg);
    QString appName(const QString &pkg) const;
    void showContextMenu(const QPoint &pos);
    void showContextFor(const QString &pkg, const QPoint &globalPos);
    void startPkg(const QString &pkg);
    void stopPkg(const QString &pkg);
    void clearPkg(const QString &pkg);
    void uninstallPkg(const QString &pkg);
    void exportApk(const QString &pkg);
    void showPkgDetail(const QString &pkg);

    AdbManager *m_adb = nullptr;
    AppIconFetcher *m_icons = nullptr;
    QList<AppIconFetcher *> m_iconPool;   // 并行抓图标的多个通道（同时跑多个包，提速）
    QList<AppLabelFetcher *> m_labelPool; // 并行读应用中文名的通道
    int m_labelActive = 0;
    int m_iconTotal = 0;
    int m_iconDoneCount = 0;
    int m_iconActiveWorkers = 0;
    QString m_serial;
    QString m_devKey;                   // 设备自身序列号（ro.serialno），用于读取旧版按设备存的图标缓存做迁移
    QHash<QString, QString> m_pkgSig;   // 本次从手机读到的应用签名（版本名|版本代码），用于与本地图标库对比
    bool m_sigLoaded = false;           // 应用签名是否已读完（读完才开始判断哪些图标需要联网抓）
    QProcess *m_pluginProc = nullptr;   // 插件导出进程（adb exec-out content read）
    bool m_pluginTrying = false;
    bool m_pluginTried = false;
    bool m_pluginImported = false;      // 插件导出成功：不再批量抓系统应用，等用户点选时单个按需抓
    QLineEdit *m_search = nullptr;
    QTableWidget *m_table = nullptr;
    QStackedWidget *m_stack = nullptr;
    RubberBandListWidget *m_grid = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_iconBtn = nullptr;
    QWidget *m_batchBar = nullptr;
    QLabel *m_batchInfo = nullptr;
    QToolButton *m_tabAll = nullptr;
    QToolButton *m_tabThird = nullptr;
    QToolButton *m_tabSystem = nullptr;

    // 右侧常驻属性面板
    QWidget *m_detail = nullptr;
    QLabel *m_dtIcon = nullptr;
    QLabel *m_dtName = nullptr;
    QLabel *m_dtPkg = nullptr;
    QLabel *m_dtVer = nullptr;
    QLabel *m_dtSrc = nullptr;
    QLabel *m_dtSize = nullptr;
    QPushButton *m_dtOpen = nullptr;
    QPushButton *m_dtStop = nullptr;
    QPushButton *m_dtUninstall = nullptr;
    QPushButton *m_dtClear = nullptr;
    QPushButton *m_dtExport = nullptr;
    QPushButton *m_dtMore = nullptr;
    QString m_detailPkg;

    QStringList m_packages;
    QHash<QString, QString> m_versions;
    QHash<QString, bool> m_systemFlag;
    QHash<QString, bool> m_checked;
    QSet<QString> m_noIcon;        // 本次会话里取不到可信图标的包，不再反复重试
    QSet<QString> m_iconPending;
    int m_filter = 0;   // 0 全部 / 1 第三方 / 2 系统
    int m_sortKey = 0;
    bool m_sortAsc = true;
    int m_viewMode = 0;
};