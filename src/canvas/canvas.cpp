#include "canvas.h"

#include "desktopcapture.h"
#include "inplace_text_overlay.h"
#include "platform_snap.h"
#include "privacyeditor.h"
#include "profile.h"
#include "qrui.h"
#include "shortcut_registry.h"
#include "theme.h"

#include <cmath>
#include <QApplication>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QEnterEvent>
#include <QFontDatabase>
#include <QFutureWatcher>
#include <QKeyEvent>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainterPath>
#include <QScreen>
#include <QSettings>
#include <QSpinBox>
#include <QtConcurrentRun>
#include <QTextBlock>
#include <QToolTip>

namespace
{
constexpr int Left = 1, Right = 2, Top = 4, Bottom = 8;
constexpr int TurnHandle = 8;
bool          freehand ( Tool tool )
{
    return tool == Tool::Pen || tool == Tool::Highlight;
}
bool isEffect ( Tool tool )
{
    return tool == Tool::Mosaic || tool == Tool::Blur;
}
bool isAxis ( Tool tool )
{
    return tool == Tool::Line || tool == Tool::Arrow;
}
bool proportional ( Tool tool )
{
    return tool == Tool::Text || tool == Tool::Index;
}
bool showHandle ( const Mark& m, const QSizeF& extent, int id )
{
    if ( m.tool == Tool::Loupe && id == TurnHandle )
        return false;
    if ( isAxis ( m.tool ) )
        return id < 2;
    if ( qMax ( extent.width (), extent.height () ) < 15 )
        return false;
    if ( id == TurnHandle )
        return true;
    if ( proportional ( m.tool ) )
        return !( id % 2 );
    if ( extent.height () < 15 )
        return id == 3 || id == 7;
    if ( extent.width () < 15 )
        return id == 1 || id == 5;
    return true;
}
QPointF atHandle ( QRectF box, int id )
{
    const auto center = box.center ();
    switch ( id )
    {
    case 0:
        return box.topLeft ();
    case 1:
        return { center.x (), box.top () };
    case 2:
        return box.topRight ();
    case 3:
        return { box.right (), center.y () };
    case 4:
        return box.bottomRight ();
    case 5:
        return { center.x (), box.bottom () };
    case 6:
        return box.bottomLeft ();
    default:
        return { box.left (), center.y () };
    }
}
const QStringList defaultSwatches =
    { "#f24b4e", "#ff9c30", "#f4e239", "#13bb9e", "#2887ef", "#955ee9", "#182535", "#ffffff" };
const QStringList tips = {
    "移动选区或标注  V",
    "矩形  Shift+1",
    "椭圆  O",
    "折线  Shift+2   单击添加节点，双击结束，拖动绘制直线",
    "箭头  Shift+3",
    "编号  Shift+4",
    "画笔  Shift+5",
    "荧光笔  Shift+6",
    "马赛克  Shift+7",
    "文字  Shift+8",
    "聚光灯  Shift+0",
    "模糊"
};
int clamp ( int n, int a, int b )
{
    return qBound ( a, n, qMax ( a, b ) );
}
QString hoverLabel ( const QRect& region, const QString& role, const QList<QRect>& levels )
{
    QString text = QString ( "%1 × %2 px" ).arg ( region.width () ).arg ( region.height () );
    if ( !role.isEmpty () )
        text += "  ·  " + role;
    if ( levels.size () > 1 )
        text += QString ( "  (%1/%2)" ).arg ( levels.indexOf ( region ) + 1 ).arg ( levels.size () );
    return text;
}
QRect tagAt ( QRectF box, QRectF target, QSize viewport, int labelWidth )
{
    const bool below = target.top () < 36
                    || ( target.center ().y () > viewport.height () / 2 && target.bottom () + 36 < viewport.height () );
    const int  top   = below ? qRound ( box.bottom () ) + 6 : qRound ( box.top () ) - 30;
    return {
        clamp ( qRound ( box.left () ), 6, viewport.width () - labelWidth - 6 ),
        clamp ( top, 6, viewport.height () - 32 ),
        labelWidth,
        24
    };
}
QRegion hoverDamage ( QRectF from, QRectF to, QSize size, QRectF target = {}, int labelWidth = 0 )
{
    const auto before = from.toAlignedRect ();
    const auto after  = to.toAlignedRect ();
    QRegion    dirty;
    if ( !before.isEmpty () )
        dirty += before.adjusted ( -3, -3, 3, 3 );
    if ( !after.isEmpty () )
        dirty += after.adjusted ( -3, -3, 3, 3 );
    const auto common = before.intersected ( after );
    if ( common.width () > 6 && common.height () > 6 )
        dirty -= common.adjusted ( 3, 3, -3, -3 );
    if ( target.isEmpty () )
    {
        // A new element may change the label width and switch the hint side.
        for ( auto y : { before.top (), before.bottom (), after.top (), after.bottom () } )
            dirty += QRect ( 0, y - 36, size.width (), 73 );
        dirty += QRect ( 0, 0, size.width (), 52 );
        dirty += QRect ( 0, size.height () - 52, size.width (), 52 );
    }
    else if ( labelWidth )
    {
        dirty += tagAt ( from, target, size, labelWidth ).adjusted ( -2, -2, 2, 2 );
        dirty += tagAt ( to, target, size, labelWidth ).adjusted ( -2, -2, 2, 2 );
    }
    return dirty;
}
Qt::CursorShape edgeCursor ( int edges )
{
    if ( edges == Left || edges == Right )
        return Qt::SizeHorCursor;
    if ( edges == Top || edges == Bottom )
        return Qt::SizeVerCursor;
    return edges == ( Left | Top ) || edges == ( Right | Bottom ) ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor;
}
QRect resizeCrop ( QRect start, QSize bounds, int edges, QPoint delta, Qt::KeyboardModifiers keys = {} )
{
    const bool symmetric = keys.testFlag ( Qt::AltModifier );
    const int  x         = edges & Left ? -1 : edges & Right ? 1 : 0;
    const int  y         = edges & Top ? -1 : edges & Bottom ? 1 : 0;
    // Use pixel counts rather than inclusive right/bottom coordinates. A centred
    // edge pair must stop as soon as either side reaches the image boundary.
    const auto limit = [ symmetric ] ( int pos, int len, int extent, int direction )
    {
        if ( symmetric || !direction )
            return len + 2 * qMin ( pos, extent - pos - len );
        return direction < 0 ? pos + len : extent - pos;
    };
    const auto origin = [ symmetric ] ( int pos, int len, int next, int direction )
    {
        if ( symmetric || !direction )
            return ( 2 * pos + len - next ) / 2;
        return direction < 0 ? pos + len - next : pos;
    };
    const int maxW = limit ( start.x (), start.width (), bounds.width (), x );
    const int maxH = limit ( start.y (), start.height (), bounds.height (), y );
    const int step = symmetric ? 2 : 1;
    // An even pixel span has a half-pixel centre, so 2 is its symmetric minimum.
    const int minW = symmetric && start.width () % 2 == 0 ? 2 : 1;
    const int minH = symmetric && start.height () % 2 == 0 ? 2 : 1;
    int       w    = qMax ( minW, start.width () + x * delta.x () * step );
    int       h    = qMax ( minH, start.height () + y * delta.y () * step );
    if ( keys.testFlag ( Qt::ShiftModifier ) )
    {
        const int size = !x ? h : !y ? w : qMax ( w, h );
        w = h = qMin ( size, qMin ( maxW, maxH ) );
    }
    else
    {
        w = qMin ( w, maxW );
        h = qMin ( h, maxH );
    }
    return { origin ( start.x (), start.width (), w, x ), origin ( start.y (), start.height (), h, y ), w, h };
}
} // namespace

Canvas::Canvas ( QImage frame, bool selectAll, const QList<CropRecord>& recent )
    : image ( std::move ( frame ) )
{
    image.setDevicePixelRatio ( 1 );
    fromScreen = !selectAll;
    setAttribute ( Qt::WA_DeleteOnClose );
    setWindowTitle ( "AstraShot · 截图标注" );
    setWindowFlags ( Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint );
    setMouseTracking ( true );
    hoverFrame.setTimerType ( Qt::PreciseTimer );
    hoverFrame.setInterval ( 8 );
    connect ( &hoverFrame, &QTimer::timeout, this, &Canvas::animateHover );
    controlSample.setSingleShot ( true );
    connect ( &controlSample, &QTimer::timeout, this, &Canvas::queryControls );
    setFocusPolicy ( Qt::StrongFocus );
    setCursor ( Qt::CrossCursor );
    for ( const auto& saved : recent )
        if ( saved.sourceSize == image.size () && image.rect ().contains ( saved.rect ) )
            recentCrops.append ( saved );
    if ( selectAll )
        selection = image.rect ();
    else
        ensureRegions ();
    const auto& profile = PixProfile::values ();
    if ( !profile.isEmpty () )
    {
        maxPenWidth = 75;
        rgb         = true;
    }
    maxPenWidth   = qBound ( 10, profile.value ( "Mark.MaxPenWidth" ).toInt ( maxPenWidth ), 200 );
    borderWidth   = profile.value ( "Appearance.Screenshot.SelectionBorderWidth" ).toInt ( 2 );
    magnification = profile.value ( "Screenshot.MagnifierPower" ).toInt ( 10 );
    swatches      = defaultSwatches;
    if ( profile.contains ( "MarkBar.Common.Color" ) )
    {
        ink           = QColor ( "#" + profile.value ( "MarkBar.Common.Color" ).toString () );
        swatches[ 0 ] = ink.name ();
    }
    for ( int i = 0; i < tips.size (); ++i )
        presets[ Tool ( i ) ].tool = Tool ( i );
    auto addWidth = [ & ] ( Tool id, QString name )
    {
        presets[ id ].weight = qMin ( maxPenWidth, profile.value ( "MarkBar." + name + ".PenWidth" ).toInt ( 3 ) );
    };
    addWidth ( Tool::Box, "Geometry" );
    addWidth ( Tool::Oval, "Geometry" );
    addWidth ( Tool::Line, "BrokenLine" );
    presets[ Tool::Loupe ].tool   = Tool::Loupe;
    presets[ Tool::Loupe ].weight = 2;
    addWidth ( Tool::Arrow, "Arrow" );
    addWidth ( Tool::Pen, "Pencil" );
    addWidth ( Tool::Index, "Serial" );
    addWidth ( Tool::Mosaic, "Mosaic" );
    presets[ Tool::Box ].radius = profile.value ( "MarkBar.Geometry.RectRoundRadius" ).toDouble ( -1 );
    for ( auto id : { Tool::Box, Tool::Oval } )
        presets[ id ].filled = profile.value ( "MarkBar.Geometry.Filling" ).toBool ();
    auto& text                         = presets[ Tool::Text ];
    text.textBackground                = profile.value ( "MarkBar.Text.Background" ).toBool ();
    text.textOutline                   = profile.value ( "MarkBar.Text.Outline" ).toBool ();
    text.textSize                      = profile.value ( "MarkBar.Text.Size" ).toDouble ( 16.5 );
    presets[ Tool::Mosaic ].mosaicSize = profile.value ( "MarkBar.Mosaic.MosaicStrength" ).toDouble ( 15 );
    presets[ Tool::Blur ].mosaicSize   = 12;
    presets[ Tool::Blur ].weight       = 24;
    lensEnabled                        = QSettings ().value ( "lens", true ).toBool ();
    detectMode     = SnapDetectionMode ( qBound ( 0, QSettings ().value ( "capture/detectMode", 0 ).toInt (), 2 ) );
    elementPadding = QSettings ().value ( "capture/elementPadding", 0 ).toInt ();
    qr             = new SelectionQr (
        this,
        [ this ]
        {
            return result ();
        }
    );
    actions ();
    buildSelectionTools ();
    setTool ( Tool::Select );
}

void Canvas::finishWebLink ()
{
    emit webLinkOpened ();
    // A link from a plain screenshot completes the capture. Keep edited work
    // available in the taskbar without covering the destination browser.
    if ( fromScreen && !pinEditor && marks.isEmpty () && edits.isEmpty () && shotIndex < 0 )
        close ();
    else
    {
        setAttribute ( Qt::WA_ShowWithoutActivating );
        showMinimized ();
        setAttribute ( Qt::WA_ShowWithoutActivating, false );
    }
}

void Canvas::ensureRegions ()
{
    if ( snapRequested || !canSnap () )
        return;
    snapRequested = true;
    // Work exclusively on an implicitly shared snapshot. Destroying the
    // editor disconnects its watcher; no worker ever calls a widget.
    auto ready = new QFutureWatcher<SnapIndex> ( this );
    connect (
        ready,
        &QFutureWatcher<SnapIndex>::finished,
        this,
        [ this, ready, id = frameId ]
        {
            ready->deleteLater ();
            if ( id != frameId )
                return;
            regions = ready->result ();
            if ( pointerHere && selection.isEmpty () && drag == Idle )
            {
                hoverAt ( cursorLocal, bypassHeld );
                update ();
            }
        }
    );
    ready->setFuture ( QtConcurrent::run ( &SnapIndex::build, image ) );
}

void Canvas::setPlatformSnap ( PlatformSnapSnapshot snapshot )
{
    clearHover ();
    platformSnap = std::move ( snapshot );
    if ( pointerHere && selection.isEmpty () && drag == Idle )
    {
        hoverAt ( cursorLocal, bypassHeld );
        update ();
    }
}

void Canvas::startInplaceText ( bool translate )
{
    if ( selection.isEmpty () || privacy || textOverlay || input )
        return;
    const QImage crop = result ();
    if ( crop.isNull () )
        return;
    const QRect target  = viewRect ( selection ).toAlignedRect ();
    auto*       overlay = new InplaceTextOverlay (
        crop,
        target,
        translate ? InplaceTextOverlay::Mode::Translate : InplaceTextOverlay::Mode::SelectText,
        this
    );
    textOverlay = overlay;
    overlay->setGeometry ( rect () );
    bar->hide ();
    options->hide ();
    connect (
        overlay,
        &InplaceTextOverlay::openFullReview,
        this,
        [ this ] ( const QImage&, bool tr )
        {
            emit requested ( tr ? Output::Translate : Output::OCR );
        }
    );
    connect (
        overlay,
        &InplaceTextOverlay::finished,
        this,
        [ this, overlay ]
        {
            if ( textOverlay == overlay )
                textOverlay = nullptr;
            overlay->hide ();
            overlay->deleteLater ();
            setFocus ();
            positionTools ();
            update ();
        }
    );
    overlay->show ();
    overlay->raise ();
    overlay->setFocus ();
}

