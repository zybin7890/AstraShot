// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "privacyeditor.h"

#include "profile.h"
#include "qrui.h"
#include "theme.h"

#include <algorithm>
#include <cmath>
#include <QCheckBox>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QSettings>
#include <QSlider>
#include <QToolTip>
#include <QWheelEvent>

void Canvas::startPrivacy ()
{
    if ( privacy || drag != Idle || input || selection.isEmpty () )
        return;
    setTool ( Tool::Select );
    auto       background = marks;
    const auto oldMask    = [ area = selection ] ( const Mark& m )
    {
        return m.privacyMask && !m.angle && QRectF ( area ).contains ( m.bounds () );
    };
    QList<QRect> prior;
    for ( const auto& m : std::as_const ( marks ) )
        if ( oldMask ( m ) )
            prior.append ( m.bounds ().toAlignedRect ().translated ( -selection.topLeft () ) );
    background.removeIf ( oldMask );
    auto crop = renderArea ( image, selection, background, selectedPath () );
    if ( crop.isNull () )
        return;
    auto overlay = new PrivacyEditor ( std::move ( crop ), this, std::move ( prior ), viewRect ( selection ) );
    privacy      = overlay;
    privacy->setGeometry ( rect () );
    connect (
        overlay,
        &PrivacyEditor::completed,
        this,
        [ this, overlay, oldMask ] ( bool keep, bool send, Output action, int nextTool )
        {
            if ( keep )
            {
                auto       masks   = overlay->masks ();
                const auto removed = marks.removeIf ( oldMask );
                for ( auto& m : masks )
                {
                    m.translate ( selection.topLeft () );
                    marks.append ( m );
                }
                if ( removed || !masks.isEmpty () )
                    commit ();
            }
            privacy = nullptr;
            overlay->hide ();
            overlay->deleteLater ();
            setFocus ();
            positionTools ();
            if ( nextTool )
            {
                // Keep the pin editor open. Let the canvas resolve the same shifted key as usual.
                QKeyEvent press ( QEvent::KeyPress, nextTool, Qt::ShiftModifier );
                keyPressEvent ( &press );
            }
            else if ( keep && ( send || pinEditor ) )
                emit requested ( send ? action : Output::ApplyPin );
        }
    );
    privacy->show ();
    privacy->raise ();
    privacy->setFocus ();
}

namespace
{
QString description ( PrivacyKind kind )
{
    switch ( kind )
    {
    case PrivacyKind::Phone:
        return "手机号";
    case PrivacyKind::Email:
        return "邮箱";
    case PrivacyKind::Url:
        return "网址";
    case PrivacyKind::Ip:
        return "IP 地址";
    case PrivacyKind::Nickname:
        return "昵称";
    case PrivacyKind::Avatar:
        return "头像";
    case PrivacyKind::Qr:
        return "二维码";
    case PrivacyKind::Text:
        return "文字";
    }
    return {};
}

Qt::CursorShape edgeCursor ( Qt::Edges edges )
{
    if ( !edges )
        return Qt::PointingHandCursor;
    if ( !( edges & ( Qt::TopEdge | Qt::BottomEdge ) ) )
        return Qt::SizeHorCursor;
    if ( !( edges & ( Qt::LeftEdge | Qt::RightEdge ) ) )
        return Qt::SizeVerCursor;
    return edges.testFlag ( Qt::TopEdge ) == edges.testFlag ( Qt::LeftEdge ) ? Qt::SizeFDiagCursor
                                                                             : Qt::SizeBDiagCursor;
}
} // namespace

