#include "ApkRes.h"

#include <QHash>
#include <QVector>
#include <QtZlib/zlib.h>

namespace ApkRes {
namespace {

inline quint16 u16(const QByteArray &b, int o)
{
    if (o < 0 || o + 2 > b.size())
        return 0;
    const uchar *p = reinterpret_cast<const uchar *>(b.constData() + o);
    return quint16(p[0]) | (quint16(p[1]) << 8);
}
inline quint32 u32(const QByteArray &b, int o)
{
    if (o < 0 || o + 4 > b.size())
        return 0;
    const uchar *p = reinterpret_cast<const uchar *>(b.constData() + o);
    return quint32(p[0]) | (quint32(p[1]) << 8) | (quint32(p[2]) << 16) | (quint32(p[3]) << 24);
}
inline uchar byteAt(const QByteArray &b, int o)
{
    if (o < 0 || o >= b.size())
        return 0;
    return uchar(b.at(o));
}

// 二进制字符串池：按索引解码单个字符串
QString poolAt(const QByteArray &b, int chunkOff, quint32 idx)
{
    if (u16(b, chunkOff) != 0x0001)
        return {};
    const int hs = u16(b, chunkOff + 2);
    const quint32 strCount = u32(b, chunkOff + 8);
    const quint32 flags = u32(b, chunkOff + 16);
    const quint32 stringsStart = u32(b, chunkOff + 20);
    if (idx >= strCount)
        return {};
    const int offPos = chunkOff + hs + int(idx) * 4;
    if (offPos + 4 > b.size())
        return {};
    const quint32 soff = u32(b, offPos);
    int p = chunkOff + int(stringsStart) + int(soff);
    if (p < 0 || p >= b.size())
        return {};
    const bool utf8 = (flags & 0x100) != 0;
    if (utf8) {
        int len = byteAt(b, p++);
        if (len & 0x80) {
            len = ((len & 0x7f) << 8) | byteAt(b, p++);
        }
        int blen = byteAt(b, p++);
        if (blen & 0x80) {
            blen = ((blen & 0x7f) << 8) | byteAt(b, p++);
        }
        if (p + blen > b.size())
            blen = qMax(0, b.size() - p);
        return QString::fromUtf8(b.constData() + p, blen);
    }
    int len = u16(b, p);
    p += 2;
    if (len & 0x8000) {
        len = ((len & 0x7fff) << 16) | u16(b, p);
        p += 2;
    }
    const int bytes = len * 2;
    if (p + bytes > b.size())
        len = qMax(0, (b.size() - p) / 2);
    QString s = QString::fromUtf16(reinterpret_cast<const char16_t *>(b.constData() + p), len);
    return s;
}

QByteArray inflateRawLocal(const QByteArray &deflated, int expected)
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
    out.resize(qBound(4096, expected > 0 ? expected : deflated.size() * 4, 16 * 1024 * 1024));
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

struct Attr {
    int resId = 0;
    QString name;
    int dataType = 0;
    quint32 data = 0;
};

// 遍历二进制 XML 的所有 START_ELEMENT 回调；fn(name, attrs) 返回 false 停止
template <typename Fn>
void walkXml(const QByteArray &xml, Fn fn)
{
    if (xml.size() < 8 || u16(xml, 0) != 0x0003)
        return;
    int poolOff = -1;
    QVector<quint32> resMap;
    const int end = qMin(xml.size(), int(u32(xml, 4)));
    int off = u16(xml, 2);
    if (off < 8)
        off = 8;
    while (off + 8 <= end) {
        const quint16 type = u16(xml, off);
        const quint16 hs = u16(xml, off + 2);
        const quint32 cs = u32(xml, off + 4);
        if (cs < 8 || off + int(cs) > end)
            break;
        if (type == 0x0001) {
            poolOff = off;
        } else if (type == 0x0180) {
            resMap.clear();
            for (int p = off + hs; p + 4 <= off + int(cs); p += 4)
                resMap.append(u32(xml, p));
        } else if (type == 0x0102) {
            const quint32 nameIdx = u32(xml, off + 20);
            const QString name = poolOff >= 0 ? poolAt(xml, poolOff, nameIdx) : QString();
            const int attrStart = u16(xml, off + 24);
            const int attrSize = u16(xml, off + 26);
            const int attrCount = u16(xml, off + 28);
            QVector<Attr> attrs;
            int ap = off + 16 + attrStart;
            const int step = attrSize >= 20 ? attrSize : 20;
            for (int i = 0; i < attrCount && ap + 20 <= off + int(cs); ++i, ap += step) {
                Attr a;
                const quint32 aname = u32(xml, ap + 4);
                if (poolOff >= 0)
                    a.name = poolAt(xml, poolOff, aname);
                const int rid = int(u32(xml, ap + 8)); // rawValue 不用；下面按资源映射
                Q_UNUSED(rid);
                if (aname < quint32(resMap.size()))
                    a.resId = int(resMap.at(int(aname)));
                a.dataType = byteAt(xml, ap + 15);
                a.data = u32(xml, ap + 16);
                attrs.append(a);
            }
            if (!fn(name, attrs))
                return;
        }
        off += int(cs);
    }
}

QStringList pathsForIdRec(const QByteArray &arsc, quint32 resId, int depth)
{
    QStringList out;
    if (depth > 6 || arsc.size() < 12)
        return out;
    if (u16(arsc, 0) != 0x0002)
        return out;
    const int tableHeader = u16(arsc, 2);
    const int end = qMin(arsc.size(), int(u32(arsc, 4)));
    const quint32 pkgWant = (resId >> 24) & 0xff;
    const quint32 typeWant = (resId >> 16) & 0xff;
    const quint32 entryWant = resId & 0xffff;

    // 全局值字符串池（表头后第一个 chunk）
    int globalPool = tableHeader;
    if (u16(arsc, globalPool) != 0x0001)
        globalPool = -1;

    auto resolveEntryValue = [&](int typeChunk, quint16 entryIdx) -> bool {
        const uchar flags = byteAt(arsc, typeChunk + 9);
        const quint32 entryCount = u32(arsc, typeChunk + 12);
        const quint32 entriesStart = u32(arsc, typeChunk + 16);
        const int typeHeader = u16(arsc, typeChunk + 2);
        const int chunkEnd = typeChunk + int(u32(arsc, typeChunk + 4));
        int entryOff = -1;
        const int offArr = typeChunk + typeHeader;
        if (flags & 0x01) { // sparse: (uint16 idx, uint16 offset/4)
            for (quint32 i = 0; i < entryCount; ++i) {
                const int p = offArr + int(i) * 4;
                if (p + 4 > chunkEnd)
                    break;
                if (u16(arsc, p) == entryIdx) {
                    entryOff = int(u16(arsc, p + 2)) * 4;
                    break;
                }
            }
        } else if (entryIdx < entryCount) {
            if (flags & 0x02) { // offset16 ×4
                const quint16 v = u16(arsc, offArr + int(entryIdx) * 2);
                if (v != 0xffff)
                    entryOff = int(v) * 4;
            } else {
                const quint32 v = u32(arsc, offArr + int(entryIdx) * 4);
                if (v != 0xffffffffu)
                    entryOff = int(v);
            }
        }
        if (entryOff < 0)
            return false;
        const int e = typeChunk + int(entriesStart) + entryOff;
        if (e + 8 > chunkEnd)
            return false;
        const quint16 esize = u16(arsc, e);
        const quint16 eflags = u16(arsc, e + 2);
        int dtype = 0;
        quint32 data = 0;
        if (eflags & 0x0008) { // compact entry: key(2) flags(2) data(4)
            dtype = (eflags >> 8) & 0xff;
            data = u32(arsc, e + 4);
        } else {
            if (eflags & 0x0001) // complex (bag/map)：不是文件
                return false;
            const int v = e + int(esize);
            if (v + 8 > chunkEnd)
                return false;
            dtype = byteAt(arsc, v + 3);
            data = u32(arsc, v + 4);
        }
        if (dtype == 0x03) { // TYPE_STRING
            if (globalPool >= 0) {
                const QString s = poolAt(arsc, globalPool, data);
                if (!s.isEmpty()) {
                    out << s;
                    return true;
                }
            }
            return false;
        }
        if (dtype == 0x01 || dtype == 0x02 || dtype == 0x07) { // reference / attribute / dynamic ref
            if (data == resId)
                return false;
            const QStringList sub = pathsForIdRec(arsc, data, depth + 1);
            if (!sub.isEmpty()) {
                out << sub;
                return true;
            }
        }
        return false;
    };

    int off = tableHeader;
    while (off + 8 <= end) {
        const quint16 type = u16(arsc, off);
        const quint32 cs = u32(arsc, off + 4);
        if (cs < 8 || off + int(cs) > end)
            break;
        if (type == 0x0200) { // package
            const quint32 pkgId = u32(arsc, off + 8) & 0xff;
            if (pkgId == pkgWant) {
                const int pkgHeader = u16(arsc, off + 2);
                const int subEnd = off + int(cs);
                int sub = off + pkgHeader;
                while (sub + 8 <= subEnd) {
                    const quint16 st = u16(arsc, sub);
                    const quint32 scs = u32(arsc, sub + 4);
                    if (scs < 8 || sub + int(scs) > subEnd)
                        break;
                    if (st == 0x0201) {
                        const quint32 tid = u32(arsc, sub + 8) & 0xff;
                        if (tid == typeWant)
                            resolveEntryValue(sub, quint16(entryWant));
                    }
                    sub += int(scs);
                }
            }
        }
        off += int(cs);
    }
    out.removeDuplicates();
    return out;
}

} // namespace

QList<ZipEntry> listZip(const QByteArray &buf)
{
    QList<ZipEntry> out;
    const QByteArray sig = QByteArrayLiteral("PK\x01\x02");
    int from = 0;
    while (true) {
        const int p = buf.indexOf(sig, from);
        if (p < 0 || p + 46 > buf.size())
            break;
        from = p + 4;
        const quint16 nlen = u16(buf, p + 28);
        const quint16 elen = u16(buf, p + 30);
        const quint16 clen = u16(buf, p + 32);
        if (p + 46 + nlen + elen + clen > buf.size())
            continue;
        ZipEntry e;
        e.method = int(u16(buf, p + 10));
        e.csize = u32(buf, p + 20);
        e.usize = u32(buf, p + 24);
        e.local = u32(buf, p + 42);
        e.name = QString::fromUtf8(buf.constData() + p + 46, nlen);
        out.append(e);
    }
    return out;
}

QByteArray rawPayload(const QByteArray &chunk, const ZipEntry &e, int *method)
{
    const int m = u16(chunk, 8);
    const int nlen = u16(chunk, 26);
    const int elen = u16(chunk, 28);
    const int off = 30 + nlen + elen;
    if (off < 0 || chunk.size() < off + int(e.csize))
        return {};
    if (method)
        *method = m;
    return chunk.mid(off, int(e.csize));
}

quint32 manifestIcon(const QByteArray &manifest)
{
    quint32 found = 0;
    walkXml(manifest, [&](const QString &name, const QVector<Attr> &attrs) -> bool {
        if (name != QLatin1String("application"))
            return true;
        for (const Attr &a : attrs) {
            const bool isIcon = (a.resId == 0x01010002)
                                || (a.resId == 0 && a.name.compare(QLatin1String("icon"), Qt::CaseInsensitive) == 0);
            if (!isIcon)
                continue;
            if (a.dataType == 0x01 || a.dataType == 0x07) { // reference / dynamic reference
                found = a.data;
                return false;
            }
        }
        return true;
    });
    return found;
}

quint32 manifestLabel(const QByteArray &manifest)
{
    quint32 found = 0;
    walkXml(manifest, [&](const QString &name, const QVector<Attr> &attrs) -> bool {
        if (name != QLatin1String("application"))
            return true;
        for (const Attr &a : attrs) {
            const bool isLabel = (a.resId == 0x01010001)
                                 || (a.resId == 0 && a.name.compare(QLatin1String("label"), Qt::CaseInsensitive) == 0);
            if (!isLabel)
                continue;
            if (a.dataType == 0x01 || a.dataType == 0x07) {
                found = a.data;
                return false;
            }
        }
        return true;
    });
    return found;
}

// 单个配置下的字符串值解析（与 pathsForIdRec 相同的表遍历，但只取字符串）
static QString stringForIdRec(const QByteArray &arsc, quint32 resId, int depth);

QString stringForId(const QByteArray &arsc, quint32 resId)
{
    if (arsc.size() < 12 || u16(arsc, 0) != 0x0002)
        return {};
    const int tableHeader = u16(arsc, 2);
    const int end = qMin(arsc.size(), int(u32(arsc, 4)));
    const quint32 pkgWant = (resId >> 24) & 0xff;
    const quint32 typeWant = (resId >> 16) & 0xff;
    const quint32 entryWant = resId & 0xffff;
    int globalPool = tableHeader;
    if (u16(arsc, globalPool) != 0x0001)
        globalPool = -1;

    QString best;
    int bestScore = -1;
    int off = tableHeader;
    while (off + 8 <= end) {
        const quint16 type = u16(arsc, off);
        const quint32 cs = u32(arsc, off + 4);
        if (cs < 8 || off + int(cs) > end)
            break;
        if (type == 0x0200 && (u32(arsc, off + 8) & 0xff) == pkgWant) {
            const int pkgHeader = u16(arsc, off + 2);
            const int pkgEnd = off + int(cs);
            int sub = off + pkgHeader;
            while (sub + 8 <= pkgEnd) {
                const quint16 st = u16(arsc, sub);
                const quint32 scs = u32(arsc, sub + 4);
                if (scs < 8 || sub + int(scs) > pkgEnd)
                    break;
                if (st == 0x0201 && (u32(arsc, sub + 8) & 0xff) == typeWant) {
                    // 配置里的语言/国家：ResTable_config 位于 type chunk 头 +20
                    const int cfg = sub + 20;
                    const char l0 = char(byteAt(arsc, cfg + 8));
                    const char l1 = char(byteAt(arsc, cfg + 9));
                    const char c0 = char(byteAt(arsc, cfg + 10));
                    const char c1 = char(byteAt(arsc, cfg + 11));
                    int score = 1;
                    if (l0 == 'z' && l1 == 'h')
                        score = (c0 == 'C' && c1 == 'N') ? 3 : 2;
                    else if (l0 == 0 && l1 == 0)
                        score = 1;
                    else
                        score = 0;

                    const uchar flags = byteAt(arsc, sub + 9);
                    const quint32 entryCount = u32(arsc, sub + 12);
                    const quint32 entriesStart = u32(arsc, sub + 16);
                    const int typeHeader = u16(arsc, sub + 2);
                    const int offArr = sub + typeHeader;
                    int entryOff = -1;
                    if (flags & 0x01) {
                        for (quint32 i = 0; i < entryCount; ++i) {
                            const int p = offArr + int(i) * 4;
                            if (p + 4 > sub + int(scs))
                                break;
                            if (u16(arsc, p) == entryWant) {
                                entryOff = int(u16(arsc, p + 2)) * 4;
                                break;
                            }
                        }
                    } else if (entryWant < entryCount) {
                        if (flags & 0x02) {
                            const quint16 v = u16(arsc, offArr + int(entryWant) * 2);
                            if (v != 0xffff)
                                entryOff = int(v) * 4;
                        } else {
                            const quint32 v = u32(arsc, offArr + int(entryWant) * 4);
                            if (v != 0xffffffffu)
                                entryOff = int(v);
                        }
                    }
                    if (entryOff >= 0) {
                        const int e = sub + int(entriesStart) + entryOff;
                        const quint16 esize = u16(arsc, e);
                        const quint16 eflags = u16(arsc, e + 2);
                        int dtype = 0;
                        quint32 data = 0;
                        if (eflags & 0x0008) {
                            dtype = (eflags >> 8) & 0xff;
                            data = u32(arsc, e + 4);
                        } else if (!(eflags & 0x0001)) {
                            const int v = e + int(esize);
                            dtype = byteAt(arsc, v + 3);
                            data = u32(arsc, v + 4);
                        }
                        if (dtype == 0x03 && globalPool >= 0) {
                            const QString s = poolAt(arsc, globalPool, data);
                            if (!s.isEmpty() && score > bestScore) {
                                best = s;
                                bestScore = score;
                            }
                        } else if ((dtype == 0x01 || dtype == 0x02 || dtype == 0x07) && data != resId) {
                            const QString s = stringForIdRec(arsc, data, 1);
                            if (!s.isEmpty() && score > bestScore) {
                                best = s;
                                bestScore = score;
                            }
                        }
                    }
                }
                sub += int(scs);
            }
        }
        off += int(cs);
    }
    best.replace(QStringLiteral("\\'"), QStringLiteral("'"));
    return best.trimmed();
}

static QString stringForIdRec(const QByteArray &arsc, quint32 resId, int depth)
{
    if (depth > 4)
        return {};
    return stringForId(arsc, resId);
}

QStringList pathsForId(const QByteArray &arsc, quint32 resId)
{
    return pathsForIdRec(arsc, resId, 0);
}

QByteArray inflateRaw(const QByteArray &deflated, int expected)
{
    return inflateRawLocal(deflated, expected);
}

bool colorForId(const QByteArray &arsc, quint32 resId, quint32 *argb)
{
    // 颜色一般直接以 TYPE_INT_COLOR_* 存在资源表里；这里复用路径解析思路单独找一遍
    if (arsc.size() < 12 || u16(arsc, 0) != 0x0002)
        return false;
    const int tableHeader = u16(arsc, 2);
    const int end = qMin(arsc.size(), int(u32(arsc, 4)));
    const quint32 pkgWant = (resId >> 24) & 0xff;
    const quint32 typeWant = (resId >> 16) & 0xff;
    const quint16 entryWant = quint16(resId & 0xffff);
    bool ok = false;
    int off = tableHeader;
    while (off + 8 <= end && !ok) {
        const quint16 type = u16(arsc, off);
        const quint32 cs = u32(arsc, off + 4);
        if (cs < 8 || off + int(cs) > end)
            break;
        if (type == 0x0200 && (u32(arsc, off + 8) & 0xff) == pkgWant) {
            const int pkgHeader = u16(arsc, off + 2);
            const int subEnd = off + int(cs);
            int sub = off + pkgHeader;
            while (sub + 8 <= subEnd && !ok) {
                const quint16 st = u16(arsc, sub);
                const quint32 scs = u32(arsc, sub + 4);
                if (scs < 8 || sub + int(scs) > subEnd)
                    break;
                if (st == 0x0201 && (u32(arsc, sub + 8) & 0xff) == typeWant) {
                    const uchar flags = byteAt(arsc, sub + 9);
                    const quint32 entryCount = u32(arsc, sub + 12);
                    const quint32 entriesStart = u32(arsc, sub + 16);
                    const int typeHeader = u16(arsc, sub + 2);
                    const int offArr = sub + typeHeader;
                    int entryOff = -1;
                    if (flags & 0x01) {
                        for (quint32 i = 0; i < entryCount; ++i) {
                            const int p = offArr + int(i) * 4;
                            if (u16(arsc, p) == entryWant) {
                                entryOff = int(u16(arsc, p + 2)) * 4;
                                break;
                            }
                        }
                    } else if (entryWant < entryCount) {
                        if (flags & 0x02) {
                            const quint16 v = u16(arsc, offArr + int(entryWant) * 2);
                            if (v != 0xffff)
                                entryOff = int(v) * 4;
                        } else {
                            const quint32 v = u32(arsc, offArr + int(entryWant) * 4);
                            if (v != 0xffffffffu)
                                entryOff = int(v);
                        }
                    }
                    if (entryOff >= 0) {
                        const int e = sub + int(entriesStart) + entryOff;
                        const quint16 esize = u16(arsc, e);
                        const quint16 eflags = u16(arsc, e + 2);
                        int dtype = 0;
                        quint32 data = 0;
                        if (eflags & 0x0008) {
                            dtype = (eflags >> 8) & 0xff;
                            data = u32(arsc, e + 4);
                        } else if (!(eflags & 0x0001)) {
                            const int v = e + int(esize);
                            dtype = byteAt(arsc, v + 3);
                            data = u32(arsc, v + 4);
                        }
                        if (dtype >= 0x1c && dtype <= 0x1f) {
                            quint32 c = 0;
                            if (dtype == 0x1c || dtype == 0x1e)
                                c = data;
                            else
                                c = 0xff000000u | (data & 0x00ffffffu);
                            *argb = c;
                            ok = true;
                        }
                    }
                }
                sub += int(scs);
            }
        }
        off += int(cs);
    }
    return ok;
}

QList<XmlRef> xmlRefs(const QByteArray &xml)
{
    QList<XmlRef> out;
    walkXml(xml, [&](const QString &, const QVector<Attr> &attrs) -> bool {
        for (const Attr &a : attrs) {
            if (a.dataType == 0x01 || a.dataType == 0x02 || a.dataType == 0x07) {
                XmlRef r;
                r.isColor = false;
                r.ref = a.data;
                if (a.data != 0)
                    out.append(r);
            } else if (a.dataType >= 0x1c && a.dataType <= 0x1f) {
                XmlRef r;
                r.isColor = true;
                r.color = (a.dataType == 0x1c || a.dataType == 0x1e)
                              ? a.data
                              : (0xff000000u | (a.data & 0x00ffffffu));
                out.append(r);
            }
        }
        return true;
    });
    return out;
}

} // namespace ApkRes