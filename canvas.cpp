#include "canvas.h"

#include "profile.h"
#include "qrui.h"

#include <cmath>
#include <QApplication>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QEnterEvent>
#include <QFontDatabase>
#include <QFutureWatcher>
#include <QKeyEvent>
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
    "直线  Shift+2",
    "箭头  Shift+3",
    "编号  Shift+4",
    "画笔  Shift+5",
    "荧光笔  Shift+6",
    "马赛克  Shift+7",
    "文字  Shift+8",
    "聚光灯  Shift+0",
    "模糊  Shift+9"
};
int clamp ( int n, int a, int b )
{
    return qBound ( a, n, qMax ( a, b ) );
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
    setAttribute ( Qt::WA_DeleteOnClose );
    setWindowTitle ( "AstraShot · 截图标注" );
    setWindowFlags ( Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint );
    setMouseTracking ( true );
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
    borderWidth         = profile.value ( "Appearance.Screenshot.SelectionBorderWidth" ).toInt ( 2 );
    magnification       = profile.value ( "Screenshot.MagnifierPower" ).toInt ( 10 );
    swatches            = defaultSwatches;
    if ( profile.contains ( "MarkBar.Common.Color" ) )
    {
        ink           = QColor ( "#" + profile.value ( "MarkBar.Common.Color" ).toString () );
        swatches[ 0 ] = ink.name ();
    }
    for ( int i = 0; i < tips.size (); ++i )
        presets[ Tool ( i ) ].tool = Tool ( i );
    auto addWidth = [ & ] ( Tool id, QString name )
    {
        presets[ id ].weight = profile.value ( "MarkBar." + name + ".PenWidth" ).toInt ( 3 );
    };
    addWidth ( Tool::Box, "Geometry" );
    addWidth ( Tool::Oval, "Geometry" );
    addWidth ( Tool::Line, "BrokenLine" );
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
    qr = new SelectionQr ( this, [ this ] { return result (); } );
    actions ();
    buildSelectionTools ();
    setTool ( Tool::Select );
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
        [ this, ready ]
        {
            regions = ready->result ();
            ready->deleteLater ();
            if ( pointerHere && selection.isEmpty () && drag == Idle )
            {
                hoverAt ( cursorLocal, bypassHeld );
                update ();
            }
        }
    );
    ready->setFuture ( QtConcurrent::run ( &SnapIndex::build, image ) );
}

