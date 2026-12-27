#pragma once

#include <QImage>
#include <QList>
#include <QPolygonF>
#include <QString>

struct QrCode
{
    QString   text;
    QPolygonF corners;
};

QList<QrCode> readQrCodes ( const QImage& image );