void Canvas::clearHover ()
{
    ++hoverEpoch;
    controlSample.stop ();
    controls.clear ();
    controlWindow = 0;
    sampledAt     = { -1, -1 };
    hoverFrame.stop ();
    region     = {};
    heldRegion = {};
    levels.clear ();
    regionRoles.clear ();
    wheelSteps = 0;
}
void Canvas::queryControls ()
{
    if ( queryingControls || !controlWindow || sampledAt == point || drag != Idle || !selection.isEmpty () )
        return;
    queryingControls = true;
    auto* ready      = new QFutureWatcher<QList<ElementSnapResult>> ( this );
    connect (
        ready,
        &QFutureWatcher<QList<ElementSnapResult>>::finished,
        this,
        [ this, ready, pixel = point, epoch = hoverEpoch ]
        {
            ready->deleteLater ();
            queryingControls = false;
            // Only one provider call in flight. Never apply a previous frame,
            // window, or pointer sample, even when the old box still overlaps.
            if ( !controlWindow || drag != Idle || !selection.isEmpty () )
                return;
            if ( epoch != hoverEpoch || pixel != point )
            {
                if ( sampledAt != point )
                    controlSample.start ( 0 );
                return;
            }
            // Keep previously resolved siblings for this frozen HWND. Quickly
            // moving A -> B -> A must not select the window again while the
            // provider processes the second visit. Always hit-test exact bounds.
            const auto hits = ready->result ();
            for ( auto it = hits.crbegin (); it != hits.crend (); ++it )
            {
                controls.removeIf (
                    [ & ] ( const auto& hit )
                    {
                        return hit.rect == it->rect;
                    }
                );
                controls.prepend ( *it );
            }
            if ( controls.size () > 128 )
                controls.resize ( 128 );
            sampledAt         = pixel;
            const auto old    = region;
            const auto before = hoverBox ();
            const auto depth  = levels.size ();
            const auto role   = regionRoles.value ( region );
            hoverAt ( cursorLocal, bypassHeld );
            if ( old != region || levels.size () != depth || role != regionRoles.value ( region ) )
                update ( hoverDamage ( before, hoverBox (), size () ) );
        }
    );
    ready->setFuture ( QtConcurrent::run ( &PlatformSnapSnapshot::controlsAt, platformSnap, point, elementPadding ) );
}

QRectF Canvas::hoverBox () const
{
    return viewRect ( drag == Idle && hoverFrame.isActive () ? hoverVisual : QRectF ( region ) );
}

void Canvas::targetHover ( QRect target )
{
    if ( target == region )
        return;
    auto from = hoverFrame.isActive () ? hoverVisual : QRectF ( region );
    region    = target;
    if ( from.isEmpty () || target.isEmpty () || drag != Idle )
    {
        hoverFrame.stop ();
        return;
    }

    // Interrupt from the displayed frame, not the previous destination. For
    // separate controls limit travel so a fast jump never sweeps the desktop.
    const QRectF to ( target );
    if ( !from.intersects ( to ) )
    {
        const auto delta    = from.center () - to.center ();
        const auto distance = std::hypot ( delta.x (), delta.y () );
        from                = to.translated ( delta * qMin ( 1., 22. / ( scale * distance ) ) );
    }
    hoverStart = hoverVisual = from.united ( QRectF ( point, QSizeF ( 1, 1 ) ) );
    hoverClock.start ();
    if ( !hoverFrame.isActive () )
        hoverFrame.start ();
}

void Canvas::animateHover ()
{
    if ( drag != Idle || !selection.isEmpty () || region.isEmpty () )
    {
        hoverFrame.stop ();
        return;
    }
    const auto   before = hoverBox ();
    const qreal  t      = qBound ( 0., hoverClock.nsecsElapsed () / 72000000., 1. );
    const qreal  left   = ( 1 - t ) * ( 1 - t ) * ( 1 - t );
    const QRectF to ( region );
    hoverVisual = QRectF (
        to.topLeft () + ( hoverStart.topLeft () - to.topLeft () ) * left,
        to.bottomRight () + ( hoverStart.bottomRight () - to.bottomRight () ) * left
    );
    hoverVisual = hoverVisual.united ( QRectF ( point, QSizeF ( 1, 1 ) ) );
    if ( t >= 1. )
        hoverFrame.stop ();

    // Repaint the moving shade, antialiased edges and the size tag only.
    int labelWidth = 0;
    if ( showTools && mode == Mode::Rect )
        labelWidth =
            fontMetrics ().horizontalAdvance ( hoverLabel ( region, regionRoles.value ( region ), levels ) ) + 20;
    update ( hoverDamage ( before, hoverBox (), size (), viewRect ( region ), labelWidth ) );
}

void Canvas::hoverAt ( QPointF pos, bool bypass )
{
    cursorLocal = pos;
    pointerHere = viewRect ( image.rect () ).contains ( pos );
    if ( !pointerHere || bypass || !canSnap () || !selection.isEmpty () || drag != Idle || tool != Tool::Select )
    {
        clearHover ();
        return;
    }
    point = toPixel ( pos );
    levels.clear ();
    regionRoles.clear ();

    // Keep one real containment chain. A contour crossing the active window,
    // or a smaller but overlapping sibling, cannot be a parent or child.
    auto insert = [ & ] ( QRect candidate, const QString& role, bool pixel = false )
    {
        const QRect r = candidate.intersected ( image.rect () );
        if ( !r.contains ( point ) )
            return;
        qsizetype index = 0;
        for ( const auto& existing : std::as_const ( levels ) )
        {
            if ( existing == r )
                return;
            if ( pixel )
            {
                const auto d = qAbs ( elementPadding ) + 2;
                if ( existing.adjusted ( -d, -d, d, d ).contains ( r )
                     && r.adjusted ( -d, -d, d, d ).contains ( existing ) )
                    return;
            }
            if ( r.contains ( existing ) )
                ++index;
            else if ( !existing.contains ( r ) )
                return;
        }
        levels.insert ( index, r );
        regionRoles.insert ( r, role );
    };

    const bool native =
        fromScreen && shotIndex == -1 && platformSnap.isValid () && detectMode != SnapDetectionMode::Pixels;
    const auto handle = native && detectMode == SnapDetectionMode::Elements ? platformSnap.handleAt ( point ) : 0;
    if ( handle != controlWindow )
    {
        ++hoverEpoch;
        controlWindow = handle;
        sampledAt     = { -1, -1 };
        controls.clear ();
    }
    if ( controlWindow && sampledAt != point && !queryingControls && !controlSample.isActive () )
        controlSample.start ( sampledAt.x () < 0 ? 0 : 12 );
    QRect control, picture;
    auto  insertElement = [ & ] ( const ElementSnapResult& hit )
    {
        if ( !hit.rect.contains ( point ) )
            return;
        insert ( hit.rect, hit.roleLabel );
        if ( !levels.contains ( hit.rect ) )
            return;
        if ( hit.kind == ElementSnapResult::Control && ( control.isEmpty () || control.contains ( hit.rect ) ) )
            control = hit.rect;
        if ( hit.kind == ElementSnapResult::Image && ( picture.isEmpty () || picture.contains ( hit.rect ) ) )
            picture = hit.rect;
    };
    for ( const auto& hit : std::as_const ( controls ) )
        insertElement ( hit );
    QRect frame = image.rect ();
    if ( native )
    {
        const auto nativeHits = platformSnap.hierarchyAt ( point, detectMode, elementPadding );
        for ( const auto& hit : nativeHits )
        {
            if ( hit.kind == ElementSnapResult::Window )
                frame = hit.rect;
            insertElement ( hit );
        }
    }
    if ( !native || detectMode == SnapDetectionMode::Elements )
        for ( const auto& r : regions.at ( point ) )
            if ( frame.contains ( r ) )
                insert ( r, native ? "元素" : "区域", true );

    if ( !levels.contains ( heldRegion ) )
        heldRegion = {};
    // Even the first pixel of a button belongs to that button. Motion is a
    // presentation detail and must not keep the old parent as the hit target.
    // A button's decorative icon can be a valid smaller contour. Keep it
    // available to the wheel, but default to the actual actionable element.
    auto next = heldRegion;
    if ( next.isEmpty () && !levels.isEmpty () )
    {
        next = outerOnly ? levels.last () : levels.first ();
        if ( !control.isEmpty () || !picture.isEmpty () )
            next = control.isEmpty () ? picture : control;
    }
    if ( next != region )
        wheelSteps = 0;
    targetHover ( next );
}
bool Canvas::event ( QEvent* e )
{
    if ( refreshing && e->type () == QEvent::WindowDeactivate )
    {
        refreshing = false;
        setWindowOpacity ( 1 );
    }
    if ( pinEditor && e->type () == QEvent::Close )
        emit pinEditingFinished ();
    if ( e->type () == QEvent::FocusOut )
        bypassHeld = shiftTap = false;
    if ( e->type () == QEvent::MouseButtonPress || e->type () == QEvent::Wheel )
        shiftTap = false;
    if ( e->type () == QEvent::Enter && selection.isEmpty () && drag == Idle )
    {
        // The screenshot can appear beneath an already stationary pointer.
        hoverAt ( static_cast<QEnterEvent*> ( e )->position (), bypassHeld );
        lens = lensEnabled && pointerHere;
        update ();
    }
    if ( e->type () == QEvent::KeyPress && drag == Idle && !input )
    {
        auto k = static_cast<QKeyEvent*> ( e );
        if ( k->key () != Qt::Key_Shift )
            shiftTap = false;
        else if ( !k->isAutoRepeat () )
            shiftTap = !( k->modifiers () & ( Qt::ControlModifier | Qt::MetaModifier ) );
        if ( !pinEditor && onSelect != Output::Long && onSelect != Output::Record
             && ( ShortcutRegistry::matchesLocal ( "capture.nextMode", k )
                  || ( ( k->key () == Qt::Key_Tab || k->key () == Qt::Key_Backtab )
                       && k->modifiers ().testFlag ( Qt::ControlModifier ) ) ) )
        {
            const bool reverse = k->key () == Qt::Key_Backtab || k->modifiers ().testFlag ( Qt::ShiftModifier );
            if ( !k->isAutoRepeat () )
                chooseMode ( Mode ( ( int ( mode ) + ( reverse ? 3 : 1 ) ) % 4 ) );
            return true;
        }
        if ( selection.isEmpty () && canSnap () && !k->modifiers ()
             && ( ShortcutRegistry::matchesLocal ( "capture.detectMode", k ) || k->key () == Qt::Key_Tab ) )
        {
            if ( !k->isAutoRepeat () )
            {
                if ( platformSnap.isValid () )
                    detectMode = SnapDetectionMode ( ( int ( detectMode ) + 1 ) % 3 );
                else
                    outerOnly = !outerOnly;
                clearHover ();
                if ( pointerHere )
                    hoverAt ( cursorLocal, false );
                update ();
            }
            return true;
        }
    }
    return QWidget::event ( e );
}
void Canvas::actions ()
{
    bar = strip ( this );
    bar->setAttribute ( Qt::WA_NoMousePropagation );
    for ( int i = 0; i < tips.size (); ++i )
    {
        auto b = actionButton (
            Icon ( i + 1 ),
            tips[ i ],
            [ this, i ]
            {
                setTool ( tool == Tool ( i ) ? Tool::Select : Tool ( i ) );
            }
        );
        b->setCheckable ( true );
        buttons << b;
    }
    buttons << actionButton (
        Undo,
        "撤销  Ctrl+Z",
        [ this ]
        {
            undo ( false );
        }
    )
            << actionButton (
                   Redo,
                   "重做  Ctrl+Y",
                   [ this ]
                   {
                       undo ( true );
                   }
               )
            << ( recordButton = actionButton (
                     Record,
                     "录屏  G",
                     [ this ]
                     {
                         emit requested ( Output::Record );
                     }
                 ) )
            << ( scrollButton = actionButton (
                     Join,
                     "长截图  L",
                     [ this ]
                     {
                         emit requested ( Output::Long );
                     }
                 ) )
            << actionButton (
                   Scan,
                   "原位识字  E   ·   文档识别  Shift+E\n表格识别  Shift+Q   ·   复制文字  Shift+C\n公式识别  Shift+F",
                   [ this ]
                   {
                       startInplaceText ( false );
                   }
               )
            << actionButton (
                   Translate,
                   "原位翻译  "
                       + ( ShortcutRegistry::localKey ( "common.translate" ).isEmpty ()
                               ? QString ( "F" )
                               : ShortcutRegistry::localKey ( "common.translate" ) ),
                   [ this ]
                   {
                       startInplaceText ( true );
                   }
               )
            << actionButton (
                   Pin,
                   "贴到桌面  Ctrl+T",
                   [ this ]
                   {
                       emit requested ( Output::Pin );
                   }
               )
            << actionButton (
                   PrivacyIcon,
                   "自动马赛克  Shift+[",
                   [ this ]
                   {
                       startPrivacy ();
                   }
               )
            << actionButton (
                   Save,
                   "另存为  Ctrl+S",
                   [ this ]
                   {
                       emit requested ( Output::Save );
                   }
               )
            << actionButton (
                   Close,
                   "取消  Esc",
                   [ this ]
                   {
                       close ();
                   }
               )
            << actionButton (
                   Check,
                   "复制并关闭  Enter",
                   [ this ]
                   {
                       emit requested ( pinEditor ? Output::ApplyPin : Output::Copy );
                   },
                   true
               );
#ifdef Q_OS_WIN
    if ( fromScreen )
        buttons.insert (
            buttons.size () - 4,
            windowPinButton = actionButton (
                LiveIcon,
                "窗口贴图  Alt+W",
                [ this ]
                {
                    emit requested ( Output::WindowPin );
                }
            )
        );
#endif
    buttons.insert (
        buttons.size () - 3,
        actionButton (
            More,
            "更多标注   折线、放大镜、水印、消除背景",
            [ this ]
            {
                openExtras ();
            }
        )
    );
    for ( auto* b : buttons )
        b->setParent ( bar );
    if ( !PixProfile::values ().isEmpty () )
        buildToolGroups ();
    for ( int i = 0; i < 3; ++i )
    {
        auto divider = new QWidget ( bar );
        divider->setStyleSheet ( Theme::isDark () ? "background:rgba(255,255,255,28);" : "background:#cbd5e1;" );
        divider->resize ( 1, 20 );
        dividers << divider;
    }
    options = strip ( this );
    options->setAttribute ( Qt::WA_NoMousePropagation );
    options->setAccessibleName ( "标注样式" );
    auto row = new QHBoxLayout ( options );
    row->setSizeConstraint ( QLayout::SetNoConstraint );
    row->setSpacing ( 8 );
    row->setContentsMargins ( 10, 6, 10, 6 );
    auto group = [ row ] ( QWidget*& widget )
    {
        widget     = new QWidget;
        auto items = new QHBoxLayout ( widget );
        items->setContentsMargins ( 0, 0, 0, 0 );
        items->setSpacing ( 3 );
        row->addWidget ( widget );
        return items;
    };
    auto paletteRow = group ( palette );
    for ( const auto& hex : swatches )
    {
        auto b = new QPushButton;
        b->setToolTip ( hex.toUpper () );
        b->setAccessibleName ( hex );
        b->setFixedSize ( 21, 21 );
        b->setFocusPolicy ( Qt::NoFocus );
        b->setCursor ( Qt::PointingHandCursor );
        b->setCheckable ( true );
        b->setStyleSheet ( QString (
            "QPushButton{background:%1;border:1px solid rgba(255,255,255,48);border-radius:10px;padding:0;}"
            "QPushButton:checked{border:2.5px solid #ffffff;} QPushButton:hover{border:2px solid %2;}"
        )
                .arg ( hex, Theme::accentColor ().name () ) );
        connect (
            b,
            &QPushButton::clicked,
            this,
            [ this, hex ]
            {
                changeColor ( QColor ( hex ) );
            }
        );
        paletteRow->addWidget ( b );
        colors << b;
    }
    custom = actionButton (
        Plus,
        "自定义颜色",
        [ this ]
        {
            auto c = QColorDialog::getColor ( current < 0 ? ink : marks.at ( current ).ink, this, "标注颜色" );
            if ( c.isValid () )
                changeColor ( c );
        }
    );
    custom->setFixedSize ( 27, 27 );
    paletteRow->addWidget ( custom );
    auto spin = [ this ] ( QString id, QString tip )
    {
        auto edit = new QSpinBox;
        edit->setObjectName ( id );
        edit->setAccessibleName ( tip );
        edit->setToolTip ( tip );
        edit->setButtonSymbols ( QAbstractSpinBox::NoButtons );
        edit->setAlignment ( Qt::AlignCenter );
        edit->setKeyboardTracking ( false );
        edit->setFocusPolicy ( Qt::ClickFocus );
        edit->setStyleSheet (
            Theme::isDark () ? QString (
                                   "QSpinBox{font-size:12px;background:#252931;color:#eef2f6;border:1px solid "
                                   "rgba(255,255,255,26);padding:1px;border-radius:5px;}"
                                   "QSpinBox:focus{border-color:%1;}"
                               )
                                   .arg ( Theme::accentColor ().name () )
                             : QString (
                                   "QSpinBox{font-size:12px;background:#f1f5f9;color:#0f172a;border:1px solid "
                                   "#cbd5e1;padding:1px;border-radius:5px;}"
                                   "QSpinBox:focus{border-color:%1;background:white;}"
                               )
                                   .arg ( Theme::accentColor ().name () )
        );
        edit->setFixedSize ( 59, 30 );
        edit->installEventFilter ( this );
        return edit;
    };
    auto sizes = group ( sizeTools );
    sizeTitle  = label ( "线宽", "hint" );
    sizes->addWidget ( sizeTitle );
    sizeEdit  = spin ( "markSize", "调整数值  [ / ]" );
    auto less = actionButton (
        Minus,
        "减小  [",
        [ this ]
        {
            sizeEdit->stepDown ();
        }
    );
    auto more = actionButton (
        Plus,
        "增大  ]",
        [ this ]
        {
            sizeEdit->stepUp ();
        }
    );
    less->setFixedSize ( 24, 28 );
    more->setFixedSize ( 24, 28 );
    sizes->addWidget ( less );
    sizes->addWidget ( sizeEdit );
    sizes->addWidget ( more );
    connect ( sizeEdit, &QSpinBox::valueChanged, this, &Canvas::changeSize );
    addExtraTools ( row );

    auto toggle = [ this ] ( QHBoxLayout* layout, QString text, QString tip, bool Mark::* property )
    {
        auto b = new QPushButton ( text );
        b->setObjectName ( "icon" );
        b->setCheckable ( true );
        b->setFocusPolicy ( Qt::NoFocus );
        b->setCursor ( Qt::PointingHandCursor );
        b->setToolTip ( tip );
        b->setAccessibleName ( tip );
        b->setFixedSize ( text.size () == 1 ? 28 : 40, 30 );
        connect (
            b,
            &QPushButton::clicked,
            this,
            [ this, property ] ( bool on )
            {
                changeStyle (
                    [ = ] ( Mark& m )
                    {
                        m.*property = on;
                    }
                );
            }
        );
        layout->addWidget ( b );
        return b;
    };
    auto shapes = group ( shapeTools );
    fill        = toggle ( shapes, "填充", "实心填充", &Mark::filled );
    radius      = spin ( "markRadius", "矩形圆角半径" );
    radius->setRange ( 0, 200 );
    radius->setPrefix ( "R " );
    shapes->addWidget ( radius );
    connect (
        radius,
        &QSpinBox::valueChanged,
        this,
        [ this ] ( int n )
        {
            changeStyle (
                [ n ] ( Mark& m )
                {
                    m.radius = n;
                }
            );
        }
    );
    auto textRow = group ( textTools );
    family       = new QComboBox;
    family->setAccessibleName ( "文字字体" );
    family->setToolTip ( "文字字体" );
    family->setFixedSize ( 121, 30 );
    family->setFocusPolicy ( Qt::NoFocus );
    family->setStyleSheet (
        Theme::isDark () ? "QComboBox{font-size:12px;padding:2px 6px;background:#252931;color:#eef2f6;border:1px solid "
                           "rgba(255,255,255,26);border-radius:5px;}"
                         : "QComboBox{font-size:12px;padding:2px 6px;background:#f1f5f9;color:#0f172a;border:1px solid "
                           "#cbd5e1;border-radius:5px;}"
    );
    family->addItems ( QFontDatabase::families () );
    textRow->addWidget ( family );
    connect (
        family,
        &QComboBox::activated,
        this,
        [ this ] ( int i )
        {
            changeStyle (
                [ name = family->itemText ( i ) ] ( Mark& m )
                {
                    m.family = name;
                }
            );
        }
    );
    bold      = toggle ( textRow, "B", "加粗", &Mark::bold );
    italic    = toggle ( textRow, "I", "斜体", &Mark::italic );
    underline = toggle ( textRow, "U", "下划线", &Mark::underline );
    bold->setStyleSheet ( "font-weight:700;" );
    italic->setStyleSheet ( "font-style:italic;" );
    underline->setStyleSheet ( "text-decoration:underline;" );
    background   = toggle ( textRow, "底色", "文字底色", &Mark::textBackground );
    outline      = toggle ( textRow, "描边", "文字描边", &Mark::textOutline );
    auto objects = group ( objectTools );
    rotate       = actionButton (
        Rotate,
        "旋转 90°   Alt + ← / → 精调",
        [ this ]
        {
            turn ( 90 );
        }
    );
    auto copy = actionButton (
        Copy,
        "复制标注  Ctrl+D",
        [ this ]
        {
            duplicate ();
        }
    );
    auto drop = actionButton (
        Trash,
        "删除标注  Delete",
        [ this ]
        {
            removeCurrent ();
        }
    );
    drop->setIcon ( glyph ( Trash, "#c3404a" ) );
    for ( auto b : { rotate, copy, drop } )
    {
        b->setFixedSize ( 29, 29 );
        objects->addWidget ( b );
    }
}

