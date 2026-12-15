#pragma once

#include <QWidget>

class QLabel;
class QToolButton;
class QCheckBox;

class SettingsPage : public QWidget
{
    Q_OBJECT
public:
    explicit SettingsPage(QWidget *parent = nullptr);

    void reloadHotkeys();

signals:
    void themeChanged(const QString &name);
    void logVisibilityChanged(bool visible);
    void hotkeysChanged();

private:
    void buildUi();
    QWidget *buildSkins();
    QWidget *buildCustom();
    QWidget *buildSidebar();
    QWidget *buildHotkeys();
    QWidget *buildUpdate();
    void applyAndEmit();
    void checkUpdate();
    void startDownload(const QString &url, const QString &fileName,
                       QToolButton *btn, const QString &idleText);

    QToolButton *m_accentBtn = nullptr;
    QToolButton *m_bgBtn = nullptr;
    QLabel *m_accentLabel = nullptr;
    QLabel *m_bgLabel = nullptr;
    QToolButton *m_leftBtn = nullptr;
    QToolButton *m_rightBtn = nullptr;
    QCheckBox *m_systemFrame = nullptr;
    QLabel *m_curVer = nullptr;
    QLabel *m_newVer = nullptr;
    QLabel *m_updateNote = nullptr;
    QToolButton *m_updateBtn = nullptr;
    QToolButton *m_downloadBtn = nullptr;
    QToolButton *m_downloadExeBtn = nullptr;
    QString m_latestUrl;
    QString m_downloadUrl;
    QString m_downloadName;
    QString m_exeUrl;
    QString m_exeName;
};
