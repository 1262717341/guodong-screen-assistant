#pragma once

#include <QByteArray>
#include <QPixmap>
#include <QWidget>

class AdbManager;
class QCheckBox;
class QLabel;
class QPushButton;

class SnapshotPage : public QWidget
{
    Q_OBJECT
public:
    explicit SnapshotPage(AdbManager *adb, QWidget *parent = nullptr);
    void setSerial(const QString &serial);
    void refresh();

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void buildUi();
    void showPixmap();
    void saveAs();
    void pullSnapshot(const QString &remote);
    void setStatusText(const QString &text, bool ok);

    AdbManager *m_adb = nullptr;
    QString m_serial;
    QLabel *m_preview = nullptr;
    QLabel *m_status = nullptr;
    QCheckBox *m_auto = nullptr;
    QPushButton *m_saveBtn = nullptr;
    QPixmap m_pixmap;
    bool m_busy = false;
};
