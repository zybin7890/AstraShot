#include "canvas.h"
#include "profile.h"
#include "qrui.h"
#include "theme.h"

#include <QApplication>
#include <QMouseEvent>
#include <QSlider>
#include <QSpinBox>

namespace
{
const QStringList modes = { "矩形", "自由", "多边形", "多区域" };
const QStringList usage = {
    "单击窗口或拖出矩形",
    "按住左键圈选，松开自动闭合",
    "逐点单击，双击或按 Enter 闭合",
    "点选或框选多个区域，按 Alt 减选，Enter 完成"
};
const Icon   symbols[] = { Box, FreeSelect, PolygonSelect, RegionsSelect };
const QColor activeInk ( "#FFFFFF" ), normalInk ( "#DFE8EE" );
} // namespace

void Canvas::buildSelectionTools ()
{
    modeBar = strip ( this );
    modeBar->setObjectName ( "cropModes" );
    modeBar->setAccessibleName ( "截图模式" );
    modeBar->setAttribute ( Qt::WA_NoMousePropagation );
    modeBar->setStyleSheet ( QString (
        "#cropModes {background:rgba(24,27,33,246);border:1px solid rgba(255,255,255,26);border-radius:8px;}"
        "#cropModes QPushButton{border:0; background:transparent; color:#e5e9f0; padding:0; border-radius:5px;"
        " font-size:12px; font-weight:500;}"
        "#cropModes QPushButton:hover{background:rgba(255,255,255,20);}"
        "#cropModes QPushButton:checked{background:rgba(%1,%2,%3,64);color:#ffffff;}"
        "#cropModes QPushButton#finishCrop:enabled{background:%4;color:white;}"
        "#cropModes QPushButton#finishCrop:hover{background:%5;}"
        "#cropModes QPushButton#subtractCrop:checked{background:#7f1d1d;color:#fecaca;}"
        "#cropModes QPushButton:disabled{color:#64748b;background:transparent;}"
    )
            .arg ( Theme::accentColor ().red () )
            .arg ( Theme::accentColor ().green () )
            .arg ( Theme::accentColor ().blue () )
            .arg ( Theme::accentColor ().name (), Theme::accentColor ().darker ( 112 ).name () ) );
    auto row = new QHBoxLayout ( modeBar );
    row->setContentsMargins ( 6, 6, 6, 6 );
    row->setSpacing ( 3 );
    auto make = [ this, row ] ( QString text, QString name, QString tip, Icon symbol )
    {
        auto b = new QPushButton ( glyph ( symbol, normalInk ), text, modeBar );
        b->setObjectName ( name );
        b->setToolTip ( tip );
        b->setAccessibleName ( text );
        b->setCursor ( Qt::PointingHandCursor );
        b->setIconSize ( { 17, 17 } );
        b->setFocusPolicy ( Qt::NoFocus );
        row->addWidget ( b );
        return b;
    };
    for ( int i = 0; i < modes.size (); ++i )
    {
        auto b = make (
            modes[ i ],
            "cropMode" + QString::number ( i ),
            modes[ i ] + "  ·  " + usage[ i ] + "\nCtrl+Tab 切换模式",
            symbols[ i ]
        );
        b->setCheckable ( true );
        modeButtons << b;
        connect (
            b,
            &QPushButton::clicked,
            this,
            [ this, i ]
            {
                chooseMode ( Mode ( i ) );
            }
        );
    }
    subtract = make ( "减选", "subtractCrop", "从当前选区扣去区域，再点一次改为添加。也可以按住 Alt。", Minus );
    subtract->setCheckable ( true );
    connect (
        subtract,
        &QPushButton::toggled,
        this,
        [ this ] ( bool enabled )
        {
            subtract->setIcon ( glyph ( Minus, enabled ? QColor ( "#662f22" ) : normalInk ) );
            update ();
        }
    );
    complete = make ( "完成", "finishCrop", "完成选区  Enter", Check );
    complete->setIcon ( glyph ( Check, Qt::white ) );
    connect ( complete, &QPushButton::clicked, this, &Canvas::finishDraft );
    cornerButton = actionButton (
        RoundCorners,
        "截图圆角",
        [ this ]
        {
            if ( cornerButton->isChecked () && !rounding )
            {
                const int ratio = PixProfile::values ().value ( "Screenshot.roundRectRatio" ).toInt ();
                const int limit = qMin ( selection.width (), selection.height () ) / 2;
                if ( ratio > 0 )
                {
                    cornerEdit->setMaximum ( limit );
                    cornerEdit->setValue ( qRound ( limit * ratio / 100. ) );
                }
            }
            positionTools ();
        }
    );
    cornerButton->setParent ( bar );
    cornerButton->setCheckable ( true );
    cornerButton->setObjectName ( "icon" );
    cornerBar = strip ( this );
    cornerBar->setAccessibleName ( "截图圆角" );
    cornerBar->setAttribute ( Qt::WA_NoMousePropagation );
    auto cornerRow = new QHBoxLayout ( cornerBar );
    cornerRow->setContentsMargins ( 12, 6, 9, 6 );
    cornerRow->setSpacing ( 9 );
    auto slider = radiusSlider = new QSlider ( Qt::Horizontal );
    slider->setAccessibleName ( "圆角半径" );
    slider->setFocusPolicy ( Qt::NoFocus );
    slider->setFixedWidth ( 121 );
    slider->setStyleSheet ( QString (
        "QSlider::groove:horizontal{height:3px;background:#3a404c;border-radius:1.5px;}"
        "QSlider::sub-page:horizontal{background:%1;border-radius:1.5px;}"
        "QSlider::handle:horizontal{width:12px;margin:-4.5px 0;border-radius:6px;background:#ffffff;border:1px solid "
        "%1;}"
    )
            .arg ( Theme::accentColor ().name () ) );
    cornerEdit = new QSpinBox;
    cornerEdit->setObjectName ( "cropRadius" );
    cornerEdit->setAccessibleName ( "截图圆角半径" );
    cornerEdit->setSuffix ( " px" );
    cornerEdit->setAlignment ( Qt::AlignCenter );
    cornerEdit->setButtonSymbols ( QAbstractSpinBox::NoButtons );
    cornerEdit->setRange ( 0, 9999 );
    cornerEdit->setFixedSize ( 75, 32 );
    cornerEdit->setKeyboardTracking ( false );
    cornerRow->addWidget ( new QLabel ( "圆角" ) );
    cornerRow->addWidget ( slider );
    cornerRow->addWidget ( cornerEdit );
    connect ( slider, &QSlider::valueChanged, cornerEdit, &QSpinBox::setValue );
    connect (
        cornerEdit,
        &QSpinBox::valueChanged,
        this,
        [ this, slider ] ( int px )
        {
            qr->invalidate ();
            rounding = px;
            slider->setValue ( px );
            positionTools ();
            update ();
        }
    );
    connect (
        cornerEdit,
        &QSpinBox::editingFinished,
        this,
        [ this ]
        {
            setFocus ();
        }
    );
    cornerBar->adjustSize ();
    for ( int i = 0; i < modeButtons.size (); ++i )
    {
        modeButtons[ i ]->setChecked ( i == 0 );
        connect (
            modeButtons[ i ],
            &QPushButton::toggled,
            this,
            [ this, i ] ( bool on )
            {
                modeButtons[ i ]->setIcon ( glyph ( symbols[ i ], on ? activeInk : normalInk ) );
            }
        );
    }
    modeButtons.first ()->setIcon ( glyph ( Box, activeInk ) );
}

