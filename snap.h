#pragma once
#include <QImage>
#include <QList>
#include <QRect>

// Immutable original-pixel rectangles. No window handles or live screen reads.
class SnapIndex
{
public:
    static SnapIndex build ( const QImage& source );
    QList<QRect>     at ( QPoint pixel ) const;
    int              size () const
    {
        return int ( boxes.size () );
    }

private:
    QList<QRect> boxes;
};
