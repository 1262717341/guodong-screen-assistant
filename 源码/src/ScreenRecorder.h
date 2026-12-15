#pragma once

#include <QByteArray>
#include <QFile>
#include <QImage>
#include <QString>
#include <QVector>

// 轻量 MJPEG-AVI 录屏写入器：支持画面 + 48kHz 双声道 16bit PCM 声音
class ScreenRecorder
{
public:
    ScreenRecorder() = default;
    ~ScreenRecorder();

    bool start(const QString &path, int width, int height, int fps = 20,
               bool withAudio = false);
    bool addFrame(const QImage &image);
    void addAudio(const QByteArray &pcm);
    bool stop();
    bool isOpen() const { return m_file.isOpen(); }
    bool hasAudio() const { return m_hasAudio; }
    int frameCount() const { return m_frames; }
    QString path() const { return m_path; }

private:
    struct IdxEntry {
        bool audio;
        quint32 offset;
        quint32 size;
    };

    QFile m_file;
    QString m_path;
    int m_width = 0;
    int m_height = 0;
    int m_fps = 20;
    int m_frames = 0;
    bool m_hasAudio = false;
    qint64 m_audioStrHDataPos = 0;
    qint64 m_audioBytes = 0;
    QByteArray m_audioPending;
    qint64 m_moviStart = 0;     // 'movi' fourcc 的位置
    qint64 m_moviSizePos = 0;   // movi LIST 的 size 字段位置
    qint64 m_riffSizePos = 4;
    qint64 m_hdrlSizePos = 12;
    qint64 m_strlSizePos = 0;
    qint64 m_avihDataPos = 0;
    qint64 m_strhDataPos = 0;
    quint32 m_maxChunk = 0;
    quint32 m_maxAudioChunk = 0;
    QVector<IdxEntry> m_index;
};