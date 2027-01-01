// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "canvas.h"
#include "profile.h"
#include "shortcut_registry.h"
#include "theme.h"

#include <cmath>
#include <QComboBox>
#include <QMenu>
#include <QMouseEvent>
#include <QToolTip>

void Canvas::openExtras ()
{
    QMenu menu ( this );
    menu.addAction (
        glyph ( Line ),
        "折线\tShift+2",
        [ this ]
        {
            setTool ( Tool::Line );
        }
    );
    menu.addAction (
        glyph ( Focus ),
        "放大镜\tShift+=",
        [ this ]
        {
            setTool ( Tool::Loupe );
        }
    );
    menu.addAction ( glyph ( Text ), "水印…\tShift+-", this, &Canvas::startWatermark );
    menu.addAction ( glyph ( FreeSelect ), "消除背景…\tShift+B", this, &Canvas::startCutout );
    menu.addAction ( glyph ( PrivacyIcon ), "自动马赛克\tShift+[", this, &Canvas::startPrivacy );
    auto key = ShortcutRegistry::localKey ( "common.translate" );
    if ( !key.isEmpty () || PixProfile::values ().value ( "ScreenShot.ActBarFlag.Translate" ).toInt () == 532 )
        menu.addAction (
            glyph ( Translate ),
            "翻译\t" + key,
            [ this ]
            {
                startInplaceText ( true );
            }
        );
    menu.addSeparator ();
    menu.addAction (
        glyph ( Join ),
        "打开拼图窗口\tAlt+D",
        [ this ]
        {
            emit requested ( Output::Collage );
        }
    );
    auto b = qobject_cast<QPushButton*> ( sender () );
    menu.exec ( b ? b->mapToGlobal ( QPoint ( 0, b->height () ) ) : QCursor::pos () );
}

void Canvas::addExtraTools ( QHBoxLayout* row )
{
    auto combo = [ & ] ( const QStringList& names, QString title )
    {
        auto box = new QComboBox;
        box->addItems ( names );
        box->setAccessibleName ( title );
        box->setToolTip ( title );
        box->setFocusPolicy ( Qt::NoFocus );
        box->setFixedSize ( 86, 30 );
        row->addWidget ( box );
        return box;
    };
    lineStyle = combo ( { "折线", "曲线", "波浪线", "填充" }, "线型" );
    lensShape = combo ( { "椭圆", "矩形" }, "放大镜形状" );
    connect (
        lineStyle,
        &QComboBox::activated,
        this,
        [ this ] ( int i )
        {
            changeStyle (
                [ i ] ( Mark& m )
                {
                    m.lineStyle = i;
                }
            );
        }
    );
    connect (
        lensShape,
        &QComboBox::activated,
        this,
        [ this ] ( int i )
        {
            changeStyle (
                [ i ] ( Mark& m )
                {
                    m.rectangular = i == 1;
                }
            );
        }
    );
    auto check = [ & ] ( Icon icon, QString text, bool Mark::* prop )
    {
        auto b = actionButton (
            icon,
            text,
            []
            {
            }
        );
        b->setCheckable ( true );
        connect (
            b,
            &QPushButton::clicked,
            this,
            [ this, prop ] ( bool on )
            {
                changeStyle (
                    [ prop, on ] ( Mark& m )
                    {
                        m.*prop = on;
                    }
                );
            }
        );
        row->addWidget ( b );
        return b;
    };
    lensMarks = check ( Pen, "一起放大已有标注", &Mark::includeMarks );
    lensLink  = check ( Line, "连接放大镜和取样位置", &Mark::connector );
}

QPointF Canvas::linePoint ( QMouseEvent* event ) const
{
    auto at = QPointF ( toPixel ( event->position () ) );
    if ( !linePoints.isEmpty () && event->modifiers ().testFlag ( Qt::ShiftModifier ) )
    {
        QLineF line ( linePoints.last (), at );
        line.setAngle ( 45. * qRound ( line.angle () / 45. ) );
        at = line.p2 ();
    }
    return at;
}

void Canvas::drawLinePreview ( QPainter& p ) const
{
    auto stroke = presets.value ( Tool::Line );
    stroke.ink  = ink;
    stroke.path = linePoints;
    if ( stroke.path.last () != lineEnd )
        stroke.path << lineEnd;
    stroke.start = linePoints.first ();
    stroke.end   = lineEnd;
    stroke.draw ( p, image );
    p.save ();
    p.setPen ( QPen ( Theme::accentColor (), 2 / scale ) );
    p.setBrush ( Qt::white );
    for ( auto v : linePoints )
        p.drawEllipse ( v, 4 / scale, 4 / scale );
    p.restore ();
}

void Canvas::finishLine ( bool accept )
{
    if ( accept && linePoints.size () > 1 )
    {
        auto m  = presets.value ( Tool::Line );
        m.ink   = ink;
        m.path  = linePoints;
        m.start = m.path.first ();
        m.end   = m.path.last ();
        marks << m;
        current = int ( marks.size () ) - 1;
        commit ();
    }
    linePoints.clear ();
    update ();
}

