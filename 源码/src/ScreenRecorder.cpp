#include "ScreenRecorder.h"

#include <QBuffer>
#include <QDataStream>
#include <QDir>
#include <QFileInfo>
#include <QImageWriter>

namespace {

void putU32(QDataStream &ds, quint32 v) { ds << v; }
void putU16(QDataStream &ds, quint16 v) { ds << v; }
void putCC(QDataStream &ds, const char cc[4])
{
    for (int i = 0; i < 4; ++i)
        ds << quint8(cc[i]);
}

} // namespace

ScreenRecorder::~ScreenRecorder()
{
    if (m_file.isOpen())
        stop();
}

bool ScreenRecorder::start(const QString &path, int width, int height, int fps,
                           bool withAudio)
{
    if (width <= 0 || height <= 0)
        return false;
    m_path = path;
    QDir().mkpath(QFileInfo(path).absolutePath());
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    m_width = width;
    m_height = height;
    m_fps = qBound(5, fps, 60);
    m_frames = 0;
    m_hasAudio = withAudio;
    m_audioBytes = 0;
    m_audioPending.clear();
    m_maxChunk = 0;
    m_maxAudioChunk = 0;
    m_index.clear();

    QDataStream ds(&m_file);
    ds.setByteOrder(QDataStream::LittleEndian);

    putCC(ds, "RIFF");
    m_riffSizePos = m_file.pos();
    putU32(ds, 0);
    putCC(ds, "AVI ");

    putCC(ds, "LIST");
    m_hdrlSizePos = m_file.pos();
    putU32(ds, 0);
    putCC(ds, "hdrl");

    // avih
    putCC(ds, "avih");
    putU32(ds, 56);
    m_avihDataPos = m_file.pos();
    putU32(ds, quint32(1000000 / m_fps)); // dwMicroSecPerFrame
    putU32(ds, m_hasAudio ? 192000u : 0); // dwMaxBytesPerSec
    putU32(ds, 0);                        // dwPaddingGranularity
    putU32(ds, 0x10);                     // AVIF_HASINDEX
    putU32(ds, 0);                        // dwTotalFrames (patch)
    putU32(ds, 0);                        // dwInitialFrames
    putU32(ds, m_hasAudio ? 2 : 1);       // dwStreams
    putU32(ds, 0);                        // dwSuggestedBufferSize
    putU32(ds, quint32(m_width));
    putU32(ds, quint32(m_height));
    for (int i = 0; i < 4; ++i)
        putU32(ds, 0);

    // strl (video)
    putCC(ds, "LIST");
    m_strlSizePos = m_file.pos();
    putU32(ds, 0);
    putCC(ds, "strl");

    putCC(ds, "strh");
    putU32(ds, 56);
    m_strhDataPos = m_file.pos();
    putCC(ds, "vids");
    putCC(ds, "MJPG");
    putU32(ds, 0);                  // dwFlags
    putU16(ds, 0);                  // wPriority
    putU16(ds, 0);                  // wLanguage
    putU32(ds, 0);                  // dwInitialFrames
    putU32(ds, 1);                  // dwScale
    putU32(ds, quint32(m_fps));     // dwRate
    putU32(ds, 0);                  // dwStart
    putU32(ds, 0);                  // dwLength (patch)
    putU32(ds, 0);                  // dwSuggestedBufferSize
    putU32(ds, 0xFFFFFFFFu);        // dwQuality
    putU32(ds, 0);                  // dwSampleSize
    putU16(ds, 0);
    putU16(ds, 0);
    putU16(ds, quint16(m_width));
    putU16(ds, quint16(m_height));

    putCC(ds, "strf");
    putU32(ds, 40);
    putU32(ds, 40);                 // biSize
    putU32(ds, quint32(m_width));   // biWidth
    putU32(ds, quint32(m_height));  // biHeight
    putU16(ds, 1);                  // biPlanes
    putU16(ds, 24);                 // biBitCount
    putCC(ds, "MJPG");              // biCompression
    putU32(ds, 0);                  // biSizeImage
    putU32(ds, 0);
    putU32(ds, 0);
    putU32(ds, 0);
    putU32(ds, 0);

    // 视频 strl 到这里结束，回填它的大小
    const qint64 videoStrlEnd = m_file.pos();
    m_file.seek(m_strlSizePos);
    putU32(ds, quint32(videoStrlEnd - (m_strlSizePos + 4)));
    m_file.seek(videoStrlEnd);

    if (m_hasAudio) {
        // strl (audio): 48kHz / 双声道 / 16bit PCM
        putCC(ds, "LIST");
        const qint64 audioStrlPos = m_file.pos();
        putU32(ds, 0);
        putCC(ds, "strl");

        putCC(ds, "strh");
        putU32(ds, 56);
        m_audioStrHDataPos = m_file.pos();
        putCC(ds, "auds");
        putU32(ds, 0);              // fccHandler
        putU32(ds, 0);              // dwFlags
        putU16(ds, 0);              // wPriority
        putU16(ds, 0);              // wLanguage
        putU32(ds, 0);              // dwInitialFrames
        putU32(ds, 4);              // dwScale = nBlockAlign
        putU32(ds, 192000);         // dwRate = nAvgBytesPerSec
        putU32(ds, 0);              // dwStart
        putU32(ds, 0);              // dwLength (patch, in samples)
        putU32(ds, 0);              // dwSuggestedBufferSize
        putU32(ds, 0xFFFFFFFFu);    // dwQuality
        putU32(ds, 4);              // dwSampleSize
        putU16(ds, 0);
        putU16(ds, 0);
        putU16(ds, 0);
        putU16(ds, 0);

        putCC(ds, "strf");
        putU32(ds, 18);             // WAVEFORMATEX
        putU16(ds, 1);              // WAVE_FORMAT_PCM
        putU16(ds, 2);              // nChannels
        putU32(ds, 48000);          // nSamplesPerSec
        putU32(ds, 192000);         // nAvgBytesPerSec
        putU16(ds, 4);              // nBlockAlign
        putU16(ds, 16);             // wBitsPerSample
        putU16(ds, 0);              // cbSize

        const qint64 audioEnd = m_file.pos();
        m_file.seek(audioStrlPos);
        putU32(ds, quint32(audioEnd - (audioStrlPos + 4)));
        m_file.seek(audioEnd);
    }

    // hdrl 到 movi 之前结束，回填它的大小
    const qint64 hdrlEnd = m_file.pos();
    m_file.seek(m_hdrlSizePos);
    putU32(ds, quint32(hdrlEnd - (m_hdrlSizePos + 4)));
    m_file.seek(hdrlEnd);

    // LIST movi
    putCC(ds, "LIST");
    m_moviSizePos = m_file.pos();
    putU32(ds, 0);
    putCC(ds, "movi");
    m_moviStart = m_file.pos() - 4;
    m_file.flush();
    return true;
}

