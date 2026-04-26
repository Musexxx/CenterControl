#include "autoclosemessagebox.h"
#include <QLabel>
#include <QVBoxLayout>
#include <QTimer>
#include <QMouseEvent>

AutoCloseMessageBox::AutoCloseMessageBox(const QString &text, int autoCloseMs, QWidget *parent)
    : QDialog(parent)
{
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);

    setStyleSheet(
        "QDialog {"
        "   background-color: #FFE4E1;"
        "   border: 2px solid #FF6B6B;"
        "   border-radius: 10px;"
        "}"
        "QLabel {"
        "   color: #FF0000;"
        "   font-size: 14px;"
        "   font-weight: bold;"
        "   padding: 10px;"
        "}"
        );

    QVBoxLayout *layout = new QVBoxLayout(this);
    QLabel *label = new QLabel(text, this);
    label->setAlignment(Qt::AlignCenter);
    layout->addWidget(label);

    setFixedSize(300, 100);

    if (parent) {
        move(parent->geometry().center() - rect().center());
    }

    autoCloseTimer = new QTimer(this);
    autoCloseTimer->setSingleShot(true);
    connect(autoCloseTimer, &QTimer::timeout, this, &QDialog::accept);
    autoCloseTimer->start(autoCloseMs);

    connect(this, &QDialog::finished, this, &QDialog::deleteLater);
}

void AutoCloseMessageBox::mousePressEvent(QMouseEvent *)
{
    accept();
}
