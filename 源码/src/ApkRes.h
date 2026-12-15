#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

// ---------------------------------------------------------------------------
// APK 资源解析（自实现，不依赖 aapt）
//   1) 从尾部中央目录里定位 AndroidManifest.xml / resources.arsc / 图标文件条目
//   2) 解析二进制 AndroidManifest，拿到 application 的 android:icon 资源 ID
//   3) 解析 resources.arsc 把资源 ID 解析成 APK 内的图片/XML 路径
//   4) 解析二进制 adaptive-icon / layer-list XML 里的引用，用于合成自适应图标
// ---------------------------------------------------------------------------
namespace ApkRes {

struct ZipEntry {
    QString name;
    int method = 0;
    quint32 csize = 0;
    quint32 usize = 0;
    quint32 local = 0;
};

QList<ZipEntry> listZip(const QByteArray &buf);
// chunk 从 local header（PK\x03\x04）开始；返回压缩数据本体与压缩方式
QByteArray rawPayload(const QByteArray &chunk, const ZipEntry &e, int *method);
QByteArray inflateRaw(const QByteArray &deflated, int expected);

// 二进制 AndroidManifest.xml 中 <application android:icon> 的资源 ID，没有则返回 0
quint32 manifestIcon(const QByteArray &manifest);
// <application android:label> 的资源 ID，没有则返回 0
quint32 manifestLabel(const QByteArray &manifest);
// 把字符串资源 ID 解析成文字（优先简体中文配置，其次其他中文，再其次默认）
QString stringForId(const QByteArray &arsc, quint32 resId);

// 把资源 ID 解析成 APK 内文件路径（含所有配置变体，保持出现顺序）
QStringList pathsForId(const QByteArray &arsc, quint32 resId);
// 把资源 ID 解析成具体颜色（TYPE_INT_COLOR_*），成功返回 true
bool colorForId(const QByteArray &arsc, quint32 resId, quint32 *argb);

struct XmlRef {
    bool isColor = false;
    quint32 color = 0;
    quint32 ref = 0;
};
// 二进制 XML（adaptive-icon / layer-list）中出现的所有 drawable 引用与颜色值
QList<XmlRef> xmlRefs(const QByteArray &xml);

} // namespace ApkRes