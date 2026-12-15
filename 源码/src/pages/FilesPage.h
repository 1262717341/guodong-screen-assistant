#pragma once

#include <QHash>
#include <QIcon>
#include <QSet>
#include <QStringList>
#include <QWidget>

class AdbManager;
class QLabel;
class QListWidget;
class QHBoxLayout;
class QScrollArea;
class FileGridWidget;
class QMimeData;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;

// 「文件管理」方案二：Win 资源管理器式大图标平铺 + 面包屑地址栏 + 右键菜单
class FilesPage : public QWidget
{
    Q_OBJECT
public:
    explicit FilesPage(AdbManager *adb, QWidget *parent = nullptr);
    void setSerial(const QString &serial);
    void refresh();
    void goUp();
    void makeDir();
    void upload();
    void setSortKey(int key, bool asc);   // 0 名称 / 1 大小 / 2 类型（文件夹永远排前面）
    void setViewMode(int mode);           // 0 大图标平铺 / 1 详细列表

signals:
    void message(const QString &text, bool error);

protected:
    // 拖拽上传的回退入口：拖到文件管理页任意位置都能上传（列表区另有高亮提示）
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragMoveEvent(QDragMoveEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    void buildUi();
    void navigate(const QString &path);
    void download();
    void downloadEntry(const QString &name);
    void removeSelected();
    void removeEntry(const QString &name);
    void showDetail();
    void showDetailOf(const QString &name);
    void renameEntry(const QString &name);
    void copySelected();
    void copyName(const QString &name);
    void pasteHere();
    void openEntry(const QString &name);
    void fillTable();
    void rebuildCrumbs();
    void showContextMenu(const QPoint &pos);
    QString selectedName() const;
    bool selectedIsDir() const;
    QString remotePath(const QString &name) const;
    int entryIndex(const QString &name) const;
    QStringList checkedNames() const;
    void updateBatchBar();
    void downloadEntries(const QStringList &names);
    void removeEntries(const QStringList &names);
    void clearChecks();
    void startThumbs();
    void pumpThumb();
    void uploadLocals(const QStringList &locals);
    QMimeData *makeDragMime(const QStringList &names);
    void startDragOut(const QString &name);
    QString dragLocalPath(const QString &name) const;
    void prefetchDragFile(const QString &name);

    AdbManager *m_adb = nullptr;
    QString m_serial;
    QString m_path = QStringLiteral("/sdcard");
    QLabel *m_status = nullptr;
    FileGridWidget *m_list = nullptr;
    QWidget *m_batchBar = nullptr;
    QLabel *m_batchInfo = nullptr;
    bool m_filling = false;
    QHash<QString, QIcon> m_thumbs;   // remotePath -> 缩略图
    QSet<QString> m_thumbTried;
    QStringList m_thumbQueue;
    bool m_thumbBusy = false;
    int m_thumbGen = 0;
    QSet<QString> m_dragReady;      // 已预先拉到临时目录、可直接拖出的文件名
    QSet<QString> m_dragPrefetching;
    QWidget *m_crumbs = nullptr;
    QHBoxLayout *m_crumbLay = nullptr;
    int m_sortKey = 0;
    bool m_sortAsc = true;
    int m_viewMode = 0;

    struct Entry {
        QString name;
        QString size;
        QString type;
        QString mtime;
        QString owner;
        QString perms;
        bool dir = false;
        bool checked = false;
    };
    QList<Entry> m_entries;
    QStringList m_clipboard;   // 已复制的远端路径
};