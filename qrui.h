#pragma once
#include "qrcode.h"

#include <QFutureWatcher>
#include <QTimer>
#include <functional>

class QPushButton;
class QWidget;

// One worker per selection. Superseded results are discarded on the UI thread.
class SelectionQr final : public QObject
{
public:
    SelectionQr ( QWidget* parent, std::function<QImage ()> pixels );
    void position ( const QRect& crop, const QRect& visible, const QRect& toolbar );
    void invalidate ();
    void toggle ();
    void inspect ();

private:
    QWidget*                       owner;
    QPushButton*                   chip;
    std::function<QImage ()>       pixels;
    QFutureWatcher<QList<QrCode>>  scanner;
    QTimer                         delay;
    QRect                          area, screen, tools;
    QList<QrCode>                  codes;
    bool                           enabled = true, busy = false, stale = false, ready = false;
    void                           schedule ();
    void                           place ();
};

void inspectQr ( QWidget* parent, QImage pixels, QList<QrCode> cached = {} );
