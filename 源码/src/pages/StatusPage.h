#pragma once

#include <QWidget>

class AdbManager;
class ScrcpySession;
class QLabel;
class QPlainTextEdit;
class QTimer;

// 旧版「03 状态 · 日志」抽屉：设备条 + 八项实时指标 + 实时日志
class StatusPage : public QWidget
{
    Q_OBJECT
public:
    StatusPage(AdbManager *adb, ScrcpySession *session, QWidget *parent = nullptr);

    void setSerial(const QString &serial);
    void setMirrorStatus(bool soundOff, bool mirrored, int rotation);
    void appendLog(const QString &line, bool error = false);

private:
    void buildUi();
    void tick();

    AdbManager *m_adb = nullptr;
    ScrcpySession *m_session = nullptr;
    QString m_serial;

    QLabel *m_devName = nullptr;
    QLabel *m_serialLabel = nullptr;
    QLabel *m_fps = nullptr;
    QLabel *m_res = nullptr;
    QLabel *m_drops = nullptr;
    QLabel *m_frames = nullptr;
    QLabel *m_codec = nullptr;
    QLabel *m_bitrate = nullptr;
    QLabel *m_sound = nullptr;
    QLabel *m_view = nullptr;
    bool m_soundOff = false;
    bool m_mirrored = false;
    int m_rotation = 0;
    QPlainTextEdit *m_log = nullptr;
    QTimer *m_timer = nullptr;

    qint64 m_lastFrames = 0;
    int m_currentFps = 0;
};
