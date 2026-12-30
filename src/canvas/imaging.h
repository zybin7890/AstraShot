#pragma once
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

enum class Tool
{
    Select,
    Box,
    Oval,
    Line,
    Arrow,
    Index,
    Pen,
    Highlight,
    Mosaic,
    Text,
    Spotlight,
    Blur,
    Loupe,
    Watermark,
    Cutout
};
struct Mark
{
    Tool         tool = Tool::Select;
    QPointF      start, end;
    QPolygonF    path;
    QColor       ink    = "#F24B4E";
    qreal        weight = 3;
    QString      text;
    qreal        radius = -1, textSize = 0, mosaicSize = 0;
    bool         textBackground = false, textOutline = false, filled = false;
    bool         privacyMask = false;
    QPointF      offset;
    qreal        factor    = 1.5;
    int          lineStyle = 0, placement = 0, opacity = 30, spacing = 64, tilt = -30;
    bool         rectangular = false, includeMarks = true, connector = true;
    QImage       replacement;
    QRectF       magnified () const;
    QPainterPath linePath () const;
    void         drawStamp ( QPainter& painter ) const;
    void         drawLoupe (
        QPainter&           painter,
        const QImage&       image,
        const QList<Mark>&  marks,
        QRect               selection,
        const QPainterPath& crop
    ) const;
    qreal      angle = 0;
    QString    family;
    bool       bold = true, italic = false, underline = false;
    QFont      font () const;
    QRectF     bounds () const;
    QTransform rotation () const;
    bool       hit ( QPointF point, qreal tolerance ) const;
    void       draw ( QPainter& p, const QImage& source, const QPainterPath& crop = {} ) const;
    void       translate ( QPointF d );
};
QImage renderArea ( const QImage& image, QRect rect, const QList<Mark>& marks, const QPainterPath& crop = {} );
// Positions are along the scroll axis. A band owns its source by implicit
// sharing, so a preview never needs a second, flattened copy of the image.
struct StitchAxis
{
    Qt::Orientation direction = Qt::Vertical;
    bool            horizontal () const
    {
        return direction == Qt::Horizontal;
    }
    int length ( QSize size ) const
    {
        return horizontal () ? size.width () : size.height ();
    }
    int span ( QSize size ) const
    {
        return horizontal () ? size.height () : size.width ();
    }
    QSize size ( int length, int span ) const
    {
        return horizontal () ? QSize ( length, span ) : QSize ( span, length );
    }
    QPoint offset ( int pos ) const
    {
        return horizontal () ? QPoint ( pos, 0 ) : QPoint ( 0, pos );
    }
    QRect band ( int pos, int count, int span ) const
    {
        return { offset ( pos ), size ( count, span ) };
    }
    bool fits ( QSize size ) const
    {
        return !size.isEmpty () && length ( size ) <= 32000 && qint64 ( size.width () ) * size.height () <= 90000000;
    }
};
struct StitchBand
{
    QImage source;
    int    skip = 0;
    int    length ( StitchAxis axis ) const
    {
        return axis.length ( source.size () ) - skip;
    }
};
int     overlapRows ( const QImage& upper, const QImage& lower, StitchAxis axis = {} );
QImage  stitch ( const QImage& upper, const QImage& lower, int overlap );
void    paintStitch ( QPainter& p, const QList<StitchBand>& bands, StitchAxis axis, QSize canvas, int begin, int end );
QImage  stitch ( const QList<StitchBand>& bands, StitchAxis axis, QSize canvas, int tail = 0 );
QImage  loadPicture ( const QString& file );
bool    writePicture ( const QImage& image, const QString& file, QString& error );
QString historyDir ();
QStringList historyFiles ();
bool        remember ( const QImage& image );
void        trimHistory ( int limit );