PrivacyEditor::PrivacyEditor ( QImage source, QWidget* parent, QList<QRect> prior, QRectF anchorRect )
    : QWidget ( parent )
    , pixels ( std::move ( source ) )
    , inplaceAnchor ( anchorRect )
    , preview ( pixels )
    , backdrop ( PrivacyScan::textBackground ( pixels ) )
{
    setObjectName ( "privacyEditor" );
    if ( inplaceAnchor.isEmpty () )
        setAttribute ( Qt::WA_OpaquePaintEvent );
    setAttribute ( Qt::WA_NoMousePropagation );
    setFocusPolicy ( Qt::StrongFocus );
    setMouseTracking ( true );
    QSettings prefs;
    blur = prefs.value ( "privacy/blur", false ).toBool ();
    initialPixels =
        qBound ( 4, qRound ( PixProfile::values ().value ( "MarkBar.Mosaic.MosaicStrength" ).toDouble ( 18 ) ), 100 );
    amount[ 0 ] = qBound ( 4, prefs.value ( "privacy/pixels", initialPixels ).toInt (), 100 );
    amount[ 1 ] = qBound ( 4, prefs.value ( "privacy/radius", 12 ).toInt (), 100 );
    status      = new QLabel ( this );
    status->setObjectName ( "privacyStatus" );
    status->setStyleSheet ( "background:transparent;color:#eaf4f7;font-size:16px;font-weight:600" );
    help = new QLabel ( this );
    help->setStyleSheet ( "background:transparent;color:#acbdca;font-size:13px" );
    controls = strip ( this );
    pixelate = button (
        "马赛克",
        Mosaic,
        "",
        [ this ]
        {
            chooseMode ( false );
        }
    );
    soften = button (
        "模糊",
        Blur,
        "",
        [ this ]
        {
            chooseMode ( true );
        }
    );
    const QString accentHex = Theme::accentColor ().name ();
    for ( auto b : { pixelate, soften } )
    {
        b->setCheckable ( true );
        b->setStyleSheet ( QString (
            "QPushButton{padding:4px 6px;border-radius:6px}"
            "QPushButton:checked{background:%1;border-color:%1;color:white}"
        )
                .arg ( accentHex ) );
    }
    intensity = new QSlider ( Qt::Horizontal );
    intensity->setObjectName ( "privacyIntensity" );
    intensity->setAccessibleName ( "遮挡强度" );
    intensity->setRange ( 4, 100 );
    intensity->setStyleSheet ( QString (
        "QSlider::groove:horizontal{height:3px;background:#3a404c;border-radius:1.5px}"
        "QSlider::sub-page:horizontal{background:%1;border-radius:1.5px}"
        "QSlider::handle:horizontal{background:#ffffff;border:1px solid %1;width:12px;margin:-4.5px "
        "0;border-radius:6px}"
    )
            .arg ( accentHex ) );
    number = label ( "" );
    number->setAlignment ( Qt::AlignCenter );
    sync = new QCheckBox ( "同步相同内容" );
    sync->setObjectName ( "privacySync" );
    sync->setChecked ( prefs.value ( "privacy/sync", true ).toBool () );
    automatic = new QCheckBox ( "自动遮盖隐私" );
    automatic->setObjectName ( "privacyAutomatic" );
    automatic->setChecked ( prefs.value ( "privacy/automatic", true ).toBool () );
    back = actionButton (
        Undo,
        "撤销  Ctrl+Z",
        [ this ]
        {
            undo ( false );
        }
    );
    forward = actionButton (
        Redo,
        "重做  Ctrl+Y",
        [ this ]
        {
            undo ( true );
        }
    );
    auto cancel = actionButton (
        Close,
        "取消  Esc",
        [ this ]
        {
            finish ( false );
        }
    );
    cancel->setObjectName ( "privacyCancel" );
    apply = button (
        "应用",
        Check,
        "primary",
        [ this ]
        {
            finish ( true );
        }
    );
    apply->setAccessibleName ( "应用遮挡" );
    for (
        QWidget* w :
        QList<QWidget*>{ pixelate, soften, intensity, number, automatic, sync, back, forward, cancel, apply }
    )
    {
        w->setParent ( controls );
        w->setFocusPolicy ( Qt::NoFocus );
    }
    connect (
        intensity,
        &QSlider::valueChanged,
        this,
        [ this ] ( int n )
        {
            amount[ blur ] = n;
            number->setText ( QString::number ( n ) );
            refresh ();
        }
    );
    connect (
        automatic,
        &QCheckBox::toggled,
        this,
        [ this ]
        {
            if ( busy )
                return;
            before = targets;
            autoSelect ();
            commit ();
        }
    );
    chooseMode ( blur );
    scan = new PrivacyScan ( this );
    connect (
        scan,
        &PrivacyScan::finished,
        this,
        [ this, prior = std::move ( prior ) ] ( QList<PrivacyTarget> result, QString note )
        {
            if ( cancelled )
                return;
            targets = std::move ( result );
            warning = std::move ( note );
            for ( const auto& t : targets )
                defaults << t.active;
            busy = false;
            if ( prior.isEmpty () )
                autoSelect ();
            else
            {
                // Reopening must preserve manual boxes, resized edges and opt-outs.
                // Match detections only to retain linked selection, never to move a mask.
                for ( auto& t : targets )
                    t.active = false;
                for ( const auto& box : prior )
                {
                    PrivacyTarget* found = nullptr;
                    double         best  = .45;
                    for ( auto& t : targets )
                    {
                        if ( t.active || !t.rect.intersects ( box ) )
                            continue;
                        const auto   a = t.rect & box, b = t.rect | box;
                        const double score = double ( a.width () ) * a.height () / b.width () / b.height ();
                        if ( score > best )
                        {
                            found = &t;
                            best  = score;
                        }
                    }
                    if ( found )
                    {
                        found->active = true;
                        found->rect   = box;
                    }
                    else
                        targets.append ( { box, -1, PrivacyKind::Text, true } );
                }
            }
            refresh ();
        }
    );
    scan->start ( pixels );
}

