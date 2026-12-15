#pragma once

#include <QByteArray>
#include <QString>

// Windows 原生 waveOut 播放器：播放 scrcpy raw PCM（48000Hz / 双声道 / 16bit 小端）
class AudioPlayer
{
public:
    AudioPlayer();
    ~AudioPlayer();

    bool start(int sampleRate = 48000, int channels = 2);
    void write(const QByteArray &pcm);
    void setMuted(bool muted);
    bool isMuted() const { return m_muted; }
    bool isActive() const { return m_open; }
    void stop();
    QString lastError() const { return m_err; }

private:
    struct Impl;
    Impl *d = nullptr;
    bool m_open = false;
    bool m_muted = false;
    QString m_err;
};