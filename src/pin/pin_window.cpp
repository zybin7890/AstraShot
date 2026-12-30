#include "pin_window.h"

#include "capture.h"
#include "dynamicpin.h"
#include "inline_rename.h"
#include "profile.h"
#include "qrui.h"
#include "saveoptions.h"
#include "scrollpage.h"
#include "shortcut_registry.h"
#include "theme.h"
#include "toolprocess.h"

#include <cmath>
#include <cstring>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPrinter>
#include <QProcess>
#include <QScreen>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QStackedLayout>
#include <QTimer>
#include <QToolTip>
#include <QWindow>
#include <utility>

QStringList selectImages ( QWidget* parent, bool many, bool horizontal )
{
    auto filter = QString ( "图片 (*.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff);;所有文件 (*)" );
    if ( many )
        return QFileDialog::getOpenFileNames (
            parent,
            horizontal ? "按从左到右的顺序选择图片" : "按从上到下的顺序选择图片",
            {},
            filter
        );
    auto path = QFileDialog::getOpenFileName ( parent, "打开图片", {}, filter );
    return path.isEmpty () ? QStringList{} : QStringList{ path };
}

bool printPicture ( QPrinter& printer, const QImage& image )
{
    if ( image.isNull () )
        return false;
    QPainter painter;
    if ( !painter.begin ( &printer ) )
        return false;
    const auto page = painter.viewport ();
    QRect      target ( {}, image.size ().scaled ( page.size (), Qt::KeepAspectRatio ) );
    target.moveCenter ( page.center () );
    painter.setRenderHint ( QPainter::SmoothPixmapTransform );
    painter.drawImage ( target, image );
    return painter.end () && printer.printerState () != QPrinter::Error;
}

bool saveAs ( QWidget* parent, const QImage& image, bool quick )
{
    return SaveOptions::save ( parent, image, quick );
}