void PrivacyEditor::layoutControls ()
{
    const int  w     = qMin ( 838, width () - 16 );
    const bool tight = w < 804;
    const int  h     = tight ? 99 : 56;
    int        barX  = ( width () - w ) / 2;
    int        barY  = height () - h - 12;
    if ( !inplaceAnchor.isEmpty () )
    {
        barX = qBound ( 8, qRound ( inplaceAnchor.center ().x () ) - w / 2, qMax ( 8, width () - w - 8 ) );
        barY = qRound ( inplaceAnchor.bottom () ) + 12;
        if ( barY + h > height () - 8 )
            barY = inplaceAnchor.top () > h + 20 ? qRound ( inplaceAnchor.top () ) - h - 12 : height () - h - 12;
    }
    controls->setGeometry ( barX, barY, w, h );
    if ( !inplaceAnchor.isEmpty () )
    {
        const int topSpace = qRound ( inplaceAnchor.top () );
        if ( topSpace >= 50 )
        {
            status->setGeometry (
                qBound ( 12, qRound ( inplaceAnchor.left () ), qMax ( 12, width () - 320 ) ),
                topSpace - 48,
                width () - 24,
                24
            );
            help->setGeometry (
                qBound ( 12, qRound ( inplaceAnchor.left () ), qMax ( 12, width () - 360 ) ),
                topSpace - 24,
                width () - 24,
                20
            );
            help->show ();
        }
        else
        {
            status->setGeometry ( barX, qMax ( 6, barY - 26 ), w, 22 );
            help->hide ();
        }
    }
    else
    {
        status->setGeometry ( 18, 9, width () - 36, 25 );
        help->setGeometry ( 18, 34, width () - 36, 23 );
        help->show ();
    }
    controls->findChild<QPushButton*> ( "privacyCancel" )->setGeometry ( w - 144, h - 45, 34, 34 );
    apply->setGeometry ( w - 102, h - 46, 90, 36 );
    forward->setGeometry ( w - 184, h - 45, 34, 34 );
    back->setGeometry ( w - 224, h - 45, 34, 34 );
    const int  left = tight ? 10 : w - 477;
    const int  row  = tight ? 10 : h - 45;
    const bool mini = w < 490;
    automatic->setGeometry ( left, h - 45, mini ? 88 : 124, 34 );
    sync->setGeometry ( left + ( mini ? 94 : 126 ), h - 45, mini ? 76 : 122, 34 );
    automatic->setText ( mini ? "自动" : "自动遮盖隐私" );
    sync->setText ( mini ? "同步" : "同步相同内容" );
    pixelate->setGeometry ( 10, row, 82, 35 );
    soften->setGeometry ( 97, row, 72, 35 );
    int limit = tight ? w - 10 : left - 8;
    intensity->setGeometry ( 180, row, qMax ( 32, limit - 214 ), 35 );
    number->setGeometry ( limit - 34, row, 34, 35 );
    if ( w < 390 )
    {
        back->hide ();
        forward->hide ();
    }
    else
    {
        back->show ();
        forward->show ();
    }
}

