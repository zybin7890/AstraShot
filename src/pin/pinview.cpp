#include "dynamicpin.h"
#include "pin_window.h"
#include "theme.h"

#include <QApplication>
#include <QPainterPath>
#include <QScreen>
#include <QSlider>
#include <QTimer>
#include <QVariantAnimation>
#include <QWindow>

bool PinWindow::matchesClipboard ( const QImage& frame, const QString& text, const QString& markup ) const
{
    // A matching preview frame says nothing about the document behind it.
    return !stream && !animation && !isFilePin () && !pinCanvas && !layers.hidden && layers.marks.isEmpty ()
        && note == text && html == markup && image == frame;
}

void PinWindow::stopFeedback ()
{
    if ( !feedback )
        return;
    feedback->stop ();
    feedback->deleteLater ();
    feedback = nullptr;
    move ( feedbackOrigin );
}

void PinWindow::notifyDuplicate ()
{
    if ( isHidden () )
        show ();
    raise ();
    if ( moving || framing || selecting || panning || qApp->platformName ().startsWith ( "wayland" ) )
    {
        hint ( "这张贴图已打开" );
        return;
    }
    stopFeedback ();
    feedbackOrigin = pos ();
    feedback       = new QVariantAnimation ( this );
    feedback->setDuration ( 290 );
    feedback->setKeyValues ( { { 0, 0 }, { .16, -5 }, { .36, 5 }, { .55, -4 }, { .73, 3 }, { .9, -1 }, { 1, 0 } } );
    connect (
        feedback,
        &QVariantAnimation::valueChanged,
        this,
        [ this ] ( const QVariant& value )
        {
            move ( feedbackOrigin + QPoint ( value.toInt (), 0 ) );
        }
    );
    connect ( feedback, &QVariantAnimation::finished, this, &PinWindow::stopFeedback );
    feedback->start ();
}

QIcon PinWindow::previewIcon () const
{
    QPixmap out ( 88, 60 );
    out.fill ( Qt::transparent );
    QPainter p ( &out );
    p.setRenderHints ( QPainter::Antialiasing | QPainter::SmoothPixmapTransform );
    QPainterPath clip;
    clip.addRoundedRect ( out.rect (), 9, 9 );
    p.setClipPath ( clip );
    p.fillRect ( out.rect (), Theme::tokens ().surfaceBg );
    auto size = image.size ().scaled ( out.size (), Qt::KeepAspectRatio );
    p.drawImage (
        QRect ( ( 88 - size.width () ) / 2, ( 60 - size.height () ) / 2, size.width (), size.height () ),
        image
    );
    p.end ();
    return QIcon ( out );
}