void Canvas::positionSelectionTools ()
{
    // PixPin-style zero clutter before selection: only show mode bar for non-rect draft modes.
    bool show = selection.isEmpty () && showTools && !input && drag == Idle && mode != Mode::Rect;
    modeBar->setVisible ( show );
    if ( show )
    {
        const bool multi     = mode == Mode::Multiple;
        bool       compact   = width () < ( multi ? 530 : mode == Mode::Polygon ? 465 : 390 );
        const int  itemWidth = qBound ( 24, ( width () - 43 ) / ( multi ? 6 : 4 ), 40 );
        for ( int i = 0; i < modeButtons.size (); ++i )
        {
            auto b = modeButtons.at ( i );
            b->setText ( compact ? QString () : modes.at ( i ) );
            b->setFixedSize ( compact ? itemWidth : i < 2 ? 77 : 92, 34 );
        }
        subtract->setVisible ( multi );
        complete->setVisible ( multi || mode == Mode::Polygon );
        for ( auto b : { subtract, complete } )
        {
            b->setText ( compact ? QString () : b->accessibleName () );
            b->setFixedSize ( compact ? itemWidth : 66, 34 );
        }
        complete->setEnabled ( multi ? !pieces.isEmpty () && !pieces.constLast ().isEmpty () : vertices.size () >= 3 );
        modeBar->layout ()->activate ();
        modeBar->adjustSize ();
        modeBar->move ( ( width () - modeBar->width () ) / 2, 14 );
        modeBar->raise ();
    }
    cornerButton->setVisible ( cutout.isEmpty () );
    cornerBar->setVisible (
        !bar->isHidden () && cornerButton->isChecked () && cutout.isEmpty () && options->isHidden ()
    );
    if ( !cornerBar->isHidden () )
    {
        const int high = qBound ( 0, qMin ( selection.width (), selection.height () ) / 2, 9999 );
        radiusSlider->setMaximum ( high );
        cornerEdit->setMaximum ( high );
    }
    const bool boxOnly = !shaped ();
    for ( auto b : { recordButton, scrollButton } )
    {
        // A live recording or stitched frame cannot be cropped by a static path.
        b->setEnabled ( boxOnly );
        b->setToolTip ( boxOnly ? b->accessibleName () : "录屏和长截图需要直角矩形选区" );
    }
}

