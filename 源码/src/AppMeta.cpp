#include "AppMeta.h"

#include "AdbManager.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <functional>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>

#include <windows.h>
#include <objbase.h>
#include <wincodec.h>

#include <algorithm>
#include <cstring>

// zlib 在 Qt6Core 里是带 Z_PREFIX 编译的（导出符号 z_inflate*），这个前缀由 Qt 的 zconf.h 负责
#include <QtZlib/zlib.h>

namespace {

qint64 le16(const uchar *p) { return qint64(p[0]) | (qint64(p[1]) << 8); }
qint64 le32(const uchar *p)
{
    return qint64(p[0]) | (qint64(p[1]) << 8) | (qint64(p[2]) << 16) | (qint64(p[3]) << 24);
}

// 名字里能看出是启动图标的给加分；国内 App 常把 res 混淆成 9w.png 这种，名字分就是 0
int nameBonus(const QString &name)
{
    const QString low = name.toLower();
    int score = 0;
    if (low.contains("ic_launcher"))
        score += 60;
    else if (low.contains("app_icon") || low.contains("appicon"))
        score += 54;
    else if (low.contains("icon"))
        score += 30;
    if (low.contains("round"))
        score -= 6;
    if (low.contains("foreground") || low.contains("background") || low.contains("monochrome"))
        score -= 25;
    if (low.contains("notification") || low.contains("small") || low.contains("badge")
        || low.contains("shortcut") || low.contains("splash") || low.contains("banner"))
        score -= 30;
    if (low.contains("xxxhdpi"))
        score += 12;
    else if (low.contains("xxhdpi"))
        score += 10;
    else if (low.contains("xhdpi"))
        score += 8;
    return score;
}

// 只看内容：启动图标基本是正方形、常带透明通道，尺寸在 48~512 之间
int imageScore(const QImage &img, const QString &name)
{
    if (img.isNull())
        return -1;
    const int w = img.width();
    const int h = img.height();
    if (w < 32 || h < 32)
        return -1;

    int s = 0;
    const int big = qMax(w, h);
    if (qAbs(w - h) * 10 <= big)
        s += 45;
    if (img.hasAlphaChannel())
        s += 12;
    const int side = qMin(w, h);
    if (side >= 96 && side <= 512)
        s += 10;
    // 开屏图 / 活动 banner 也常是正方形，靠尺寸压掉：启动图标极少超过 512
    if (big > 768)
        s -= 80;
    else if (big > 560)
        s -= 30;
    s += qBound(0, nameBonus(name) / 2, 30);
    return s;
}

// 无名字线索时，按解压后体积猜。注意别按"大图"猜：
// Android 启动图标是 144/192/512 见方，PNG 只有几 KB 到几十 KB；
// 上百 KB 的基本都是开屏图、banner、背景图。
int sizeRank(quint32 usize)
{
    if (usize >= 4096u && usize <= 80000u)
        return 0;
    if (usize > 80000u && usize <= 200000u)
        return 1;
    if (usize > 200000u)
        return 3;
    return 2;
}

// 不透明像素占比：启动图标是"实心一块"，应用内插画/开屏图往往大片留白
double opaqueRatio(const QImage &img)
{
    if (img.isNull())
        return 0.0;
    const QImage t = img.scaled(32, 32, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                         .convertToFormat(QImage::Format_ARGB32);
    int solid = 0;
    for (int y = 0; y < t.height(); ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(t.constScanLine(y));
        for (int x = 0; x < t.width(); ++x) {
            if (qAlpha(row[x]) > 40)
                ++solid;
        }
    }
    return double(solid) / double(t.width() * t.height());
}

// 宁缺毋滥：没有名字线索的图很容易抓成应用内的插画、开屏图（实测就有把
// "空盒子插画"当成图标的例子），与其显示一张错图，不如保留首字母色块。
bool acceptedScore(int score, const QString &name)
{
    if (score < 0)
        return false;
    return nameBonus(name) > 0 && score >= 40;
}

// 名字被混淆时（res/9w.png 这种）只能靠图形特征：正方、有透明、尺寸在启动图标
// 区间、而且主体是实心一块
bool acceptedShape(const QImage &img, const QString &name)
{
    if (img.isNull() || nameBonus(name) > 0)
        return false;
    if (!img.hasAlphaChannel())
        return false;
    const int w = img.width();
    const int h = img.height();
    if (qMin(w, h) < 96 || qMin(w, h) > 512)
        return false;
    if (qAbs(w - h) > qMax(4, qMax(w, h) / 16))
        return false;
    const double r = opaqueRatio(img);
    return r >= 0.45 && r <= 0.97;
}

// 从 APK 尾部的中央目录里挑出候选图片：具名的优先，其余按体积猜，最多 6 个
QList<AppIconCandidate> listCandidates(const QByteArray &buf, int maxCount)
{
    QList<AppIconCandidate> named;
    QList<AppIconCandidate> unnamed;
    int from = 0;
    const QByteArray sig = QByteArrayLiteral("PK\x01\x02");
    while (true) {
        const int p = buf.indexOf(sig, from);
        if (p < 0 || p + 46 > buf.size())
            break;
        from = p + 4;

        const uchar *d = reinterpret_cast<const uchar *>(buf.constData() + p);
        const int nlen = int(le16(d + 28));
        if (p + 46 + nlen > buf.size())
            continue;
        const QString name = QString::fromUtf8(buf.constData() + p + 46, nlen);

        const QString low = name.toLower();
        if (!name.startsWith(QLatin1String("res/")))
            continue;
        if (!(low.endsWith(".png") || low.endsWith(".webp") || low.endsWith(".jpg")
              || low.endsWith(".jpeg")))
            continue;

        AppIconCandidate c;
        c.name = name;
        c.method = int(le16(d + 10));
        c.csize = quint32(le32(d + 20));
        c.usize = quint32(le32(d + 24));
        c.local = quint32(le32(d + 42));
        if (c.csize == 0 || c.csize > 4u * 1024u * 1024u)
            continue;
        if (c.usize < 600 || c.usize > 4u * 1024u * 1024u)
            continue;

        if (nameBonus(name) > 0)
            named << c;
        else if (nameBonus(name) == 0)
            unnamed << c;
    }

    std::sort(named.begin(), named.end(), [](const AppIconCandidate &a, const AppIconCandidate &b) {
        const int sa = nameBonus(a.name);
        const int sb = nameBonus(b.name);
        if (sa != sb)
            return sa > sb;
        return a.usize > b.usize;
    });
    std::sort(unnamed.begin(), unnamed.end(),
              [](const AppIconCandidate &a, const AppIconCandidate &b) {
                  const int ra = sizeRank(a.usize);
                  const int rb = sizeRank(b.usize);
                  if (ra != rb)
                      return ra < rb;
                  const qint64 da = qAbs(qint64(a.usize) - 20000);
                  const qint64 db = qAbs(qint64(b.usize) - 20000);
                  return da < db;
              });

    QList<AppIconCandidate> out = named;
    for (const AppIconCandidate &c : unnamed) {
        if (out.size() >= maxCount)
            break;
        out << c;
    }
    if (out.size() > maxCount)
        out.resize(maxCount);
    return out;
}

QByteArray dataAtLocal(const QByteArray &chunk, quint32 csize, int *methodOut)
{
    if (chunk.size() < 30)
        return {};
    const uchar *d = reinterpret_cast<const uchar *>(chunk.constData());
    if (d[0] != 'P' || d[1] != 'K' || d[2] != 3 || d[3] != 4)
        return {};
    const int method = int(le16(d + 8));
    const int nlen = int(le16(d + 26));
    const int elen = int(le16(d + 28));
    const qint64 off = 30 + nlen + elen;
    if (off < 0 || chunk.size() < off + qint64(csize))
        return {};
    if (methodOut)
        *methodOut = method;
    return chunk.mid(int(off), int(csize));
}

QString safeSegment(QString s)
{
    static const QString bad = QStringLiteral("\\/:*?\"<>| ");
    for (const QChar &c : bad)
        s.replace(c, QLatin1Char('_'));
    s.replace(QLatin1Char(':'), QLatin1Char('_'));
    return s;
}

} // namespace

// ---------------------------------------------------------------------------
// 常用包名 → 中文名
// ---------------------------------------------------------------------------
namespace {

struct NameRow {
    const char *pkg;
    const char *name;
};

const NameRow kNames[] = {
    {"com.tencent.mm", "微信"},
    {"com.tencent.mobileqq", "QQ"},
    {"com.tencent.tim", "TIM"},
    {"com.tencent.wework", "企业微信"},
    {"com.tencent.qqmail", "QQ邮箱"},
    {"com.tencent.qqmusic", "QQ音乐"},
    {"com.tencent.qqlive", "腾讯视频"},
    {"com.tencent.news", "腾讯新闻"},
    {"com.tencent.mtt", "QQ浏览器"},
    {"com.tencent.qqpimsecure", "腾讯手机管家"},
    {"com.tencent.android.qqdownloader", "应用宝"},
    {"com.tencent.tmgp.sgame", "王者荣耀"},
    {"com.tencent.tmgp.pubgmhd", "和平精英"},
    {"com.tencent.lolm", "英雄联盟手游"},
    {"com.tencent.karaoke", "全民K歌"},
    {"com.tencent.weishi", "微视"},
    {"com.tencent.wetype", "微信输入法"},
    {"com.tencent.docs", "腾讯文档"},
    {"com.tencent.wemeet.app", "腾讯会议"},
    {"com.eg.android.AlipayGphone", "支付宝"},
    {"com.alibaba.android.rimet", "钉钉"},
    {"com.taobao.taobao", "淘宝"},
    {"com.tmall.wireless", "天猫"},
    {"com.taobao.idlefish", "闲鱼"},
    {"com.alibaba.wireless", "1688"},
    {"com.taobao.trip", "飞猪"},
    {"com.jingdong.app.mall", "京东"},
    {"com.xunmeng.pinduoduo", "拼多多"},
    {"com.achievo.vipshop", "唯品会"},
    {"com.sankuai.meituan", "美团"},
    {"com.sankuai.meituan.takeoutnew", "美团外卖"},
    {"com.dianping.v1", "大众点评"},
    {"me.ele", "饿了么"},
    {"com.xingin.xhs", "小红书"},
    {"com.ss.android.ugc.aweme", "抖音"},
    {"com.ss.android.ugc.aweme.lite", "抖音极速版"},
    {"com.ss.android.ugc.live", "抖音火山版"},
    {"com.ss.android.article.news", "今日头条"},
    {"com.ss.android.article.lite", "今日头条极速版"},
    {"com.ss.android.article.video", "西瓜视频"},
    {"com.ss.android.lark", "飞书"},
    {"com.smile.gifmaker", "快手"},
    {"com.kuaishou.nebula", "快手极速版"},
    {"tv.danmaku.bili", "哔哩哔哩"},
    {"com.duowan.kiwi", "虎牙直播"},
    {"air.tv.douyu.android", "斗鱼"},
    {"com.zhihu.android", "知乎"},
    {"com.sina.weibo", "微博"},
    {"com.netease.cloudmusic", "网易云音乐"},
    {"com.netease.newsreader.activity", "网易新闻"},
    {"com.netease.mail", "网易邮箱"},
    {"com.ximalaya.ting.android", "喜马拉雅"},
    {"com.qiyi.video", "爱奇艺"},
    {"com.youku.phone", "优酷"},
    {"com.hunantv.imgo.activity", "芒果TV"},
    {"com.sohu.sohuvideo", "搜狐视频"},
    {"cn.wps.moffice_eng", "WPS Office"},
    {"com.youdao.dict", "有道词典"},
    {"com.eusoft.eudic", "欧路词典"},
    {"com.evernote", "印象笔记"},
    {"com.unionpay", "云闪付"},
    {"com.icbc", "工商银行"},
    {"com.chinamworld.main", "建设银行"},
    {"com.android.bankabc", "农业银行"},
    {"com.bankcomm.Bankcomm", "交通银行"},
    {"cmb.pb", "招商银行"},
    {"com.UCMobile", "UC浏览器"},
    {"com.baidu.searchbox", "百度"},
    {"com.baidu.BaiduMap", "百度地图"},
    {"com.baidu.netdisk", "百度网盘"},
    {"com.baidu.input", "百度输入法"},
    {"com.autonavi.minimap", "高德地图"},
    {"com.sdu.didi.psnger", "滴滴出行"},
    {"com.MobileTicket", "铁路12306"},
    {"com.ctrip.hmobile", "携程旅行"},
    {"com.Qunar", "去哪儿旅行"},
    {"com.hexin.plat.android", "同花顺"},
    {"com.eastmoney.android.berlin", "东方财富"},
    {"com.xueqiu.android", "雪球"},
    {"com.sohu.inputmethod.sogou", "搜狗输入法"},
    {"com.iflytek.inputmethod", "讯飞输入法"},
    {"com.kugou.android", "酷狗音乐"},
    {"cn.kuwo.player", "酷我音乐"},
    {"com.luna.music", "汽水音乐"},
    {"com.xiaomi.market", "小米应用商店"},
    {"com.mi.globalbrowser", "小米浏览器"},
    {"com.android.chrome", "Chrome"},
    {"com.android.vending", "Google Play"},
    {"com.google.android.gms", "Google 服务框架"},
    {"com.termux", "Termux"},
    {"bin.mt.plus", "MT管理器"},
    {"com.estrongs.android.pop", "ES文件浏览器"},
    {"com.larus.nova", "豆包"},
    {"com.deepseek.chat", "DeepSeek"},
    {"org.telegram.messenger", "Telegram"},
    {"com.zhiliaoapp.musically", "TikTok"},
    {"com.whatsapp", "WhatsApp"},
    {"com.facebook.katana", "Facebook"},
    {"com.instagram.android", "Instagram"},
    {"com.microsoft.office.officehubrow", "Microsoft 365"},
    {"com.adobe.reader", "Adobe Acrobat"},
    {"com.spotify.music", "Spotify"},
    {"com.github.android", "GitHub"},
};

QHash<QString, QString> buildNameTable()
{
    QHash<QString, QString> table;
    for (const NameRow &r : kNames)
        table.insert(QString::fromLatin1(r.pkg), QString::fromUtf8(r.name));
    return table;
}

} // namespace

QString AppMeta::displayName(const QString &pkg)
{
    static const QHash<QString, QString> table = buildNameTable();
    return table.value(pkg);
}

QString AppMeta::cacheRoot()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty())
        base = QCoreApplication::applicationDirPath() + QStringLiteral("/appmeta");
    return base + QStringLiteral("/appmeta");
}