QPainterPath Mark::linePath () const
{
    const auto   nodes = path.isEmpty () ? QPolygonF{ start, end } : path;
    QPainterPath route ( nodes.first () );
    for ( qsizetype i = 1; i < nodes.size (); ++i )
    {
        const auto a = nodes[ i - 1 ], b = nodes[ i ];
        if ( lineStyle == 1 && nodes.size () > 2 )
        {
            const auto prev = i > 1 ? nodes[ i - 2 ] : a;
            const auto next = i + 1 < nodes.size () ? nodes[ i + 1 ] : b;
            route.cubicTo ( a + ( b - prev ) / 6., b - ( next - a ) / 6., b );
        }
        else if ( lineStyle == 2 && a != b )
        {
            const QLineF segment ( a, b );
            const auto   normal = segment.normalVector ().unitVector ();
            const auto   delta  = ( normal.p2 () - a ) * qMax ( 2., weight * 1.25 );
            const int    count  = qBound ( 1, int ( segment.length () / qMax ( 4., weight * 2 ) ), 4096 );
            for ( int n = 0; n < count; ++n )
                route.quadTo (
                    segment.pointAt ( ( n + .5 ) / count ) + ( n % 2 ? delta : -delta ),
                    segment.pointAt ( ( n + 1. ) / count )
                );
        }
        else
            route.lineTo ( b );
    }
    if ( lineStyle == 3 && nodes.size () > 2 )
        route.closeSubpath ();
    return route;
}

QRectF Mark::magnified () const
{
    const QRectF sample = bounds ();
    QRectF       target ( QPointF (), sample.size () * factor );
    target.moveCenter ( sample.center () + offset );
    return target;
}

void Mark::drawLoupe (
    QPainter&           p,
    const QImage&       source,
    const QList<Mark>&  layers,
    QRect               selection,
    const QPainterPath& crop
) const
{
    auto       sample = bounds ();
    const auto area   = sample.toAlignedRect () & selection & source.rect ();
    if ( area.isEmpty () )
        return;
    // Render only the covered patch. Never re-sample hidden crop pixels, other
    // magnifiers or the unredacted pixels behind a privacy mask.
    QList<Mark> under;
    for ( const auto& m : layers )
        if ( m.tool != Tool::Loupe
             && ( includeMarks || m.privacyMask || m.tool == Tool::Mosaic || m.tool == Tool::Blur
                  || m.tool == Tool::Cutout ) )
            under << m;
    const auto pixels = renderArea ( source, area, under, crop );
    if ( pixels.isNull () )
        return;
    auto target = magnified ();
    auto shape  = [ & ] ( QRectF r )
    {
        QPainterPath path;
        if ( rectangular )
            path.addRoundedRect ( r, 3., 3. );
        else
            path.addEllipse ( r );
        return path;
    };
    p.save ();
    p.setRenderHints ( QPainter::Antialiasing | QPainter::SmoothPixmapTransform );
    p.setPen ( QPen ( ink, weight, Qt::SolidLine, Qt::RoundCap ) );
    p.setBrush ( Qt::NoBrush );
    if ( !offset.isNull () )
    {
        const auto ring = shape ( sample );
        if ( connector )
        {
            QPainterPath path;
            path.addRect ( source.rect () );
            p.save ();
            p.setClipPath ( path.subtracted ( ring ), Qt::IntersectClip );
            p.drawLine ( sample.center (), target.center () );
            p.restore ();
        }
        p.drawPath ( ring );
    }
    const auto circle = shape ( target );
    p.save ();
    p.setClipPath ( circle, Qt::IntersectClip );
    p.drawImage (
        QRectF (
            target.topLeft () + ( QPointF ( area.topLeft () ) - sample.topLeft () ) * factor,
            QSizeF ( area.size () ) * factor
        ),
        pixels
    );
    p.restore ();
    p.drawPath ( circle );
    p.restore ();
}

namespace
{
struct MarkAction
{
    Tool        tool;
    Icon        icon;
    const char* label;
};
const QList<QList<MarkAction>>& toolActions ()
{
    static const QList<QList<MarkAction>> actions{
        { { Tool::Box, Box, "矩形  Shift+1" },
            { Tool::Oval, Oval, "椭圆  O" },
            { Tool::Spotlight, Spotlight, "聚光灯  Shift+0" } },
        { { Tool::Pen, Pen, "铅笔  Shift+5" }, { Tool::Highlight, Highlight, "荧光笔  Shift+6" } },
        { { Tool::Arrow, Arrow, "箭头  Shift+3" },
            { Tool::Line, Line, "折线  Shift+2" },
            { Tool::Loupe, ZoomGlass, "放大镜  Shift+=" } },
        { { Tool::Text, Text, "文字  Shift+8" }, { Tool::Watermark, Text, "水印  Shift+-" } },
        { { Tool::Index, Index, "编号  Shift+4" } },
        { { Tool::Mosaic, Mosaic, "马赛克  Shift+7" }, { Tool::Blur, Blur, "模糊" } },
        { { Tool::Select, EraseInk, "橡皮擦  Shift+9" }, { Tool::Cutout, FreeSelect, "消除背景  Shift+B" } }
    };
    return actions;
}
} // namespace

