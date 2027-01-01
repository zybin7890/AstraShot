// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "canvas.h"
#include "capture.h"
#include "desktopcapture.h"
#include "qrui.h"

#include <QScreen>
#include <QTimer>
#include <QToolTip>

void Canvas::renewFrame ()
{
    ++frameId;
    snapRequested = lens = false;
    regions              = {};
    clearHover ();
    qr->invalidate ();
    if ( selection.isEmpty () )
        ensureRegions ();
    updateLayout ();
}

void Canvas::changeShot ( int direction )
{
    if ( shotIndex == -1 )
        archivedShots = historyFiles ();
    int    next = shotIndex + direction;
    QImage picture;
    while ( next >= 0 && next < archivedShots.size () )
    {
        picture = loadPicture ( archivedShots.at ( next ) );
        if ( !picture.isNull () )
            break;
        next += direction;
    }
    if ( next < -1 || next >= archivedShots.size () )
        return;
    if ( next == -1 )
        picture = initialShot;
    if ( picture.isNull () )
        return;
    // Keep only the current bitmap and the original screen. Undo data belongs
    // to each record so browsing cannot apply masks to a different picture.
    if ( shotIndex == -1 )
    {
        initialShot = image;
        edits.clear ();
    }
    auto& old = edits[ shotIndex ];
    old       = { selection, cutout, rounding, recentIndex, undoList, redoList, zoom, pan };
    shotIndex = next;
    image     = picture;
    image.setDevicePixelRatio ( 1 );
    mode = Mode::Rect;
    for ( auto b : modeButtons )
        b->setChecked ( b == modeButtons.first () );
    if ( !edits.contains ( next ) )
        edits.insert ( next, { image.rect (), {}, 0, -1, { {} }, {}, 1., {} } );
    const FrameState state = edits.value ( next );
    selection              = state.area;
    cutout                 = state.clip;
    rounding               = state.radius;
    recentIndex            = state.cropIndex;
    undoList               = state.undo;
    redoList               = state.redo;
    marks                  = undoList.constLast ();
    zoom                   = state.zoom;
    pan                    = state.pan;
    if ( next == -1 )
    {
        initialShot = {};
        edits.clear ();
    }
    if ( windowPinButton )
        windowPinButton->setEnabled ( next == -1 );
    setTool ( Tool::Select );
    renewFrame ();
}

void Canvas::toggleCursor ()
{
    if ( !withoutPointer.isNull () )
        image = std::exchange ( withoutPointer, QImage{} );
    else if ( !pointer.image.isNull () )
    {
        withoutPointer = image;
        QPainter paint ( &image );
        paint.drawImage ( pointer.position, pointer.image );
    }
    else
    {
        QToolTip::showText ( mapToGlobal ( rect ().center () ), "截图时没有可用的鼠标指针", this );
        return;
    }
    qr->invalidate ();
    update ();
}

void Canvas::startRefresh ()
{
    if ( !Capture::directScreen () )
        return;
    refreshing = true;
    QToolTip::hideText ();
    // Keep keyboard focus for the key-up event while revealing the source.
    setWindowOpacity ( 0 );
}

void Canvas::endRefresh ()
{
    QTimer::singleShot (
        40,
        this,
        [ this ]
        {
            if ( !refreshing )
                return;
            refreshing    = false;
            auto* monitor = screen ();
#ifdef Q_OS_WIN
            const auto desk = DesktopCapture::matching ( monitor, image.size () );
            QImage     next = desk.bounds.size () == image.size () ? desk.read () : QImage ();
#else
            QImage next = monitor ? monitor->grabWindow ( 0 ).toImage () : QImage ();
#endif
            setWindowOpacity ( 1 );
            if ( next.isNull () || next.size () != image.size () )
            {
                QToolTip::showText ( mapToGlobal ( rect ().center () ), "屏幕不可用或尺寸已变，已保留原截图", this );
                return;
            }
            bool visible = !withoutPointer.isNull ();
#ifdef Q_OS_WIN
            pointer = desk.cursor ( monitor, next );
#else
            pointer = CursorLayer::capture ( monitor, next );
#endif
            withoutPointer = {};
            next.setDevicePixelRatio ( 1 );
            image = std::move ( next );
            if ( visible && !pointer.image.isNull () )
                toggleCursor ();
            renewFrame ();
        }
    );
}