static QString iconsDir()
{
    return AppMeta::cacheRoot() + QStringLiteral("/icons");
}

static QString sigTag(const QString &sig)
{
    if (sig.isEmpty())
        return QStringLiteral("latest");
    return QString::fromLatin1(QCryptographicHash::hash(sig.toUtf8(), QCryptographicHash::Sha1)
                                   .toHex().left(12));
}

QString AppMeta::iconFileFor(const QString &pkg, const QString &sig)
{
    return iconsDir() + QLatin1Char('/') + safeSegment(pkg) + QLatin1Char('_') + sigTag(sig)
           + QStringLiteral(".png");
}

// 全局图标库「每个包最近一次用的签名」索引，内存缓存一份，避免每次刷新都读盘
static QHash<QString, QString> &iconIndex()
{
    static QHash<QString, QString> idx;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        QFile f(iconsDir() + QStringLiteral("/index.json"));
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
            if (doc.isObject()) {
                const QJsonObject obj = doc.object();
                for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
                    idx.insert(it.key(), it.value().toString());
            }
        }
    }
    return idx;
}

static void saveIconIndex()
{
    QDir().mkpath(iconsDir());
    QJsonObject obj;
    const QHash<QString, QString> &idx = iconIndex();
    for (auto it = idx.constBegin(); it != idx.constEnd(); ++it)
        obj.insert(it.key(), it.value());
    QSaveFile f(iconsDir() + QStringLiteral("/index.json"));
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    f.commit();
}