void PrivacyEditor::resizeEvent ( QResizeEvent* )
{
    layoutControls ();
}

void PrivacyEditor::chooseMode ( bool useBlur )
{
    blur = useBlur;
    pixelate->setChecked ( !blur );
    soften->setChecked ( blur );
    intensity->setValue ( amount[ blur ] );
    number->setText ( QString::number ( amount[ blur ] ) );
    refresh ();
}

void PrivacyEditor::autoSelect ()
{
    for ( int i = 0; i < defaults.size (); ++i )
        targets[ i ].active = automatic->isChecked () && defaults[ i ];
}

QList<Mark> PrivacyEditor::masks () const
{
    QList<Mark> result;
    for ( const auto& item : targets )
    {
        if ( !item.active || item.rect.isEmpty () )
            continue;
        Mark m;
        m.tool        = blur ? Tool::Blur : Tool::Mosaic;
        m.start       = item.rect.topLeft ();
        m.end         = QRectF ( item.rect ).bottomRight ();
        m.mosaicSize  = amount[ blur ];
        m.privacyMask = true;
        result << m;
    }
    return result;
}

void PrivacyEditor::refresh ()
{
    back->setEnabled ( !previous.isEmpty () );
    forward->setEnabled ( !next.isEmpty () );
    apply->setEnabled ( !busy );
    const auto chosen = masks ();
    if ( busy )
    {
        status->setText ( "正在本机识别隐私信息…" );
        help->setText ( "Esc 取消" );
    }
    else
    {
        status->setText ( QString ( "自动马赛克    已遮盖 %1 处" ).arg ( chosen.size () ) );
        help->setText (
            warning.isEmpty () ? "点击增减，拖边框调整范围，空白处拖动补选。请检查遗漏后再保存。" : warning
        );
        help->setToolTip ( help->text () );
    }
    preview = chosen.isEmpty () ? pixels : renderArea ( pixels, pixels.rect (), chosen );
    update ();
}

void PrivacyEditor::commit ()
{
    previous.append ( std::move ( before ) );
    if ( previous.size () > 64 )
        previous.removeFirst ();
    next.clear ();
    hover = dragged = -1;
    selecting       = false;
    refresh ();
}

void PrivacyEditor::undo ( bool redo )
{
    auto& from = redo ? next : previous;
    auto& to   = redo ? previous : next;
    if ( from.isEmpty () || selecting || dragged >= 0 )
        return;
    to.append ( targets );
    targets = from.takeLast ();
    hover   = -1;
    refresh ();
}