bool ScreenRecorder::addFrame(const QImage &image)
{
    if (!m_file.isOpen() || image.isNull())
        return false;
    QByteArray jpg;
    QBuffer buf(&jpg);
    buf.open(QIODevice::WriteOnly);
    QImageWriter writer(&buf, "jpg");
    writer.setQuality(82);
    if (!writer.write(image))
        return false;
    buf.close();

    const quint32 size = quint32(jpg.size());
    const qint64 chunkPos = m_file.pos();
    if (chunkPos < 0)
        return false;
    m_index.push_back({false, quint32(chunkPos - m_moviStart), size});
    if (size > m_maxChunk)
        m_maxChunk = size;

    QDataStream ds(&m_file);
    ds.setByteOrder(QDataStream::LittleEndian);
    putCC(ds, "00dc");
    putU32(ds, size);
    if (m_file.write(jpg) != jpg.size())
        return false;
    if (size & 1)
        m_file.write(QByteArray(1, '\0'));
    ++m_frames;
    return true;
}

void ScreenRecorder::addAudio(const QByteArray &pcm)
{
    if (!m_file.isOpen() || !m_hasAudio || pcm.isEmpty())
        return;
    m_audioPending.append(pcm);
    const int chunkBytes = 3840; // 约 20ms（48k/2ch/16bit）
    QDataStream ds(&m_file);
    ds.setByteOrder(QDataStream::LittleEndian);
    while (m_audioPending.size() >= chunkBytes) {
        QByteArray chunk = m_audioPending.left(chunkBytes);
        m_audioPending.remove(0, chunkBytes);
        const quint32 size = quint32(chunk.size());
        const qint64 chunkPos = m_file.pos();
        m_index.push_back({true, quint32(chunkPos - m_moviStart), size});
        putCC(ds, "01wb");
        putU32(ds, size);
        m_file.write(chunk);
        if (size & 1)
            m_file.write(QByteArray(1, '\0'));
        m_audioBytes += size;
        if (size > m_maxAudioChunk)
            m_maxAudioChunk = size;
    }
}