void Canvas::applyDefaultRounding ()
{
    if ( pinEditor || !cutout.isEmpty () || selection.isEmpty () || rounding > 0 )
        return;
    if ( !PixProfile::value ( "Screenshot.enableRoundRect", false ).toBool () )
        return;
    const int limit = qMin ( selection.width (), selection.height () ) / 2;
    const int ratio = PixProfile::value ( "Screenshot.roundRectRatio", 35 ).toInt ();
    const int px    = qBound ( 0, qRound ( limit * ratio / 100.0 ), limit );
    if ( px <= 0 )
        return;
    cornerButton->setChecked ( true );
    radiusSlider->setMaximum ( limit );
    cornerEdit->setMaximum ( limit );
    cornerEdit->setValue ( px );
    rounding = px;
}

void Canvas::discardDraft ()
{
    vertices.clear ();
    pieces.clear ();
    futurePieces.clear ();
    reducing = false;
    subtract->setChecked ( false );
}
void Canvas::chooseMode ( Mode next )
{
    if ( drag != Idle || input )
        return;
    if ( mode != next || !selection.isEmpty () )
    {
        discardDraft ();
        recentIndex = -1;
        cutout      = {};
        selection   = {};
        mode        = next;
        lens        = false;
        rounding    = 0;
        cornerButton->setChecked ( false );
        cornerEdit->setValue ( 0 );
        clearHover ();
        ensureRegions ();
        if ( pointerHere )
            hoverAt ( cursorLocal, bypassHeld );
    }
    for ( int i = 0; i < modeButtons.size (); ++i )
        modeButtons[ i ]->setChecked ( i == int ( mode ) );
    setTool ( Tool::Select );
    setFocus ();
}
void Canvas::recallCrop ( bool next )
{
    if ( recentCrops.isEmpty () )
        return;
    const int count = int ( recentCrops.size () );
    const int index = recentIndex < 0 ? ( next ? count - 1 : 0 ) : ( recentIndex + ( next ? count - 1 : 1 ) ) % count;
    chooseMode ( Mode::Rect );
    const auto& crop = recentCrops.at ( index );
    recentIndex      = index;
    selection        = crop.rect;
    cutout           = crop.contour;
    const int high   = qMin ( 9999, qMin ( selection.width (), selection.height () ) / 2 );
    radiusSlider->setMaximum ( high );
    cornerEdit->setMaximum ( high );
    cornerEdit->setValue ( crop.radius );
    clearHover ();
    lens = false;
    setTool ( rememberedTool () );
}
// A polygon ends at a pixel boundary. At reduced zoom the last reachable
// pointer position must still be able to include the whole last row/column.
QPointF Canvas::cropVertex ( QPointF pos ) const
{
    auto       p      = toPixel ( pos );
    const auto bounds = viewRect ( image.rect () );
    if ( pos.x () >= bounds.right () - 1 )
        p.setX ( image.width () );
    if ( pos.y () >= bounds.bottom () - 1 )
        p.setY ( image.height () );
    return p;
}
bool Canvas::pickPoint ( QMouseEvent* e )
{
    if ( !selection.isEmpty () || mode == Mode::Rect )
        return false;
    if ( !viewRect ( image.rect () ).contains ( e->position () ) )
        return true;
    lens = false;
    if ( mode == Mode::Multiple )
    {
        hoverAt ( e->position (), bypassHeld || e->modifiers ().testFlag ( Qt::ShiftModifier ) );
        reducing = subtract->isChecked () || e->modifiers ().testFlag ( Qt::AltModifier );
        drag     = Compose;
    }
    else
    {
        clearHover ();
        const auto vertex = cropVertex ( e->position () );
        if ( mode == Mode::Polygon && vertices.size () >= 3
             && QLineF ( vertices.constFirst (), vertex ).length () * scale <= 7 )
        {
            finishDraft ();
            return true;
        }
        if ( mode == Mode::Lasso )
        {
            vertices.clear ();
            drag = Trace;
        }
        if ( vertices.isEmpty () || vertices.constLast () != vertex )
            vertices << vertex;
    }
    positionTools ();
    update ();
    return true;
}
void Canvas::addPiece ( const QRect& area )
{
    if ( area.isEmpty () )
        return;
    QRegion       old  = pieces.isEmpty () ? QRegion () : pieces.constLast ();
    const QRegion next = reducing ? old.subtracted ( area ) : old.united ( area );
    if ( next != old )
    {
        pieces.append ( next );
        if ( pieces.size () > 100 )
            pieces.removeFirst ();
        futurePieces.clear ();
    }
}
void Canvas::stepPiece ( bool forward )
{
    if ( forward && !futurePieces.isEmpty () )
        pieces << futurePieces.takeLast ();
    else if ( !forward && !pieces.isEmpty () )
        futurePieces << pieces.takeLast ();
    positionTools ();
    update ();
}
QPainterPath Canvas::regionPath () const
{
    QPainterPath path;
    if ( !pieces.isEmpty () )
        path.addRegion ( pieces.constLast () );
    return path.simplified ();
}