void Canvas::syncStyle ()
{
    const Mark& m    = current < 0 ? presets[ tool ] : marks.at ( current );
    const bool  text = m.tool == Tool::Text, effect = isEffect ( m.tool ), spot = m.tool == Tool::Spotlight;
    const auto  color = current < 0 ? ink : m.ink;
    const bool  tight = width () < ( text ? 830 : 630 );
    palette->setVisible ( !effect && !spot );
    bool fromPalette = false;
    for ( int i = 0; i < colors.size (); ++i )
    {
        bool chosen = QColor ( swatches[ i ] ) == color;
        colors[ i ]->setChecked ( chosen );
        colors[ i ]->setVisible ( !tight || i < 3 || chosen );
        fromPalette |= chosen;
    }
    custom->setIcon ( glyph ( Plus, fromPalette || color.lightness () > 155 ? QColor ( "#29434e" ) : Qt::white ) );
    custom->setStyleSheet (
        fromPalette ? QString () : "QPushButton#icon{background:" + color.name () + ";border:1px solid #abc3cb;}"
    );
    sizeTools->setVisible ( !spot );
    sizeTitle->setVisible ( !tight );
    sizeTitle->setText ( text ? "字号" : m.tool == Tool::Blur ? "半径" : effect ? "色块" : "线宽" );
    QSignalBlocker a ( sizeEdit ), b ( radius );
    sizeEdit->setRange ( text ? 4 : 1, text ? 300 : effect ? 160 : maxPenWidth );
    sizeEdit->setSuffix ( text ? " pt" : " px" );
    sizeEdit->setValue ( qRound ( text ? m.textSize : effect ? m.mosaicSize : m.weight ) );
    const bool magnifier = m.tool == Tool::Loupe;
    {
        QSignalBlocker l ( lineStyle ), shape ( lensShape ), annotated ( lensMarks ), link ( lensLink );
        lineStyle->setVisible ( m.tool == Tool::Line );
        lineStyle->setCurrentIndex ( m.lineStyle );
        lensShape->setVisible ( magnifier );
        lensShape->setCurrentIndex ( m.rectangular ? 1 : 0 );
        lensMarks->setVisible ( magnifier && width () >= 620 );
        lensLink->setVisible ( magnifier && width () >= 700 );
        lensMarks->setChecked ( m.includeMarks );
        lensLink->setChecked ( m.connector );
        if ( magnifier )
        {
            sizeTitle->setText ( "倍率" );
            sizeEdit->setRange ( 100, 800 );
            sizeEdit->setSingleStep ( 10 );
            sizeEdit->setSuffix ( "%" );
            sizeEdit->setValue ( qRound ( m.factor * 100 ) );
        }
        else
            sizeEdit->setSingleStep ( 1 );
    }
    shapeTools->setVisible ( m.tool == Tool::Box || m.tool == Tool::Oval );
    fill->setChecked ( m.filled );
    radius->setVisible ( m.tool == Tool::Box );
    radius->setValue ( qRound ( m.radius < 0 ? m.weight : m.radius ) );
    textTools->setVisible ( text );
    if ( text )
    {
        family->setCurrentText ( m.font ().family () );
        family->setVisible ( width () >= 700 );
        bold->setChecked ( m.bold );
        italic->setChecked ( m.italic );
        underline->setChecked ( m.underline );
        background->setChecked ( m.textBackground );
        outline->setChecked ( m.textOutline );
    }
    objectTools->setVisible ( current >= 0 && width () >= ( text ? 585 : 525 ) );
    rotate->setVisible ( !isAxis ( m.tool ) && !magnifier );
    // Resolve nested layouts before positioning the floating strip. Changes
    // in font, active tool or viewport width can hide entire groups.
    for ( auto group : { palette, sizeTools, shapeTools, textTools, objectTools } )
        if ( !group->isHidden () )
            group->layout ()->activate ();
    options->layout ()->invalidate ();
    options->resize ( options->sizeHint () );
    options->layout ()->activate ();
}

QString Canvas::toolPreference () const
{
    const auto& prefs = PixProfile::values ();
    if ( pinEditor && prefs.value ( "Mark.rememberLastToolInPin" ).toBool () )
        return "annotation/pinTool";
    if ( fromScreen && !pinEditor && prefs.value ( "Mark.rememberLastToolInScreenShot" ).toBool () )
        return "annotation/captureTool";
    return {};
}

Tool Canvas::rememberedTool () const
{
    const QString key = toolPreference ();
    if ( key.isEmpty () )
        return Tool::Select;
    const int value = QSettings ().value ( key, 0 ).toInt ();
    return value > 0 && value <= int ( Tool::Loupe ) ? Tool ( value ) : Tool::Select;
}

void Canvas::setTool ( Tool next )
{
    if ( drag != Idle )
        return;
    if ( !linePoints.isEmpty () )
        finishLine ( true );
    if ( input )
        finishText ( true );
    if ( eraser )
        unsetCursor ();
    eraser = false;
    tool   = next;
    // Dismissing a tool or entering a one-shot dialog is not a new drawing choice.
    if ( next > Tool::Select && next <= Tool::Loupe && !selection.isEmpty () )
    {
        const QString key = toolPreference ();
        if ( !key.isEmpty () )
            QSettings ().setValue ( key, int ( next ) );
    }
    current = -1;
    for ( int i = 0; i < tips.size (); ++i )
        buttons[ i ]->setChecked ( i == int ( tool ) );
    positionTools ();
    update ();
}
void Canvas::changeStyle ( const std::function<void ( Mark& )>& change )
{
    if ( drag != Idle )
        return;
    const auto target = current < 0 ? tool : marks.at ( current ).tool;
    change ( presets[ target ] );
    if ( current >= 0 )
    {
        change ( marks[ current ] );
        commit ();
    }
    else
    {
        syncStyle ();
        update ();
    }
}
void Canvas::changeColor ( QColor color )
{
    ink = color;
    changeStyle (
        [ color ] ( Mark& m )
        {
            m.ink = color;
        }
    );
}
void Canvas::changeSize ( int value )
{
    changeStyle (
        [ value ] ( Mark& m )
        {
            if ( m.tool == Tool::Text )
                m.textSize = value;
            else if ( m.tool == Tool::Loupe )
                m.factor = value / 100.;
            else if ( isEffect ( m.tool ) )
                m.mosaicSize = value;
            else
                m.weight = value;
        }
    );
}
void Canvas::duplicate ()
{
    if ( current < 0 )
        return;
    Mark copy = marks.at ( current );
    copy.translate ( { 12, 12 } );
    marks << copy;
    current = int ( marks.size () ) - 1;
    commit ();
}
void Canvas::removeCurrent ()
{
    if ( current < 0 )
        return;
    marks.removeAt ( current );
    current = -1;
    commit ();
}
void Canvas::turn ( qreal degrees )
{
    if ( current < 0 || isAxis ( marks.at ( current ).tool ) || marks.at ( current ).tool == Tool::Loupe )
        return;
    auto& m = marks[ current ];
    m.angle = std::remainder ( m.angle + degrees, 360. );
    commit ();
}

