#pragma once

#include "ApkRes.h"
#include <QByteArray>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

class AdbManager;

// ---------------------------------------------------------------------------
// 应用显示名与图标缓存
//   名称：内置常用包名对照表（未收录就原样显示包名，不做猜测）
//   图标：从设备 APK 里按需提取启动图标，按「包名 + 应用签名」落盘到全局缓存，
//         换手机 / 换连接方式只要应用版本一致就直接读本地，不再重复抓取
//   解析只读 APK 尾部的中央目录和图标那一个条目，不整包拉取
// ---------------------------------------------------------------------------
namespace AppMeta {

QString displayName(const QString &pkg);                    // 中文名，未收录返回空
QString cacheRoot();                                        // …/ScrcpyNative/appmeta

// 全局图标库（与设备无关）：文件名由 包名 + 签名（版本名|版本代码）决定
QString iconFileFor(const QString &pkg, const QString &sig);
// 该签名的图标是否已在本地（精确判断，不看其他版本）
bool hasIconFor(const QString &pkg, const QString &sig);
// 该签名是否已处理过（有图标，或确认手机里这个应用确实没有可提取的图标——记 7 天内不再反复重试）
bool isIconKnown(const QString &pkg, const QString &sig);
void markIconMissing(const QString &pkg, const QString &sig);
// sig 非空：优先取该版本的图标，没有则退而取最近缓存；sig 为空：取该包最近一次缓存的图标（不联网）
QImage cachedIconFor(const QString &pkg, const QString &sig);
QString saveIconFor(const QString &pkg, const QString &sig, const QImage &img);

// 旧版按设备序列号存的缓存（cacheRoot/<serial>/<pkg>.png），用于平滑迁移复用
QImage legacyCachedIcon(const QString &serialOrKey, const QString &pkg);

// 手机里应用的真实名称（从 APK 的资源表读取，优先中文），按包名缓存到全局
bool hasLabelEntry(const QString &pkg);
QString cachedLabel(const QString &pkg);
void saveLabel(const QString &pkg, const QString &label);

QByteArray inflateRaw(const QByteArray &deflated, int expectedSize);

// 离线从一个本地 APK 文件里取启动图标（自检用，也便于以后做本地安装包预览）
QImage iconFromApkFile(const QString &apkPath);

} // namespace AppMeta

// 从 APK 中央目录里挑出来的一个候选图标条目
struct AppIconCandidate {
    QString name;
    int method = 0;
    quint32 csize = 0;
    quint32 usize = 0;
    quint32 local = 0;
};

// ---------------------------------------------------------------------------
// 图标抓取队列：一次一个包，串行跑，随时可停
// ---------------------------------------------------------------------------
class AppIconFetcher : public QObject
{
    Q_OBJECT
public:
    explicit AppIconFetcher(AdbManager *adb, QObject *parent = nullptr);

    // signatures: pkg -> 手机端应用签名（版本名|版本代码），抓到的图标按这个签名入库
    void start(const QString &serial, const QStringList &pkgs,
               const QHash<QString, QString> &signatures);
    void cancel();
    bool busy() const { return m_busy; }

signals:
    void iconReady(const QString &pkg);
    void labelReady(const QString &pkg, const QString &label);
    void oneDone(const QString &pkg, bool ok);
    void progress(int done, int total, const QString &current);
    void finished(int okCount, int failedCount);

private:
    void next();
    void stepPath();
    void stepSize();
    void stepTail();
    void stepEntry();
    void stepManifest();
    void stepArsc();
    void stepAdaptive(const QByteArray &xml);
    void finishOne(bool ok);
    void readEntry(const ApkRes::ZipEntry &e, const std::function<void(bool, QByteArray)> &cb);
    void runAdaptiveRefs(const QByteArray &xml, int depth,
                         QList<QPair<QString, ApkRes::ZipEntry>> &rasters, bool &hasBgColor,
                         quint32 &bgColor, int &xmlBudget);
    void saveDone(const QImage &img);

    AdbManager *m_adb = nullptr;
    QString m_serial;
    QHash<QString, QString> m_signatures; // pkg -> 当前手机端签名
    QStringList m_queue;
    QString m_pkg;
    QString m_stage;
    QString m_apkPath;
    int m_total = 0;
    int m_done = 0;
    int m_ok = 0;
    int m_failed = 0;
    bool m_busy = false;
    bool m_cancelled = false;
    qint64 m_fileSize = 0;
    QByteArray m_tail;
    QByteArray m_arsc;
    QList<ApkRes::ZipEntry> m_entries;
    ApkRes::ZipEntry m_manifestEntry;
    ApkRes::ZipEntry m_arscEntry;
    quint32 m_iconRes = 0;
    quint32 m_labelRes = 0;
    QList<QPair<QString, ApkRes::ZipEntry>> m_rasters;
    quint32 m_bgColor = 0;
    bool m_hasBgColor = false;
    QImage m_best;
};

// ---------------------------------------------------------------------------
// 应用名称抓取：解析 APK 的 Manifest 与资源表拿到手机里的应用显示名，缓存到 labels.json
// ---------------------------------------------------------------------------
class AppLabelFetcher : public QObject
{
    Q_OBJECT
public:
    explicit AppLabelFetcher(AdbManager *adb, QObject *parent = nullptr);
    void start(const QString &serial, const QStringList &pkgs);
    void cancel();
    bool busy() const { return m_busy; }

signals:
    void labelReady(const QString &pkg, const QString &label);
    void oneDone(const QString &pkg);
    void finished();

private:
    void next();
    void finishOne();
    void readEntry(const ApkRes::ZipEntry &e, const std::function<void(bool, QByteArray)> &cb);
    void parseTail(const QByteArray &tail);

    AdbManager *m_adb = nullptr;
    QString m_serial;
    QStringList m_queue;
    QString m_pkg;
    QString m_apkPath;
    qint64 m_fileSize = 0;
    bool m_busy = false;
    bool m_cancelled = false;
    QList<ApkRes::ZipEntry> m_entries;
    ApkRes::ZipEntry m_manifestEntry;
    ApkRes::ZipEntry m_arscEntry;
};