bool AppMeta::hasIconFor(const QString &pkg, const QString &sig)
{
    if (pkg.isEmpty())
        return false;
    if (sig.isEmpty()) {
        const QString last = iconIndex().value(pkg);
        return !last.isEmpty() && QFileInfo::exists(iconFileFor(pkg, last));
    }
    return QFileInfo::exists(iconFileFor(pkg, sig));
}

static QString missFileFor(const QString &pkg, const QString &sig)
{
    return iconsDir() + QLatin1Char('/') + safeSegment(pkg) + QLatin1Char('_') + sigTag(sig)
           + QStringLiteral(".none");
}

bool AppMeta::isIconKnown(const QString &pkg, const QString &sig)
{
    if (hasIconFor(pkg, sig))
        return true;
    const QFileInfo miss(missFileFor(pkg, sig));
    return miss.exists() && miss.lastModified().isValid()
           && miss.lastModified().daysTo(QDateTime::currentDateTime()) < 7;
}

void AppMeta::markIconMissing(const QString &pkg, const QString &sig)
{
    if (pkg.isEmpty())
        return;
    QDir().mkpath(iconsDir());
    QFile f(missFileFor(pkg, sig));
    if (f.open(QIODevice::WriteOnly))
        f.close();
}

QImage AppMeta::cachedIconFor(const QString &pkg, const QString &sig)
{
    if (pkg.isEmpty())
        return {};
    QStringList tries;
    if (!sig.isEmpty()) {
        tries << sig;
        const QString last = iconIndex().value(pkg);
        if (!last.isEmpty() && last != sig)
            tries << last;
    } else {
        const QString last = iconIndex().value(pkg);
        if (!last.isEmpty())
            tries << last;
        tries << QStringLiteral("latest");
    }
    for (const QString &s : tries) {
        const QString path = iconFileFor(pkg, s);
        if (!QFileInfo::exists(path))
            continue;
        QImage img;
        if (img.load(path))
            return img;
    }
    return {};
}