void Canvas::commit ()
{
    qr->invalidate ();
    undoList << marks;
    if ( undoList.size () > 100 )
        undoList.removeFirst ();
    redoList.clear ();
    positionTools ();
    update ();
}
void Canvas::undo ( bool forward )
{
    if ( drag != Idle )
        return;
    if ( forward && !redoList.empty () )
        undoList << redoList.takeLast ();
    else if ( !forward && undoList.size () > 1 )
        redoList << undoList.takeLast ();
    qr->invalidate ();
    marks   = undoList.constLast ();
    current = -1;
    positionTools ();
    update ();
}

QPoint Canvas::toPixel ( QPointF pos ) const
{
    auto v = ( pos - origin ) / scale;
    return { clamp ( qFloor ( v.x () ), 0, image.width () - 1 ), clamp ( qFloor ( v.y () ), 0, image.height () - 1 ) };
}
QRectF Canvas::viewRect ( QRectF r ) const
{
    return { origin + r.topLeft () * scale, r.size () * scale };
}
void Canvas::resizeEvent ( QResizeEvent* )
{
    updateLayout ();
    if ( privacy )
        privacy->setGeometry ( rect () );
}
void Canvas::updateLayout ()
{
    const auto reserved =
        pinEditor ? qMin ( height () / 2, width () >= ( toolGroups.empty () ? 840 : 680 ) ? 128 : 172 ) : 0;
    scale = zoom * qMin ( double ( width () ) / image.width (), double ( height () - reserved ) / image.height () );
    if ( pinEditor )
        scale = qMin ( scale, zoom );
    QPointF center ( ( width () - image.width () * scale ) / 2., ( height () - image.height () * scale ) / 2. );
    auto    dx = qMax ( 0., -center.x () ), dy = qMax ( 0., -center.y () );
    pan    = { qBound ( -dx, pan.x (), dx ), qBound ( -dy, pan.y (), dy ) };
    origin = center + pan;
    if ( pinEditor && center.y () > 0 )
        origin.ry () -= qMin ( center.y (), reserved / 2. );
    if ( pointerHere && selection.isEmpty () && drag == Idle )
        hoverAt ( cursorLocal, bypassHeld );
    positionTools ();
    update ();
}
void Canvas::positionTools ()
{
    auto r       = viewRect ( selection ).intersected ( rect () );
    bool visible = showTools && !input && !r.isEmpty () && drag == Idle;
    bar->setVisible ( visible );
    options->setVisible ( visible && ( current >= 0 || ( tool != Tool::Select && tool != Tool::Spotlight ) ) );
    positionSelectionTools ();
    if ( !visible )
    {
        qr->position ( {}, {}, {} );
        return;
    }
    if ( !options->isHidden () )
        syncStyle ();
    buttons[ tips.size () ]->setEnabled ( undoList.size () > 1 );
    buttons[ tips.size () + 1 ]->setEnabled ( !redoList.empty () );
    auto order = buttons;
    order.move ( int ( Tool::Blur ), int ( Tool::Mosaic ) + 1 );
    if ( !toolGroups.isEmpty () )
    {
        syncToolGroups ();
        order = toolGroups + buttons.mid ( tips.size () );
    }
    if ( pinEditor )
    {
        for ( auto* b : { recordButton, scrollButton, cornerButton } )
        {
            b->hide ();
            order.removeOne ( b );
        }
    }
    else if ( cutout.isEmpty () )
        order.insert ( 1, cornerButton );
    const int toolCount = int ( order.indexOf ( buttons.at ( tips.size () ) ) );
    const int count     = int ( order.size () );
    int       required  = 0;
    for ( auto b : order )
        required += b->width () + 3;
    const bool single  = width () >= required + 62;
    int        section = 0, left = 7, top = 7, span = 0;
    for ( auto divider : dividers )
        divider->hide ();
    for ( int i = 0; i < count; ++i )
    {
        if ( !single && left > 7 && left + order[ i ]->width () > width () - 27 )
        {
            top += 37;
            left = 7;
        }
        if ( single && ( i == toolCount || i == toolCount + 2 || i == count - 2 ) )
        {
            auto divider = dividers[ section++ ];
            divider->move ( left + 3, 14 );
            divider->show ();
            left += 10;
        }
        order[ i ]->move ( left, top );
        left += order[ i ]->width () + 3;
        span = qMax ( span, left );
    }
    bar->resize ( span + 4, top + 41 );
    const int total = bar->height ()
                    + ( !cornerBar->isHidden () ? cornerBar->height () + 7
                        : options->isHidden ()  ? 0
                                                : options->height () + 7 );
    int       x     = clamp ( qRound ( r.right () ) - bar->width (), 10, width () - bar->width () - 10 );
    int       y     = qRound ( r.bottom () ) + 13;
    if ( y + total > height () - 10 )
        y = ( r.top () > total + 16 ) ? qRound ( r.top () ) - total - 12 : height () - total - 13;
    if ( current >= 0 )
    {
        const auto& m      = marks.at ( current );
        auto        bounds = viewRect ( m.rotation ().mapRect ( m.bounds () ) ).adjusted ( -10, -42, 10, 10 );
        if ( bounds.intersects ( QRectF ( x, y, bar->width (), total ) ) && bounds.top () > total + 16 )
            y = 10;
    }
    bar->move ( x, qMax ( 8, y ) );
    qr->position ( selection, r.toAlignedRect (), QRect ( bar->pos (), QSize ( bar->width (), total ) ) );
    cornerBar->move ( clamp ( x, 8, width () - cornerBar->width () - 8 ), bar->geometry ().bottom () + 7 );
    options->move (
        clamp ( x + bar->width () - options->width (), 8, width () - options->width () - 8 ),
        bar->geometry ().bottom () + 7
    );
}
int Canvas::edgeAt ( QPointF pos ) const
{
    auto box = viewRect ( selection );
    if ( box.isEmpty () || !box.adjusted ( -8, -8, 8, 8 ).contains ( pos ) )
        return 0;
    auto x = pos.x (), y = pos.y ();
    return ( qAbs ( x - box.left () ) < 8      ? Left
               : qAbs ( x - box.right () ) < 8 ? Right
                                               : 0 )
         | ( qAbs ( y - box.top () ) < 8      ? Top
             : qAbs ( y - box.bottom () ) < 8 ? Bottom
                                              : 0 );
}

int Canvas::markAt ( QPointF pos ) const
{
    // Brush strokes must still be able to start on top of each other.
    // Switch to Select to move a freehand stroke.
    if ( ( !editExisting && !eraser ) || freehand ( tool ) || !viewRect ( selection ).contains ( pos ) )
        return -1;
    const QPointF pixel = ( pos - origin ) / scale;
    for ( int i = int ( marks.size () ) - 1; i >= 0; --i )
    {
        const auto& m = marks.at ( i );
        if ( ( tool == Tool::Select || tool == m.tool ) && m.hit ( pixel, 5 / scale ) )
            return i;
    }
    return -1;
}
void Canvas::eraseAt ( QPointF pos )
{
    if ( const int index = markAt ( pos ); index >= 0 )
    {
        marks.removeAt ( index );
        update ();
    }
}
QPointF Canvas::handlePos ( const Mark& m, int id ) const
{
    if ( isAxis ( m.tool ) )
        return origin + ( id == 0 ? m.start : m.end ) * scale;
    auto point = atHandle ( m.bounds (), id == TurnHandle ? 1 : id );
    if ( id == TurnHandle )
        point.ry () -= 29 / scale;
    return origin + m.rotation ().map ( point ) * scale;
}
int Canvas::handleAt ( QPointF pos ) const
{
    if ( current < 0 )
        return -1;
    const auto& m = marks.at ( current );
    if ( m.tool == Tool::Line && !m.path.isEmpty () )
    {
        for ( int n = 0; n < m.path.size (); ++n )
            if ( QLineF ( pos, origin + m.path.at ( n ) * scale ).length () <= 8 )
                return 100 + n;
        return -1;
    }
    if ( !isAxis ( m.tool ) && m.bounds ().isEmpty () )
        return -1;
    const auto extent   = m.bounds ().size () * scale;
    int        closest  = -1;
    qreal      distance = 8;
    for ( int i = 0; i < ( isAxis ( m.tool ) ? 2 : 9 ); ++i )
    {
        if ( !showHandle ( m, extent, i ) )
            continue;
        qreal d = QLineF ( pos, handlePos ( m, i ) ).length ();
        if ( d < distance )
        {
            closest  = i;
            distance = d;
        }
    }
    return closest;
}
void Canvas::drawHandles ( QPainter& p, const Mark& m ) const
{
    if ( m.tool == Tool::Line && !m.path.isEmpty () )
    {
        p.save ();
        p.setPen ( QPen ( Theme::accentColor (), 2 ) );
        p.setBrush ( Qt::white );
        for ( auto node : m.path )
            p.drawEllipse ( origin + node * scale, 4.5, 4.5 );
        p.restore ();
        return;
    }
    if ( !isAxis ( m.tool ) && m.bounds ().isEmpty () )
        return;
    const auto extent = m.bounds ().size () * scale;
    if ( m.tool != Tool::Loupe && !isAxis ( m.tool ) && !showHandle ( m, extent, TurnHandle ) )
        return;
    const QColor handleInk = Theme::accentColor ();
    p.save ();
    p.setBrush ( Qt::NoBrush );
    if ( !isAxis ( m.tool ) )
    {
        QPolygonF border;
        for ( int i : { 0, 2, 4, 6 } )
            border << handlePos ( m, i );
        p.setPen ( QPen ( QColor ( 255, 255, 255, 215 ), 2 ) );
        p.drawPolygon ( border );
        p.setPen ( QPen ( handleInk, 1.4, Qt::DashLine ) );
        p.drawPolygon ( border );
        if ( m.tool != Tool::Loupe )
        {
            const auto pivot = handlePos ( m, TurnHandle );
            p.setPen ( QPen ( handleInk, 1.5 ) );
            p.drawLine ( handlePos ( m, 1 ), pivot );
            p.setBrush ( Qt::white );
            p.drawEllipse ( pivot, 10., 10. );
            glyph ( Rotate, handleInk ).paint ( &p, QRect ( pivot.toPoint () - QPoint ( 7, 7 ), QSize ( 14, 14 ) ) );
            if ( drag == TurnMark )
            {
                auto tag = QRectF ( pivot + QPointF ( 16, -12 ), QSizeF ( 54, 24 ) );
                p.setPen ( QPen ( QColor ( 255, 255, 255, 28 ), 1 ) );
                p.setBrush ( QColor ( 24, 27, 33, 242 ) );
                p.drawRoundedRect ( tag, 6, 6 );
                p.setPen ( Qt::white );
                p.drawText ( tag, Qt::AlignCenter, QString::number ( qRound ( m.angle ) ) + "°" );
            }
        }
    }
    p.setPen ( QPen ( handleInk, 1.8 ) );
    p.setBrush ( Qt::white );
    for ( int i = 0; i < ( isAxis ( m.tool ) ? 2 : 8 ); ++i )
    {
        if ( !showHandle ( m, extent, i ) )
            continue;
        p.drawEllipse ( handlePos ( m, i ), 4.6, 4.6 );
    }
    p.restore ();
}
void Canvas::transformMark ( QPointF pos, bool snap )
{
    auto& m             = marks[ current ];
    m                   = preview;
    const QRectF before = preview.bounds ();
    if ( handle >= 100 && m.tool == Tool::Line )
    {
        const int index = handle - 100;
        auto      node  = m.path.at ( index ) + point - anchor;
        if ( snap && m.path.size () >= 2 )
        {
            QLineF segment ( m.path.at ( index ? index - 1 : 1 ), node );
            segment.setAngle ( qRound ( segment.angle () / 45. ) * 45. );
            node = segment.p2 ();
        }
        m.path[ index ] = node;
        m.start         = m.path.first ();
        m.end           = m.path.last ();
        return;
    }
    if ( drag == TurnMark )
    {
        const auto center = origin + before.center () * scale;
        if ( QLineF ( pos, center ).length () < 2 )
            return;
        double angle = preview.angle + QLineF ( center, dragOrigin ).angle () - QLineF ( center, pos ).angle ();
        m.angle      = std::remainder ( snap ? qRound ( angle / 15. ) * 15. : angle, 360. );
        return;
    }
    if ( isAxis ( m.tool ) )
    {
        auto& endpoint = handle == 0 ? m.start : m.end;
        auto  fixed    = handle == 0 ? m.end : m.start;
        endpoint += point - anchor;
        if ( snap )
        {
            QLineF axis ( fixed, endpoint );
            axis.setAngle ( 15. * qRound ( axis.angle () / 15. ) );
            endpoint = axis.p2 ();
        }
        return;
    }
    const auto turn = preview.rotation (), inverse = turn.inverted ();
    const auto delta  = inverse.map ( ( pos - origin ) / scale ) - inverse.map ( ( dragOrigin - origin ) / scale );
    const auto fixed  = atHandle ( before, ( handle + 4 ) % 8 );
    auto       corner = atHandle ( before, handle );
    QRectF     box    = before;
    if ( corner.x () < fixed.x () )
        box.setLeft ( qMin ( corner.x () + delta.x (), fixed.x () - 2 ) );
    if ( corner.x () > fixed.x () )
        box.setRight ( qMax ( corner.x () + delta.x (), fixed.x () + 2 ) );
    if ( corner.y () < fixed.y () )
        box.setTop ( qMin ( corner.y () + delta.y (), fixed.y () - 2 ) );
    if ( corner.y () > fixed.y () )
        box.setBottom ( qMax ( corner.y () + delta.y (), fixed.y () + 2 ) );
    if ( proportional ( m.tool ) || ( snap && handle % 2 == 0 ) )
    {
        qreal ratio = QLineF ( fixed, atHandle ( box, handle ) ).length () / QLineF ( fixed, corner ).length ();
        if ( m.tool == Tool::Text )
            m.textSize = qBound ( 4., qreal ( qRound ( m.textSize * ratio ) ), 300. );
        else if ( m.tool == Tool::Index )
            m.weight =
                qBound ( 1., qreal ( qRound ( ( ( 11 + 2 * m.weight ) * ratio - 11 ) / 2 ) ), qreal ( maxPenWidth ) );
        else
            box = QRectF ( fixed, fixed + ( corner - fixed ) * ratio ).normalized ();
    }
    if ( !proportional ( m.tool ) )
    {
        if ( m.path.isEmpty () )
        {
            m.start = box.topLeft ();
            m.end   = box.bottomRight ();
        }
        else
        {
            QTransform resize;
            resize.translate ( box.x (), box.y () )
                .scale ( box.width () / before.width (), box.height () / before.height () )
                .translate ( -before.x (), -before.y () );
            m.path  = resize.map ( m.path );
            m.start = m.path.first ();
            m.end   = m.path.last ();
        }
    }
    // The opposite control stays fixed in image coordinates, even after
    // rotating or remeasuring a text label.
    const auto lock = atHandle ( m.bounds (), ( handle + 4 ) % 8 );
    m.translate ( turn.map ( fixed ) - m.rotation ().map ( lock ) );
}