PinView PinWindow::view () const
{
    return {
        feedback ? feedbackOrigin : pos (),
        zoom,
        alpha,
        detail,
        focus,
        tile,
        thumbnail,
        textMode,
        windowFlags ().testFlag ( Qt::WindowStaysOnTopHint ),
        note,
        html,
        animation ? animation->bytes () : QByteArray (),
        animation ? animation->index () : 0,
        animation ? animation->speed () : 1.,
        animation && animation->playing (),
        withShadow,
        layers,
        locked,
        files
    };
}
void PinWindow::restoreView ( const PinView& v )
{
    if ( isFilePin () )
    {
        files.clear ();
        hoveredFile = -1;
        setMouseTracking ( false );
    }
    zoom       = v.zoom;
    alpha      = v.alpha;
    detail     = v.detail;
    focus      = v.focus;
    tile       = v.tile;
    tileSource = {};
    resetZoom = resetAlpha = 1;
    thumbnail              = v.thumbnail;
    setNote ( v.note, v.html );
    withShadow = v.shadow;
    layers     = v.layers;
    locked     = v.locked;
    updateLock ();
    if ( !v.animation.isEmpty () )
        if ( auto movie = DynamicPin::fromData ( v.animation, this ) )
        {
            movie->restore ( v.frame, v.speed, v.playing );
            setAnimation ( movie );
        }
    setTextMode ( v.text );
    if ( !v.files.isEmpty () && !v.text && v.animation.isEmpty () )
    {
        setFiles ( v.files );
        if ( isFilePin () )
            setZoom ( v.zoom );
    }
    if ( v.top != windowFlags ().testFlag ( Qt::WindowStaysOnTopHint ) )
        pinTop ();
    refreshSize ();
    if ( !qApp->platformName ().startsWith ( "wayland" )
         && QGuiApplication::screenAt ( v.position + rect ().center () ) )
        move ( v.position );
}
void PinWindow::assignGroup ( int id, const QString& name, QColor color, bool freeze )
{
    group       = id;
    groupName   = name;
    border      = color;
    groupLocked = freeze;
    if ( groupLocked )
    {
        stopPassing ();
        moving = framing = panning = false;
    }
    updateLock ();
}
void PinWindow::updateLock ()
{
    lock->setIcon ( glyph ( isLocked () ? Unlock : Lock ) );
    lock->setToolTip ( groupLocked ? "本组已锁定，按 G 管理分组" : locked ? "解锁位置  L" : "锁定位置  L" );
    setCursor ( textMode ? Qt::IBeamCursor : isLocked () ? Qt::ArrowCursor : Qt::OpenHandCursor );
    update ();
}
QRectF PinWindow::contentRect () const
{
    const int pad = withShadow ? 16 : 2;
    return QRectF ( rect () ).adjusted ( pad, pad, -pad, title.isEmpty () ? -pad : -pad - 32 );
}
void PinWindow::clampFocus ()
{
    if ( !thumbnail )
        return;
    const QSizeF visible = contentRect ().size ();
    detail         = qMax ( detail, qMax ( visible.width () / image.width (), visible.height () / image.height () ) );
    const double x = qMin ( image.width () * .5, visible.width () / ( 2 * detail ) );
    const double y = qMin ( image.height () * .5, visible.height () / ( 2 * detail ) );
    focus          = { qBound ( x, focus.x (), image.width () - x ), qBound ( y, focus.y (), image.height () - y ) };
}
void PinWindow::toggleThumbnail ( QPointF center )
{
    if ( isLocked () )
        return;
    if ( !thumbnail )
    {
        if ( !tile.isValid () )
        {
            tile   = QSize ( qBound ( 74, width () / 2, 234 ), qBound ( 54, height () / 2, 148 ) );
            detail = qMax ( 1., zoom );
            focus  = QRectF ( image.rect () ).center ();
        }
        if ( !center.isNull () )
            focus = ( center - imageRect ().topLeft () ) / zoom;
    }
    thumbnail = !thumbnail;
    resetZoom = resetAlpha = 1;
    moving = panning = framing = selecting = false;
    anchor = extent = -1;
    refreshSize ();
    emit statusChanged ();
    if ( thumbnail )
        hint ( animation ? "Shift 双击恢复完整动图" : "Shift 拖动平移 · 右键拖选 · R 查看完整贴图" );
}
void PinWindow::refreshSize ( bool keepCenter )
{
    auto center = geometry ().center ();
    auto sz =
        thumbnail ? tile + QSize ( 4, 4 ) : ( image.size () * zoom + QSize ( 6, 6 ) ).expandedTo ( QSize ( 44, 36 ) );
    if ( !title.isEmpty () )
    {
        sz.rheight () += 32;
        sz.setWidth ( qMax ( sz.width (), 128 ) );
    }
    if ( withShadow )
        sz += QSize ( 28, 28 );
    resize ( sz );
    if ( keepCenter && isVisible () && !qApp->platformName ().startsWith ( "wayland" ) )
        move ( center - rect ().center () );
    clampFocus ();
    const int gap = withShadow ? 21 : 7;
    tools->move ( width () - tools->width () - gap, gap );
    if ( thumbnail || width () <= tools->width () + 12 || height () <= tools->height () + 15 )
        tools->hide ();
    update ();
}