QString AppMeta::saveIconFor(const QString &pkg, const QString &sig, const QImage &img)
{
    if (pkg.isEmpty() || img.isNull())
        return {};
    const QString path = iconFileFor(pkg, sig);
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (!img.save(path, "PNG"))
        return {};
    const QString tag = sig.isEmpty() ? QStringLiteral("latest") : sig;
    if (iconIndex().value(pkg) != tag) {
        iconIndex().insert(pkg, tag);
        saveIconIndex();
    }
    return path;
}

QImage AppMeta::legacyCachedIcon(const QString &serialOrKey, const QString &pkg)
{
    if (serialOrKey.isEmpty() || pkg.isEmpty())
        return {};
    const QString path = cacheRoot() + QLatin1Char('/') + safeSegment(serialOrKey)
                         + QLatin1Char('/') + safeSegment(pkg) + QStringLiteral(".png");
    if (!QFileInfo::exists(path))
        return {};
    QImage img;
    img.load(path);
    return img;
}

QByteArray AppMeta::inflateRaw(const QByteArray &deflated, int expectedSize)
{
    if (deflated.isEmpty())
        return {};

    z_stream s;
    std::memset(&s, 0, sizeof(s));
    if (inflateInit2(&s, -MAX_WBITS) != Z_OK)
        return {};

    s.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(deflated.constData()));
    s.avail_in = uInt(deflated.size());

    QByteArray out;
    const int startSize = expectedSize > 0 ? qBound(4096, expectedSize, 8 * 1024 * 1024)
                                           : qMax(4096, deflated.size() * 3);
    out.resize(startSize);

    int used = 0;
    s.next_out = reinterpret_cast<Bytef *>(out.data());
    s.avail_out = uInt(out.size());

    int rc = Z_OK;
    for (int guard = 0; guard < 128; ++guard) {
        rc = inflate(&s, Z_NO_FLUSH);
        if (rc == Z_STREAM_END)
            break;
        if (rc != Z_OK && rc != Z_BUF_ERROR)
            break;
        if (s.avail_out == 0) {
            used = int(s.total_out);
            out.resize(out.size() * 2);
            s.next_out = reinterpret_cast<Bytef *>(out.data() + used);
            s.avail_out = uInt(out.size() - used);
            continue;
        }
        if (rc == Z_BUF_ERROR || s.avail_in == 0)
            break;
    }

    const int produced = int(s.total_out);
    inflateEnd(&s);
    if (rc != Z_STREAM_END || produced <= 0)
        return {};
    out.resize(produced);
    return out;
}

QImage AppMeta::iconFromApkFile(const QString &apkPath)
{
    QFile f(apkPath);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const qint64 size = f.size();
    if (size < 1024)
        return {};

    const qint64 tailLen = qMin<qint64>(size, 2400000);
    if (!f.seek(size - tailLen))
        return {};
    const QByteArray tail = f.read(tailLen);
    const QList<AppIconCandidate> cands = listCandidates(tail, 8);
    if (cands.isEmpty())
        return {};

    QImage best;
    int bestScore = -1;
    QString bestName;
    QImage shapePick;
    for (const AppIconCandidate &c : cands) {
        if (!f.seek(c.local))
            continue;
        const QByteArray chunk = f.read(int(c.csize) + 4096);
        int method = c.method;
        const QByteArray data = dataAtLocal(chunk, c.csize, &method);
        if (data.isEmpty())
            continue;
        const QByteArray raw = method == 0 ? data : inflateRaw(data, int(c.usize));
        if (raw.isEmpty())
            continue;
        QImage img;
        if (!img.loadFromData(raw) || img.isNull())
            continue;
        const int s = imageScore(img, c.name);
        if (s > bestScore) {
            bestScore = s;
            bestName = c.name;
            best = img;
        }
        if (shapePick.isNull() && acceptedShape(img, c.name))
            shapePick = img;
        if (bestScore >= 90)
            break;
    }
    if (acceptedScore(bestScore, bestName))
        return best;
    return shapePick;
}

// ---------------------------------------------------------------------------
// AppIconFetcher
// ---------------------------------------------------------------------------
// Qt 官方构建不带 WebP 解码插件；现在大量 APK 的启动图标是 .webp，
// 这里用 Windows 自带的 WIC 解码兜底（系统装了 WebP 图像扩展即可）。
static QImage decodeImageBytes(const QByteArray &data)
{
    QImage img;
    if (data.isEmpty())
        return img;
    if (img.loadFromData(data) && !img.isNull())
        return img;

    const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(hrInit);
    IWICImagingFactory *factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory)))
        || !factory) {
        if (needUninit)
            CoUninitialize();
        return QImage();
    }
    IWICStream *stream = nullptr;
    if (SUCCEEDED(factory->CreateStream(&stream))) {
        if (SUCCEEDED(stream->InitializeFromMemory(
                reinterpret_cast<BYTE *>(const_cast<char *>(data.constData())),
                DWORD(data.size())))) {
            IWICBitmapDecoder *dec = nullptr;
            if (SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr,
                                                           WICDecodeMetadataCacheOnLoad, &dec))) {
                IWICBitmapFrameDecode *frame = nullptr;
                if (SUCCEEDED(dec->GetFrame(0, &frame))) {
                    IWICFormatConverter *conv = nullptr;
                    if (SUCCEEDED(factory->CreateFormatConverter(&conv))) {
                        if (SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppBGRA,
                                                       WICBitmapDitherTypeNone, nullptr, 0.0,
                                                       WICBitmapPaletteTypeCustom))) {
                            UINT w = 0, h = 0;
                            conv->GetSize(&w, &h);
                            if (w > 0 && h > 0 && w <= 2048 && h <= 2048) {
                                QImage out(int(w), int(h), QImage::Format_ARGB32);
                                if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, w * h * 4,
                                                               out.bits()))) {
                                    img = out;
                                }
                            }
                        }
                        conv->Release();
                    }
                    frame->Release();
                }
                dec->Release();
            }
        }
        stream->Release();
    }
    factory->Release();
    if (needUninit)
        CoUninitialize();
    return img;
}