QString Canvas::sampleText () const
{
    const auto color = image.pixelColor ( point );
    if ( rgb )
        return QString ( "rgb(%1, %2, %3)" ).arg ( color.red () ).arg ( color.green () ).arg ( color.blue () );
    return PixProfile::values ().isEmpty () ? color.name ().toUpper () : color.name ();
}
QPoint Canvas::samplePoint () const
{
    return relative && !selection.isEmpty () ? point - selection.topLeft () : point;
}
QRect Canvas::lensRect () const
{
    const int size  = ( 2 * qMax ( 2, qRound ( 60. / magnification ) ) + 1 ) * magnification;
    const int panel = qMax ( 174, size );
    auto      pos   = origin + QPointF ( point ) * scale;
    int       x = qRound ( pos.x () ) + 24, y = qRound ( pos.y () ) + 24;
    if ( x + panel + 24 > width () )
        x -= panel + 62;
    if ( y + size + 80 > height () )
        y -= size + 114;
    return { qMax ( 6, x ), qMax ( 6, y ), panel + 12, size + 61 };
}
void Canvas::drawLens ( QPainter& p ) const
{
    const auto bounds = lensRect ();
    const int  cell = magnification, size = bounds.height () - 61, span = size / cell, center = ( span / 2 ) * cell;
    p.save ();
    p.translate ( bounds.topLeft () );
    p.setPen ( QPen ( QColor ( 255, 255, 255, 36 ), 1 ) );
    p.setBrush ( QColor ( 24, 27, 33, 246 ) );
    p.drawRoundedRect ( QRectF ( QPointF (), bounds.size () ), 10, 10 );
    p.translate ( 6, 6 );
    p.save ();
    p.translate ( ( bounds.width () - 12 - size ) / 2, 0 );
    p.setRenderHint ( QPainter::SmoothPixmapTransform, false );
    p.drawImage (
        QRect ( 0, 0, size, size ),
        image,
        QRect ( point - QPoint ( span / 2, span / 2 ), QSize ( span, span ) )
    );
    p.setPen ( QPen ( QColor ( 10, 32, 42, 60 ), 1 ) );
    for ( int i = 0; i <= span; ++i )
    {
        p.drawLine ( 0, i * cell, size, i * cell );
        p.drawLine ( i * cell, 0, i * cell, size );
    }
    p.setBrush ( Qt::NoBrush );
    p.setPen ( QPen ( Qt::black, 4 ) );
    p.drawRect ( center, center, cell, cell );
    p.setPen ( QPen ( Theme::accentColor (), 2 ) );
    p.drawRect ( center, center, cell, cell );
    p.restore ();
    auto font = p.font ();
    font.setPixelSize ( 12 );
    p.setFont ( font );
    auto sample = image.pixelColor ( point );
    p.fillRect ( 3, size + 9, 15, 15, sample );
    p.setPen ( Qt::white );
    p.drawText ( 24, size + 22, sampleText () + "   C" );
    p.setPen ( QColor ( "#94a3b8" ) );
    const auto xy = samplePoint ();
    p.drawText (
        3,
        size + 43,
        QString ( "%1  X %2   Y %3" )
            .arg ( relative && !selection.isEmpty () ? "选区" : "屏幕" )
            .arg ( xy.x () )
            .arg ( xy.y () )
    );
    p.restore ();
}

