// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "canvas.h"

#include <cmath>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QFontComboBox>
#include <QLineEdit>
#include <QScreen>
#include <QSettings>
#include <QSpinBox>

void Mark::drawStamp ( QPainter& painter ) const
{
    const auto area = bounds ();
    if ( text.isEmpty () || area.isEmpty () )
        return;
    painter.setClipRect ( area, Qt::IntersectClip );
    painter.setOpacity ( painter.opacity () * opacity / 100. );
    const auto   typeface = font ();
    const auto   fm       = QFontMetricsF ( typeface );
    QPainterPath stamp;
    stamp.addText ( QPointF ( 0, fm.ascent () ), typeface, text );
    const auto box = stamp.boundingRect ();
    if ( box.isEmpty () )
        return;
    stamp.translate ( -box.center () );
    auto draw = [ & ] ( QPointF center )
    {
        painter.save ();
        painter.translate ( center );
        if ( textOutline )
        {
            const QColor border = ink.lightness () < 128 ? Qt::white : Qt::black;
            painter.strokePath (
                stamp,
                QPen ( border, qMax ( 1., typeface.pixelSize () / 12. ), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin )
            );
        }
        painter.fillPath ( stamp, ink );
        painter.restore ();
    };
    if ( placement != 0 )
    {
        const QPointF pad ( box.width () / 2. + 15, box.height () / 2. + 15 );
        const QPointF positions[] = {
            area.center (),
            area.center (),
            area.topLeft () + pad,
            area.topRight () + QPointF ( -pad.x (), pad.y () ),
            area.bottomLeft () + QPointF ( pad.x (), -pad.y () ),
            area.bottomRight () - pad
        };
        draw ( positions[ qBound ( 1, placement, 5 ) ] );
        return;
    }
    painter.translate ( area.center () );
    painter.rotate ( tilt );
    const auto limits = QTransform ().rotate ( -tilt ).mapRect ( area.translated ( -area.center () ) );
    const auto dx     = qMax ( 18., box.width () + spacing );
    const auto dy     = qMax ( 16., fm.height () + spacing );
    for ( int j = -qCeil ( limits.height () / dy / 2. ); j <= qCeil ( limits.height () / dy / 2. ); ++j )
        for ( int i = -qCeil ( limits.width () / dx / 2. ) - 1; i <= qCeil ( limits.width () / dx / 2. ); ++i )
            draw ( { ( i + ( j % 2 ? .5 : 0. ) ) * dx, j * dy } );
}