AppIconFetcher::AppIconFetcher(AdbManager *adb, QObject *parent)
    : QObject(parent)
    , m_adb(adb)
{
}

void AppIconFetcher::start(const QString &serial, const QStringList &pkgs,
                           const QHash<QString, QString> &signatures)
{
    cancel();
    if (serial.isEmpty() || pkgs.isEmpty())
        return;

    m_serial = serial;
    m_signatures = signatures;
    m_queue = pkgs;
    m_total = pkgs.size();
    m_done = 0;
    m_ok = 0;
    m_failed = 0;
    m_cancelled = false;
    m_busy = true;
    next();
}

void AppIconFetcher::cancel()
{
    m_cancelled = true;
    m_busy = false;
    m_queue.clear();
}

void AppIconFetcher::next()
{
    if (m_cancelled)
        return;
    if (m_queue.isEmpty()) {
        m_busy = false;
        emit finished(m_ok, m_failed);
        return;
    }

    m_pkg = m_queue.takeFirst();
    const QString sig = m_signatures.value(m_pkg);
    if (AppMeta::isIconKnown(m_pkg, sig)) {
        ++m_done;
        ++m_ok;
        emit iconReady(m_pkg);
        emit oneDone(m_pkg, true);
        emit progress(m_done, m_total, m_pkg);
        QTimer::singleShot(0, this, &AppIconFetcher::next);
        return;
    }
    emit progress(m_done, m_total, m_pkg);
    stepPath();
}

void AppIconFetcher::stepPath()
{
    m_stage = QStringLiteral("path");
    m_labelRes = 0;
    // 一次 shell 同时取 APK 路径和大小，少一次 adb 往返
    const QString cmd = QStringLiteral(
        "p=$(pm path '%1' | head -1 | cut -d: -f2); echo \"$p\"; stat -c %s \"$p\" 2>/dev/null")
        .arg(m_pkg);
    m_adb->shell(m_serial, cmd,
                 [this](bool ok, const QByteArray &out, const QByteArray &) {
                     if (m_cancelled)
                         return;
                     if (!ok) {
                         finishOne(false);
                         return;
                     }
                     const QStringList lines =
                         QString::fromUtf8(out).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                     m_apkPath.clear();
                     m_fileSize = 0;
                     for (const QString &raw : lines) {
                         const QString line = raw.trimmed();
                         if (m_apkPath.isEmpty() && line.startsWith(QLatin1Char('/'))) {
                             m_apkPath = line;
                         } else if (m_fileSize == 0 && !line.isEmpty()) {
                             bool isNum = false;
                             const qint64 v = line.toLongLong(&isNum);
                             if (isNum)
                                 m_fileSize = v;
                         }
                     }
                     if (m_apkPath.isEmpty() || m_fileSize <= 1024) {
                         finishOne(false);
                         return;
                     }
                     stepTail();
                 },
                 15000);
}

void AppIconFetcher::stepSize()
{
    stepTail();
}

// 按资源表里给出的路径在 ZIP 中央目录里找条目：先精确匹配，再尝试补全扩展名/前缀
static bool findEntryByPath(const QList<ApkRes::ZipEntry> &entries, const QString &rawPath,
                            ApkRes::ZipEntry *out)
{
    QString path = rawPath;
    while (path.startsWith(QLatin1Char('/')))
        path.remove(0, 1);
    if (path.isEmpty())
        return false;
    for (const ApkRes::ZipEntry &ze : entries) {
        if (ze.name == path) {
            *out = ze;
            return true;
        }
    }
    static const char *exts[] = {".png", ".webp", ".jpg", ".jpeg", ".xml"};
    for (const char *ext : exts) {
        const QString full = path + QLatin1String(ext);
        for (const ApkRes::ZipEntry &ze : entries) {
            if (ze.name == full) {
                *out = ze;
                return true;
            }
        }
    }
    // 少数 APK 资源表里省略了扩展名（如 res/KS6，实际条目 res/KS6.webp）
    const QString prefix = path + QLatin1Char('.');
    for (const ApkRes::ZipEntry &ze : entries) {
        if (ze.name.startsWith(prefix)) {
            *out = ze;
            return true;
        }
    }
    return false;
}

void AppIconFetcher::stepTail()
{
    m_stage = QStringLiteral("tail");
    // 先读文件末尾 64KB 的 EOCD，按中央目录真实大小决定要读多少尾部，
    // 小 APK 少传数据（更快），超大 APK 的中央目录（几万个条目）也不会被截断
    const qint64 probe = qMin<qint64>(m_fileSize, 65536);
    const QString cmd = QStringLiteral("tail -c %1 '%2'").arg(probe).arg(m_apkPath);
    auto takeTail = [this](const QByteArray &tail) {
        if (m_cancelled)
            return;
        if (tail.size() < 256) {
            finishOne(false);
            return;
        }
        m_tail = tail;
        m_entries = ApkRes::listZip(m_tail);
        m_manifestEntry = ApkRes::ZipEntry();
        m_arscEntry = ApkRes::ZipEntry();
        for (const ApkRes::ZipEntry &e : std::as_const(m_entries)) {
            if (e.name == QLatin1String("AndroidManifest.xml"))
                m_manifestEntry = e;
            else if (e.name == QLatin1String("resources.arsc"))
                m_arscEntry = e;
        }
        if (m_manifestEntry.name.isEmpty() || m_arscEntry.name.isEmpty()) {
            finishOne(false);
            return;
        }
        m_rasters.clear();
        m_bgColor = 0;
        m_hasBgColor = false;
        stepManifest();
    };

    m_adb->run({QStringLiteral("-s"), m_serial, QStringLiteral("exec-out"), cmd},
               [this, probe, takeTail](bool ok, const QByteArray &out, const QByteArray &) {
                   if (m_cancelled)
                       return;
                   if (!ok || out.size() < 128) {
                       finishOne(false);
                       return;
                   }
                   int eocd = -1;
                   for (int i = out.size() - 22; i >= 0 && i >= out.size() - 65557; --i) {
                       const uchar *q = reinterpret_cast<const uchar *>(out.constData() + i);
                       if (q[0] == 0x50 && q[1] == 0x4b && q[2] == 5 && q[3] == 6) {
                           eocd = i;
                           break;
                       }
                   }
                   qint64 cdSize = 0;
                   if (eocd >= 0) {
                       const uchar *p = reinterpret_cast<const uchar *>(out.constData() + eocd);
                       cdSize = qint64(p[12]) | (qint64(p[13]) << 8) | (qint64(p[14]) << 16)
                                | (qint64(p[15]) << 24);
                   }
                   const qint64 want = qMin<qint64>(m_fileSize,
                                                    cdSize > 0 ? cdSize + 70000 : 4000000);
                   if (want <= probe || out.size() >= want) {
                       takeTail(out);
                       return;
                   }
                   const QString cmd2 = QStringLiteral("tail -c %1 '%2'").arg(want).arg(m_apkPath);
                   m_adb->run({QStringLiteral("-s"), m_serial, QStringLiteral("exec-out"), cmd2},
                              [this, takeTail](bool ok2, const QByteArray &out2, const QByteArray &) {
                                  if (m_cancelled)
                                      return;
                                  if (!ok2) {
                                      finishOne(false);
                                      return;
                                  }
                                  takeTail(out2);
                              },
                              30000);
               },
               30000);
}

