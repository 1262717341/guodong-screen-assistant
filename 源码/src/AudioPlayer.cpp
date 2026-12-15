#include "AudioPlayer.h"

#include <windows.h>
#include <mmsystem.h>

#include <cstring>

namespace {
constexpr int kBufCount = 6;
constexpr int kBufBytes = 4096;   // 约 21ms 一块（48k/2ch/16bit）

struct Header {
    WAVEHDR hdr{};
    QByteArray data;
    bool prepared = false;
};
} // namespace

struct AudioPlayer::Impl
{
    HWAVEOUT wo = nullptr;
    Header h[kBufCount];
    int rate = 48000;
    int channels = 2;
    QByteArray pending;
};

AudioPlayer::AudioPlayer()
    : d(new Impl)
{
}

AudioPlayer::~AudioPlayer()
{
    stop();
    delete d;
}

bool AudioPlayer::start(int sampleRate, int channels)
{
    stop();
    m_err.clear();
    if (channels <= 0)
        channels = 2;
    WAVEFORMATEX fmt{};
    fmt.wFormatTag = WAVE_FORMAT_PCM;
    fmt.nChannels = WORD(channels);
    fmt.nSamplesPerSec = DWORD(sampleRate);
    fmt.wBitsPerSample = 16;
    fmt.nBlockAlign = WORD(channels * 2);
    fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;
    fmt.cbSize = 0;
    MMRESULT r = waveOutOpen(&d->wo, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL);
    if (r != MMSYSERR_NOERROR) {
        m_err = QStringLiteral("waveOutOpen 失败（代码 %1）").arg(int(r));
        d->wo = nullptr;
        return false;
    }
    d->rate = sampleRate;
    d->channels = channels;
    d->pending.clear();
    for (int i = 0; i < kBufCount; ++i) {
        std::memset(&d->h[i].hdr, 0, sizeof(WAVEHDR));
        d->h[i].data.resize(kBufBytes);
        d->h[i].prepared = false;
    }
    m_open = true;
    m_muted = false;
    return true;
}

void AudioPlayer::setMuted(bool muted)
{
    m_muted = muted;
    if (d->wo)
        waveOutSetVolume(d->wo, muted ? 0 : 0xFFFFFFFFu);
}

void AudioPlayer::write(const QByteArray &pcm)
{
    if (!m_open || !d->wo || pcm.isEmpty())
        return;
    d->pending.append(pcm);
    // 积压太多（> 600ms）就丢最旧的，避免声音越拖越晚
    const int maxPending = d->rate * d->channels * 2 * 6 / 10;
    if (d->pending.size() > maxPending)
        d->pending.remove(0, d->pending.size() - maxPending);

    for (int i = 0; i < kBufCount && !d->pending.isEmpty(); ++i) {
        Header &h = d->h[i];
        if (h.prepared && !(h.hdr.dwFlags & WHDR_DONE))
            continue;
        if (h.prepared) {
            waveOutUnprepareHeader(d->wo, &h.hdr, sizeof(WAVEHDR));
            h.prepared = false;
        }
        const int block = d->rate * d->channels * 2 / 50;   // 20ms 整数帧
        const int n = qMin(block, d->pending.size());
        // 保证整帧（每帧 channels*2 字节）
        const int frame = d->channels * 2;
        const int take = (n / frame) * frame;
        if (take <= 0)
            break;
        if (h.data.size() < take)
            h.data.resize(take);
        std::memcpy(h.data.data(), d->pending.constData(), size_t(take));
        d->pending.remove(0, take);

        std::memset(&h.hdr, 0, sizeof(WAVEHDR));
        h.hdr.lpData = h.data.data();
        h.hdr.dwBufferLength = DWORD(take);
        if (waveOutPrepareHeader(d->wo, &h.hdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
            m_err = QStringLiteral("waveOutPrepareHeader 失败");
            continue;
        }
        h.prepared = true;
        if (waveOutWrite(d->wo, &h.hdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
            waveOutUnprepareHeader(d->wo, &h.hdr, sizeof(WAVEHDR));
            h.prepared = false;
            m_err = QStringLiteral("waveOutWrite 失败");
        }
    }
}

void AudioPlayer::stop()
{
    if (d->wo) {
        waveOutReset(d->wo);
        for (int i = 0; i < kBufCount; ++i) {
            if (d->h[i].prepared) {
                waveOutUnprepareHeader(d->wo, &d->h[i].hdr, sizeof(WAVEHDR));
                d->h[i].prepared = false;
            }
        }
        waveOutClose(d->wo);
        d->wo = nullptr;
    }
    d->pending.clear();
    m_open = false;
    m_muted = false;
}