void PrivacyEditor::finish ( bool keep, bool send, Output action, int nextTool )
{
    if ( cancelled || ( keep && ( busy || selecting || dragged >= 0 || panning ) ) )
        return;
    cancelled = true;
    scan->cancel ();
    if ( keep )
    {
        QSettings prefs;
        // Do not turn an inherited profile preference into an explicit override on first use.
        const auto store = [ &prefs ] ( const QString& key, auto value, auto fallback )
        {
            const QVariant previous = prefs.value ( key, fallback );
            if ( previous.value<decltype ( value )> () != value )
                prefs.setValue ( key, value );
        };
        store ( "privacy/pixels", amount[ 0 ], initialPixels );
        store ( "privacy/radius", amount[ 1 ], 12 );
        store ( "privacy/blur", blur, false );
        store ( "privacy/sync", sync->isChecked (), true );
        store ( "privacy/automatic", automatic->isChecked (), true );
    }
    emit completed ( keep, send, action, nextTool );
}

QRectF PrivacyEditor::viewport () const
{
    if ( !inplaceAnchor.isEmpty () )
        return QRectF ( rect () );
    return QRectF ( 12, 64, qMax ( 1, width () - 24 ), qMax ( 1, controls->y () - 76 ) );
}
QRectF PrivacyEditor::previewRect () const
{
    if ( !inplaceAnchor.isEmpty () && qFuzzyCompare ( zoom, 1.0 ) && pan.isNull () )
        return inplaceAnchor;
    const auto area = viewport ();
    const auto fit  = qMin ( area.width () / pixels.width (), area.height () / pixels.height () );
    QSizeF     size = QSizeF ( pixels.size () ) * ( zoom * qMin ( fit, 1. ) );
    QRectF     box ( {}, size );
    const auto dx = qMax ( 0., ( size.width () - area.width () ) / 2 );
    const auto dy = qMax ( 0., ( size.height () - area.height () ) / 2 );
    box.moveCenter ( area.center () + QPointF ( qBound ( -dx, pan.x (), dx ), qBound ( -dy, pan.y (), dy ) ) );
    return box;
}

QPoint PrivacyEditor::pixel ( QPointF position ) const
{
    const auto view  = previewRect ();
    auto       point = ( position - view.topLeft () ) * ( pixels.width () / view.width () );
    return {
        qBound ( 0, qFloor ( point.x () ), pixels.width () - 1 ),
        qBound ( 0, qFloor ( point.y () ), pixels.height () - 1 )
    };
}
QRectF PrivacyEditor::display ( const QRect& area ) const
{
    const auto view  = previewRect ();
    const auto scale = view.width () / pixels.width ();
    return { view.topLeft () + QPointF ( area.topLeft () ) * scale, QSizeF ( area.size () ) * scale };
}

int PrivacyEditor::targetAt ( QPointF pos, Qt::Edges& sides ) const
{
    int    best     = -1;
    double smallest = 1e16;
    sides           = {};
    for ( int i = 0; i < targets.size (); ++i )
    {
        const auto   b    = display ( targets[ i ].rect );
        const double area = b.width () * b.height ();
        if ( !b.adjusted ( -3, -3, 3, 3 ).contains ( pos ) || area >= smallest )
            continue;
        best     = i;
        smallest = area;
        sides    = {};
        if ( !targets[ i ].active )
            continue;
        const auto border = qMin ( 5., qMin ( b.width (), b.height () ) * .25 );
        if ( pos.x () < b.left () + border )
            sides |= Qt::LeftEdge;
        else if ( pos.x () > b.right () - border )
            sides |= Qt::RightEdge;
        if ( pos.y () < b.top () + border )
            sides |= Qt::TopEdge;
        else if ( pos.y () > b.bottom () - border )
            sides |= Qt::BottomEdge;
    }
    return best;
}