void Canvas::startWatermark ()
{
    if ( selection.isEmpty () || input || drag != Idle || privacy )
        return;
    setTool ( Tool::Select );
    const auto match = [ area = selection ] ( const Mark& m )
    {
        return m.tool == Tool::Watermark && m.bounds () == QRectF ( area );
    };
    auto       under  = marks;
    auto       pos    = std::find_if ( under.cbegin (), under.cend (), match );
    const bool exists = pos != under.cend ();
    Mark       draft;
    draft.tool     = Tool::Watermark;
    draft.start    = selection.topLeft ();
    draft.end      = QRectF ( selection ).bottomRight ();
    draft.textSize = 18;
    draft.ink      = QColor ( "#465467" );
    draft.text     = "仅供预览";
    if ( exists )
        draft = *pos;
    under.removeIf ( match );
    const auto frame = renderArea ( image, selection, under, selectedPath () );
    if ( frame.isNull () )
        return;
    auto form = new QDialog ( this );
    form->setObjectName ( "watermarkDialog" );
    form->setWindowTitle ( "水印" );
    form->setAttribute ( Qt::WA_DeleteOnClose );
    auto panel = new QVBoxLayout ( form );
    panel->setContentsMargins ( 18, 16, 18, 16 );
    panel->setSpacing ( 12 );
    auto line = new QHBoxLayout;
    auto text = new QLineEdit ( draft.text );
    text->setObjectName ( "watermarkText" );
    text->setMaxLength ( 160 );
    text->setPlaceholderText ( "输入水印文字" );
    auto clock = button (
        "插入时间",
        Timer,
        "",
        [ text ]
        {
            text->insert ( QDateTime::currentDateTime ().toString ( "yyyy-MM-dd HH:mm" ) );
        }
    );
    line->addWidget ( text, 1 );
    line->addWidget ( clock );
    panel->addLayout ( line );
    auto preview = new QLabel;
    preview->setMinimumSize ( 310, 150 );
    preview->setAlignment ( Qt::AlignCenter );
    preview->setSizePolicy ( QSizePolicy::Ignored, QSizePolicy::Ignored );
    preview->setStyleSheet ( "background:#15212c;border-radius:10px;" );
    panel->addWidget ( preview, 1 );
    auto spin = [] ( int lo, int hi, int v, QString suffix )
    {
        auto s = new QSpinBox;
        s->setRange ( lo, hi );
        s->setValue ( v );
        s->setSuffix ( suffix );
        return s;
    };
    auto style = new QHBoxLayout;
    auto font  = new QFontComboBox;
    font->setCurrentFont ( draft.font () );
    font->setMinimumWidth ( 96 );
    font->setSizePolicy ( QSizePolicy::Ignored, QSizePolicy::Fixed );
    auto size    = spin ( 6, 200, qRound ( draft.textSize ), " pt" );
    auto outline = new QCheckBox ( "描边" );
    outline->setChecked ( draft.textOutline );
    auto color = actionButton (
        Palette,
        "文字颜色",
        []
        {
        }
    );
    color->setProperty ( "tint", draft.ink );
    color->setIcon ( glyph ( Palette, draft.ink ) );
    auto placement = new QComboBox;
    placement->setObjectName ( "watermarkPosition" );
    placement->addItems ( { "平铺", "居中", "左上", "右上", "左下", "右下" } );
    placement->setCurrentIndex ( draft.placement );
    style->addWidget ( font, 1 );
    style->addWidget ( size );
    style->addWidget ( color );
    style->addWidget ( outline );
    style->addWidget ( placement );
    panel->addLayout ( style );
    auto props   = new QHBoxLayout;
    auto alpha   = spin ( 10, 100, draft.opacity, "%" );
    auto spacing = spin ( 8, 500, draft.spacing, " px" );
    auto tilt    = spin ( -90, 90, draft.tilt, "°" );
    props->addWidget ( label ( "不透明度" ) );
    props->addWidget ( alpha, 1 );
    props->addWidget ( label ( "间距" ) );
    props->addWidget ( spacing, 1 );
    props->addWidget ( label ( "角度" ) );
    props->addWidget ( tilt, 1 );
    panel->addLayout ( props );
    auto actions = new QHBoxLayout;
    auto clear   = button (
        "移除水印",
        Trash,
        "",
        [ form ]
        {
            form->done ( 2 );
        }
    );
    clear->setVisible ( exists );
    actions->addWidget ( clear );
    actions->addStretch ();
    actions->addWidget ( button (
        "取消",
        Close,
        "",
        [ form ]
        {
            form->reject ();
        }
    ) );
    auto apply = button (
        "应用",
        Check,
        "primary",
        [ form ]
        {
            form->accept ();
        }
    );
    apply->setObjectName ( "applyStamp" );
    apply->setDefault ( true );
    actions->addWidget ( apply );
    panel->addLayout ( actions );
    auto value = [ = ] () mutable
    {
        auto m        = draft;
        m.text        = text->text ().trimmed ();
        m.ink         = color->property ( "tint" ).value<QColor> ();
        m.family      = font->currentFont ().family ();
        m.textSize    = size->value ();
        m.placement   = placement->currentIndex ();
        m.textOutline = outline->isChecked ();
        m.opacity     = alpha->value ();
        m.spacing     = spacing->value ();
        m.tilt        = tilt->value ();
        return m;
    };
    auto refresh = [ = ] () mutable
    {
        auto m = value ();
        m.translate ( -m.start );
        spacing->setEnabled ( m.placement == 0 );
        tilt->setEnabled ( m.placement == 0 );
        apply->setEnabled ( !m.text.isEmpty () );
        const auto bounds = preview->size () - QSize ( 20, 20 );
        QImage     layer  = frame.scaled ( bounds, Qt::KeepAspectRatio, Qt::SmoothTransformation );
        QPainter   p ( &layer );
        p.scale ( qreal ( layer.width () ) / frame.width (), qreal ( layer.height () ) / frame.height () );
        m.draw ( p, frame );
        p.end ();
        preview->setPixmap ( QPixmap::fromImage ( layer ) );
    };
    connect ( text, &QLineEdit::textChanged, form, refresh );
    connect ( font, &QFontComboBox::currentFontChanged, form, refresh );
    connect ( placement, &QComboBox::currentIndexChanged, form, refresh );
    connect ( outline, &QCheckBox::toggled, form, refresh );
    for ( auto box : { size, alpha, spacing, tilt } )
        connect ( box, &QSpinBox::valueChanged, form, refresh );
    connect (
        color,
        &QPushButton::clicked,
        form,
        [ = ] () mutable
        {
            auto chosen = QColorDialog::getColor ( value ().ink, form, "水印颜色" );
            if ( !chosen.isValid () )
                return;
            color->setProperty ( "tint", chosen );
            color->setIcon ( glyph ( Palette, chosen ) );
            refresh ();
        }
    );
    connect (
        form,
        &QDialog::finished,
        this,
        [ =, this ] ( int code ) mutable
        {
            if ( code == QDialog::Rejected )
                return;
            marks.removeIf ( match );
            if ( code == QDialog::Accepted )
                marks << value ();
            commit ();
            if ( pinEditor )
                emit requested ( Output::ApplyPin );
        }
    );
    form->resize ( QSize ( 642, 526 ).boundedTo ( screen ()->availableSize () ) );
    form->open ();
    refresh ();
    text->setFocus ();
    text->selectAll ();
}