bool ScreenRecorder::stop()
{
    if (!m_file.isOpen())
        return false;

    QDataStream ds(&m_file);
    ds.setByteOrder(QDataStream::LittleEndian);

    // 把不足 20ms 的尾巴音频也写进 movi
    if (m_hasAudio && m_audioPending.size() >= 4) {
        const int take = (m_audioPending.size() / 4) * 4;
        QByteArray chunk = m_audioPending.left(take);
        m_audioPending.clear();
        const quint32 size = quint32(chunk.size());
        const qint64 chunkPos = m_file.pos();
        m_index.push_back({true, quint32(chunkPos - m_moviStart), size});
        putCC(ds, "01wb");
        putU32(ds, size);
        m_file.write(chunk);
        if (size & 1)
            m_file.write(QByteArray(1, '\0'));
        m_audioBytes += size;
        if (size > m_maxAudioChunk)
            m_maxAudioChunk = size;
    }

    // idx1
    const qint64 idxStart = m_file.pos();
    putCC(ds, "idx1");
    putU32(ds, quint32(m_index.size() * 16));
    for (const IdxEntry &e : m_index) {
        if (e.audio)
            putCC(ds, "01wb");
        else
            putCC(ds, "00dc");
        putU32(ds, e.audio ? 0u : 0x10u);
        putU32(ds, e.offset);
        putU32(ds, e.size);
    }

    const qint64 endPos = m_file.pos();
    m_file.seek(m_riffSizePos);
    putU32(ds, quint32(endPos - 8));
    m_file.seek(m_avihDataPos + 16);
    putU32(ds, quint32(m_frames));
    m_file.seek(m_avihDataPos + 28);
    putU32(ds, quint32(m_maxChunk));
    m_file.seek(m_avihDataPos + 32);
    putU32(ds, quint32(m_width));
    m_file.seek(m_avihDataPos + 36);
    putU32(ds, quint32(m_height));
    m_file.seek(m_strhDataPos + 32);
    putU32(ds, quint32(m_frames));
    m_file.seek(m_strhDataPos + 36);
    putU32(ds, quint32(m_maxChunk));
    if (m_hasAudio) {
        m_file.seek(m_audioStrHDataPos + 32);
        putU32(ds, quint32(m_audioBytes / 4));
        m_file.seek(m_audioStrHDataPos + 36);
        putU32(ds, quint32(m_maxAudioChunk));
    }
    m_file.seek(m_moviSizePos);
    putU32(ds, quint32(idxStart - (m_moviSizePos + 4)));
    m_file.seek(endPos);
    m_file.flush();
    m_file.close();
    return m_frames > 0;
}