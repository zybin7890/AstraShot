#pragma once
#include <QFont>
#include <QImage>

struct PinWord
{
    QRectF  bounds;
    QString text;
    int     line;
    QString before;
};
using PinWords = QList<PinWord>;

PinWords readPinWords ( const QByteArray& tsv, QSize size );
int      wordAt ( const PinWords& words, QPointF position, double tolerance = 0 );
QString  textRange ( const PinWords& words, int first, int last );
QImage   pinColorCard ( const QString& text, const QFont& family, PinWords* words );
QImage   pinNote ( const QString& text, QFont font, PinWords* words );