void PrivacyEditor::paintEvent ( QPaintEvent* )
{
    QPainter   painter ( this );
    const auto canvas = previewRect ();
    if ( inplaceAnchor.isEmpty () )
    {
        painter.fillRect ( rect (), QColor ( "#121418" ) );
        painter.setClipRect ( viewport () );
    }
    else
    {
        QPainterPath dim;
        dim.addRect ( rect () );
        dim.addRect ( canvas );
        painter.fillPath ( dim, QColor ( 0, 0, 0, 108 ) );
    }
    if ( backdrop != Qt::transparent )
        painter.fillRect ( canvas, backdrop );
    painter.setRenderHint ( QPainter::SmoothPixmapTransform, canvas.width () < pixels.width () );
    painter.drawImage ( canvas, preview );
    if ( busy )
        return;
    painter.setRenderHint ( QPainter::Antialiasing );
    for ( int i = 0; i < targets.size (); ++i )
    {
        const auto& t = targets[ i ];
        bool        hot =
            i == hover || ( hover >= 0 && sync->isChecked () && t.group > 0 && t.group == targets[ hover ].group );
        const auto r = display ( t.rect );
        if ( !r.intersects ( viewport () ) )
            continue;
        const auto color = t.active ? QColor ( hot ? "#ff846a" : "#12bba6" ) : QColor ( hot ? "#08c9a8" : "#6d9fdb" );
        painter.setPen ( QPen ( color, hot ? 2 : 1, !hot && !t.active ? Qt::DashLine : Qt::SolidLine ) );
        painter.setBrush ( hot ? QBrush ( QColor ( color.red (), color.green (), color.blue (), 33 ) ) : Qt::NoBrush );
        painter.drawRoundedRect ( r, 3, 3 );
        if ( i == hover && t.active )
        {
            painter.setBrush ( Qt::white );
            for ( const auto point : { r.topLeft (), r.topRight (), r.bottomLeft (), r.bottomRight () } )
                painter.drawEllipse ( point, 3., 3. );
        }
    }
    if ( selecting )
    {
        painter.setPen ( QPen ( removing ? QColor ( "#fc806b" ) : QColor ( "#13c8ac" ), 2, Qt::DashLine ) );
        painter.setBrush ( QColor ( 29, 168, 157, 40 ) );
        painter.drawRect ( display ( QRect ( first, end ).normalized () ) );
    }
}

void PrivacyEditor::change ( const QList<int>& affected, bool active )
{
    QSet<int> groups;
    for ( auto i : affected )
    {
        targets[ i ].active = active;
        if ( sync->isChecked () && targets[ i ].group > 0 )
            groups.insert ( targets[ i ].group );
    }
    for ( auto& t : targets )
        if ( groups.contains ( t.group ) )
            t.active = active;
}

void PrivacyEditor::mousePressEvent ( QMouseEvent* event )
{
    auto pos = event->position ();
    if ( busy || !viewport ().contains ( pos ) || !previewRect ().contains ( pos ) )
        return;
    if ( event->button () == Qt::MiddleButton )
    {
        origin  = pos - ( previewRect ().center () - viewport ().center () );
        panning = true;
        setCursor ( Qt::ClosedHandCursor );
        return;
    }
    if ( event->button () != Qt::LeftButton && event->button () != Qt::RightButton )
        return;
    first = end = pixel ( pos );
    before      = targets;
    removing    = event->button () == Qt::RightButton;
    manualBox   = !removing && event->modifiers ().testFlag ( Qt::ControlModifier );
    dragged = hover = manualBox ? -1 : targetAt ( pos, edges );
    if ( removing )
        edges = {};
    selecting = dragged < 0;
}