// 按中央目录里的 local 偏移读一个 ZIP 条目，并解压成原始字节
void AppIconFetcher::readEntry(const ApkRes::ZipEntry &e,
                               const std::function<void(bool, QByteArray)> &cb)
{
    if (m_cancelled)
        return;
    const quint32 need = e.csize + 4096u;
    const QString cmd = QStringLiteral("tail -c +%1 '%2' | head -c %3")
                            .arg(quint64(e.local) + 1)
                            .arg(m_apkPath)
                            .arg(need);
    m_adb->run({QStringLiteral("-s"), m_serial, QStringLiteral("exec-out"), cmd},
               [this, e, cb](bool ok, const QByteArray &out, const QByteArray &) {
                   if (m_cancelled)
                       return;
                   if (!ok) {
                       cb(false, {});
                       return;
                   }
                   int method = e.method;
                   const QByteArray raw = ApkRes::rawPayload(out, e, &method);
                   if (raw.isEmpty()) {
                       cb(false, {});
                       return;
                   }
                   QByteArray data = method == 0 ? raw : ApkRes::inflateRaw(raw, int(e.usize));
                   cb(!data.isEmpty(), data);
               },
               60000);
}

void AppIconFetcher::stepManifest()
{
    m_stage = QStringLiteral("manifest");
    readEntry(m_manifestEntry, [this](bool ok, QByteArray data) {
        if (m_cancelled)
            return;
        if (!ok) {
            finishOne(false);
            return;
        }
        m_iconRes = ApkRes::manifestIcon(data);
        m_labelRes = ApkRes::manifestLabel(data);
        if (m_iconRes == 0 && m_labelRes == 0) {
            finishOne(false);
            return;
        }
        stepArsc();
    });
}

void AppIconFetcher::stepArsc()
{
    m_stage = QStringLiteral("arsc");
    readEntry(m_arscEntry, [this](bool ok, QByteArray data) {
        if (m_cancelled)
            return;
        if (!ok) {
            finishOne(false);
            return;
        }
        m_arsc = data;
        // 顺带把应用显示名读出来（已经下载了资源表，不额外花流量）
        if (m_labelRes != 0) {
            const QString label = ApkRes::stringForId(m_arsc, m_labelRes);
            if (!label.isEmpty() && label.size() <= 40) {
                AppMeta::saveLabel(m_pkg, label);
                emit labelReady(m_pkg, label);
            } else {
                AppMeta::saveLabel(m_pkg, QString());
            }
        }
        if (m_iconRes == 0) {
            finishOne(false);
            return;
        }
        const QStringList paths = ApkRes::pathsForId(m_arsc, m_iconRes);
        QStringList xmlPaths;
        for (const QString &raw : paths) {
            ApkRes::ZipEntry found;
            if (!findEntryByPath(m_entries, raw, &found))
                continue;
            const QString low = found.name.toLower();
            if (low.endsWith(QLatin1String(".xml"))) {
                xmlPaths << found.name;
            } else {
                // 少数加固包条目没有扩展名（如 res/KS6），同样当图片去解码试试
                m_rasters.append({found.name, found});
            }
        }
        if (!m_rasters.isEmpty()) {
            // 多个密度里挑解压后最大的那张（最清晰的启动图标）
            auto best = std::max_element(
                m_rasters.begin(), m_rasters.end(),
                [](const QPair<QString, ApkRes::ZipEntry> &a,
                   const QPair<QString, ApkRes::ZipEntry> &b) {
                    return a.second.usize < b.second.usize;
                });
            const ApkRes::ZipEntry ze = best->second;
            readEntry(ze, [this](bool ok2, QByteArray imgData) {
                if (m_cancelled)
                    return;
                if (!ok2) {
                    finishOne(false);
                    return;
                }
                QImage img = decodeImageBytes(imgData);
                saveDone(img);
            });
            return;
        }
        if (xmlPaths.isEmpty()) {
            finishOne(false);
            return;
        }
        // adaptive-icon / layer-list XML：解析里面的 drawable 引用与颜色
        ApkRes::ZipEntry xmlEntry;
        bool hasXml = false;
        for (const ApkRes::ZipEntry &ze : std::as_const(m_entries)) {
            if (ze.name == xmlPaths.first()) {
                xmlEntry = ze;
                hasXml = true;
                break;
            }
        }
        if (!hasXml) {
            finishOne(false);
            return;
        }
        readEntry(xmlEntry, [this](bool ok2, QByteArray xmlData) {
            if (m_cancelled)
                return;
            if (!ok2) {
                finishOne(false);
                return;
            }
            stepAdaptive(xmlData);
        });
    });
}