// The recovery controller is a separate, ordinary top-level window. Making
// it a child would leave it behind the very same transparent input surface.
void PinWindow::beginPassing ()
{
    if ( passing || isLocked () || !isVisible () )
        return;
    auto panel = new QDialog;
    panel->setObjectName ( "passRecovery" );
    panel->setWindowTitle ( "AstraShot · 退出鼠标穿透" );
    panel->setWindowFlags ( Qt::Window | Qt::WindowStaysOnTopHint | Qt::WindowTitleHint | Qt::WindowCloseButtonHint );
    auto col = new QVBoxLayout ( panel );
    col->setContentsMargins ( 15, 12, 15, 12 );
    col->setSpacing ( 8 );
    auto row = new QHBoxLayout;
    row->addWidget ( label ( "鼠标穿透", "badge" ) );
    auto slider = new QSlider ( Qt::Horizontal );
    passAlpha   = qMin ( alpha, .5 );
    slider->setRange ( 10, 100 );
    slider->setValue ( qRound ( passAlpha * 100 ) );
    slider->setAccessibleName ( "穿透时的不透明度" );
    slider->setMinimumWidth ( 100 );
    slider->setStyleSheet ( QString (
        "QSlider::groove:horizontal{height:4px;background:%1;border-radius:2px;}"
        "QSlider::sub-page:horizontal{background:%2;border-radius:2px;}"
        "QSlider::handle:horizontal{background:%2;width:12px;height:12px;margin:-4px 0;border-radius:6px;}"
    )
            .arg ( Theme::tokens ().borderStrong.name ( QColor::HexArgb ), Theme::accentColor ().name () ) );
    row->addWidget ( slider );
    auto value = label ( QString::number ( slider->value () ) + "%" );
    value->setMinimumWidth ( 42 );
    row->addWidget ( value );
    row->addWidget ( button (
        "退出穿透",
        Back,
        "primary",
        [ this ]
        {
            stopPassing ();
        }
    ) );
    col->addLayout ( row );
    col->addWidget ( label (
        qApp->platformName ().startsWith ( "wayland" ) ? "穿透效果取决于 Wayland 合成器。关闭此窗即可恢复。"
                                                       : "关闭此窗或按 Esc 即可恢复贴图操作。",
        "hint"
    ) );
    connect (
        slider,
        &QSlider::valueChanged,
        this,
        [ this, value ] ( int n )
        {
            passAlpha = n / 100.;
            value->setText ( QString::number ( n ) + "%" );
            update ();
        }
    );
    recovery = panel;
    panel->adjustSize ();
    if ( !qApp->platformName ().startsWith ( "wayland" ) )
    {
        const auto screenArea = screen ()->availableGeometry ();
        int        x          = qBound (
            screenArea.x (),
            geometry ().x (),
            qMax ( screenArea.x (), screenArea.right () - panel->width () )
        );
        int y = geometry ().bottom () + 12;
        if ( y + panel->height () + 30 > screenArea.bottom () )
            y = qMax ( screenArea.top () + 32, geometry ().top () - panel->height () - 40 );
        panel->move ( x, y );
    }
    panel->show ();
    if ( !panel->isVisible () )
    {
        panel->deleteLater ();
        recovery = nullptr;
        return;
    }
    connect ( this, &QObject::destroyed, panel, &QObject::deleteLater );
    connect (
        panel,
        &QDialog::finished,
        this,
        [ this, panel ]
        {
            if ( recovery == panel )
                stopPassing ();
        }
    );
    // Minimize, externally hidden windows and lost controls all fail closed.
    // The guard belongs to the pin, so destroying the controller cannot
    // destroy its only remaining recovery path. A prior guard must never
    // affect a later request, even after a quick exit and re-entry.
    auto watch = new QTimer ( this );
    connect (
        watch,
        &QTimer::timeout,
        this,
        [ this, watch, panel ]
        {
            if ( !passing || ( recovery && recovery != panel ) )
            {
                watch->stop ();
                watch->deleteLater ();
                return;
            }
            if ( !recovery || !recovery->isVisible () || recovery->isMinimized () || !recovery->windowHandle ()
                 || !recovery->windowHandle ()->isExposed () || !isVisible () || isMinimized () )
            {
                watch->stop ();
                watch->deleteLater ();
                stopPassing ();
            }
        }
    );
    passing = true;
    tools->hide ();
    // Remapping a Wayland toplevel lets the compositor reposition the pin.
    // Change the input region of the existing surface in place instead.
    if ( qApp->platformName ().startsWith ( "wayland" ) && windowHandle () )
        windowHandle ()->setFlag ( Qt::WindowTransparentForInput, true );
    else
    {
        setWindowFlag ( Qt::WindowTransparentForInput, true );
        show ();
    }
    update ();
    panel->raise ();
    panel->activateWindow ();
    watch->start ( 350 );
    emit statusChanged ();
}
void PinWindow::stopPassing ()
{
    if ( !passing )
        return;
    passing = false;
    if ( auto panel = recovery.data () )
    {
        recovery = nullptr;
        panel->hide ();
        panel->deleteLater ();
    }
    const auto showAgain = isVisible ();
    if ( qApp->platformName ().startsWith ( "wayland" ) && windowHandle () )
    {
        windowHandle ()->setFlag ( Qt::WindowTransparentForInput, false );
        if ( showAgain && !isMinimized () )
            windowHandle ()->requestActivate ();
    }
    else
    {
        setWindowFlag ( Qt::WindowTransparentForInput, false );
        if ( showAgain )
            show ();
    }
    update ();
    emit statusChanged ();
}