void PrivacyEditor::mouseMoveEvent ( QMouseEvent* event )
{
    if ( busy )
        return;
    const auto pos = event->position ();
    if ( panning )
    {
        pan = pos - origin;
        update ();
        return;
    }
    end = pixel ( pos );
    if ( dragged >= 0 && edges )
    {
        auto r = before[ dragged ].rect;
        if ( edges.testFlag ( Qt::LeftEdge ) )
            r.setLeft ( qMin ( end.x (), r.right () ) );
        if ( edges.testFlag ( Qt::RightEdge ) )
            r.setRight ( qMax ( end.x (), r.left () ) );
        if ( edges.testFlag ( Qt::TopEdge ) )
            r.setTop ( qMin ( end.y (), r.bottom () ) );
        if ( edges.testFlag ( Qt::BottomEdge ) )
            r.setBottom ( qMax ( end.y (), r.top () ) );
        targets[ dragged ].rect = r;
        update ();
        return;
    }
    if ( !selecting && dragged < 0 )
    {
        Qt::Edges sides;
        hover = targetAt ( pos, sides );
        setCursor ( hover >= 0 ? edgeCursor ( sides ) : Qt::CrossCursor );
        if ( hover >= 0 )
        {
            const auto& t    = targets[ hover ];
            const auto  name = t.group < 0 ? QString ( "手动选区" ) : description ( t.kind );
            help->setText (
                name
                + ( sides      ? "    拖动边缘调整此处"
                    : t.active ? "    点击移除遮挡"
                               : "    点击添加遮挡" )
            );
        }
        else
            help->setText (
                warning.isEmpty () ? "拖动补选，右键移除，滚轮缩放，中键平移。请检查遗漏后再保存。" : warning
            );
    }
    update ();
}

void PrivacyEditor::mouseReleaseEvent ( QMouseEvent* event )
{
    if ( panning )
    {
        panning = false;
        unsetCursor ();
        return;
    }
    if ( busy || ( dragged < 0 && !selecting ) )
        return;
    mouseMoveEvent ( event );
    if ( dragged >= 0 && edges )
    {
        commit ();
        return;
    }
    if ( dragged >= 0 )
        change ( { dragged }, !removing && !targets[ dragged ].active );
    else
    {
        const auto box = QRect ( first, end ).normalized ();
        QList<int> affected;
        for ( int i = 0; i < targets.size (); ++i )
            if ( !manualBox && box.contains ( targets[ i ].rect.center () ) )
                affected.append ( i );
        if ( !affected.isEmpty () )
            change ( affected, !removing );
        else if ( !removing && box.width () >= 3 && box.height () >= 3 )
            targets.append ( { box, -1, PrivacyKind::Text, true } );
        else
        {
            selecting = false;
            update ();
            return;
        }
    }
    commit ();
}

void PrivacyEditor::leaveEvent ( QEvent* )
{
    hover = -1;
    update ();
}

void PrivacyEditor::wheelEvent ( QWheelEvent* e )
{
    if ( dragged >= 0 || selecting || panning )
        return;
    const auto old   = previewRect ();
    zoom             = qBound ( 1., zoom * std::pow ( 1.18, e->angleDelta ().y () / 120. ), 20. );
    const auto ratio = previewRect ().width () / old.width ();
    pan              = e->position () - viewport ().center () - ( e->position () - old.center () ) * ratio;
    update ();
}

bool PrivacyEditor::handle ( QKeyEvent* e )
{
    if ( e->key () == Qt::Key_Escape )
        finish ( false );
    else if ( e->key () == Qt::Key_Return || e->key () == Qt::Key_Enter )
        finish ( true );
    else if ( e->matches ( QKeySequence::Copy ) )
        finish ( true, true, Output::Copy );
    else if ( e->matches ( QKeySequence::Save ) )
        finish ( true, true, Output::Save );
    else if ( e->key () == Qt::Key_S && e->modifiers () == ( Qt::ControlModifier | Qt::ShiftModifier ) )
        finish ( true, true, Output::QuickSave );
    else if ( e->key () == Qt::Key_T && e->modifiers () == Qt::ControlModifier )
        finish ( true, true, Output::Pin );
    else if ( e->modifiers () == Qt::ShiftModifier && !e->isAutoRepeat () && Canvas::isAnnotationKey ( e->key () ) )
        finish ( true, false, Output::Edit, e->key () );
    else if ( e->matches ( QKeySequence::Undo ) )
        undo ( false );
    else if (
        e->matches ( QKeySequence::Redo ) || ( e->key () == Qt::Key_Y && e->modifiers () == Qt::ControlModifier )
    )
        undo ( true );
    return true;
}
void PrivacyEditor::keyPressEvent ( QKeyEvent* e )
{
    handle ( e );
}