PinWindow::PinWindow ( QImage frame, PinWords mapped )
    : image ( std::move ( frame ) )
    , words ( std::move ( mapped ) )
{
    setWindowTitle ( "AstraShot · 贴图" );
    setWindowFlags ( Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint );
    setAttribute ( Qt::WA_TranslucentBackground );
    setAttribute ( Qt::WA_DeleteOnClose );
    setCursor ( Qt::OpenHandCursor );
    connect ( this, &PinWindow::locateFileRequested, this, &SaveOptions::revealFile );
    tools    = strip ( this );
    auto row = new QHBoxLayout ( tools );
    row->setContentsMargins ( 4, 4, 4, 4 );
    row->setSpacing ( 0 );
    identify = actionButton (
        Scan,
        "直接选字  I",
        [ this ]
        {
            toggleText ();
        }
    );
    identify->setCheckable ( true );
    row->addWidget ( identify );
    editButton = actionButton (
        Pen,
        "编辑标注  Space",
        [ this ]
        {
            QKeyEvent key ( QEvent::KeyPress, stream ? Qt::Key_P : Qt::Key_Space, Qt::NoModifier );
            keyPressEvent ( &key );
        }
    );
    row->addWidget ( editButton );
    lock = actionButton (
        Lock,
        "锁定位置  L",
        [ this ]
        {
            toggle ();
        }
    );
    row->addWidget ( lock );
    row->addWidget ( actionButton (
        More,
        "更多操作",
        [ this ]
        {
            menu ( tools->mapToGlobal ( QPoint ( 0, tools->height () ) ) );
        }
    ) );
    row->addWidget ( actionButton (
        Close,
        "关闭贴图  Esc",
        [ this ]
        {
            if ( !isLocked () )
                close ();
            else
                hint ( groupLocked ? "按 G 管理分组锁定" : "按 L 解锁后关闭" );
        }
    ) );
    tools->adjustSize ();
    tools->hide ();
    auto fit = screen ()->availableGeometry ().size () * 0.8;
    setZoom (
        qMin ( 1., qMin ( double ( fit.width () ) / image.width (), double ( fit.height () ) / image.height () ) )
    );
    setAlpha ( QSettings ().value ( "opacity", 100 ).toInt () / 100. );
    if ( !words.isEmpty () )
        setTextMode ( true );
}
void PinWindow::setZoom ( double v )
{
    if ( thumbnail )
    {
        detail = qBound ( .02, v, 16. );
        clampFocus ();
        update ();
    }
    else
    {
        zoom = qBound ( 0.02, v, qMin ( 8., 16000. / qMax ( image.width (), image.height () ) ) );
        refreshSize ();
    }
}
void PinWindow::setAlpha ( double v )
{
    alpha = qBound ( .10, v, 1. );
    // Apply in the backing store too on Wayland where window opacity is unsupported.
    update ();
}
void PinWindow::toggle ()
{
    if ( groupLocked )
    {
        emit groups ();
        return;
    }
    locked = !locked;
    updateLock ();
    emit statusChanged ();
}
void PinWindow::rotate ( int angle )
{
    transformImage ( QTransform ().rotate ( angle ) );
}
void PinWindow::transformImage ( const QTransform& transform )
{
    if ( originalImage.isNull () )
    {
        originalLayers = std::exchange ( layers, PinLayers{} );
        originalImage  = image;
        originalWords  = words;
    }
    cancelRecognition ();
    const auto map = QImage::trueMatrix ( transform, image.width (), image.height () );
    for ( auto& word : words )
        word.bounds = map.mapRect ( word.bounds );
    if ( tile.isValid () )
    {
        focus = map.map ( focus );
        if ( !qFuzzyIsNull ( transform.m12 () ) )
        {
            tile.transpose ();
            tileSource.transpose ();
        }
    }
    image = image.transformed ( transform );
    refreshSize ();
}
void PinWindow::adjustImage ( int key )
{
    if ( key == Qt::Key_0 )
    {
        if ( !originalImage.isNull () )
        {
            cancelRecognition ();
            setTextMode ( false );
            image     = std::exchange ( originalImage, QImage () );
            layers    = std::exchange ( originalLayers, PinLayers{} );
            words     = std::exchange ( originalWords, PinWords () );
            thumbnail = false;
            tile      = {};
        }
        setZoom ( 1 );
        setAlpha ( 1 );
        return;
    }
    if ( key == Qt::Key_1 || key == Qt::Key_2 )
        return rotate ( key == Qt::Key_1 ? 90 : -90 );
    if ( key == Qt::Key_3 || key == Qt::Key_4 )
        return transformImage ( QTransform::fromScale ( key == Qt::Key_3 ? -1 : 1, key == Qt::Key_4 ? -1 : 1 ) );
    if ( originalImage.isNull () )
    {
        originalLayers = std::exchange ( layers, PinLayers{} );
        originalImage  = image;
        originalWords  = words;
    }
    auto result = image.convertToFormat ( QImage::Format_ARGB32 );
    if ( result.isNull () )
        return;
    const int delta = key == Qt::Key_7 ? 26 : -26;
    for ( int y = 0; y < result.height (); ++y )
    {
        auto row = reinterpret_cast<QRgb*> ( result.scanLine ( y ) );
        for ( int x = 0; x < result.width (); ++x )
        {
            auto pixel   = row[ x ];
            auto channel = [ = ] ( int value )
            {
                if ( key == Qt::Key_5 )
                    return qGray ( pixel );
                if ( key == Qt::Key_6 )
                    return 255 - value;
                return qBound ( 0, value + delta, 255 );
            };
            row[ x ] = qRgba (
                channel ( qRed ( pixel ) ),
                channel ( qGreen ( pixel ) ),
                channel ( qBlue ( pixel ) ),
                qAlpha ( pixel )
            );
        }
    }
    image = std::move ( result );
    update ();
}
void PinWindow::discardPin ()
{
    if ( isLocked () )
        return;
    if ( PixProfile::value ( "Pin.ConfirmationFlags", 10 ).toInt () != 0 )
    {
        QMessageBox prompt (
            QMessageBox::Question,
            "销毁贴图",
            "销毁后无法恢复这张贴图。已保存的图片文件会保留。",
            QMessageBox::Yes | QMessageBox::Cancel,
            this
        );
        prompt.setDefaultButton ( QMessageBox::Cancel );
        if ( prompt.exec () != QMessageBox::Yes || isLocked () )
            return;
    }
    discardOnClose = true;
    close ();
}
void PinWindow::closeEvent ( QCloseEvent* event )
{
    stopFeedback ();
    stopPassing ();
    cancelRecognition ();
    emit closing ( discardOnClose || isLive () ? QImage{} : image );
    QWidget::closeEvent ( event );
}
void PinWindow::paintEvent ( QPaintEvent* )
{
    if ( pinCanvas )
        return;
    QPainter p ( this );
    p.setRenderHints ( QPainter::Antialiasing | QPainter::SmoothPixmapTransform );
    p.setOpacity ( passing ? passAlpha : alpha );
    QRectF r = contentRect ();
    if ( !title.isEmpty () )
        r.adjust ( 0, 0, 0, 32 );
    // Keep the shadow and backing tint outside translucent pixels. Stacking
    // them with the image would raise the effective opacity above the slider.
    if ( p.opacity () < 1. )
        p.setClipRegion ( QRegion ( rect () ).subtracted ( contentRect ().toRect () ) );
    if ( withShadow )
    {
        for ( int i = 12; i > 0; --i )
        {
            p.setPen ( Qt::NoPen );
            p.setBrush ( QColor ( 0, 0, 0, 15 - i ) );
            p.drawRoundedRect ( r.adjusted ( -i, -i + 3, i, i + 3 ), 9 + i, 9 + i );
        }
    }
    QPainterPath mask;
    mask.addRoundedRect ( r, 9, 9 );
    p.fillPath ( mask, QColor ( 255, 255, 255, 35 ) );
    p.setClipPath ( mask );
    p.save ();
    p.setClipRect ( contentRect (), Qt::IntersectClip );
    const auto target = imageRect ();
    p.drawImage ( target, layers.hidden && !layers.base.isNull () ? layers.base : image );
    if ( isFilePin () )
        drawFileHover ( p );
    if ( textMode )
    {
        p.save ();
        p.translate ( target.topLeft () );
        p.scale ( zoomLevel (), zoomLevel () );
        p.setPen ( Qt::NoPen );
        for ( int i = 0; i < words.size (); ++i )
        {
            auto b = words[ i ].bounds;
            if ( anchor >= 0 && i >= qMin ( anchor, extent ) && i <= qMax ( anchor, extent ) )
            {
                const QColor ac = Theme::accentColor ();
                p.setBrush ( QColor ( ac.red (), ac.green (), ac.blue (), 106 ) );
                p.drawRoundedRect ( b.adjusted ( -1, -1, 1, 1 ), 2, 2 );
            }
            else
            {
                const QColor ac = Theme::accentColor ();
                p.fillRect (
                    QRectF ( b.left (), b.bottom (), b.width (), 1.5 / zoomLevel () ),
                    QColor ( ac.red (), ac.green (), ac.blue (), 185 )
                );
            }
        }
        p.restore ();
    }
    if ( framing )
    {
        QPainterPath shade;
        shade.addRect ( contentRect () );
        shade.addRect ( QRectF ( dragStart, dragEnd ).normalized ().intersected ( contentRect () ) );
        p.fillPath ( shade, QColor ( 0, 0, 0, 128 ) );
        p.setPen ( QPen ( Theme::accentColor (), 2 ) );
        p.setBrush ( Qt::NoBrush );
        p.drawRect ( QRectF ( dragStart, dragEnd ).normalized () );
    }
    p.restore ();
    if ( !title.isEmpty () )
    {
        QRectF band ( r.left (), r.bottom () - 32, r.width (), 32 );
        p.fillRect ( band, Theme::isDark () ? QColor ( 24, 27, 33, 242 ) : QColor ( "#f1f5f9" ) );
        p.setPen ( Theme::tokens ().textPrimary );
        p.drawText ( band, Qt::AlignCenter, fontMetrics ().elidedText ( title, Qt::ElideRight, width () - 20 ) );
    }
    drawMediaStatus ( p );
    p.setClipping ( false );
    p.setOpacity ( 1. );
    p.setPen ( QPen (
        selectedPin   ? Theme::accentColor ()
        : passing     ? Theme::passThroughColor ()
        : isLocked () ? Theme::lockBorderColor ()
                      : border,
        selectedPin              ? 4
        : passing || isLocked () ? 3
                                 : 2
    ) );
    p.drawPath ( mask );
    if ( selectedPin )
    {
        const auto center = mask.boundingRect ().topLeft () + QPointF ( 14, 14 );
        p.setPen ( Qt::NoPen );
        p.setBrush ( Theme::accentColor () );
        p.drawEllipse ( center, 9, 9 );
        p.setPen ( QPen ( Qt::white, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
        p.drawPolyline (
            QPolygonF{ center + QPointF ( -4, 0 ), center + QPointF ( -1, 3 ), center + QPointF ( 4, -3 ) }
        );
    }
}
void PinWindow::enterEvent ( QEnterEvent* )
{
    if ( !pinCanvas && !isFilePin () && !thumbnail && !passing && width () > tools->width () + 12
         && height () > tools->height () + 15 )
        tools->show ();
}
void PinWindow::leaveEvent ( QEvent* )
{
    if ( hoveredFile >= 0 )
    {
        hoveredFile = -1;
        update ();
    }
    tools->hide ();
}
void PinWindow::mousePressEvent ( QMouseEvent* e )
{
    if ( passing )
        return;
    stopFeedback ();
    if ( e->button () == Qt::MiddleButton && !e->modifiers () && !isLocked () )
    {
        const int midAct = QSettings ().value ( "mouse/pinMiddleClick", 0 ).toInt ();
        if ( midAct == 1 )
        {
            close ();
            return;
        }
        if ( midAct == 2 )
        {
            togglePassing ();
            return;
        }
        const bool reset = !qFuzzyCompare ( zoomLevel (), 1. ) || !qFuzzyCompare ( alpha, 1. );
        if ( reset )
        {
            resetZoom  = zoomLevel ();
            resetAlpha = alpha;
        }
        zoomAt ( reset ? 1. : resetZoom, e->position (), true );
        setAlpha ( reset ? 1. : resetAlpha );
        return;
    }
    if ( e->button () == Qt::RightButton && !isLocked () && !isFilePin () )
    {
        dragStart = dragEnd = e->position ();
        framing             = true;
        tools->hide ();
        return;
    }
    if ( e->button () != Qt::LeftButton )
        return;
    if ( e->modifiers () == Qt::ControlModifier )
    {
        emit choosePins ( false, true );
        return;
    }
    emit choosePins ( false, false );
    if ( thumbnail && !isLocked () && e->modifiers ().testFlag ( Qt::ShiftModifier ) )
    {
        panning   = true;
        panStart  = focus;
        dragStart = e->position ();
        setCursor ( Qt::ClosedHandCursor );
        return;
    }
    if ( textMode && !e->modifiers ().testFlag ( Qt::AltModifier )
         && ( !thumbnail || PixProfile::values ().value ( "Pin.textSelectableInRoiMode" ).toBool ( true ) ) )
    {
        anchor = extent = hitWord ( e->position () );
        selecting       = anchor >= 0;
        update ();
        if ( selecting )
        {
            tools->hide ();
            return;
        }
    }
    if ( isLocked () )
        return;
    // stopFeedback() can have put a shaking window back at its origin.
    offset = e->globalPosition ().toPoint () - pos ();
    moving = true;
    if ( !PixProfile::values ().isEmpty () && !qApp->platformName ().startsWith ( "wayland" ) )
    {
        shakeClock.start ();
        shakePeak      = e->globalPosition ().toPoint ();
        shakeDirection = shakeTurns = 0;
    }
    setCursor ( Qt::ClosedHandCursor );
}
bool PinWindow::shakeAt ( QPoint point )
{
    // Count deliberate reversals on one axis. Small corrections during a
    // normal drag do not qualify, and one gesture can toggle only once.
    if ( !shakeClock.isValid () || shakeTurns < 0 )
        return false;
    const auto delta = point - shakePeak;
    if ( shakeClock.elapsed () > 650 )
    {
        shakeClock.restart ();
        shakeDirection = shakeTurns = 0;
        shakePeak                   = point;
        return false;
    }
    constexpr int distance = 32;
    if ( !shakeDirection )
    {
        if ( qMax ( qAbs ( delta.x () ), qAbs ( delta.y () ) ) < distance )
            return false;
        shakeDirection =
            qAbs ( delta.x () ) >= qAbs ( delta.y () ) ? ( delta.x () > 0 ? 1 : -1 ) : ( delta.y () > 0 ? 2 : -2 );
        shakePeak = point;
        return false;
    }
    const int along  = qAbs ( shakeDirection ) == 1 ? delta.x () : delta.y ();
    const int travel = shakeDirection > 0 ? along : -along;
    if ( travel > 0 )
        shakePeak = point;
    if ( travel > -distance )
        return false;
    shakePeak      = point;
    shakeDirection = -shakeDirection;
    if ( ++shakeTurns < 3 )
        return false;
    shakeTurns = -1;
    return true;
}
void PinWindow::mouseMoveEvent ( QMouseEvent* e )
{
    if ( isFilePin () && !moving )
    {
        auto row = fileAt ( e->position () );
        if ( row != hoveredFile )
        {
            hoveredFile = row;
            update ();
        }
    }
    if ( framing )
    {
        dragEnd = e->position ();
        update ();
        return;
    }
    if ( panning )
    {
        focus = panStart - ( e->position () - dragStart ) / detail;
        clampFocus ();
        update ();
        return;
    }
    if ( selecting )
    {
        int i = hitWord ( e->position (), 26 );
        if ( i >= 0 && i != extent )
        {
            extent = i;
            update ();
        }
        return;
    }
    if ( !moving || isLocked () || !( e->buttons () & Qt::LeftButton ) )
        return;
    const auto point = e->globalPosition ().toPoint ();
    if ( shakeAt ( point ) )
        emit isolate ();
    if ( selectedPin && !QGuiApplication::platformName ().startsWith ( "wayland" ) )
    {
        emit moveSelection ( point - offset - pos () );
        return;
    }
    if ( !shakeClock.isValid () && windowHandle () && windowHandle ()->startSystemMove () )
    {
        moving = false;
        setCursor ( textMode ? Qt::IBeamCursor : Qt::OpenHandCursor );
    }
    else
        move ( point - offset );
}
void PinWindow::mouseReleaseEvent ( QMouseEvent* e )
{
    if ( e->button () == Qt::RightButton && !passing )
    {
        auto area = QRectF ( dragStart, e->position () )
                        .normalized ()
                        .intersected ( contentRect () )
                        .intersected ( imageRect () );
        bool pick = framing && !isLocked () && area.width () >= 6 && area.height () >= 6;
        framing   = false;
        update ();
        if ( !pick )
        {
            menu ( e->globalPosition ().toPoint () );
            return;
        }
        const bool keepScale = !PixProfile::values ().isEmpty ();
        const auto origin    = pos () + ( area.topLeft () - contentRect ().topLeft () ).toPoint ();
        focus                = ( area.center () - imageRect ().topLeft () ) / zoomLevel ();
        tileSource           = area.size () / zoomLevel ();
        detail = keepScale ? zoomLevel ()
                           : qBound ( .02, qMin ( 320. / tileSource.width (), 200. / tileSource.height () ), 16. );
        tile   = keepScale ? area.size ().toSize () : ( tileSource * detail ).toSize ().expandedTo ( QSize ( 64, 44 ) );
        resetZoom = resetAlpha = 1;
        thumbnail              = true;
        anchor = extent = -1;
        refreshSize ( !keepScale );
        if ( keepScale && !qApp->platformName ().startsWith ( "wayland" ) )
            move ( origin );
        emit statusChanged ();
        return;
    }
    moving = selecting = panning = false;
    shakeClock.invalidate ();
    setCursor ( textMode ? Qt::IBeamCursor : isLocked () ? Qt::ArrowCursor : Qt::OpenHandCursor );
}
void PinWindow::mouseDoubleClickEvent ( QMouseEvent* e )
{
    if ( e->button () != Qt::LeftButton )
        return;
    if ( isFilePin () )
    {
        if ( const auto index = fileAt ( e->position () ); index >= 0 )
            openFile ( index, false );
        return;
    }
    if ( e->modifiers ().testFlag ( Qt::ShiftModifier ) )
    {
        toggleThumbnail ( e->position () );
        return;
    }
    if ( textMode )
    {
        int i = hitWord ( e->position () );
        if ( i < 0 )
            return;
        anchor = extent = i;
        while ( anchor > 0 && words[ anchor - 1 ].line == words[ i ].line )
            --anchor;
        while ( extent + 1 < words.size () && words[ extent + 1 ].line == words[ i ].line )
            ++extent;
        update ();
        return;
    }
    if ( !isLocked () )
        close ();
}
void PinWindow::zoomAt ( qreal target, QPointF point, bool atPointer )
{
    const auto before = pos ();
    const auto pixel  = ( point - imageRect ().topLeft () ) / zoomLevel ();
    if ( thumbnail )
    {
        if ( tileSource.isEmpty () )
            tileSource = QSizeF ( tile ) / detail;
        detail = qBound ( .02, target, qMin ( 16., 16000. / qMax ( tileSource.width (), tileSource.height () ) ) );
        tile   = ( tileSource * detail ).toSize ().expandedTo ( QSize ( 1, 1 ) );
    }
    else
        zoom = qBound ( .02, target, qMin ( 8., 16000. / qMax ( image.width (), image.height () ) ) );
    refreshSize ( false );
    if ( atPointer && !qApp->platformName ().startsWith ( "wayland" ) )
        move ( before + ( point - imageRect ().topLeft () - pixel * zoomLevel () ).toPoint () );
}
void PinWindow::wheelEvent ( QWheelEvent* e )
{
    if ( isLocked () || passing )
        return;
    stopFeedback ();
    const double ticks    = e->angleDelta ().y () / 120.;
    const bool   imported = !PixProfile::values ().isEmpty ();
    if ( thumbnail && e->modifiers ().testFlag ( Qt::ShiftModifier ) )
    {
        focus.ry () -= ticks * qMin ( 48., contentRect ().height () / 3. ) / detail;
        clampFocus ();
        update ();
        return;
    }
    if ( !ticks
         || ( imported && e->modifiers () && e->modifiers () != Qt::ControlModifier
              && e->modifiers () != Qt::AltModifier ) )
        return;
    resetZoom = resetAlpha = 1;
    const double zoomStep  = qBound ( 1, QSettings ().value ( "mouse/wheelZoomStep", 10 ).toInt (), 25 ) / 100.0;
    if ( e->modifiers () & ( Qt::ControlModifier | Qt::ShiftModifier ) )
        setAlpha ( alpha + ticks * .05 );
    else if ( imported )
        zoomAt (
            zoomLevel () + ticks * ( e->modifiers () == Qt::AltModifier ? .01 : zoomStep ),
            e->position (),
            false
        );
    else
    {
        const auto pixel = ( e->position () - imageRect ().topLeft () ) / zoomLevel ();
        const auto step  = e->modifiers ().testFlag ( Qt::AltModifier ) ? .01 : zoomStep;
        setZoom ( zoomLevel () + ticks * step );
        if ( thumbnail )
        {
            focus = pixel - ( e->position () - contentRect ().center () ) / detail;
            clampFocus ();
            update ();
        }
    }
    QToolTip::showText (
        e->globalPosition ().toPoint (),
        QString ( "缩放 %1%    不透明度 %2%" ).arg ( qRound ( zoomLevel () * 100 ) ).arg ( qRound ( alpha * 100 ) ),
        this,
        {},
        850
    );
}
QRectF PinWindow::imageRect () const
{
    const auto content = contentRect ();
    if ( thumbnail )
        return { content.center () - focus * detail, QSizeF ( image.size () ) * detail };
    const auto sz = QSizeF ( image.size () ) * zoom;
    return QRectF ( content.center () - QPointF ( sz.width () / 2, sz.height () / 2 ), sz );
}
int PinWindow::hitWord ( QPointF point, double tolerance ) const
{
    if ( !contentRect ().contains ( point ) )
        return -1;
    return wordAt ( words, ( point - imageRect ().topLeft () ) / zoomLevel (), tolerance / zoomLevel () );
}
void PinWindow::setNote ( const QString& text, const QString& markup )
{
    note = text;
    html = markup;
}
void PinWindow::copyNote ( bool formatted )
{
    auto mime = new QMimeData;
    mime->setText ( note );
    if ( formatted )
        mime->setHtml ( html.isEmpty () ? "<pre>" + note.toHtmlEscaped () + "</pre>" : html );
    qApp->clipboard ()->setMimeData ( mime );
    hint ( formatted ? "已复制 HTML" : "已复制纯文本" );
}
QString PinWindow::selectedText () const
{
    if ( textMode && !note.isEmpty () && anchor == 0 && extent == words.size () - 1 )
        return note;
    return textMode ? textRange ( words, anchor, extent ) : QString ();
}
void PinWindow::setTextMode ( bool enabled )
{
    textMode = enabled && !words.isEmpty ();
    anchor = extent = -1;
    selecting       = false;
    identify->setChecked ( textMode );
    identify->setToolTip ( textMode ? "退出选字  I" : "直接选字  I" );
    identify->setIcon ( glyph ( Scan, textMode ? Theme::accentColor () : Theme::tokens ().textPrimary ) );
    setCursor ( textMode ? Qt::IBeamCursor : isLocked () ? Qt::ArrowCursor : Qt::OpenHandCursor );
    update ();
}
void PinWindow::hint ( const QString& text )
{
    QToolTip::showText ( mapToGlobal ( QPoint ( 8, height () - 12 ) ), text, this, {}, 2300 );
}
void PinWindow::cancelRecognition ()
{
    if ( !recognizer )
        return;
    auto process = recognizer;
    recognizer   = nullptr;
    cancelToolProcess ( process, this );
    identify->setChecked ( false );
    identify->setToolTip ( "直接选字  I" );
}
void PinWindow::toggleText ()
{
    if ( recognizer )
    {
        cancelRecognition ();
        return;
    }
    if ( !words.isEmpty () )
    {
        setTextMode ( !textMode );
        return;
    }
    identify->setChecked ( false );
    const auto exe = tesseractExecutable ();
    if ( exe.isEmpty () )
    {
        hint ( "请先安装 tesseract-ocr 和语言包" );
        return;
    }
    QBuffer input;
    input.open ( QIODevice::WriteOnly );
    if ( !image.save ( &input, "PNG" ) )
    {
        hint ( "无法读取贴图" );
        return;
    }
    auto process = new QProcess ( this );
    recognizer   = process;
    identify->setToolTip ( "正在本机识别，点击取消" );
    identify->setChecked ( true );
    hint ( "正在本机识别文字…" );
    connect (
        process,
        &QProcess::errorOccurred,
        this,
        [ this, process ]
        {
            if ( process != recognizer )
                return;
            cancelRecognition ();
            hint ( "无法运行 Tesseract，请检查语言包" );
        }
    );
    connect (
        process,
        &QProcess::finished,
        this,
        [ this, process ] ( int code, QProcess::ExitStatus status )
        {
            if ( process != recognizer )
                return;
            if ( !code && status == QProcess::NormalExit )
                words = readPinWords ( process->readAllStandardOutput (), image.size () );
            cancelRecognition ();
            setTextMode ( !words.isEmpty () );
            if ( code || status != QProcess::NormalExit )
                hint ( "识别失败，请检查所选语言包" );
            else
                hint ( textMode ? "拖选文字后按 Ctrl+C 复制，按住 Alt 拖动贴图" : "没有识别到可选文字" );
        }
    );
    const auto language = QSettings ().value ( "language", "chi_sim+eng" ).toString ();
    startTesseract ( process, exe, language );
    process->write ( input.data () );
    process->closeWriteChannel ();
}
void PinWindow::setCaption ( QString text )
{
    title = text.simplified ().left ( 120 );
    setWindowTitle ( title.isEmpty () ? "AstraShot · 贴图" : title + " · AstraShot" );
    refreshSize ();
    emit statusChanged ();
}
void PinWindow::rename ()
{
    for ( auto* existing : findChildren<InlinePinRename*> () )
    {
        if ( !existing->objectName ().isEmpty () )
        {
            existing->focusEditor ();
            return;
        }
    }
    auto* inlineEdit = new InlinePinRename ( title, this );
    inlineEdit->move ( 6, withShadow ? 16 : 6 );
    connect (
        inlineEdit,
        &InlinePinRename::committed,
        this,
        [ this ] ( const QString& nextTitle )
        {
            setCaption ( nextTitle );
            setFocus ();
        }
    );
    connect (
        inlineEdit,
        &InlinePinRename::cancelled,
        this,
        [ this ]
        {
            setFocus ();
        }
    );
    inlineEdit->focusEditor ();
}
void PinWindow::pinTop ()
{
    const auto posNow = pos ();
    setWindowFlag ( Qt::WindowStaysOnTopHint, !windowFlags ().testFlag ( Qt::WindowStaysOnTopHint ) );
    move ( posNow );
    show ();
    raise ();
}
bool PinWindow::focusNextPrevChild ( bool forward )
{
    emit cycle ( forward ? 1 : -1 );
    return true;
}
void PinWindow::keyPressEvent ( QKeyEvent* e )
{
    stopFeedback ();
    if ( pinCanvas )
        return;
    if ( isFilePin () && handleFileKey ( e ) )
        return;
    if ( ( animation || stream ) && handleMediaKey ( e ) )
        return;
    if ( ( ShortcutRegistry::matchesLocal ( "pin.shadow", e ) || ( e->key () == Qt::Key_Y && !e->modifiers () ) )
         && !e->isAutoRepeat () )
        return toggleShadow ();
    if ( ShortcutRegistry::matchesLocal ( "pin.destroy", e ) || ShortcutRegistry::matchesLocal ( "pin.destroyAlt", e )
         || ( e->modifiers () == Qt::ControlModifier && e->key () == Qt::Key_D )
         || ( e->modifiers () == Qt::ShiftModifier && e->key () == Qt::Key_Escape ) )
    {
        if ( !e->isAutoRepeat () )
            discardPin ();
        return;
    }
    if ( ShortcutRegistry::matchesLocal ( "common.translate", e ) )
    {
        if ( !e->isAutoRepeat () )
            emit action ( Output::Translate, image );
    }
    else if (
        ShortcutRegistry::matchesLocal ( "img.qr", e )
        || ( e->modifiers () == Qt::ShiftModifier && e->key () == Qt::Key_D )
    )
    {
        if ( !e->isAutoRepeat () )
            inspectQr ( this, image );
    }
    else if (
        ShortcutRegistry::matchesLocal ( "common.ocrCopy", e )
        || ( e->modifiers () == Qt::ShiftModifier && e->key () == Qt::Key_C )
    )
    {
        if ( !e->isAutoRepeat () )
            emit action ( Output::CopyText, image );
    }
    else if (
        ShortcutRegistry::matchesLocal ( "common.latexOcr", e )
        || ( e->modifiers () == Qt::ShiftModifier && e->key () == Qt::Key_F )
    )
    {
        if ( !e->isAutoRepeat () )
            emit action ( Output::Formula, image );
    }
    else if ( ShortcutRegistry::matchesLocal ( "common.print", e ) || e->matches ( QKeySequence::Print ) )
    {
        if ( !e->isAutoRepeat () )
            emit action ( Output::Print, image );
    }
    else if (
        !note.isEmpty ()
        && ( ShortcutRegistry::matchesLocal ( "text.copyPlain", e )
             || ShortcutRegistry::matchesLocal ( "text.copyHtml", e )
             || ( e->key () == Qt::Key_C
                  && ( e->modifiers () == ( Qt::ControlModifier | Qt::ShiftModifier )
                       || e->modifiers () == ( Qt::ControlModifier | Qt::AltModifier ) ) ) )
    )
        copyNote (
            ShortcutRegistry::matchesLocal ( "text.copyHtml", e ) || e->modifiers ().testFlag ( Qt::AltModifier )
        );
    else if ( ShortcutRegistry::matchesLocal ( "common.copy", e ) || e->matches ( QKeySequence::Copy ) )
    {
        const auto value = selectedText ();
        if ( value.isEmpty () )
            emit action ( Output::Copy, image );
        else
        {
            qApp->clipboard ()->setText ( value );
            hint ( "文字已复制" );
        }
    }
    else if (
        ( ShortcutRegistry::matchesLocal ( "img.selectAllText", e ) || e->matches ( QKeySequence::SelectAll ) )
        && textMode
    )
    {
        anchor = 0;
        extent = int ( words.size () ) - 1;
        update ();
    }
    else if (
        ShortcutRegistry::matchesLocal ( "common.quickSave", e )
        || ( e->key () == Qt::Key_S && e->modifiers () == ( Qt::ControlModifier | Qt::ShiftModifier ) )
    )
        emit action ( Output::QuickSave, image );
    else if ( ShortcutRegistry::matchesLocal ( "common.save", e ) || e->matches ( QKeySequence::Save ) )
        emit action ( Output::Save, image );
    else if (
        e->key () == Qt::Key_Escape || ShortcutRegistry::matchesLocal ( "common.close", e )
        || ShortcutRegistry::matchesLocal ( "common.closeAlt", e )
    )
    {
        if ( recognizer )
            cancelRecognition ();
        else if ( textMode )
            setTextMode ( false );
        else if ( !isLocked () )
            close ();
        else
            hint ( groupLocked ? "在分组管理中解锁本组" : "按 L 解锁后关闭" );
    }
    else if ( ShortcutRegistry::matchesLocal ( "pin.lock", e ) || ( e->key () == Qt::Key_L && !e->modifiers () ) )
        toggle ();
    else if (
        ShortcutRegistry::matchesLocal ( "common.docOcr", e )
        || ( e->key () == Qt::Key_E && e->modifiers () == Qt::ShiftModifier )
    )
        emit action ( Output::OCR, image );
    else if (
        ShortcutRegistry::matchesLocal ( "common.tableOcr", e )
        || ( e->key () == Qt::Key_Q && e->modifiers () == Qt::ShiftModifier )
    )
        emit action ( Output::Table, image );
    else if ( e->key () == Qt::Key_E && !e->modifiers () )
    {
        if ( PixProfile::values ().contains ( "BIShortcut.Text.1#s.win" ) )
            toggleText ();
        else
            emit action ( Output::OCR, image );
    }
    else if ( ShortcutRegistry::matchesLocal ( "img.textSelect", e ) || ( e->key () == Qt::Key_I && !e->modifiers () ) )
        toggleText ();
    else if (
        ShortcutRegistry::matchesLocal ( "pin.annotate", e ) || ( e->key () == Qt::Key_Space && !e->modifiers () )
    )
        beginEdit ();
    else if (
        ( ShortcutRegistry::matchesLocal ( "pin.hideMarks", e ) || ( !e->modifiers () && e->key () == Qt::Key_H ) )
        && !e->isAutoRepeat ()
    )
        toggleMarks ();
    else if (
        ShortcutRegistry::matchesLocal ( "common.autoMosaic", e )
        || ( e->modifiers () == Qt::ShiftModifier
             && ( e->key () == Qt::Key_BracketLeft || e->key () == Qt::Key_BraceLeft ) )
    )
        beginEdit ( true );
    else if (
        !animation && !stream && e->modifiers () == Qt::ShiftModifier && !e->isAutoRepeat ()
        && Canvas::isAnnotationKey ( e->key () )
    )
    {
        beginEdit ();
        if ( pinCanvas )
        {
            QKeyEvent press ( QEvent::KeyPress, e->key (), e->modifiers () );
            QCoreApplication::sendEvent ( pinCanvas, &press );
        }
    }
    else if ( ShortcutRegistry::matchesLocal ( "pin.rename", e ) || e->key () == Qt::Key_F2 )
        rename ();
    else if ( ShortcutRegistry::matchesLocal ( "pin.top", e ) || ( e->key () == Qt::Key_T && !e->modifiers () ) )
        pinTop ();
    else if ( ShortcutRegistry::matchesLocal ( "pin.hideOthers", e ) || ( e->key () == Qt::Key_V && !e->modifiers () ) )
        emit isolate ();
    else if ( ShortcutRegistry::matchesLocal ( "pin.newGroup", e ) || ( e->key () == Qt::Key_G && !e->modifiers () ) )
        emit newGroup ();
    else if (
        ShortcutRegistry::matchesLocal ( "pin.selectAllVisible", e )
        || ( e->key () == Qt::Key_A && e->modifiers () == Qt::ShiftModifier )
    )
        emit choosePins ( true, false );
    else if (
        ( ShortcutRegistry::matchesLocal ( "pin.hideSelected", e ) || ( e->key () == Qt::Key_B && !e->modifiers () ) )
        && !e->isAutoRepeat ()
    )
        emit hideSelection ();
    else if (
        e->key () == Qt::Key_3 && e->modifiers () == Qt::ControlModifier
        && !PixProfile::clearedShortcut ( "Restore last closed" )
    )
        emit restore ();
    else if (
        ShortcutRegistry::matchesLocal ( "pin.settings", e )
        || ( e->key () == Qt::Key_P && e->modifiers () == ( Qt::ControlModifier | Qt::ShiftModifier ) )
    )
        emit settingsRequested ();
    else if (
        ShortcutRegistry::matchesLocal ( "common.collage", e )
        || ( e->key () == Qt::Key_D && e->modifiers () == Qt::AltModifier )
    )
        emit action ( Output::Collage, image );
    else if (
        ShortcutRegistry::matchesLocal ( "pin.paste", e )
        || ( e->key () == Qt::Key_V && e->modifiers () == Qt::ControlModifier )
    )
        emit pasteRequested ();
    else if ( !isLocked () && !e->isAutoRepeat () && ShortcutRegistry::matchesLocal ( "img.rotateRight", e ) )
        adjustImage ( Qt::Key_1 );
    else if ( !isLocked () && !e->isAutoRepeat () && ShortcutRegistry::matchesLocal ( "img.rotateLeft", e ) )
        adjustImage ( Qt::Key_2 );
    else if ( !isLocked () && !e->isAutoRepeat () && ShortcutRegistry::matchesLocal ( "img.flipH", e ) )
        adjustImage ( Qt::Key_3 );
    else if ( !isLocked () && !e->isAutoRepeat () && ShortcutRegistry::matchesLocal ( "img.flipV", e ) )
        adjustImage ( Qt::Key_4 );
    else if ( !isLocked () && !e->isAutoRepeat () && ShortcutRegistry::matchesLocal ( "img.grayscale", e ) )
        adjustImage ( Qt::Key_5 );
    else if ( !isLocked () && !e->isAutoRepeat () && ShortcutRegistry::matchesLocal ( "img.invert", e ) )
        adjustImage ( Qt::Key_6 );
    else if ( !isLocked () && !e->isAutoRepeat () && ShortcutRegistry::matchesLocal ( "img.brighter", e ) )
        adjustImage ( Qt::Key_7 );
    else if ( !isLocked () && !e->isAutoRepeat () && ShortcutRegistry::matchesLocal ( "img.darker", e ) )
        adjustImage ( Qt::Key_8 );
    else if ( !isLocked () && !e->isAutoRepeat () && ShortcutRegistry::matchesLocal ( "img.reset", e ) )
        adjustImage ( Qt::Key_0 );
    else if (
        !isLocked () && !( e->modifiers () & ~Qt::KeypadModifier ) && e->key () >= Qt::Key_0 && e->key () <= Qt::Key_8
        && !e->isAutoRepeat ()
    )
        adjustImage ( e->key () );
    else if ( !isLocked () && ShortcutRegistry::matchesLocal ( "img.opacityDown", e ) )
        setAlpha ( alpha - .1 );
    else if ( !isLocked () && ShortcutRegistry::matchesLocal ( "img.opacityUp", e ) )
        setAlpha ( alpha + .1 );
    else if (
        !isLocked () && !e->modifiers () && ( e->key () == Qt::Key_BracketLeft || e->key () == Qt::Key_BracketRight )
    )
        setAlpha ( alpha + ( e->key () == Qt::Key_BracketLeft ? -.1 : .1 ) );
    else if (
        !isLocked ()
        && ( ShortcutRegistry::matchesLocal ( "pin.thumbnail", e ) || ( e->key () == Qt::Key_R && !e->modifiers () ) )
    )
        toggleThumbnail ();
    else if ( !isLocked () && e->key () >= Qt::Key_Left && e->key () <= Qt::Key_Down )
    {
        if ( QGuiApplication::platformName ().startsWith ( "wayland" ) )
        {
            hint ( "Wayland 下请按住 Alt 拖动贴图" );
            return;
        }
        const int step = e->modifiers ().testFlag ( Qt::ShiftModifier ) ? 10 : 1;
        move (
            pos ()
            + QPoint (
                  ( e->key () == Qt::Key_Right ) - ( e->key () == Qt::Key_Left ),
                  ( e->key () == Qt::Key_Down ) - ( e->key () == Qt::Key_Up )
              ) * step
        );
    }
    else
        QWidget::keyPressEvent ( e );
}
void PinWindow::addStaticActions ( QMenu& popup )
{
    auto selected = selectedText ();
    if ( !note.isEmpty () )
    {
        popup.addAction (
            "复制纯文本\tCtrl+Shift+C",
            [ this ]
            {
                copyNote ( false );
            }
        );
        popup.addAction (
            "复制 HTML\tCtrl+Alt+C",
            [ this ]
            {
                copyNote ( true );
            }
        );
    }
    if ( !selected.isEmpty () )
        popup.addAction (
            "复制所选文字\tCtrl+C",
            [ selected ]
            {
                qApp->clipboard ()->setText ( selected );
            }
        );
    popup.addAction (
        selected.isEmpty () ? "复制图片\tCtrl+C" : "复制图片",
        [ this ]
        {
            emit action ( Output::Copy, image );
        }
    );
    popup.addAction (
        "打印…\tCtrl+P",
        [ this ]
        {
            emit action ( Output::Print, image );
        }
    );
    popup.addAction (
        recognizer ? "取消识别\tI"
        : textMode ? "退出选字\tI"
                   : "直接选字\tI",
        [ this ]
        {
            toggleText ();
        }
    );
    popup.addAction (
        "另存为        Ctrl+S",
        [ this ]
        {
            emit action ( Output::Save, image );
        }
    );
    popup.addAction (
        "编辑标注\tSpace",
        [ this ]
        {
            beginEdit ();
        }
    );
    popup.addAction (
        glyph ( PrivacyIcon ),
        "自动马赛克\tShift+[",
        [ this ]
        {
            beginEdit ( true );
        }
    );
    popup.addAction ( layers.hidden ? "显示标注\tH" : "隐藏标注\tH", this, &PinWindow::toggleMarks )
        ->setEnabled ( !layers.base.isNull () );
    popup.addAction (
        glyph ( QrScan ),
        "识别二维码\tShift+D",
        [ this ]
        {
            inspectQr ( this, image );
        }
    );
    popup.addAction (
        "文字识别\tShift+E",
        [ this ]
        {
            emit action ( Output::OCR, image );
        }
    );
    popup.addAction (
        "识别并复制文字\tShift+C",
        [ this ]
        {
            emit action ( Output::CopyText, image );
        }
    );
    const auto translate = PixProfile::translationKey ();
    popup.addAction (
        translate.isEmpty () ? QString ( "翻译" ) : "翻译\t" + translate,
        [ this ]
        {
            emit action ( Output::Translate, image );
        }
    );
    popup.addAction (
        "公式识别\tShift+F",
        [ this ]
        {
            emit action ( Output::Formula, image );
        }
    );
}
void PinWindow::menu ( QPoint pos )
{
    if ( isFilePin () )
        return fileMenu ( pos );
    QMenu popup ( this );
    if ( animation || stream )
        addMediaActions ( popup );
    else
        addStaticActions ( popup );
    popup.addSeparator ();
    popup.addAction (
        glyph ( Palette, border ),
        "移动或管理分组 · " + QString ( groupName ).replace ( "&", "&&" ),
        [ this ]
        {
            emit groups ();
        }
    );
    popup
        .addAction (
            glyph ( Focus ),
            ( thumbnail ? QString ( "恢复完整贴图" ) : QString ( "聚焦缩略图" ) )
                + ( animation ? "\tShift+双击" : "\tR" ),
            [ this ]
            {
                toggleThumbnail ();
            }
        )
        ->setEnabled ( !isLocked () );
    popup
        .addAction (
            glyph ( Select ),
            "开启鼠标穿透…",
            [ this ]
            {
                beginPassing ();
            }
        )
        ->setEnabled ( !isLocked () && !passing );
    popup.addAction (
        groupLocked ? "本组已锁定 · 管理分组"
        : locked    ? "解锁位置    L"
                    : "锁定位置    L",
        [ this ]
        {
            toggle ();
        }
    );
    popup.addAction (
        "贴图名称\tF2",
        [ this ]
        {
            rename ();
        }
    );
    popup.addAction (
        windowFlags ().testFlag ( Qt::WindowStaysOnTopHint ) ? "取消置顶\tT" : "贴图置顶\tT",
        [ this ]
        {
            pinTop ();
        }
    );
    popup.addAction (
        "仅显示此贴图\tV",
        [ this ]
        {
            emit isolate ();
        }
    );
    popup.addAction ( withShadow ? "关闭窗口阴影\tY" : "显示窗口阴影\tY", this, &PinWindow::toggleShadow );
    popup.addAction (
        "选中所有可见贴图\tShift+A",
        [ this ]
        {
            emit choosePins ( true, false );
        }
    );
    popup.addAction (
        glyph ( RegionsSelect ),
        "打开拼图窗口\tAlt+D",
        [ this ]
        {
            emit action ( Output::Collage, image );
        }
    );
    popup.addAction ( "用剪贴板内容替换贴图", this, &PinWindow::replaceRequested )->setEnabled ( !isLocked () );
    popup.addAction ( "隐藏选中贴图\tB", this, &PinWindow::hideSelection );
    popup.addAction ( "移动到新组…\tG", this, &PinWindow::newGroup )->setEnabled ( !isLocked () );
    popup
        .addAction (
            stream || animation ? "实际大小" : "实际大小\t0",
            [ this ]
            {
                setZoom ( 1 );
            }
        )
        ->setEnabled ( !isLocked () );
    auto transform = popup.addMenu ( stream || animation ? "不透明度" : "旋转与不透明度" );
    transform->setEnabled ( !isLocked () );
    if ( !stream && !animation )
    {
        transform->addAction (
            "顺时针旋转\t1",
            [ this ]
            {
                rotate ();
            }
        );
        transform->addAction (
            "逆时针旋转\t2",
            [ this ]
            {
                rotate ( -90 );
            }
        );
        transform->addSeparator ();
    }
    for ( int n : { 100, 90, 75, 50, 25 } )
        transform->addAction (
            QString ( "不透明度 %1%" ).arg ( n ),
            [ this, n ]
            {
                setAlpha ( n / 100. );
            }
        );
    popup.addSeparator ();
    popup
        .addAction (
            "关闭贴图\tEsc",
            [ this ]
            {
                close ();
            }
        )
        ->setEnabled ( !isLocked () );
    popup.addAction ( "销毁贴图\tCtrl+D", this, &PinWindow::discardPin )->setEnabled ( !isLocked () );
    if ( animation )
    {
        auto state = popup.addAction ( QString () );
        state->setEnabled ( false );
        const auto refresh = [ this, state ]
        {
            state->setText ( QString ( "%1×      第 %2 / %3 帧" )
                    .arg ( animation->speed (), 0, 'g', 3 )
                    .arg ( animation->index () + 1 )
                    .arg ( animation->count () ) );
        };
        refresh ();
        connect ( animation, &DynamicPin::frameChanged, state, refresh );
    }
    popup.exec ( pos );
}
void PinWindow::contextMenuEvent ( QContextMenuEvent* e )
{
    // On Linux the mouse context event can arrive on press. Defer that menu
    // to release so a right drag can frame the thumbnail.
    if ( e->reason () != QContextMenuEvent::Mouse )
        menu ( mapToGlobal ( rect ().center () ) );
    e->accept ();
}
LongWindow::LongWindow ( QImage first, QRect selection, QSize size, std::function<QImage ()> provider )
    : region ( selection )
    , full ( size )
{
    setAttribute ( Qt::WA_DeleteOnClose );
    setWindowTitle ( "AstraShot · 长截图" );
    setWindowFlag ( Qt::WindowMinimizeButtonHint );
    resize ( 848, 635 );
    pages           = new QStackedLayout ( this );
    auto manualPage = new QWidget;
    pages->addWidget ( manualPage );
    automatic = new ScrollPage ( this, std::move ( provider ) );
    pages->addWidget ( automatic );
    connect (
        automatic,
        &ScrollPage::back,
        this,
        [ this ]
        {
            pages->setCurrentIndex ( 0 );
            setWindowTitle ( "AstraShot · 长截图" );
            emit scrollStatus ( {} );
        }
    );
    connect (
        automatic,
        &ScrollPage::statusChanged,
        this,
        [ this ] ( const QString& status )
        {
            setWindowTitle ( status + " · AstraShot" );
            emit scrollStatus ( status );
        }
    );
    connect (
        automatic,
        &ScrollPage::save,
        this,
        [ this ] ( const QImage& image )
        {
            emit action ( Output::Save, image );
        }
    );
    connect (
        automatic,
        &ScrollPage::copy,
        this,
        [ this ] ( const QImage& image )
        {
            emit action ( Output::Copy, image );
        }
    );
    connect (
        automatic,
        &ScrollPage::edit,
        this,
        [ this ] ( const QImage& image )
        {
            emit edit ( image );
            close ();
        }
    );
    auto layout = new QHBoxLayout ( manualPage );
    layout->setContentsMargins ( 20, 20, 20, 20 );
    layout->setSpacing ( 20 );
    scroll  = new QScrollArea;
    preview = new StitchPreview ( scroll, frames, false );
    layout->addWidget ( scroll, 1 );
    auto side = stitchControls ( layout, 267 );
    auto top  = new QHBoxLayout;
    top->addWidget ( label ( "长截图", "title" ) );
    top->addStretch ();
    direction = new StitchDirection (
        "manual",
        [ this ] ( StitchAxis mode )
        {
            if ( !canvas.isEmpty () && !mode.fits ( canvas ) )
            {
                direction->select ( axis );
                status->setText ( "所选方向超过 32,000 像素，请先移除原图。" );
                return;
            }
            axis = mode;
            refresh ();
        }
    );
    top->addWidget ( direction );
    side->addLayout ( top );
    info = label ( "按顺序拼接同宽图片", "muted" );
    side->addWidget ( info );
    auto enterAuto = button (
        "滚动自动拼接",
        Join,
        "primary",
        [ this ]
        {
            pages->setCurrentWidget ( automatic );
            automatic->enter ( region, full, axis, autoCrop->isChecked () );
        }
    );
    const QString autoKey = ShortcutRegistry::localKey ( "long.auto" );
    enterAuto->setShortcut (
        QKeySequence::fromString ( autoKey.isEmpty () ? "A" : autoKey, QKeySequence::PortableText )
    );
    side->addWidget ( enterAuto );
    directions = label ( "", "muted" );
    directions->setWordWrap ( true );
    side->addWidget ( directions );
    side->addWidget ( button (
        "截下一屏   ·   3 秒",
        Focus,
        "",
        [ this ]
        {
            emit captureNext ();
        }
    ) );
    side->addWidget ( button (
        "从文件添加",
        Open,
        "",
        [ this ]
        {
            import ();
        }
    ) );
    autoCrop = new QCheckBox ( "回滚时自动裁剪" );
    autoCrop->setObjectName ( "manualAutoCrop" );
    autoCrop->setChecked ( PixProfile::values ().value ( "Screenshot.Long Screenshot.AutoCrop" ).toBool () );
    autoCrop->setToolTip ( "截下一屏时仅裁剪能完整匹配的位置。导入文件不会触发裁剪。" );
    side->addWidget ( autoCrop );
    auto row = new QHBoxLayout;
    row->addWidget ( label ( "末段重叠" ) );
    row->setSpacing ( 3 );
    row->addStretch ();
    overlap = new QSpinBox;
    overlap->setObjectName ( "manualOverlap" );
    overlap->setAccessibleName ( "末段重叠像素" );
    overlap->setSuffix ( " px" );
    overlap->setAlignment ( Qt::AlignCenter );
    overlap->setButtonSymbols ( QAbstractSpinBox::NoButtons );
    overlap->setFixedWidth ( 96 );
    less = actionButton (
        Minus,
        "减少重叠 1 px",
        [ this ]
        {
            overlap->stepDown ();
        }
    );
    more = actionButton (
        Plus,
        "增加重叠 1 px",
        [ this ]
        {
            overlap->stepUp ();
        }
    );
    less->setAutoRepeat ( true );
    more->setAutoRepeat ( true );
    row->addWidget ( less );
    row->addWidget ( overlap );
    row->addWidget ( more );
    side->addLayout ( row );
    connect (
        overlap,
        &QSpinBox::valueChanged,
        this,
        [ this ] ( int value )
        {
            if ( frames.size () < 2 )
                return;
            frames.last ().skip = value;
            refresh ();
        }
    );
    status = label ( "", "muted" );
    status->setWordWrap ( true );
    side->addWidget ( status );
    undo = button (
        "移除末段",
        Undo,
        "",
        [ this ]
        {
            if ( frames.isEmpty () )
                return;
            frames.removeLast ();
            refresh ();
        }
    );
    side->addWidget ( undo );
    side->addStretch ();
    auto out = new QHBoxLayout;
    copy     = button (
        "复制",
        Copy,
        "",
        [ this ]
        {
            send ( false, Output::Copy );
        }
    );
    save = button (
        "保存",
        Save,
        "",
        [ this ]
        {
            send ( false, Output::Save );
        }
    );
    out->addWidget ( copy );
    out->addWidget ( save );
    side->addLayout ( out );
    done = button (
        "继续标注",
        Pen,
        "primary",
        [ this ]
        {
            send ( true );
        }
    );
    side->addWidget ( done );
    const QString editKey = ShortcutRegistry::localKey ( "long.edit" );
    done->setShortcut ( QKeySequence::fromString ( editKey.isEmpty () ? "E" : editKey, QKeySequence::PortableText ) );
    for (
        auto pair :
        { std::pair ( QStringLiteral ( "long.cropStart" ), true ),
            std::pair ( QStringLiteral ( "long.cropEnd" ), false ) }
    )
    {
        const QString k = ShortcutRegistry::localKey ( pair.first );
        const auto    seq =
            QKeySequence::fromString ( k.isEmpty () ? ( pair.second ? "J" : "K" ) : k, QKeySequence::PortableText );
        auto cut = new QShortcut (
            seq,
            automatic,
            [ this, before = pair.second ]
            {
                automatic->trimAtViewport ( before );
            }
        );
        cut->setAutoRepeat ( false );
    }
    const auto bind = [ this ] ( const QString& keys, Output action )
    {
        auto shortcut = new QShortcut (
            QKeySequence ( keys ),
            this,
            [ this, action ]
            {
                if ( pages->currentWidget () == automatic )
                {
                    if ( automatic->inProgress () )
                        automatic->stop ();
                    if ( pages->currentWidget () != automatic || !automatic->hasResult () )
                        return;
                }
                else if ( frames.isEmpty () )
                    return;
                send ( false, action );
            }
        );
        shortcut->setAutoRepeat ( false );
    };
    bind ( "Ctrl+C", Output::Copy );
    bind ( "Ctrl+P", Output::Print );
    bind ( "Ctrl+S", Output::Save );
    bind ( "Ctrl+Shift+S", Output::QuickSave );
    bind ( "Ctrl+T", Output::Pin );
    bind ( "Shift+C", Output::CopyText );
    refresh ();
    if ( !first.isNull () )
        append ( first );
}
QImage LongWindow::result () const
{
    return pages->currentWidget () == automatic ? automatic->result () : stitch ( frames, axis, canvas );
}
void LongWindow::send ( bool annotate, Output request )
{
    auto image = result ();
    if ( image.isNull () )
    {
        status->setText ( "内存不足，请移除末段后再试。" );
        return;
    }
    if ( annotate )
    {
        emit edit ( image );
        close ();
    }
    else
        emit action ( request, image );
}
bool LongWindow::startFromSelection ()
{
    if ( frames.size () != 1 || frames.first ().source.size () != region.size ()
         || !QRect ( QPoint (), full ).contains ( region ) )
        return false;
    if ( axis.span ( region.size () ) < 24 || axis.length ( region.size () ) < 48 )
    {
        status->setText ( "选区小于 24 × 48 像素，已保留首屏。可重新框选或手动拼接。" );
        return false;
    }
    pages->setCurrentWidget ( automatic );
    automatic->enter ( region, full, axis, autoCrop->isChecked (), frames.first ().source );
    return true;
}
bool LongWindow::autoActive () const
{
    return automatic && automatic->inProgress ();
}
void LongWindow::finishScroll ()
{
    automatic->stop ();
}
void LongWindow::changeEvent ( QEvent* event )
{
    QDialog::changeEvent ( event );
    if ( event->type () == QEvent::WindowStateChange && automatic && automatic->running () && !isMinimized ()
         && ( static_cast<QWindowStateChangeEvent*> ( event )->oldState () & Qt::WindowMinimized ) )
        automatic->pause ();
}
void LongWindow::reject ()
{
    automatic->leave ();
    QDialog::reject ();
}
void LongWindow::import ()
{
    const auto paths = selectImages ( this, true, axis.horizontal () );
    for ( const auto& file : paths )
        append ( loadPicture ( file ) );
}
void LongWindow::captured ( const QImage& image )
{
    auto next = !region.isEmpty () && image.size () == full ? image.copy ( region ) : image;
    if ( frames.size () > 1 && next.size () == frames.constLast ().source.size () )
    {
        next = next.convertToFormat ( QImage::Format_ARGB32_Premultiplied );
        if ( !next.isNull () && rollback ( next ) )
            return;
    }
    append ( std::move ( next ) );
}
bool LongWindow::rollback ( const QImage& next )
{
    // Verify every returning pixel against the existing bands without copying
    // the whole canvas (or even constructing a full-sized comparison frame).
    const auto& last  = frames.constLast ();
    const int   match = overlapRows ( next, last.source, axis );
    const int   span = axis.span ( canvas ), length = axis.length ( next.size () );
    const int   back = length - match, top = axis.length ( canvas ) - length - back;
    if ( match <= 0 || top < 0 )
        return false;
    int start = 0;
    for ( const auto& frame : std::as_const ( frames ) )
    {
        int end   = start + frame.length ( axis );
        int first = qMax ( start, top ), count = qMin ( end, top + length ) - first;
        if ( count > 0 )
        {
            const auto src  = axis.band ( first - start + frame.skip, count, span );
            const auto dest = axis.band ( first - top, count, span );
            for ( int i = 0; i < src.height (); ++i )
            {
                if ( std::memcmp (
                         frame.source.constScanLine ( src.y () + i ) + src.x () * 4,
                         next.constScanLine ( dest.y () + i ) + dest.x () * 4,
                         size_t ( src.width () ) * 4
                     ) )
                    return false;
            }
        }
        start = end;
        if ( start >= top + length )
            break;
    }
    if ( !back )
    {
        status->setText ( "画面未变化，未重复添加。" );
        return true;
    }
    if ( !autoCrop->isChecked () )
    {
        status->setText ( "检测到回滚，已保留原图。" );
        return true;
    }
    int remove = back, retained = int ( frames.size () );
    while ( retained > 1 && remove >= frames.at ( retained - 1 ).length ( axis ) )
    {
        remove -= frames.at ( retained - 1 ).length ( axis );
        --retained;
    }
    if ( remove > 0 )
    {
        const auto& source = frames.at ( retained - 1 );
        const int   keep   = source.length ( axis ) - remove;
        if ( source.source.size () == next.size () && retained > 1
             && length - keep <= axis.length ( frames.at ( retained - 2 ).source.size () ) )
            frames[ retained - 1 ] = { next, length - keep };
        else
        {
            auto prefix = source.source.copy ( axis.band ( 0, source.skip + keep, span ) );
            if ( prefix.isNull () )
            {
                status->setText ( "内存不足，原图已保留。" );
                return true;
            }
            frames[ retained - 1 ].source = std::move ( prefix );
        }
    }
    frames.resize ( retained );
    refresh ();
    status->setText ( axis.horizontal () ? "已按回滚位置裁剪右侧。" : "已按回滚位置裁剪末段。" );
    return true;
}
void LongWindow::append ( QImage image )
{
    const int span = axis.span ( image.size () );
    if ( image.isNull () || ( !frames.isEmpty () && span != axis.span ( canvas ) ) )
    {
        status->setText (
            axis.horizontal () ? "无法添加。请确认图片可读取，且各段高度相同。"
                               : "无法添加。请确认图片可读取，且各段宽度相同。"
        );
        return;
    }
    // Full manual frames remain adjustable after undo. Bound their storage,
    // even if most of every new image overlaps an earlier one.
    qint64 held = 0;
    for ( const auto& frame : std::as_const ( frames ) )
        held += frame.source.sizeInBytes ();
    if ( !axis.fits ( image.size () )
         || held + qint64 ( image.width () ) * image.height () * 4 > 90000000LL * 4 + 48LL * 1024 * 1024 )
    {
        status->setText ( "图片过大或保留的原图过多，请移除末段或缩小选区。" );
        return;
    }
    image = image.convertToFormat ( QImage::Format_ARGB32_Premultiplied );
    if ( image.isNull () )
    {
        status->setText ( "内存不足，原图已保留。" );
        return;
    }
    if ( image.devicePixelRatio () != 1 )
        image.setDevicePixelRatio ( 1 );
    const int skip   = frames.isEmpty () ? 0 : overlapRows ( frames.constLast ().source, image, axis );
    const int length = ( frames.isEmpty () ? 0 : axis.length ( canvas ) ) + axis.length ( image.size () ) - skip;
    if ( !axis.fits ( axis.size ( length, span ) ) )
    {
        status->setText (
            axis.horizontal () ? "超过 32,000 列或 9,000 万像素，未添加。" : "超过 32,000 行或 9,000 万像素，未添加。"
        );
        return;
    }
    frames.append ( { std::move ( image ), skip } );
    refresh ();
}
void LongWindow::refresh ()
{
    const bool several = frames.size () > 1;
    direction->setEnabled ( !several );
    directions->setText (
        axis.horizontal () ? "向右滚动，或从左到右添加同高图片。" : "向下滚动，或从上到下添加同宽图片。"
    );
    int length = 0;
    for ( const auto& part : std::as_const ( frames ) )
        length += part.length ( axis );
    const int span = frames.isEmpty () ? 0 : axis.span ( frames.constFirst ().source.size () );
    canvas         = frames.isEmpty () ? QSize () : axis.size ( length, span );
    const QSignalBlocker blocked ( overlap );
    overlap->setEnabled ( several );
    const auto skip      = several ? frames.constLast ().skip : 0;
    const int  maxLength = span ? qMin ( 32000, 90000000 / span ) : 0;
    const int  maximum   = several ? qMin (
                                         axis.length ( frames.constLast ().source.size () ),
                                         axis.length ( frames.at ( frames.size () - 2 ).source.size () )
                                     )
                                   : 0;
    overlap->setRange ( qMax ( 0, length + skip - maxLength ), maximum );
    overlap->setValue ( skip );
    less->setEnabled ( several && skip > overlap->minimum () );
    more->setEnabled ( several && skip < maximum );
    for ( auto* b : { undo, done, copy, save } )
        b->setEnabled ( !frames.isEmpty () );
    preview->display ( canvas, axis );
    status->clear ();
    if ( frames.isEmpty () )
    {
        info->setText ( axis.horizontal () ? "按顺序拼接同高图片" : "按顺序拼接同宽图片" );
        return;
    }
    info->setText (
        QString ( "%1 段    ·    %2 × %3 px" ).arg ( frames.size () ).arg ( canvas.width () ).arg ( canvas.height () )
    );
    if ( several )
    {
        if ( !skip )
            status->setText ( "当前为直接拼接，可手动增加重叠。" );
        else if ( !frames.constLast ().length ( axis ) )
            status->setText ( "末段可能重复，请检查预览。" );
        else
            status->setText ( "虚线标出接缝，调整重叠可微调。" );
    }
}