void Canvas::finishDraft ()
{
    if ( drag != Idle || !selection.isEmpty () )
        return;
    QPainterPath path;
    if ( mode == Mode::Multiple )
        path = regionPath ();
    else if ( vertices.size () >= 3 )
    {
        path.addPolygon ( vertices );
        path.closeSubpath ();
        if ( path.simplified ().isEmpty () )
            path.clear ();
    }
    if ( path.isEmpty () )
    {
        if ( mode == Mode::Lasso )
            vertices.clear ();
        positionTools ();
        update ();
        return;
    }
    cutout    = path;
    selection = path.boundingRect ().toAlignedRect ().intersected ( image.rect () );
    clearHover ();
    discardDraft ();
    lens = false;
    setTool ( rememberedTool () );
    if ( onSelect == Output::Copy && selection.width () > 1 && selection.height () > 1 )
        emit requested ( Output::Copy );
}

// Store the original path and transform it from its own bounds on every edit.
// Repeated resizes do not accumulate rounding errors in the control points.
QPainterPath Canvas::selectedPath () const
{
    if ( !cutout.isEmpty () )
    {
        const QRectF from = cutout.boundingRect ();
        QTransform   t;
        t.translate ( selection.x (), selection.y () );
        t.scale ( selection.width () / from.width (), selection.height () / from.height () );
        t.translate ( -from.left (), -from.top () );
        return t.map ( cutout );
    }
    QPainterPath path;
    if ( rounding > 0 )
    {
        const auto r = qMin ( qreal ( rounding ), qMin ( selection.width (), selection.height () ) / 2. );
        path.addRoundedRect ( QRectF ( selection ), r, r );
    }
    return path;
}

QImage Canvas::result () const
{
    return renderArea ( image, selection, marks, selectedPath () );
}

void Canvas::drawSelectionDraft ( QPainter& p ) const
{
    p.save ();
    const QColor warn ( "#ff947a" );
    QTransform   t;
    t.translate ( origin.x (), origin.y () );
    t.scale ( scale, scale );
    QPainterPath visible;
    if ( mode == Mode::Multiple )
        visible = t.map ( regionPath () );
    else if ( !vertices.isEmpty () )
    {
        visible.addPolygon ( t.map ( vertices ) );
        if ( mode == Mode::Polygon )
            visible.lineTo ( t.map ( QPointF ( point ) ) );
    }
    QPainterPath shade;
    shade.addRect ( rect () );
    shade.addPath ( visible );
    p.fillPath ( shade, Theme::maskColor () );
    const QColor liveAccent = Theme::accentColor ();
    p.setBrush ( Qt::NoBrush );
    p.setPen ( QPen ( liveAccent, borderWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
    if ( mode == Mode::Multiple )
    {
        p.setPen (
            QPen ( QColor ( 255, 255, 255, 214 ), borderWidth + 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin )
        );
        p.drawPath ( visible );
        p.setPen ( QPen ( liveAccent, borderWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
        p.drawPath ( visible );
        if ( !region.isEmpty () )
        {
            const bool minus = drag == Compose ? reducing
                                               : subtract->isChecked ()
                                                     || QApplication::keyboardModifiers ().testFlag ( Qt::AltModifier );
            auto       hot   = minus ? warn : liveAccent;
            auto       box   = hoverBox ();
            p.setPen ( QPen ( hot, 1.6, Qt::DashLine ) );
            hot.setAlpha ( 46 );
            p.setBrush ( hot );
            p.drawRect ( box );
        }
    }
    else if ( !vertices.isEmpty () )
    {
        const auto line = t.map ( vertices );
        p.drawPolyline ( line );
        p.setPen ( QPen ( liveAccent, 1.4, Qt::DashLine ) );
        p.drawLine ( line.constLast (), t.map ( QPointF ( point ) ) );
        p.drawLine ( t.map ( QPointF ( point ) ), line.constFirst () );
        if ( mode == Mode::Polygon )
        {
            p.setPen ( QPen ( QColor ( "#181b21" ), 1 ) );
            p.setBrush ( Qt::white );
            for ( auto pt : line )
                p.drawEllipse ( pt, 3.4, 3.4 );
            p.setBrush ( liveAccent );
            p.drawEllipse ( line.constFirst (), 5.2, 5.2 );
        }
    }
    p.restore ();
}
