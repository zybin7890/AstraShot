#pragma once
#include <QImage>
#include <QPolygonF>
#include <QPainter>

enum class Tool { Select, Box, Oval, Line, Arrow, Index, Pen, Highlight, Mosaic, Text, Spotlight };
struct Mark {
    Tool tool=Tool::Select;
    QPointF start,end;
    QPolygonF path;
    QColor ink="#F24B4E";
    qreal weight=3;
    QString text;
    qreal radius=-1,textSize=0,mosaicSize=0;
    bool textBackground=false,textOutline=false,filled=false;
    QRectF bounds() const;
    void draw(QPainter &p, const QImage &source) const;
    void translate(QPointF d);
};
QImage renderArea(const QImage &image,QRect rect,const QList<Mark> &marks);
int overlapRows(const QImage &upper,const QImage &lower);
QImage stitch(const QImage &upper,const QImage &lower,int overlap);
QImage loadPicture(const QString &file);
bool writePicture(const QImage &image, const QString &file, QString &error);
QString historyDir();
QStringList historyFiles();
bool remember(const QImage &image);
void trimHistory(int limit);