// 处理 adaptive-icon 等 XML 的引用：找出前景/背景位图与背景色并合成
void AppIconFetcher::stepAdaptive(const QByteArray &xml)
{
    m_stage = QStringLiteral("adaptive");
    const QList<ApkRes::XmlRef> refs = ApkRes::xmlRefs(xml);
    QList<QPair<QString, ApkRes::ZipEntry>> imgs;
    for (const ApkRes::XmlRef &r : refs) {
        if (r.isColor) {
            if (!m_hasBgColor) {
                m_bgColor = r.color;
                m_hasBgColor = true;
            }
            continue;
        }
        const QStringList ps = ApkRes::pathsForId(m_arsc, r.ref);
        for (const QString &raw : ps) {
            ApkRes::ZipEntry ze;
            if (!findEntryByPath(m_entries, raw, &ze))
                continue;
            const QString low = ze.name.toLower();
            if (low.endsWith(QLatin1String(".xml")))
                continue;
            imgs.append({ze.name, ze});
        }
    }
    if (imgs.isEmpty()) {
        finishOne(false);
        return;
    }
    // 自适应图标 XML 通常先写 background 再写 foreground：取最后一张当主体
    const bool two = imgs.size() >= 2;
    const ApkRes::ZipEntry fgEntry = imgs.last().second;
    const ApkRes::ZipEntry bgEntry = two ? imgs.first().second : ApkRes::ZipEntry();
    readEntry(fgEntry, [this, bgEntry, two](bool okFg, QByteArray fgData) {
        if (m_cancelled)
            return;
        if (!okFg) {
            finishOne(false);
            return;
        }
        QImage fg = decodeImageBytes(fgData);
        if (fg.isNull()) {
            finishOne(false);
            return;
        }
        auto compose = [this, fg](const QImage &bg) {
            QImage out;
            if (bg.isNull() && !m_hasBgColor) {
                out = fg;
            } else {
                out = QImage(fg.size(), QImage::Format_ARGB32_Premultiplied);
                out.fill(Qt::transparent);
                QPainter p(&out);
                p.setRenderHint(QPainter::SmoothPixmapTransform, true);
                if (!bg.isNull()) {
                    p.drawImage(QRect(0, 0, out.width(), out.height()),
                                bg.scaled(out.size(), Qt::KeepAspectRatioByExpanding,
                                          Qt::SmoothTransformation));
                    p.drawImage(0, 0, fg);
                } else {
                    p.fillRect(out.rect(), QColor::fromRgba(QRgb(m_bgColor)));
                    // 前景图自带 108dp 安全区留白，放大一点让主体铺满
                    const qreal s = 1.32;
                    const QSizeF fs(fg.width() * s, fg.height() * s);
                    p.drawImage(QRectF((out.width() - fs.width()) / 2.0,
                                       (out.height() - fs.height()) / 2.0, fs.width(),
                                       fs.height()),
                                fg);
                }
                p.end();
            }
            saveDone(out);
        };
        if (!two) {
            compose(QImage());
            return;
        }
        readEntry(bgEntry, [this, compose](bool okBg, QByteArray bgData) {
            if (m_cancelled)
                return;
            QImage bg;
            if (okBg)
                bg = decodeImageBytes(bgData);
            compose(bg);
        });
    });
}

void AppIconFetcher::saveDone(const QImage &img)
{
    if (m_cancelled)
        return;
    bool ok = !img.isNull() && img.width() >= 24 && img.height() >= 24
              && !AppMeta::saveIconFor(m_pkg, m_signatures.value(m_pkg), img).isEmpty();
    if (ok)
        emit iconReady(m_pkg);
    finishOne(ok);
}

void AppIconFetcher::stepEntry()
{
    stepTail();
}

void AppIconFetcher::finishOne(bool ok)
{
    ++m_done;
    if (ok)
        ++m_ok;
    else {
        ++m_failed;
        qWarning("[icon] fail %s stage=%s size=%lld entries=%d", qUtf8Printable(m_pkg),
                 qUtf8Printable(m_stage), (long long)m_fileSize, int(m_entries.size()));
        // 记下来：这个版本确实提取不到图标，7 天内不再反复抓（避免每次连接都扫一遍系统包）
        AppMeta::markIconMissing(m_pkg, m_signatures.value(m_pkg));
    }
    emit oneDone(m_pkg, ok);
    emit progress(m_done, m_total, m_pkg);
    QTimer::singleShot(0, this, &AppIconFetcher::next);
}

// ---------------------------------------------------------------------------
// 应用名称：从手机 APK 的 Manifest + 资源表读取（优先中文），按包名缓存到 labels.json
// ---------------------------------------------------------------------------
static QHash<QString, QString> &labelIndex()
{
    static QHash<QString, QString> idx;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        QFile f(AppMeta::cacheRoot() + QStringLiteral("/labels.json"));
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
            if (doc.isObject()) {
                const QJsonObject obj = doc.object();
                for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
                    idx.insert(it.key(), it.value().toString());
            }
        }
    }
    return idx;
}

bool AppMeta::hasLabelEntry(const QString &pkg)
{
    return labelIndex().contains(pkg);
}

QString AppMeta::cachedLabel(const QString &pkg)
{
    return labelIndex().value(pkg);
}

void AppMeta::saveLabel(const QString &pkg, const QString &label)
{
    if (pkg.isEmpty())
        return;
    labelIndex().insert(pkg, label);
    QDir().mkpath(AppMeta::cacheRoot());
    QJsonObject obj;
    for (auto it = labelIndex().constBegin(); it != labelIndex().constEnd(); ++it)
        obj.insert(it.key(), it.value());
    QSaveFile f(AppMeta::cacheRoot() + QStringLiteral("/labels.json"));
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    f.commit();
}

AppLabelFetcher::AppLabelFetcher(AdbManager *adb, QObject *parent)
    : QObject(parent)
    , m_adb(adb)
{
}

void AppLabelFetcher::start(const QString &serial, const QStringList &pkgs)
{
    cancel();
    if (serial.isEmpty() || pkgs.isEmpty())
        return;
    m_serial = serial;
    m_queue = pkgs;
    m_cancelled = false;
    m_busy = true;
    next();
}

void AppLabelFetcher::cancel()
{
    m_cancelled = true;
    m_busy = false;
    m_queue.clear();
}