void Canvas::clearHover ()
{
    region     = {};
    heldRegion = {};
    levels.clear ();
    wheelSteps = 0;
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
    point          = toPixel ( pos );
    const auto old = region;
    levels         = regions.at ( point );
    if ( !levels.contains ( heldRegion ) )
        heldRegion = {};
    if ( levels.isEmpty () )
        region = {};
    else if ( !heldRegion.isEmpty () )
        region = heldRegion;
    else
    {
        region = outerOnly ? levels.last () : levels.first ();
        // Do not steal the cursor from the parent on a grazing pass over a
        // child border. Leaving a rectangle always invalidates it immediately.
        if ( !outerOnly && old != region && levels.contains ( old )
             && !region.adjusted ( 2, 2, -2, -2 ).contains ( point ) )
            region = old;
    }
    if ( old != region )
        wheelSteps = 0;
}
bool Canvas::event ( QEvent* e )
{
    if ( e->type () == QEvent::FocusOut )
        bypassHeld = false;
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
        if ( ( k->key () == Qt::Key_Tab || k->key () == Qt::Key_Backtab )
             && k->modifiers ().testFlag ( Qt::ControlModifier ) )
        {
            const bool reverse = k->key () == Qt::Key_Backtab || k->modifiers ().testFlag ( Qt::ShiftModifier );
            if ( !k->isAutoRepeat () )
                chooseMode ( Mode ( ( int ( mode ) + ( reverse ? 3 : 1 ) ) % 4 ) );
            return true;
        }
        if ( selection.isEmpty () && canSnap () && k->key () == Qt::Key_Tab && !k->modifiers () )
        {
            if ( !k->isAutoRepeat () )
            {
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
                     "短录屏  G",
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
                   QString ( "文字识别  E\n复制文字  Shift+C\n公式识别  Shift+F" )
                       + ( PixProfile::translationKey ().isEmpty () ? QString ()
                                                                    : "\n翻译  " + PixProfile::translationKey () ),
                   [ this ]
                   {
                       emit requested ( Output::OCR );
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
                       emit requested ( Output::Copy );
                   },
                   true
               );
    for ( auto* b : buttons )
        b->setParent ( bar );
    for ( int i = 0; i < 3; ++i )
    {
        auto divider = new QWidget ( bar );
        divider->setStyleSheet ( "background:#dce8ec;" );
        divider->resize ( 1, 21 );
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
        b->setStyleSheet (
            "QPushButton{background:" + hex
            + ";border:1px solid #cfdee3;border-radius:10px;padding:0;}"
              "QPushButton:checked{border:3px solid #224952;} QPushButton:hover{border:2px solid #13b49c;}"
        );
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
            "QSpinBox{font-size:13px;background:#edf5f6;border:1px solid transparent;padding:1px;border-radius:8px;}"
            "QSpinBox:focus{border-color:#14b69e;background:white;}"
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
        "QComboBox{font-size:13px;padding:2px 6px;background:#edf5f6;border:none;border-radius:8px;}"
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
    sizeEdit->setRange ( text ? 4 : 1, text ? 300 : effect ? 160 : 150 );
    sizeEdit->setSuffix ( text ? " pt" : " px" );
    sizeEdit->setValue ( qRound ( text ? m.textSize : effect ? m.mosaicSize : m.weight ) );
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
    rotate->setVisible ( !isAxis ( m.tool ) );
    // Resolve nested layouts before positioning the floating strip. Changes
    // in font, active tool or viewport width can hide entire groups.
    for ( auto group : { palette, sizeTools, shapeTools, textTools, objectTools } )
        if ( !group->isHidden () )
            group->layout ()->activate ();
    options->layout ()->invalidate ();
    options->resize ( options->sizeHint () );
    options->layout ()->activate ();
}

void Canvas::setTool ( Tool next )
{
    if ( drag != Idle )
        return;
    if ( input )
        finishText ( true );
    tool    = next;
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
    if ( current < 0 || isAxis ( marks.at ( current ).tool ) )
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
}
void Canvas::updateLayout ()
{
    scale = zoom * qMin ( double ( width () ) / image.width (), double ( height () ) / image.height () );
    QPointF center ( ( width () - image.width () * scale ) / 2., ( height () - image.height () * scale ) / 2. );
    auto    dx = qMax ( 0., -center.x () ), dy = qMax ( 0., -center.y () );
    pan    = { qBound ( -dx, pan.x (), dx ), qBound ( -dy, pan.y (), dy ) };
    origin = center + pan;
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
    if ( cutout.isEmpty () )
        order.insert ( 1, cornerButton );
    const int  toolCount = int ( tips.size () ) + int ( cutout.isEmpty () );
    const int  count     = int ( order.size () );
    const bool single    = width () >= count * 37 + 60;
    int        columns   = single ? count : qBound ( 1, ( width () - 32 ) / 37, 11 );
    int        gap = 0, section = 0;
    for ( auto divider : dividers )
        divider->hide ();
    for ( int i = 0; i < count; ++i )
    {
        if ( single && ( i == toolCount || i == toolCount + 2 || i == count - 2 ) )
        {
            auto divider = dividers[ section++ ];
            divider->move ( 10 + i * 37 + gap, 14 );
            divider->show ();
            gap += 10;
        }
        order[ i ]->move ( 7 + i % columns * 37 + gap, 7 + i / columns * 37 );
    }
    bar->resize ( 11 + 37 * columns + gap, 11 + 37 * ( ( count + columns - 1 ) / columns ) );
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
    if ( freehand ( tool ) || !viewRect ( selection ).contains ( pos ) )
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
    if ( !isAxis ( m.tool ) && m.bounds ().isEmpty () )
        return;
    const auto extent = m.bounds ().size () * scale;
    if ( !isAxis ( m.tool ) && !showHandle ( m, extent, TurnHandle ) )
        return;
    const QColor teal ( "#007e77" );
    p.save ();
    p.setBrush ( Qt::NoBrush );
    if ( !isAxis ( m.tool ) )
    {
        QPolygonF border;
        for ( int i : { 0, 2, 4, 6 } )
            border << handlePos ( m, i );
        p.setPen ( QPen ( QColor ( 255, 255, 255, 215 ), 2 ) );
        p.drawPolygon ( border );
        p.setPen ( QPen ( teal, 1.4, Qt::DashLine ) );
        p.drawPolygon ( border );
        const auto pivot = handlePos ( m, TurnHandle );
        p.setPen ( QPen ( teal, 1.5 ) );
        p.drawLine ( handlePos ( m, 1 ), pivot );
        p.setBrush ( Qt::white );
        p.drawEllipse ( pivot, 10., 10. );
        glyph ( Rotate, teal ).paint ( &p, QRect ( pivot.toPoint () - QPoint ( 7, 7 ), QSize ( 14, 14 ) ) );
        if ( drag == TurnMark )
        {
            auto tag = QRectF ( pivot + QPointF ( 16, -12 ), QSizeF ( 54, 24 ) );
            p.setPen ( Qt::NoPen );
            p.setBrush ( QColor ( "#163b46" ) );
            p.drawRoundedRect ( tag, 8, 8 );
            p.setPen ( Qt::white );
            p.drawText ( tag, Qt::AlignCenter, QString::number ( qRound ( m.angle ) ) + "°" );
        }
    }
    p.setPen ( QPen ( teal, 1.8 ) );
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
            m.weight = qBound ( 1., qreal ( qRound ( ( ( 11 + 2 * m.weight ) * ratio - 11 ) / 2 ) ), 150. );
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

QRect Canvas::lensRect () const
{
    const int size = ( 2 * qMax ( 2, qRound ( 60. / magnification ) ) + 1 ) * magnification;
    auto      pos  = origin + QPointF ( point ) * scale;
    int       x = qRound ( pos.x () ) + 24, y = qRound ( pos.y () ) + 24;
    if ( x + size + 24 > width () )
        x -= size + 62;
    if ( y + size + 80 > height () )
        y -= size + 114;
    return { qMax ( 6, x ), qMax ( 6, y ), size + 12, size + 61 };
}
void Canvas::drawLens ( QPainter& p ) const
{
    const auto bounds = lensRect ();
    const int  cell = magnification, size = bounds.width () - 12, span = size / cell, center = ( span / 2 ) * cell;
    p.save ();
    p.translate ( bounds.topLeft () );
    p.setPen ( QPen ( QColor ( 255, 255, 255, 65 ), 1 ) );
    p.setBrush ( QColor ( "#142935" ) );
    p.drawRoundedRect ( QRectF ( QPointF (), bounds.size () ), 13, 13 );
    p.translate ( 6, 6 );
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
    p.setPen ( QPen ( accent, 2 ) );
    p.drawRect ( center, center, cell, cell );
    auto sample = image.pixelColor ( point );
    p.fillRect ( 3, size + 9, 15, 15, sample );
    p.setPen ( Qt::white );
    p.drawText ( 24, size + 22, sample.name ().toUpper () + "   C" );
    p.setPen ( QColor ( "#acc8d1" ) );
    p.drawText ( 3, size + 43, QString ( "X %1   Y %2" ).arg ( point.x () ).arg ( point.y () ) );
    p.restore ();
}

void Canvas::paintEvent ( QPaintEvent* )
{
    QPainter p ( this );
    p.setRenderHints ( QPainter::Antialiasing | QPainter::TextAntialiasing );
    p.fillRect ( rect (), QColor ( "#12202b" ) );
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
            marks.at ( i ).draw ( p, image, mask );
    if ( drag == Draw )
        preview.draw ( p, image, mask );
    p.restore ();
    const bool hovering = selection.isEmpty () && !region.isEmpty ();
    auto       box      = viewRect ( hovering ? region : selection );
    const bool drafting = selection.isEmpty () && mode != Mode::Rect;
    if ( drafting )
        drawSelectionDraft ( p );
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
        else if ( hovering || !selection.isEmpty () )
            shade.addRect ( box );
        p.fillPath ( shade, QColor ( 7, 19, 32, 124 ) );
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
        outline ( QColor ( 255, 255, 255, 214 ), borderWidth + 1.5 );
        outline ( accent, borderWidth );
        if ( !mask.isEmpty () )
        {
            if ( !cutout.isEmpty () )
            {
                p.setPen ( QPen ( QColor ( 204, 249, 242, 135 ), 1, Qt::DashLine ) );
                p.drawRect ( box );
                p.setPen ( QPen ( accent, 1.5 ) );
            }
        }
        p.setBrush ( Qt::white );
        for ( int i = 0; i < 3; ++i )
            for ( int j = 0; j < 3; ++j )
                if ( i != 1 || j != 1 )
                    p.drawEllipse ( box.topLeft () + QPointF ( i * box.width () / 2, j * box.height () / 2 ), 4., 4. );
        if ( current >= 0 && !input )
            drawHandles ( p, marks.at ( current ) );
        auto text = QString ( "%1 × %2 px" ).arg ( selection.width () ).arg ( selection.height () );
        if ( recentIndex >= 0 )
            text += QString ( "    ·    %1 / %2" ).arg ( recentIndex + 1 ).arg ( recentCrops.size () );
        const int w   = p.fontMetrics ().horizontalAdvance ( text ) + 24;
        auto      tag = QRect (
            clamp ( qRound ( box.x () ), 8, width () - w - 8 ),
            clamp ( qRound ( box.y () ) - 38, 8, height () - 40 ),
            w,
            28
        );
        p.setPen ( Qt::NoPen );
        p.setBrush ( QColor ( 12, 36, 48, 226 ) );
        p.drawRoundedRect ( tag, 8, 8 );
        p.setPen ( Qt::white );
        p.drawText ( tag, Qt::AlignCenter, text );
    }
    else if ( showTools )
    {
        QRect tag;
        if ( hovering && !drafting )
        {
            p.setPen ( QPen ( QColor ( 255, 255, 255, 220 ), 3 ) );
            p.drawRect ( box );
            p.setPen ( QPen ( accent, 1.6 ) );
            p.drawRect ( box );
            const auto text       = QString ( "%1 × %2 px    ·    %3 / %4" )
                                        .arg ( region.width () )
                                        .arg ( region.height () )
                                        .arg ( levels.indexOf ( region ) + 1 )
                                        .arg ( levels.size () );
            const int  labelWidth = p.fontMetrics ().horizontalAdvance ( text ) + 24;
            // Anchor the badge away from the magnifier, without chasing
            // the pointer as it crosses the same surface.
            const bool below =
                box.top () < 40 || ( box.center ().y () > height () / 2 && box.bottom () + 40 < height () );
            const int top = below ? qRound ( box.bottom () ) + 6 : qRound ( box.top () ) - 35;
            tag           = QRect (
                clamp ( qRound ( box.left () ), 6, width () - labelWidth - 6 ),
                clamp ( top, 6, height () - 37 ),
                labelWidth,
                28
            );
            p.setPen ( Qt::NoPen );
            p.setBrush ( QColor ( "#006a62" ) );
            p.drawRoundedRect ( tag, 9, 9 );
            p.setPen ( Qt::white );
            p.drawText ( tag, Qt::AlignCenter, text );
        }
        QString tip = hovering
                        ? ( outerOnly ? "外框优先   ·   Tab 内层   ·   单击选取   ·   Shift 跳过"
                                      : "单击选取   ·   拖动框选   ·   滚轮切层   ·   Tab 外框   ·   Shift 跳过" )
                        : "拖动框选     ·     Ctrl+A 全选     ·     C 复制颜色     ·     Esc 退出";
        if ( mode == Mode::Lasso )
            tip = "按住左键圈选   ·   松开闭合   ·   Ctrl+Tab 切换模式";
        else if ( mode == Mode::Polygon )
            tip = "单击加点   ·   右键撤回   ·   双击或 Enter 闭合";
        else if ( mode == Mode::Multiple )
            tip = "单击或框选添加   ·   Alt 减选   ·   Ctrl+Z 撤销   ·   Enter 完成";
        else if ( !recentCrops.isEmpty () )
            tip = "R 上一选区   ·   Shift+R 下一选区   ·   Ctrl+Tab 切换模式";
        else if ( !hovering )
            tip = "拖动框选   ·   Ctrl+Tab 切换模式   ·   C 取色   ·   Esc 退出";
        const int w = qMin ( width () - 12, p.fontMetrics ().horizontalAdvance ( tip ) + 44 );
        const int y = pointerHere && cursorLocal.y () > height () - 90 ? 72 : height () - 65;
        QRect     hint ( ( width () - w ) / 2, y, w, 40 );
        if ( hint.intersects ( tag ) )
            hint.moveTop ( y == 72 ? height () - 65 : 72 );
        p.setPen ( Qt::NoPen );
        p.setBrush ( QColor ( 13, 35, 48, 237 ) );
        p.drawRoundedRect ( hint, 20, 20 );
        p.setPen ( Qt::white );
        p.drawText ( hint, Qt::AlignCenter, p.fontMetrics ().elidedText ( tip, Qt::ElideRight, w - 14 ) );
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
    if ( e->button () == Qt::RightButton )
    {
        if ( tool != Tool::Select || current >= 0 )
            setTool ( Tool::Select );
        else if ( !vertices.isEmpty () )
        {
            vertices.removeLast ();
            positionTools ();
            update ();
        }
        else if ( !pieces.isEmpty () )
            stepPiece ( false );
        else if ( !selection.isEmpty () )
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
        clearHover ();
        drag     = Pan;
        panStart = e->position () - pan;
        setCursor ( Qt::ClosedHandCursor );
        positionTools ();
        return;
    }
    if ( e->button () != Qt::LeftButton )
        return;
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
    edges   = edgeAt ( e->position () );
    lens    = false;
    if ( edges && tool == Tool::Select )
        drag = Adjust;
    else if ( !viewRect ( selection ).contains ( e->position () ) )
    {
        if ( !cutout.isEmpty () )
            return;
        drag      = Create;
        selection = QRect ( anchor, anchor );
        tool      = Tool::Select;
        for ( int i = 0; i < tips.size (); ++i )
            buttons[ i ]->setChecked ( i == 0 );
    }
    else if ( int index = markAt ( e->position () ); index >= 0 )
    {
        current = index;
        preview = marks.at ( index );
        drag    = Relocate;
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
    point                     = toPixel ( e->position () );
    auto delta                = point - anchor;
    if ( drag == Pending && ( !delta.isNull () || e->modifiers ().testFlag ( Qt::ShiftModifier ) ) )
    {
        clearHover ();
        drag = Create;
    }
    const auto oldRegion = region;
    lens = ( selection.isEmpty () || drag == Create || drag == Adjust || e->modifiers ().testFlag ( Qt::AltModifier ) )
        && lensEnabled;
    switch ( drag )
    {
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
        int edge = tool == Tool::Select ? edgeAt ( e->position () ) : 0;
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
            original, image.size (), edges, delta, cutout.isEmpty () ? e->modifiers () : Qt::KeyboardModifiers{}
        );
        break;
    case ResizeMark:
    case TurnMark:
        transformMark ( e->position (), e->modifiers ().testFlag ( Qt::ShiftModifier ) );
        break;
    case Relocate:
        marks[ current ] = preview;
        marks[ current ].translate ( delta );
        break;
    case Draw:
        if ( e->modifiers ().testFlag ( Qt::ShiftModifier ) )
        {
            if ( tool == Tool::Box || tool == Tool::Oval || isEffect ( tool ) )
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
    if ( drag != Idle || region != oldRegion || levels.size () != oldDepth || !vertices.isEmpty ()
         || ( selection.isEmpty () && wasNearBottom != ( pointerHere && cursorLocal.y () > height () - 90 ) ) )
    {
        update ();
    }
    else
    {
        // The snapshot and rectangle are unchanged. Invalidate just the two
        // lens footprints, including the antialiased outline.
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
    if ( ( old == Create || old == Pending ) && copyOnSelect && selection.width () > 1 && selection.height () > 1 )
        return emit requested ( Output::Copy );
    if ( old == Draw )
    {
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
    emit requested ( Output::Copy );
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
    if ( selection.isEmpty () )
    {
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
            region = heldRegion = levels.at ( next );
            e->accept ();
            update ();
            return;
        }
    }
    setZoom ( zoom * std::pow ( 1.18, e->angleDelta ().y () / 120. ), e->position () );
}
void Canvas::keyReleaseEvent ( QKeyEvent* e )
{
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
void Canvas::keyPressEvent ( QKeyEvent* e )
{
    auto key  = e->key ();
    bool ctrl = e->modifiers () & Qt::ControlModifier, shift = e->modifiers () & Qt::ShiftModifier;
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
    if ( key == Qt::Key_Escape || ( ctrl && key == Qt::Key_W ) )
    {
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
    if ( key == Qt::Key_R && !ctrl && !e->modifiers ().testFlag ( Qt::AltModifier ) && vertices.isEmpty ()
         && pieces.isEmpty () )
        return recallCrop ( shift );
    if ( selection.isEmpty () && key == Qt::Key_Space )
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
    if ( e->matches ( QKeySequence::Undo ) )
        return undo ( false );
    if ( e->matches ( QKeySequence::Redo ) || ( ctrl && key == Qt::Key_Y ) )
        return undo ( true );
    if ( ctrl && key == Qt::Key_A )
    {
        chooseMode ( Mode::Rect );
        clearHover ();
        lens      = false;
        selection = image.rect ();
        positionTools ();
        update ();
        return;
    }
    if ( key == Qt::Key_0 && !shift )
    {
        setZoom ( 1, rect ().center () );
        return;
    }
    if ( e->modifiers () == Qt::ShiftModifier && ( key == Qt::Key_C || key == Qt::Key_F ) )
    {
        if ( !e->isAutoRepeat () && !selection.isEmpty () )
            emit requested ( key == Qt::Key_C ? Output::CopyText : Output::Formula );
        return;
    }
    if ( const auto translate = PixProfile::translationKey ();
         !e->modifiers () && !translate.isEmpty () && key == translate.front ().unicode () )
    {
        if ( !e->isAutoRepeat () && !selection.isEmpty () )
            emit requested ( Output::Translate );
        return;
    }
    if ( ( key == Qt::Key_Q && !e->modifiers () )
         || ( key == Qt::Key_D && e->modifiers () == Qt::ShiftModifier ) )
    {
        if ( !e->isAutoRepeat () && drag == Idle )
        {
            if ( key == Qt::Key_Q )
                qr->toggle ();
            else if ( !selection.isEmpty () )
                qr->inspect ();
        }
        return;
    }
    if ( !ctrl && key == Qt::Key_C && e->modifiers ().testFlag ( Qt::AltModifier ) )
    {
        qApp->clipboard ()->setText ( QString ( "%1, %2" ).arg ( point.x () ).arg ( point.y () ) );
        close ();
        return;
    }
    if ( !ctrl && key == Qt::Key_C )
    {
        qApp->clipboard ()->setText ( image.pixelColor ( point ).name ().toUpper () );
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
        return;
    if ( ctrl && key == Qt::Key_S )
        return emit requested ( shift ? Output::QuickSave : Output::Save );
    if ( ctrl && key == Qt::Key_T )
        return emit requested ( Output::Pin );
    if ( key == Qt::Key_Return || key == Qt::Key_Enter || ( ctrl && key == Qt::Key_C ) )
        return emit requested ( Output::Copy );
    if ( key == Qt::Key_Space )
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
    if ( key == Qt::Key_G && !shaped () )
        return emit requested ( Output::Record );
    if ( key == Qt::Key_L && !shaped () )
        return emit requested ( Output::Long );
    if ( key == Qt::Key_E )
        return emit requested ( shift ? Output::Formula : Output::OCR );
    if ( shift )
    {
        QString symbols = ")!@#$%^&*(";
        auto    i       = symbols.indexOf ( QChar ( ushort ( key ) ) );
        if ( i >= 0 )
            key = int ( Qt::Key_0 ) + int ( i );
        if ( key == Qt::Key_9 )
            return setTool ( Tool::Blur );
        if ( key >= Qt::Key_0 && key <= Qt::Key_8 )
        {
            int n = key - Qt::Key_0;
            return setTool (
                n == 0   ? Tool::Spotlight
                : n == 1 ? ( tool == Tool::Box ? Tool::Oval : Tool::Box )
                         : Tool ( n + 1 )
            );
        }
    }
    QPoint d ( ( key == Qt::Key_Right ) - ( key == Qt::Key_Left ), ( key == Qt::Key_Down ) - ( key == Qt::Key_Up ) );
    if ( d.isNull () )
        return;
    if ( current < 0 && cutout.isEmpty () && ( ctrl != shift ) )
    {
        const int edge = d.x () < 0 ? Left : d.x () > 0 ? Right : d.y () < 0 ? Top : Bottom;
        selection = resizeCrop ( selection, image.size (), edge, ctrl ? d : -d );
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
