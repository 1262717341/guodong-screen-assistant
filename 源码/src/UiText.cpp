#include "UiText.h"
#include "UiCardDialog.h"

#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace UiText {

static QLabel *makeBody(const QString &text)
{
    auto *l = new QLabel(text);
    l->setObjectName(QStringLiteral("DtPopupBody"));
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    l->setMinimumWidth(280);
    l->setMaximumWidth(380);
    l->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    return l;
}

bool askQuestion(QWidget *parent, const QString &title, const QString &text,
                 const QString &yesText, const QString &noText)
{
    UiCardDialog dlg(parent, title);
    dlg.contentLayout()->addWidget(makeBody(text));
    QPushButton *no = dlg.addButton(noText, false);
    QPushButton *yes = dlg.addButton(yesText, true);
    QObject::connect(yes, &QPushButton::clicked, &dlg, &QDialog::accept);
    QObject::connect(no, &QPushButton::clicked, &dlg, &QDialog::reject);
    no->setDefault(true);    // 删除等危险操作默认落在「取消」上，回车不会误删
    no->setFocus();
    return dlg.exec() == QDialog::Accepted;
}

static void showMessage(QWidget *parent, const QString &title, const QString &text)
{
    UiCardDialog dlg(parent, title);
    dlg.contentLayout()->addWidget(makeBody(text));
    QPushButton *ok = dlg.addButton(QStringLiteral("知道了"), true);
    QObject::connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
    ok->setDefault(true);
    ok->setFocus();
    dlg.exec();
}

void showInfo(QWidget *parent, const QString &title, const QString &text)
{
    showMessage(parent, title, text);
}

void showWarning(QWidget *parent, const QString &title, const QString &text)
{
    showMessage(parent, title, text);
}

bool getText(QWidget *parent, const QString &title, const QString &label,
             const QString &initial, const QString &okText, QString *out)
{
    UiCardDialog dlg(parent, title);
    dlg.contentLayout()->addWidget(makeBody(label));
    auto *edit = new QLineEdit(initial);
    edit->setObjectName(QStringLiteral("UiEdit"));
    edit->setMinimumWidth(300);
    dlg.contentLayout()->addWidget(edit);

    QPushButton *cancel = dlg.addButton(QStringLiteral("取消"), false);
    QPushButton *ok = dlg.addButton(okText, true);
    QObject::connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
    QObject::connect(edit, &QLineEdit::returnPressed, &dlg, &QDialog::accept);
    ok->setDefault(true);
    QTimer::singleShot(0, edit, [edit]() {
        edit->setFocus();
        edit->selectAll();
    });

    const bool accepted = dlg.exec() == QDialog::Accepted;
    if (accepted && out)
        *out = edit->text();
    return accepted;
}

} // namespace UiText