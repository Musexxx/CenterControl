#ifndef AUTOCLOSEMESSAGEBOX_H
#define AUTOCLOSEMESSAGEBOX_H

#include <QDialog>

class QMouseEvent;
class QTimer;

/** 短时自动关闭的提示框，点击可立即关闭 */
class AutoCloseMessageBox : public QDialog
{
    Q_OBJECT

public:
    explicit AutoCloseMessageBox(const QString &text, int autoCloseMs = 5000, QWidget *parent = nullptr);

protected:
    void mousePressEvent(QMouseEvent *event) override;

private:
    QTimer *autoCloseTimer = nullptr;
};

#endif