void Canvas::paintEvent ( QPaintEvent* )
{
    QPainter p ( this );
    p.setRenderHints ( QPainter::Antialiasing | QPainter::TextAntialiasing );
    p.fillRect ( rect (), QColor ( "#121418" ) );
    p.save ();
    p.translate ( origin );
    p.scale ( scale, scale );
    p.setRenderHint ( QPainter::SmoothPixmapTransform, scale < 1 );
    p.drawImage ( QPoint (), image );
    auto mask = selectedPath ();
    if ( !mask.isEmpty () )
        p.setClipPath ( mask );
    else
        p.setClipRect ( selection );
    for ( int i = 0; i < marks.size (); ++i )
        if ( i != editing )
        {
            const auto& m = marks.at ( i );
            if ( m.tool == Tool::Loupe )
                m.drawLoupe ( p, image, marks, selection, mask );
            else
                m.draw ( p, image, mask );
        }
    if ( !linePoints.isEmpty () )
        drawLinePreview ( p );
    if ( drag == Draw )
    {
        if ( preview.tool == Tool::Loupe )
            preview.drawLoupe ( p, image, marks, selection, mask );
        else
            preview.draw ( p, image, mask );
    }
    p.restore ();
    if ( pinEditor )
    {
        if ( current >= 0 && !input )
            drawHandles ( p, marks.at ( current ) );
        return;
    }
    const bool hovering = selection.isEmpty () && !region.isEmpty ();
    auto       box      = hovering ? hoverBox () : viewRect ( selection );
    const bool drafting = selection.isEmpty () && mode != Mode::Rect;
    if ( drafting )
        drawSelectionDraft ( p );
    else if ( hovering )
    {
        // A plain hover only needs four spans. Rasterizing a screen-sized
        // antialiased path on every edge movement is expensive at 4K.
        const auto hole  = box.intersected ( rect () );
        const auto shade = Theme::maskColor ();
        p.setRenderHint ( QPainter::Antialiasing, false );
        p.fillRect ( QRectF ( 0, 0, width (), hole.top () ), shade );
        p.fillRect ( QRectF ( 0, hole.bottom (), width (), height () - hole.bottom () ), shade );
        p.fillRect ( QRectF ( 0, hole.top (), hole.left (), hole.height () ), shade );
        p.fillRect ( QRectF ( hole.right (), hole.top (), width () - hole.right (), hole.height () ), shade );
        p.setRenderHint ( QPainter::Antialiasing );
    }
    else
    {
        QPainterPath shade;
        shade.addRect ( rect () );
        if ( !mask.isEmpty () )
        {
            QTransform t;
            t.translate ( origin.x (), origin.y () );
            t.scale ( scale, scale );
            mask = t.map ( mask );
            shade.addPath ( mask );
        }
        else if ( !selection.isEmpty () )
            shade.addRect ( box );
        p.fillPath ( shade, Theme::maskColor () );
    }
    if ( !selection.isEmpty () )
    {
        p.setBrush ( Qt::NoBrush );
        auto outline = [ & ] ( QColor color, qreal width )
        {
            p.setPen ( QPen ( color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
            if ( mask.isEmpty () )
                p.drawRect ( box );
            else
                p.drawPath ( mask );
        };
        const QColor liveAccent = Theme::accentColor ();
        outline ( QColor ( 255, 255, 255, 210 ), borderWidth + 1.0 );
        outline ( liveAccent, borderWidth );
        if ( !mask.isEmpty () )
        {
            if ( !cutout.isEmpty () )
            {
                p.setPen ( QPen ( QColor ( 255, 255, 255, 130 ), 1, Qt::DashLine ) );
                p.drawRect ( box );
                p.setPen ( QPen ( liveAccent, 1.5 ) );
            }
        }
        p.setBrush ( Qt::white );
        p.setPen ( QPen ( liveAccent, 1.4 ) );
        for ( int i = 0; i < 3; ++i )
            for ( int j = 0; j < 3; ++j )
                if ( i != 1 || j != 1 )
                    p.drawEllipse ( box.topLeft () + QPointF ( i * box.width () / 2, j * box.height () / 2 ), 4., 4. );
        if ( current >= 0 && !input )
            drawHandles ( p, marks.at ( current ) );
        auto text = QString ( "%1 × %2 px" ).arg ( selection.width () ).arg ( selection.height () );
        if ( recentIndex >= 0 )
            text += QString ( "  ·  %1/%2" ).arg ( recentIndex + 1 ).arg ( recentCrops.size () );
        if ( shotIndex >= 0 )
            text += QString ( "  历史 %1/%2" ).arg ( shotIndex + 1 ).arg ( archivedShots.size () );
        const int w   = p.fontMetrics ().horizontalAdvance ( text ) + 20;
        auto      tag = QRect (
            clamp ( qRound ( box.x () ), 8, width () - w - 8 ),
            clamp ( qRound ( box.y () ) - 32, 8, height () - 34 ),
            w,
            24
        );
        p.setPen ( QPen ( QColor ( 255, 255, 255, 28 ), 1 ) );
        p.setBrush ( QColor ( 24, 27, 33, 238 ) );
        p.drawRoundedRect ( tag, 6, 6 );
        p.setPen ( QColor ( "#eef2f6" ) );
        p.drawText ( tag, Qt::AlignCenter, text );
    }
    else if ( showTools )
    {
        QRect tag;
        if ( hovering && !drafting )
        {
            const QColor liveAccent = Theme::accentColor ();
            p.setPen ( QPen ( QColor ( 255, 255, 255, 220 ), 2.5 ) );
            p.drawRect ( box );
            p.setPen ( QPen ( liveAccent, 1.6 ) );
            p.drawRect ( box );
            const auto text       = hoverLabel ( region, regionRoles.value ( region ), levels );
            const int  labelWidth = p.fontMetrics ().horizontalAdvance ( text ) + 20;
            const auto target     = viewRect ( region );
            const auto movingTag  = tagAt ( box, target, size (), labelWidth );
            tag                   = tagAt ( target, target, size (), labelWidth );
            p.save ();
            if ( hoverFrame.isActive () && drag == Idle )
                p.setOpacity ( qBound ( 0., hoverClock.elapsed () / 44., 1. ) );
            p.setPen ( Qt::NoPen );
            p.setBrush ( liveAccent );
            p.drawRoundedRect ( movingTag, 6, 6 );
            p.setPen ( Qt::white );
            p.drawText ( movingTag, Qt::AlignCenter, text );
            p.restore ();
        }
        const QString modeLabel = detectMode == SnapDetectionMode::Elements ? "UI 元素"
                                : detectMode == SnapDetectionMode::Windows  ? "仅窗口"
                                                                            : "像素边缘";
        QString tip = hovering
                        ? QString ( "%1  ·  滚轮切层  ·  Tab 切换检测  ·  Shift 跳过  ·  单击选取" ).arg ( modeLabel )
                        : QString ( "拖动框选  ·  %1  ·  Tab 切换  ·  C 取色  ·  Esc 退出" ).arg ( modeLabel );
        if ( onSelect == Output::Record )
            tip = "录屏   松开鼠标开始录制   ·   滚轮切层   ·   Esc 取消";
        else if ( onSelect == Output::Long )
            tip = "长截图   框选后直接滚动   ·   滚轮切层   ·   Esc 取消";
        else if ( mode == Mode::Lasso )
            tip = "按住左键圈选  ·  松开闭合  ·  Ctrl+Tab 切换模式";
        else if ( mode == Mode::Polygon )
            tip = "单击加点  ·  右键撤回  ·  双击或 Enter 闭合";
        else if ( mode == Mode::Multiple )
            tip = "单击或框选添加  ·  Alt 减选  ·  Ctrl+Z 撤销  ·  Enter 完成";
        const int w = qMin ( width () - 12, p.fontMetrics ().horizontalAdvance ( tip ) + 32 );
        const int y = pointerHere && cursorLocal.y () > height () - 90 ? 18 : height () - 48;
        QRect     hint ( ( width () - w ) / 2, y, w, 30 );
        if ( hint.intersects ( tag ) )
            hint.moveTop ( y == 18 ? height () - 48 : 18 );
        p.setPen ( QPen ( QColor ( 255, 255, 255, 24 ), 1 ) );
        p.setBrush ( QColor ( 24, 27, 33, 232 ) );
        p.drawRoundedRect ( hint, 7, 7 );
        p.setPen ( QColor ( "#e5e9f0" ) );
        p.drawText ( hint, Qt::AlignCenter, p.fontMetrics ().elidedText ( tip, Qt::ElideRight, w - 12 ) );
    }
    if ( lens )
        drawLens ( p );
}
void Canvas::addText ( int index )
{
    if ( input )
        return;
    editing = index;
    if ( index >= 0 )
        preview = marks.at ( index );
    textPanel = strip ( this );
    textPanel->setAttribute ( Qt::WA_NoMousePropagation );
    auto col = new QVBoxLayout ( textPanel );
    col->setContentsMargins ( 9, 9, 9, 7 );
    col->setSpacing ( 5 );
    input = new QPlainTextEdit;
    input->setObjectName ( "annotationText" );
    input->setPlainText ( preview.text );
    input->setPlaceholderText ( "输入标注文字" );
    input->setTabChangesFocus ( false );
    input->setLineWrapMode ( QPlainTextEdit::NoWrap );
    auto font = preview.font ();
    font.setPixelSize ( qBound ( 15, qRound ( font.pixelSize () * scale ), 36 ) );
    input->setFont ( font );
    input->setStyleSheet ( QString ( "QPlainTextEdit {background:%1;color:%2;border:none;}" )
            .arg ( preview.ink.lightness () > 180 ? "#263c45" : "#f3f7f7", preview.ink.name () ) );
    col->addWidget ( input );
    auto controls = new QHBoxLayout;
    controls->addWidget ( label ( "Enter 确认   ·   Shift+Enter 换行", "hint" ) );
    controls->addStretch ();
    controls->addWidget ( actionButton (
        Close,
        "取消文字",
        [ this ]
        {
            finishText ( false );
        }
    ) );
    controls->addWidget ( actionButton (
        Check,
        "确认文字",
        [ this ]
        {
            finishText ( true );
        },
        true
    ) );
    col->addLayout ( controls );
    textPanel->resize ( qMin ( 400, width () - 16 ), 134 );
    auto pos = origin + preview.start * scale;
    textPanel->move (
        clamp ( qRound ( pos.x () ) - 14, 8, width () - textPanel->width () - 8 ),
        clamp ( qRound ( pos.y () ) - 14, 8, height () - textPanel->height () - 8 )
    );
    input->installEventFilter ( this );
    textPanel->show ();
    input->setFocus ();
    positionTools ();
    update ();
}
bool Canvas::eventFilter ( QObject* watched, QEvent* event )
{
    if ( ( watched == sizeEdit || watched == radius ) && event->type () == QEvent::KeyPress )
    {
        auto      edit = static_cast<QSpinBox*> ( watched );
        const int key  = static_cast<QKeyEvent*> ( event )->key ();
        if ( key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Escape )
        {
            if ( key == Qt::Key_Escape )
                edit->setValue ( edit->value () );
            else
                edit->interpretText ();
            setFocus ();
            return true;
        }
    }
    if ( watched == input && event->type () == QEvent::KeyPress )
    {
        auto k = static_cast<QKeyEvent*> ( event );
        if ( k->key () == Qt::Key_Escape )
        {
            finishText ( false );
            return true;
        }
        if ( ( k->key () == Qt::Key_Return || k->key () == Qt::Key_Enter )
             && !k->modifiers ().testFlag ( Qt::ShiftModifier ) )
        {
            finishText ( true );
            return true;
        }
    }
    return QWidget::eventFilter ( watched, event );
}
void Canvas::finishText ( bool keep )
{
    if ( !input )
        return;
    auto text = input->toPlainText ();
    input->removeEventFilter ( this );
    textPanel->hide ();
    textPanel->deleteLater ();
    input     = nullptr;
    textPanel = nullptr;
    if ( keep && !text.trimmed ().isEmpty () )
    {
        preview.text = text;
        if ( editing >= 0 )
            marks[ editing ] = preview;
        else
        {
            marks << preview;
            current = int ( marks.size () ) - 1;
        }
        commit ();
    }
    editing = -1;
    setFocus ();
    positionTools ();
    update ();
}

void Canvas::mousePressEvent ( QMouseEvent* e )
{
    if ( drag != Idle )
        return;
    if ( input )
    {
        finishText ( e->button () == Qt::LeftButton );
        return;
    }
    setFocus ( Qt::MouseFocusReason );
    if ( !linePoints.isEmpty () )
    {
        if ( e->button () == Qt::RightButton )
            finishLine ( true );
        else if ( e->button () == Qt::LeftButton )
        {
            lineEnd = linePoint ( e );
            if ( linePoints.last () != lineEnd )
                linePoints << lineEnd;
            update ();
        }
        return;
    }
    if ( e->button () == Qt::RightButton )
    {
        if ( eraser || tool != Tool::Select || current >= 0 )
            setTool ( Tool::Select );
        else if ( !vertices.isEmpty () )
        {
            vertices.removeLast ();
            positionTools ();
            update ();
        }
        else if ( !pieces.isEmpty () )
            stepPiece ( false );
        else if ( !selection.isEmpty () && !pinEditor )
        {
            chooseMode ( mode );
            hoverAt ( e->position (), e->modifiers ().testFlag ( Qt::ShiftModifier ) );
            positionTools ();
            update ();
        }
        else
            close ();
        return;
    }
    if ( e->button () == Qt::MiddleButton )
    {
        if ( !PixProfile::values ().isEmpty () && !selection.isEmpty () && !e->modifiers () )
            return emit requested ( Output::Pin );
        clearHover ();
        drag     = Pan;
        panStart = e->position () - pan;
        setCursor ( Qt::ClosedHandCursor );
        positionTools ();
        return;
    }
    if ( e->button () != Qt::LeftButton )
        return;
    if ( eraser && !selection.isEmpty () )
    {
        drag = Erase;
        eraseAt ( e->position () );
        return;
    }
    original = selection;
    anchor = point = toPixel ( e->position () );
    recentIndex    = -1;
    if ( pickPoint ( e ) )
        return;
    if ( selection.isEmpty () )
    {
        hoverAt ( e->position (), bypassHeld || e->modifiers ().testFlag ( Qt::ShiftModifier ) );
        if ( !region.isEmpty () )
        {
            drag = Pending;
            lens = false;
            update ();
            return;
        }
    }
    clearHover ();
    dragOrigin = e->position ();
    handle     = handleAt ( dragOrigin );
    if ( handle >= 0 )
    {
        preview = marks.at ( current );
        drag    = handle == TurnHandle ? TurnMark : ResizeMark;
        lens    = false;
        positionTools ();
        return;
    }
    current = -1;
    edges   = pinEditor ? 0 : edgeAt ( e->position () );
    lens    = false;
    if ( edges && tool == Tool::Select )
        drag = Adjust;
    else if ( !viewRect ( selection ).contains ( e->position () ) )
    {
        if ( pinEditor || !cutout.isEmpty () )
            return;
        drag      = Create;
        selection = QRect ( anchor, anchor );
        tool      = Tool::Select;
        for ( int i = 0; i < tips.size (); ++i )
            buttons[ i ]->setChecked ( i == 0 );
    }
    else if ( int index = markAt ( e->position () ); index >= 0 )
    {
        current    = index;
        preview    = marks.at ( index );
        movingLens = preview.tool == Tool::Loupe && preview.magnified ().contains ( point );
        drag       = Relocate;
    }
    else if ( tool == Tool::Select )
    {
        drag = Move;
    }
    else
    {
        preview       = presets.value ( tool );
        preview.start = preview.end = point;
        preview.ink                 = ink;
        if ( tool == Tool::Index )
        {
            int count = 1;
            for ( const auto& m : std::as_const ( marks ) )
                if ( m.tool == Tool::Index )
                    ++count;
            preview.text = QString::number ( count );
            marks << preview;
            current = int ( marks.size () ) - 1;
            commit ();
            return;
        }
        if ( tool == Tool::Text )
            return addText ();
        if ( freehand ( tool ) )
            preview.path << preview.start;
        drag = Draw;
    }
    positionTools ();
    update ();
}

void Canvas::mouseMoveEvent ( QMouseEvent* e )
{
    if ( input )
        return;
    const QRect oldLens       = lens ? lensRect () : QRect ();
    const bool  wasNearBottom = pointerHere && cursorLocal.y () > height () - 90;
    const auto  oldDepth      = levels.size ();
    cursorLocal               = e->position ();
    point                     = toPixel ( e->position () );
    if ( !linePoints.isEmpty () )
    {
        lineEnd = linePoint ( e );
        update ();
        return;
    }
    auto delta = point - anchor;
    if ( drag == Pending && ( !delta.isNull () || e->modifiers ().testFlag ( Qt::ShiftModifier ) ) )
    {
        clearHover ();
        drag = Create;
    }
    const auto oldRegion = region;
    const auto oldHover  = hoverBox ();
    lens = ( selection.isEmpty () || drag == Create || drag == Adjust || e->modifiers ().testFlag ( Qt::AltModifier ) )
        && lensEnabled;
    switch ( drag )
    {
    case Erase:
        if ( e->buttons ().testFlag ( Qt::LeftButton ) )
            eraseAt ( e->position () );
        break;
    case Trace:
        if ( const auto vertex = cropVertex ( e->position () ); vertices.isEmpty () || vertices.constLast () != vertex )
            vertices << vertex;
        break;
    case Compose:
        if ( !delta.isNull () )
            region = QRect (
                QPoint ( qMin ( point.x (), anchor.x () ), qMin ( point.y (), anchor.y () ) ),
                QPoint ( qMax ( point.x (), anchor.x () ), qMax ( point.y (), anchor.y () ) )
            );
        break;
    case Pending:
        lens = false;
        break;
    case Idle:
    {
        if ( eraser )
        {
            setCursor ( Qt::CrossCursor );
            break;
        }
        if ( selection.isEmpty () )
            hoverAt ( e->position (), bypassHeld || e->modifiers ().testFlag ( Qt::ShiftModifier ) );
        if ( int id = handleAt ( e->position () ); id >= 0 )
        {
            if ( id == TurnHandle )
                setCursor ( Qt::OpenHandCursor );
            else if ( isAxis ( marks.at ( current ).tool ) )
                setCursor ( Qt::CrossCursor );
            else
            {
                static constexpr Qt::CursorShape cursors[] =
                    { Qt::SizeFDiagCursor, Qt::SizeVerCursor, Qt::SizeBDiagCursor, Qt::SizeHorCursor };
                int offset = qRound ( marks.at ( current ).angle / 45. );
                setCursor ( cursors[ ( id + offset + 4 ) % 4 ] );
            }
            break;
        }
        int edge = !pinEditor && tool == Tool::Select ? edgeAt ( e->position () ) : 0;
        if ( edge )
            setCursor ( edgeCursor ( edge ) );
        else if ( markAt ( e->position () ) >= 0 )
            setCursor ( Qt::OpenHandCursor );
        else
            setCursor (
                tool == Tool::Select && viewRect ( selection ).contains ( e->position () ) ? Qt::SizeAllCursor
                                                                                           : Qt::CrossCursor
            );
        break;
    }
    case Pan:
        pan = e->position () - panStart;
        updateLayout ();
        break;
    case Create:
        // QRect::normalized() swaps the half-open edges of an inverted rect.
        // These are inclusive pixel indices, so order them before construction.
        selection = QRect (
            QPoint ( qMin ( point.x (), anchor.x () ), qMin ( point.y (), anchor.y () ) ),
            QPoint ( qMax ( point.x (), anchor.x () ), qMax ( point.y (), anchor.y () ) )
        );
        break;
    case Slide:
    case Move:
        if ( cutout.isEmpty () && e->modifiers ().testFlag ( Qt::ShiftModifier ) )
        {
            if ( qAbs ( delta.x () ) >= qAbs ( delta.y () ) )
                delta.setY ( 0 );
            else
                delta.setX ( 0 );
        }
        selection.moveTopLeft (
            { clamp ( original.left () + delta.x (), 0, image.width () - original.width () ),
                clamp ( original.top () + delta.y (), 0, image.height () - original.height () ) }
        );
        break;
    case Adjust:
        selection = resizeCrop (
            original,
            image.size (),
            edges,
            delta,
            cutout.isEmpty () ? e->modifiers () : Qt::KeyboardModifiers{}
        );
        break;
    case ResizeMark:
    case TurnMark:
        transformMark ( e->position (), e->modifiers ().testFlag ( Qt::ShiftModifier ) );
        break;
    case Relocate:
        marks[ current ] = preview;
        if ( movingLens )
            marks[ current ].offset += delta;
        else
        {
            marks[ current ].translate ( delta );
            if ( preview.tool == Tool::Loupe )
                marks[ current ].offset -= delta;
        }
        break;
    case Draw:
        if ( e->modifiers ().testFlag ( Qt::ShiftModifier ) )
        {
            if ( tool == Tool::Line )
            {
                QLineF segment ( anchor, point );
                segment.setAngle ( qRound ( segment.angle () / 45. ) * 45. );
                point = segment.p2 ().toPoint ();
            }
            else if ( tool == Tool::Box || tool == Tool::Oval || tool == Tool::Loupe || isEffect ( tool ) )
            {
                int len = qMin ( qAbs ( delta.x () ), qAbs ( delta.y () ) );
                point   = anchor + QPoint ( delta.x () < 0 ? -len : len, delta.y () < 0 ? -len : len );
            }
            else if ( qAbs ( delta.x () ) > qAbs ( delta.y () ) )
                point.setY ( anchor.y () );
            else
                point.setX ( anchor.x () );
        }
        preview.end = point;
        if ( !preview.path.empty () && preview.path.last () != point )
            preview.path << QPointF ( point );
        break;
    }
    if ( drag != Idle || !vertices.isEmpty ()
         || ( selection.isEmpty () && wasNearBottom != ( pointerHere && cursorLocal.y () > height () - 90 ) ) )
    {
        update ();
    }
    else
    {
        if ( region != oldRegion || levels.size () != oldDepth )
            update ( hoverDamage ( oldHover, hoverBox (), size () ) );
        // The current and previous lens footprints also need their outlines.
        if ( !oldLens.isEmpty () )
            update ( oldLens.adjusted ( -2, -2, 2, 2 ) );
        if ( lens )
            update ( lensRect ().adjusted ( -2, -2, 2, 2 ) );
    }
}
void Canvas::mouseReleaseEvent ( QMouseEvent* e )
{
    if ( drag == Idle )
        return;
    mouseMoveEvent ( e );
    auto old = drag;
    drag     = Idle;
    lens     = false;
    if ( old == Erase )
    {
        if ( marks.size () != undoList.constLast ().size () )
            commit ();
        return;
    }
    if ( old == Slide )
        setCursor ( edgeCursor ( edges ) );
    if ( old == Trace )
        return finishDraft ();
    if ( old == Compose )
    {
        addPiece ( region );
        clearHover ();
        positionTools ();
        update ();
        return;
    }
    if ( old == Pending )
    {
        selection = region;
        clearHover ();
    }
    if ( old == Pan && selection.isEmpty () )
        hoverAt ( e->position (), e->modifiers ().testFlag ( Qt::ShiftModifier ) );
    if ( ( old == Create || old == Pending ) && onSelect != Output::Edit && selection.width () > 1
         && selection.height () > 1 )
        return emit requested ( onSelect );
    if ( ( old == Create || old == Pending ) && !selection.isEmpty () )
    {
        applyDefaultRounding ();
        setTool ( rememberedTool () );
    }
    if ( old == Draw )
    {
        if ( tool == Tool::Line && QLineF ( e->position (), dragOrigin ).length () < 4 )
        {
            linePoints = { preview.start };
            lineEnd    = preview.start;
            positionTools ();
            update ();
            return;
        }
        if ( tool == Tool::Loupe && ( preview.bounds ().width () < 2 || preview.bounds ().height () < 2 ) )
        {
            const auto box = QRectF ( point - QPoint ( 32, 32 ), QSizeF ( 64, 64 ) ).intersected ( selection );
            preview.start  = box.topLeft ();
            preview.end    = box.bottomRight ();
        }
        if ( isEffect ( tool ) && point == anchor )
        {
            auto delta = QPointF ( preview.weight / 2., preview.weight / 2. );
            preview.start -= delta;
            preview.end += delta;
        }
        if ( preview.start != preview.end || !preview.path.isEmpty () )
        {
            marks << preview;
            current = freehand ( tool ) ? -1 : int ( marks.size () ) - 1;
            commit ();
        }
    }
    if ( old == Relocate && point != anchor )
        commit ();
    if ( old == ResizeMark || old == TurnMark )
    {
        if ( e->position () == dragOrigin )
            marks[ current ] = preview;
        else
            commit ();
    }
    positionTools ();
    update ();
}
void Canvas::mouseDoubleClickEvent ( QMouseEvent* e )
{
    if ( e->button () != Qt::LeftButton )
        return;
    if ( !linePoints.isEmpty () )
    {
        const auto p = linePoint ( e );
        if ( linePoints.last () != p )
            linePoints << p;
        return finishLine ( true );
    }
    if ( selection.isEmpty () && mode != Mode::Rect )
    {
        if ( mode == Mode::Polygon )
        {
            auto vertex = cropVertex ( e->position () );
            if ( vertices.isEmpty () || vertices.constLast () != vertex )
                vertices << QPointF ( vertex );
        }
        if ( mode != Mode::Lasso )
            finishDraft ();
        return;
    }
    const int index = markAt ( e->position () );
    if ( index >= 0 && marks.at ( index ).tool == Tool::Text )
    {
        drag    = Idle;
        current = index;
        return addText ( current );
    }
    if ( tool != Tool::Select )
        return;
    drag = Idle;
    if ( selection.isEmpty () )
    {
        hoverAt ( e->position (), bypassHeld || e->modifiers ().testFlag ( Qt::ShiftModifier ) );
        if ( !region.isEmpty () )
            selection = region;
        clearHover ();
    }
    if ( selection.width () <= 1 && selection.height () <= 1 )
        selection = image.rect ();
    if ( pinEditor )
        return emit requested ( Output::ApplyPin );
    if ( onSelect != Output::Edit )
        return emit requested ( onSelect );
    const int dblAct = QSettings ().value ( "mouse/captureDoubleClick", 0 ).toInt ();
    emit      requested ( dblAct == 1 ? Output::Pin : dblAct == 2 ? Output::Save : Output::Copy );
}
void Canvas::leaveEvent ( QEvent* )
{
    lens        = false;
    pointerHere = false;
    if ( drag == Idle )
        clearHover ();
    update ();
}
void Canvas::setZoom ( qreal level, QPointF center )
{
    auto before = ( center - origin ) / scale;
    auto ratio  = qBound ( 1., level, 100. ) / zoom;
    zoom *= ratio;
    pan = center - before * scale * ratio
        - QPointF (
            ( width () - image.width () * scale * ratio ) / 2,
            ( height () - image.height () * scale * ratio ) / 2
        );
    updateLayout ();
}
void Canvas::wheelEvent ( QWheelEvent* e )
{
    if ( drag != Idle || input )
        return;
    if ( !e->modifiers () && e->angleDelta ().y () )
    {
        for ( int n = int ( marks.size () ) - 1; n >= 0; --n )
            if ( marks[ n ].tool == Tool::Loupe && marks[ n ].magnified ().contains ( toPixel ( e->position () ) ) )
            {
                current  = n;
                auto& m  = marks[ n ];
                m.factor = qBound ( 1., m.factor + ( e->angleDelta ().y () > 0 ? .1 : -.1 ), 8. );
                commit ();
                return;
            }
    }
    if ( selection.isEmpty () )
    {
        const auto before = hoverBox ();
        hoverAt ( e->position (), bypassHeld || e->modifiers ().testFlag ( Qt::ShiftModifier ) );
        if ( !e->modifiers () && levels.size () > 1 && !region.isEmpty () )
        {
            const int step = e->pixelDelta ().y () ? e->pixelDelta ().y () * 3 : e->angleDelta ().y ();
            if ( step * wheelSteps < 0 )
                wheelSteps = 0;
            wheelSteps += step;
            const auto index = levels.indexOf ( region );
            const auto next  = qBound<qsizetype> ( 0, index + wheelSteps / 120, levels.size () - 1 );
            wheelSteps %= 120;
            heldRegion = levels.at ( next );
            targetHover ( heldRegion );
            e->accept ();
            update ( hoverDamage ( before, hoverBox (), size () ) );
            return;
        }
    }
    setZoom ( zoom * std::pow ( 1.18, e->angleDelta ().y () / 120. ), e->position () );
}
void Canvas::keyReleaseEvent ( QKeyEvent* e )
{
    if ( refreshing && e->key () == Qt::Key_F5 && !e->isAutoRepeat () )
        return endRefresh ();
    if ( e->key () == Qt::Key_Space && drag == Slide && !e->isAutoRepeat () )
    {
        original = selection;
        anchor   = point;
        drag     = Adjust;
        lens     = lensEnabled;
        setCursor ( edgeCursor ( edges ) );
        update ();
        return;
    }
    if ( e->key () == Qt::Key_Shift && !e->isAutoRepeat () )
    {
        bypassHeld = false;
        if ( shiftTap && drag == Idle )
        {
            rgb = !rgb;
            update ();
        }
        shiftTap = false;
        if ( pointerHere && selection.isEmpty () && drag == Idle )
        {
            hoverAt ( cursorLocal, false );
            update ();
        }
    }
    if ( e->key () == Qt::Key_Alt && drag == Idle && !selection.isEmpty () )
    {
        lens = false;
        update ();
    }
}
static int annotationDigit ( int key )
{
    if ( key >= Qt::Key_0 && key <= Qt::Key_9 )
        return key - Qt::Key_0;
    // Windows Qt can deliver the shifted glyph, e.g. Shift+7 arrives as Key_Ampersand.
    if ( key < 0 || key > 127 )
        return -1;
    return int ( QStringLiteral ( ")!@#$%^&*(" ).indexOf ( QChar ( ushort ( key ) ) ) );
}

bool Canvas::isAnnotationKey ( int key )
{
    return annotationDigit ( key ) >= 0 || key == Qt::Key_B || key == Qt::Key_Minus || key == Qt::Key_Underscore
        || key == Qt::Key_Plus || key == Qt::Key_Equal;
}

void Canvas::keyPressEvent ( QKeyEvent* e )
{
    if ( privacy )
    {
        privacy->handle ( e );
        return;
    }
    auto key  = e->key ();
    bool ctrl = e->modifiers () & Qt::ControlModifier, shift = e->modifiers () & Qt::ShiftModifier;
    if ( refreshing )
        return;
    if ( !linePoints.isEmpty () )
    {
        if ( key == Qt::Key_Escape )
            return finishLine ( false );
        if ( key == Qt::Key_Backspace || e->matches ( QKeySequence::Undo ) )
        {
            linePoints.removeLast ();
            update ();
            return;
        }
        if ( key == Qt::Key_Return || key == Qt::Key_Enter )
            return finishLine ( true );
        if ( e->matches ( QKeySequence::Copy ) || e->matches ( QKeySequence::Save ) || ctrl )
            finishLine ( true );
    }
    if ( fromScreen && !e->modifiers () && drag == Idle && !input && vertices.isEmpty () && pieces.isEmpty () )
    {
        if ( ShortcutRegistry::matchesLocal ( "capture.prevShot", e ) || key == Qt::Key_Comma )
            return changeShot ( 1 );
        if ( ShortcutRegistry::matchesLocal ( "capture.nextShot", e ) || key == Qt::Key_Period )
            return changeShot ( -1 );
        if ( ( ShortcutRegistry::matchesLocal ( "capture.toggleCursor", e ) || key == Qt::Key_QuoteLeft )
             && !e->isAutoRepeat () && shotIndex < 0 )
            return toggleCursor ();
        if ( ( ShortcutRegistry::matchesLocal ( "capture.refresh", e ) || key == Qt::Key_F5 ) && !e->isAutoRepeat ()
             && shotIndex < 0 )
            return startRefresh ();
    }
    if ( !e->isAutoRepeat () && !input )
    {
        QPoint cursorDelta;
        if ( ShortcutRegistry::matchesLocal ( "common.cursorUp", e ) )
            cursorDelta = { 0, -1 };
        else if ( ShortcutRegistry::matchesLocal ( "common.cursorDown", e ) )
            cursorDelta = { 0, 1 };
        else if ( ShortcutRegistry::matchesLocal ( "common.cursorLeft", e ) )
            cursorDelta = { -1, 0 };
        else if ( ShortcutRegistry::matchesLocal ( "common.cursorRight", e ) )
            cursorDelta = { 1, 0 };
        if ( !cursorDelta.isNull () )
        {
            QCursor::setPos ( QCursor::pos () + cursorDelta );
            return;
        }
    }
    if ( e->modifiers () == Qt::ShiftModifier && !selection.isEmpty () && drag == Idle && !e->isAutoRepeat () )
    {
        if ( key == Qt::Key_Equal || key == Qt::Key_Plus )
            return setTool ( Tool::Loupe );
        if ( key == Qt::Key_Minus || key == Qt::Key_Underscore )
            return startWatermark ();
        if ( key == Qt::Key_B )
            return startCutout ();
    }
    if ( !selection.isEmpty () && drag == Idle && !e->isAutoRepeat () )
    {
        if ( ShortcutRegistry::matchesLocal ( "common.toolLoupe", e ) )
            return setTool ( Tool::Loupe );
        if ( ShortcutRegistry::matchesLocal ( "common.toolWatermark", e ) )
            return startWatermark ();
        if ( ShortcutRegistry::matchesLocal ( "common.toolCutout", e ) )
            return startCutout ();
    }
#ifdef Q_OS_WIN
    if ( ( ShortcutRegistry::matchesLocal ( "capture.windowPin", e )
             || ( key == Qt::Key_W && e->modifiers () == Qt::AltModifier ) )
         && fromScreen && shotIndex < 0 && !selection.isEmpty () )
    {
        if ( drag == Idle && !e->isAutoRepeat () )
            emit requested ( Output::WindowPin );
        return;
    }
#endif
    if ( ShortcutRegistry::matchesLocal ( "common.autoMosaic", e )
         || ( e->modifiers () == Qt::ShiftModifier && ( key == Qt::Key_BracketLeft || key == Qt::Key_BraceLeft ) ) )
    {
        if ( !e->isAutoRepeat () )
            startPrivacy ();
        return;
    }
    if ( key == Qt::Key_Escape && ( drag == Trace || drag == Compose || !vertices.isEmpty () || !pieces.isEmpty () ) )
    {
        drag = Idle;
        clearHover ();
        discardDraft ();
        positionTools ();
        update ();
        return;
    }
    if ( key == Qt::Key_Escape && ( drag == TurnMark || drag == ResizeMark || drag == Relocate ) )
    {
        marks[ current ] = preview;
        drag             = Idle;
        positionTools ();
        update ();
        return;
    }
    if ( key == Qt::Key_Escape || ShortcutRegistry::matchesLocal ( "common.close", e )
         || ShortcutRegistry::matchesLocal ( "common.closeAlt", e )
         || ( ctrl && key == Qt::Key_W && !PixProfile::values ().contains ( "BIShortcut.pixpin.1#s.win" ) ) )
    {
        if ( fromScreen && !pinEditor && PixProfile::values ().value ( "Screenshot.ConfirmOnCloseByKey" ).toBool () )
        {
            if ( e->isAutoRepeat ()
                 || QMessageBox::question (
                        this,
                        "退出截图",
                        "要放弃这次截图吗？",
                        QMessageBox::Yes | QMessageBox::No,
                        QMessageBox::No
                    ) != QMessageBox::Yes )
                return;
        }
        close ();
        return;
    }
    if ( key == Qt::Key_Shift && selection.isEmpty () && drag == Idle )
    {
        bypassHeld = true;
        clearHover ();
        update ();
        return;
    }
    if ( key == Qt::Key_Space )
    {
        if ( e->isAutoRepeat () )
            return;
        if ( drag == Adjust && cutout.isEmpty () )
        {
            original = selection;
            anchor   = point;
            drag     = Slide;
            lens     = false;
            setCursor ( Qt::SizeAllCursor );
            update ();
            return;
        }
    }
    if ( drag != Idle )
        return;
    if ( pinEditor && !e->modifiers () && ( key == Qt::Key_Space || key == Qt::Key_Return || key == Qt::Key_Enter ) )
    {
        if ( !e->isAutoRepeat () )
            emit requested ( Output::ApplyPin );
        return;
    }
    if ( !pinEditor && shotIndex < 0
         && ( ShortcutRegistry::matchesLocal ( "capture.prevCrop", e )
              || ShortcutRegistry::matchesLocal ( "capture.nextCrop", e )
              || ( key == Qt::Key_R && !ctrl && !e->modifiers ().testFlag ( Qt::AltModifier ) ) )
         && vertices.isEmpty () && pieces.isEmpty () )
        return recallCrop ( ShortcutRegistry::matchesLocal ( "capture.nextCrop", e ) || shift );
    if ( ( ShortcutRegistry::matchesLocal ( "capture.help", e ) || ( key == Qt::Key_F1 && !e->modifiers () ) )
         && !e->isAutoRepeat () )
    {
        if ( QToolTip::isVisible () )
            QToolTip::hideText ();
        else
            QToolTip::showText (
                mapToGlobal ( rect ().center () ),
                "Ctrl+C 复制    Ctrl+S 保存    Ctrl+T 贴图\n"
                "Shift 切换颜色格式    P 切换坐标    = / - 模拟滚轮\n"
                "Shift+C 复制文字    Shift+E 文档    Shift+Q 表格    Shift+F 公式\n"
                "L 长截图    G 录屏    空格 隐藏标注栏    Ctrl+Tab 切换截图模式\n"
                "Shift+[ 自动马赛克    Alt+W 窗口贴图",
                this
            );
        return;
    }
    if ( ( ShortcutRegistry::matchesLocal ( "capture.coordMode", e ) || ( key == Qt::Key_P && !e->modifiers () ) )
         && !e->isAutoRepeat () )
    {
        relative = !relative;
        update ();
        return;
    }
    if ( ShortcutRegistry::matchesLocal ( "common.wheelUp", e )
         || ShortcutRegistry::matchesLocal ( "common.wheelDown", e )
         || ( !( e->modifiers () & ~Qt::KeypadModifier )
              && ( key == Qt::Key_Equal || key == Qt::Key_Minus
                   || ( key == Qt::Key_Plus && e->modifiers ().testFlag ( Qt::KeypadModifier ) ) ) ) )
    {
        const bool  down = ShortcutRegistry::matchesLocal ( "common.wheelDown", e ) || key == Qt::Key_Minus;
        const auto  pos  = cursorLocal.isNull () ? QPointF ( rect ().center () ) : cursorLocal;
        QWheelEvent wheel (
            pos,
            mapToGlobal ( pos ),
            {},
            { 0, down ? -120 : 120 },
            Qt::NoButton,
            Qt::NoModifier,
            Qt::NoScrollPhase,
            false
        );
        return wheelEvent ( &wheel );
    }
    if ( ShortcutRegistry::matchesLocal ( "common.clearMarks", e )
         || ( e->modifiers () == ( Qt::ControlModifier | Qt::ShiftModifier ) && key == Qt::Key_Z ) )
    {
        if ( !marks.isEmpty () )
        {
            current = -1;
            marks.clear ();
            commit ();
        }
        return;
    }
    if ( ShortcutRegistry::matchesLocal ( "common.editMarks", e )
         || ( e->modifiers () == Qt::ControlModifier && key == Qt::Key_E ) )
    {
        if ( !e->isAutoRepeat () )
        {
            editExisting = !editExisting;
            current      = -1;
            positionTools ();
            update ();
        }
        return;
    }
    if ( selection.isEmpty () && ( ShortcutRegistry::matchesLocal ( "capture.toggleBar", e ) || key == Qt::Key_Space ) )
    {
        showTools = !showTools;
        positionTools ();
        update ();
        return;
    }
    if ( selection.isEmpty () && mode != Mode::Rect )
    {
        if ( key == Qt::Key_Backspace || e->matches ( QKeySequence::Undo ) )
        {
            if ( mode == Mode::Multiple )
                return stepPiece ( false );
            if ( !vertices.isEmpty () )
                vertices.removeLast ();
            positionTools ();
            update ();
            return;
        }
        if ( mode == Mode::Multiple && ( e->matches ( QKeySequence::Redo ) || ( ctrl && key == Qt::Key_Y ) ) )
            return stepPiece ( true );
        if ( key == Qt::Key_Return || key == Qt::Key_Enter )
            return finishDraft ();
    }
    if ( ShortcutRegistry::matchesLocal ( "common.undo", e ) || e->matches ( QKeySequence::Undo ) )
        return undo ( false );
    if ( ShortcutRegistry::matchesLocal ( "common.redo", e ) || e->matches ( QKeySequence::Redo )
         || ( ctrl && key == Qt::Key_Y ) )
        return undo ( true );
    if ( ShortcutRegistry::matchesLocal ( "capture.selectAll", e ) || ( ctrl && key == Qt::Key_A ) )
    {
        if ( pinEditor )
            return;
        auto target = image.rect ();
#ifdef Q_OS_WIN
        if ( fromScreen && shotIndex < 0 )
        {
            // chooseMode clears selection, so decide the next screen first.
            const auto desk    = DesktopCapture::current ( screen () );
            const auto pointer = QGuiApplication::screenAt ( QCursor::pos () );
            target             = desk.select ( image.size (), selection, pointer ? pointer : screen () );
        }
#endif
        chooseMode ( Mode::Rect );
        clearHover ();
        lens      = false;
        selection = target;
        applyDefaultRounding ();
        setTool ( rememberedTool () );
        return;
    }
    if ( key == Qt::Key_0 && !shift )
    {
        setZoom ( 1, rect ().center () );
        return;
    }
    if ( ShortcutRegistry::matchesLocal ( "common.ocrCopy", e )
         || ( e->modifiers () == Qt::ShiftModifier && key == Qt::Key_C ) )
    {
        if ( !e->isAutoRepeat () && !selection.isEmpty () )
            emit requested ( Output::CopyText );
        return;
    }
    if ( ShortcutRegistry::matchesLocal ( "common.latexOcr", e )
         || ( e->modifiers () == Qt::ShiftModifier && key == Qt::Key_F ) )
    {
        if ( !e->isAutoRepeat () && !selection.isEmpty () )
            emit requested ( Output::Formula );
        return;
    }
    if ( textOverlay && textOverlay->handleKey ( e ) )
        return;
    if ( ShortcutRegistry::matchesLocal ( "common.translate", e ) )
    {
        if ( !e->isAutoRepeat () && !selection.isEmpty () )
            startInplaceText ( true );
        return;
    }
    if ( ShortcutRegistry::matchesLocal ( "common.tableOcr", e )
         || ( key == Qt::Key_Q && e->modifiers () == Qt::ShiftModifier ) )
    {
        if ( !selection.isEmpty () && !e->isAutoRepeat () )
            emit requested ( Output::Table );
        return;
    }
    if ( ShortcutRegistry::matchesLocal ( "capture.toggleQr", e ) || ( key == Qt::Key_Q && !e->modifiers () )
         || ( key == Qt::Key_D && e->modifiers () == Qt::ShiftModifier ) )
    {
        if ( !e->isAutoRepeat () && drag == Idle )
        {
            if ( ShortcutRegistry::matchesLocal ( "capture.toggleQr", e ) || ( key == Qt::Key_Q && !e->modifiers () ) )
                qr->toggle ();
            else if ( !selection.isEmpty () )
                qr->inspect ();
        }
        return;
    }
    if ( ShortcutRegistry::matchesLocal ( "common.copyCoord", e )
         || ( !ctrl && key == Qt::Key_C && e->modifiers ().testFlag ( Qt::AltModifier ) ) )
    {
        const auto xy = samplePoint ();
        qApp->clipboard ()->setText ( QString ( "%1, %2" ).arg ( xy.x () ).arg ( xy.y () ) );
        close ();
        return;
    }
    if ( ShortcutRegistry::matchesLocal ( "common.copyColor", e ) || ( !ctrl && !shift && key == Qt::Key_C ) )
    {
        qApp->clipboard ()->setText ( sampleText () );
        close ();
        return;
    }
    if ( key == Qt::Key_Alt )
    {
        lens = lensEnabled;
        update ();
        return;
    }
    if ( selection.isEmpty () )
    {
        if ( fromScreen && !pinEditor && mode == Mode::Rect && drag == Idle && !e->isAutoRepeat () )
        {
            if ( ShortcutRegistry::matchesLocal ( "capture.longShot", e ) )
                onSelect = Output::Long;
            else if ( ShortcutRegistry::matchesLocal ( "capture.record", e ) )
                onSelect = Output::Record;
            else if (
                onSelect != Output::Edit && !region.isEmpty () && ( key == Qt::Key_Return || key == Qt::Key_Enter )
            )
            {
                selection = region;
                clearHover ();
                return emit requested ( onSelect );
            }
            else
                return;
            update ();
        }
        return;
    }
    if ( ShortcutRegistry::matchesLocal ( "common.print", e ) || e->matches ( QKeySequence::Print ) )
        return emit requested ( Output::Print );
    if ( ShortcutRegistry::matchesLocal ( "common.quickSave", e ) || ( ctrl && shift && key == Qt::Key_S ) )
        return emit requested ( Output::QuickSave );
    if ( ShortcutRegistry::matchesLocal ( "common.save", e ) || ( ctrl && key == Qt::Key_S ) )
        return emit requested ( Output::Save );
    if ( ShortcutRegistry::matchesLocal ( "capture.pin", e ) || ( ctrl && key == Qt::Key_T ) )
        return emit requested ( Output::Pin );
    if ( ShortcutRegistry::matchesLocal ( "common.collage", e )
         || ( key == Qt::Key_D && e->modifiers () == Qt::AltModifier ) )
        return emit requested ( Output::Collage );
    if ( ShortcutRegistry::matchesLocal ( "capture.copy", e ) || ShortcutRegistry::matchesLocal ( "common.copy", e )
         || key == Qt::Key_Return || key == Qt::Key_Enter || ( ctrl && key == Qt::Key_C ) )
        return emit requested ( Output::Copy );
    if ( ShortcutRegistry::matchesLocal ( "capture.toggleBar", e ) || key == Qt::Key_Space )
    {
        showTools = !showTools;
        positionTools ();
        return;
    }
    if ( key == Qt::Key_Delete )
        return removeCurrent ();
    if ( ctrl && key == Qt::Key_D )
        return duplicate ();
    if ( !options->isHidden () && !sizeTools->isHidden () )
    {
        if ( key == Qt::Key_BracketLeft )
            return sizeEdit->stepDown ();
        if ( key == Qt::Key_BracketRight )
            return sizeEdit->stepUp ();
    }
    if ( current >= 0 && e->modifiers ().testFlag ( Qt::AltModifier )
         && ( key == Qt::Key_Left || key == Qt::Key_Right ) )
        return turn ( ( key == Qt::Key_Left ? -1 : 1 ) * ( shift ? 15 : 1 ) );
    if ( key == Qt::Key_V )
        return setTool ( Tool::Select );
    if ( key == Qt::Key_O )
        return setTool ( Tool::Oval );
    if ( !pinEditor && !shaped () && ( ShortcutRegistry::matchesLocal ( "capture.record", e ) || key == Qt::Key_G ) )
        return emit requested ( Output::Record );
    if ( !pinEditor && !shaped () && ( ShortcutRegistry::matchesLocal ( "capture.longShot", e ) || key == Qt::Key_L ) )
        return emit requested ( Output::Long );
    if ( ShortcutRegistry::matchesLocal ( "common.docOcr", e )
         || ( key == Qt::Key_E && e->modifiers () == Qt::ShiftModifier ) )
    {
        emit requested ( Output::OCR );
        return;
    }
    if ( key == Qt::Key_E && !e->modifiers () )
    {
        startInplaceText ( false );
        return;
    }
    if ( !e->isAutoRepeat () )
    {
        if ( ShortcutRegistry::matchesLocal ( "common.toolShape", e ) )
            return setTool (
                tool == Tool::Box                                                           ? Tool::Oval
                : tool == Tool::Oval                                                        ? Tool::Box
                : PixProfile::values ().value ( "MarkBar.Geometry.PathMode" ).toInt () == 3 ? Tool::Oval
                                                                                            : Tool::Box
            );
        if ( ShortcutRegistry::matchesLocal ( "common.toolPolyline", e ) )
            return setTool ( Tool::Line );
        if ( ShortcutRegistry::matchesLocal ( "common.toolArrow", e ) )
            return setTool ( Tool::Arrow );
        if ( ShortcutRegistry::matchesLocal ( "common.toolIndex", e ) )
            return setTool ( Tool::Index );
        if ( ShortcutRegistry::matchesLocal ( "common.toolPen", e ) )
            return setTool ( Tool::Pen );
        if ( ShortcutRegistry::matchesLocal ( "common.toolHighlight", e ) )
            return setTool ( Tool::Highlight );
        if ( ShortcutRegistry::matchesLocal ( "common.toolMosaic", e ) )
            return setTool ( Tool::Mosaic );
        if ( ShortcutRegistry::matchesLocal ( "common.toolText", e ) )
            return setTool ( Tool::Text );
        if ( ShortcutRegistry::matchesLocal ( "common.toolEraser", e ) )
            return toggleEraser ();
        if ( ShortcutRegistry::matchesLocal ( "common.toolSpotlight", e ) )
            return setTool ( Tool::Spotlight );
    }
    if ( e->modifiers () == Qt::ShiftModifier )
    {
        const int n = annotationDigit ( key );
        if ( n == 9 )
        {
            if ( e->isAutoRepeat () )
                return;
            return toggleEraser ();
        }
        if ( n >= 0 )
        {
            return setTool (
                n == 0   ? Tool::Spotlight
                : n == 1 ? ( tool == Tool::Box                                                             ? Tool::Oval
                               : tool == Tool::Oval                                                        ? Tool::Box
                               : PixProfile::values ().value ( "MarkBar.Geometry.PathMode" ).toInt () == 3 ? Tool::Oval
                                                                                                           : Tool::Box )
                         : Tool ( n + 1 )
            );
        }
    }
    QPoint d ( ( key == Qt::Key_Right ) - ( key == Qt::Key_Left ), ( key == Qt::Key_Down ) - ( key == Qt::Key_Up ) );
    if ( d.isNull () )
        return;
    if ( pinEditor && current < 0 )
        return;
    if ( current < 0 && cutout.isEmpty () && ( ctrl != shift ) )
    {
        const int edge = d.x () < 0 ? Left : d.x () > 0 ? Right : d.y () < 0 ? Top : Bottom;
        selection      = resizeCrop ( selection, image.size (), edge, ctrl ? d : -d );
        positionTools ();
        update ();
        return;
    }
    if ( shift )
        d *= 10;
    if ( current >= 0 )
    {
        marks[ current ].translate ( d );
        commit ();
    }
    else if ( ctrl )
    {
        selection.setRight ( clamp ( selection.right () + d.x (), selection.left (), image.width () - 1 ) );
        selection.setBottom ( clamp ( selection.bottom () + d.y (), selection.top (), image.height () - 1 ) );
    }
    else
        selection.moveTopLeft (
            { clamp ( selection.x () + d.x (), 0, image.width () - selection.width () ),
                clamp ( selection.y () + d.y (), 0, image.height () - selection.height () ) }
        );
    positionTools ();
    update ();
}