void Canvas::toggleEraser ()
{
    const bool enable = !eraser;
    setTool ( Tool::Select );
    eraser = enable;
    if ( eraser )
    {
        setCursor ( Qt::CrossCursor );
        QToolTip::showText ( mapToGlobal ( rect ().center () ), "橡皮擦　拖动擦除标注，右键退出", this );
    }
    syncToolGroups ();
}

void Canvas::buildToolGroups ()
{
    for ( int i = 0; i <= int ( Tool::Blur ); ++i )
        buttons.at ( i )->hide ();
    for ( const auto& entries : toolActions () )
    {
        const int  index = int ( groupTools.size () );
        const auto first = entries.first ().tool;
        groupTools
            << ( first == Tool::Box && PixProfile::values ().value ( "MarkBar.Geometry.PathMode" ).toInt () == 3
                       ? Tool::Oval
                       : first );
        auto select = [ this, index ] ( Tool id )
        {
            if ( id == Tool::Cutout )
                return startCutout ();
            if ( id == Tool::Watermark )
                return startWatermark ();
            if ( id == Tool::Select )
                return toggleEraser ();
            groupTools[ index ] = id;
            setTool ( id );
        };
        auto main = actionButton (
            entries.first ().icon,
            entries.first ().label,
            [ this, index, select ]
            {
                if ( groupTools[ index ] == tool && tool != Tool::Select )
                    setTool ( Tool::Select );
                else
                    select ( groupTools[ index ] );
            }
        );
        const int iconPx = qBound ( 15, Theme::toolbarIconSize () + 3, 22 );
        main->setParent ( bar );
        main->setCheckable ( true );
        main->setIconSize ( { iconPx, iconPx } );
        main->setProperty ( "markGroup", index );
        toolGroups << main;
        if ( first == Tool::Select )
            eraseTool = main;
        if ( entries.size () == 1 )
            continue;
        main->setFixedWidth ( iconPx + 30 );
        main->setStyleSheet ( "QPushButton#icon{padding-right:17px;}" );
        auto arrow = actionButton (
            Chevron,
            "展开工具",
            []
            {
            }
        );
        arrow->setParent ( main );
        arrow->setIcon ( glyph ( Chevron, Theme::tokens ().textSecondary ) );
        arrow->setIconSize ( { 14, 14 } );
        arrow->setFixedSize ( 19, main->height () - 2 );
        arrow->move ( iconPx + 10, 1 );
        arrow->setStyleSheet (
            "QPushButton#icon{border:none;padding:0;border-radius:6px;}"
            "QPushButton#icon:hover{background:rgba(128,153,164,56);}"
        );
        connect (
            arrow,
            &QPushButton::clicked,
            this,
            [ this, entries, arrow, select ]
            {
                auto menu = new QMenu ( this );
                menu->setAttribute ( Qt::WA_DeleteOnClose );
                for ( auto a : entries )
                    menu->addAction (
                        glyph ( a.icon ),
                        QString::fromUtf8 ( a.label ),
                        [ select, a ]
                        {
                            select ( a.tool );
                        }
                    );
                if ( entries.first ().tool == Tool::Mosaic )
                    menu->addAction ( glyph ( PrivacyIcon ), "自动马赛克  Shift+[", this, &Canvas::startPrivacy );
                menu->popup ( arrow->mapToGlobal ( QPoint ( 0, arrow->height () ) ) );
            }
        );
    }
}

void Canvas::syncToolGroups ()
{
    for ( int i = 0; i < toolGroups.size (); ++i )
    {
        auto        main    = toolGroups[ i ];
        const auto& entries = toolActions ().at ( i );
        if ( tool != Tool::Select )
            for ( const auto& a : entries )
                if ( a.tool == tool )
                    groupTools[ i ] = tool;
        for ( const auto& a : entries )
            if ( a.tool == groupTools[ i ] )
            {
                auto label = QString::fromUtf8 ( a.label );
                const bool active = main == eraseTool ? eraser : tool == a.tool;
                if ( label != main->accessibleName () || main->isChecked () != active )
                {
                    main->setToolTip ( label );
                    main->setAccessibleName ( label );
                    main->setIcon ( glyph ( a.icon, active ? Theme::tokens ().accentInk : Theme::tokens ().textPrimary ) );
                }
                if ( main->isChecked () != active )
                    main->setChecked ( active );
                break;
            }
    }
}