void AppLabelFetcher::next()
{
    if (m_cancelled)
        return;
    if (m_queue.isEmpty()) {
        m_busy = false;
        emit finished();
        return;
    }
    m_pkg = m_queue.takeFirst();
    const QString cmd = QStringLiteral(
        "p=$(pm path '%1' | head -1 | cut -d: -f2); echo \"$p\"; stat -c %s \"$p\" 2>/dev/null")
        .arg(m_pkg);
    m_adb->shell(m_serial, cmd, [this](bool ok, const QByteArray &out, const QByteArray &) {
        if (m_cancelled)
            return;
        if (!ok) {
            finishOne();
            return;
        }
        const QStringList lines = QString::fromUtf8(out).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        m_apkPath.clear();
        m_fileSize = 0;
        for (const QString &raw : lines) {
            const QString line = raw.trimmed();
            if (m_apkPath.isEmpty() && line.startsWith(QLatin1Char('/'))) {
                m_apkPath = line;
            } else if (m_fileSize == 0 && !line.isEmpty()) {
                bool isNum = false;
                const qint64 v = line.toLongLong(&isNum);
                if (isNum)
                    m_fileSize = v;
            }
        }
        if (m_apkPath.isEmpty() || m_fileSize <= 1024) {
            finishOne();
            return;
        }
        const qint64 probe = qMin<qint64>(m_fileSize, 65536);
        const QString c1 = QStringLiteral("tail -c %1 '%2'").arg(probe).arg(m_apkPath);
        m_adb->run({QStringLiteral("-s"), m_serial, QStringLiteral("exec-out"), c1},
                   [this, probe](bool ok1, const QByteArray &o1, const QByteArray &) {
                       if (m_cancelled)
                           return;
                       if (!ok1 || o1.size() < 128) {
                           finishOne();
                           return;
                       }
                       int eocd = -1;
                       for (int i = o1.size() - 22; i >= 0 && i >= o1.size() - 65557; --i) {
                           const uchar *q = reinterpret_cast<const uchar *>(o1.constData() + i);
                           if (q[0] == 0x50 && q[1] == 0x4b && q[2] == 5 && q[3] == 6) {
                               eocd = i;
                               break;
                           }
                       }
                       qint64 cdSize = 0;
                       if (eocd >= 0) {
                           const uchar *p = reinterpret_cast<const uchar *>(o1.constData() + eocd);
                           cdSize = qint64(p[12]) | (qint64(p[13]) << 8) | (qint64(p[14]) << 16)
                                    | (qint64(p[15]) << 24);
                       }
                       const qint64 want = qMin<qint64>(m_fileSize,
                                                        cdSize > 0 ? cdSize + 70000 : 4000000);
                       if (want <= probe || o1.size() >= want) {
                           parseTail(o1);
                           return;
                       }
                       const QString c2 = QStringLiteral("tail -c %1 '%2'").arg(want).arg(m_apkPath);
                       m_adb->run({QStringLiteral("-s"), m_serial, QStringLiteral("exec-out"), c2},
                                  [this](bool ok2, const QByteArray &o2, const QByteArray &) {
                                      if (m_cancelled)
                                          return;
                                      if (!ok2) {
                                          finishOne();
                                          return;
                                      }
                                      parseTail(o2);
                                  },
                                  30000);
                   },
                   30000);
    }, 15000);
}

void AppLabelFetcher::parseTail(const QByteArray &tail)
{
    if (m_cancelled)
        return;
    m_entries = ApkRes::listZip(tail);
    m_manifestEntry = ApkRes::ZipEntry();
    m_arscEntry = ApkRes::ZipEntry();
    for (const ApkRes::ZipEntry &e : std::as_const(m_entries)) {
        if (e.name == QLatin1String("AndroidManifest.xml"))
            m_manifestEntry = e;
        else if (e.name == QLatin1String("resources.arsc"))
            m_arscEntry = e;
    }
    if (m_manifestEntry.name.isEmpty() || m_arscEntry.name.isEmpty()) {
        finishOne();
        return;
    }
    readEntry(m_manifestEntry, [this](bool ok, QByteArray manifest) {
        if (m_cancelled)
            return;
        if (!ok) {
            finishOne();
            return;
        }
        const quint32 labelRes = ApkRes::manifestLabel(manifest);
        if (labelRes == 0) {
            finishOne();
            return;
        }
        readEntry(m_arscEntry, [this, labelRes](bool ok2, QByteArray arsc) {
            if (m_cancelled)
                return;
            if (ok2) {
                const QString label = ApkRes::stringForId(arsc, labelRes);
                if (!label.isEmpty() && label.size() <= 40) {
                    AppMeta::saveLabel(m_pkg, label);
                    emit labelReady(m_pkg, label);
                } else {
                    AppMeta::saveLabel(m_pkg, QString());
                }
            }
            finishOne();
        });
    });
}

void AppLabelFetcher::readEntry(const ApkRes::ZipEntry &e,
                                const std::function<void(bool, QByteArray)> &cb)
{
    if (m_cancelled)
        return;
    const quint32 need = e.csize + 4096u;
    const QString cmd = QStringLiteral("tail -c +%1 '%2' | head -c %3")
                            .arg(quint64(e.local) + 1)
                            .arg(m_apkPath)
                            .arg(need);
    m_adb->run({QStringLiteral("-s"), m_serial, QStringLiteral("exec-out"), cmd},
               [this, e, cb](bool ok, const QByteArray &out, const QByteArray &) {
                   if (m_cancelled)
                       return;
                   if (!ok) {
                       cb(false, {});
                       return;
                   }
                   int method = e.method;
                   const QByteArray raw = ApkRes::rawPayload(out, e, &method);
                   if (raw.isEmpty()) {
                       cb(false, {});
                       return;
                   }
                   const QByteArray data = method == 0 ? raw : ApkRes::inflateRaw(raw, int(e.usize));
                   cb(!data.isEmpty(), data);
               },
               60000);
}

void AppLabelFetcher::finishOne()
{
    if (m_cancelled)
        return;
    emit oneDone(m_pkg);
    QTimer::singleShot(0, this, &AppLabelFetcher::next);
}
