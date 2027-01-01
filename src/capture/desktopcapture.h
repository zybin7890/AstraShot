// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include "cursorlayer.h"

#include <QList>
#include <QPointer>
#include <QScreen>

class QWidget;

// The entire editor, including the cursor, recorder and scroll selection,
// uses the same native-pixel coordinate space. Monitor origins can be negative.
struct DesktopCapture
{
    struct Part
    {
        QPointer<QScreen> screen;
        QRect             pixels;
        bool              operator== ( const Part& ) const = default;
    };
    QList<Part> parts;
    QRect       bounds;

    static DesktopCapture current ( QScreen* monitor, bool extend = true );
    static DesktopCapture matching ( QScreen* monitor, QSize frame );
    static bool           performance ();
    QRect                 local ( QScreen* monitor ) const;
    QRect                 select ( QSize size, QRect previous, QScreen* pointerDisplay ) const;
    bool                  spans ( QSize size ) const
    {
        return parts.size () > 1 && bounds.size () == size;
    }
    bool        valid () const;
    QImage      read ( QRect region = {} ) const;
    CursorLayer cursor ( QScreen* monitor, const QImage& frame ) const;
    void        show ( QWidget* editor ) const;
};
