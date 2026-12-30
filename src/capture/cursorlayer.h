// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#pragma once
#include <QImage>

class QScreen;

// Pixel coordinates in the unscaled capture, with the hotspot already removed.
struct CursorLayer
{
    QImage             image;
    QPoint             position;
    static CursorLayer capture ( QScreen* screen, const QImage& frame );
    static CursorLayer captureArea ( QRect desktopPixels, const QImage& frame );

#ifdef Q_OS_WIN
private:
    friend class CursorLayerTests;
    static CursorLayer render ( quintptr cursor, QPoint point, const QImage& frame );
#endif
};
