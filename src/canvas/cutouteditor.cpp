// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "background.h"
#include "canvas.h"

#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QMouseEvent>
#include <QScreen>
#include <QShortcut>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>

namespace
{
class CutoutPreview final : public QWidget
{
public:
    QImage        source, alpha, picture;
    QColor        sample, backdrop = Qt::transparent;
    bool          drawing = false, restore = false;
    QPointF       cursorPosition, previous;
    QList<QImage> undoMasks, redoMasks;
    int           brushSize = 28, strength = 50, operation = 0;

    explicit CutoutPreview ( QImage input )
        : source ( std::move ( input ) )
    {
        setObjectName ( "cutoutPreview" );
        setMinimumSize ( 310, 190 );
        setMouseTracking ( true );
        setCursor ( Qt::CrossCursor );
        resetMask ();
    }
    QRectF target () const
    {
        const auto size = QSizeF ( source.size () ).scaled ( sizeHintArea (), Qt::KeepAspectRatio );
        QRectF     dest ( {}, size );
        dest.moveCenter ( QRectF ( rect () ).center () );
        return dest;
    }
    QSizeF sizeHintArea () const
    {
        return QSizeF ( width () - 24, height () - 24 );
    }
    void resetMask ()
    {
        alpha = Background::mask ( source, strength, sample );
        undoMasks.clear ();
        redoMasks.clear ();
        refresh ();
    }
    void refresh ()
    {
        picture = Background::compose ( source, alpha, backdrop );
        update ();
    }
    void undo ( bool forward )
    {
        auto& from = forward ? redoMasks : undoMasks;
        if ( drawing || from.isEmpty () )
            return;
        ( forward ? undoMasks : redoMasks ).append ( alpha );
        alpha = from.takeLast ();
        refresh ();
    }
    QPointF pixel ( QPointF pos ) const
    {
        const auto dest = target ();
        return ( pos - dest.topLeft () ) * ( source.width () / dest.width () );
    }
    void mousePressEvent ( QMouseEvent* e ) override
    {
        if ( !target ().contains ( e->position () ) )
            return;
        const auto pt = pixel ( e->position () );
        if ( operation == 2 || e->modifiers ().testFlag ( Qt::ControlModifier ) )
        {
            sample = source.pixelColor (
                qBound ( 0, int ( pt.x () ), source.width () - 1 ),
                qBound ( 0, int ( pt.y () ), source.height () - 1 )
            );
            resetMask ();
            return;
        }
        if ( e->button () != Qt::LeftButton && e->button () != Qt::RightButton )
            return;
        restore = ( operation == 1 ) != ( e->button () == Qt::RightButton );
        undoMasks.append ( alpha );
        while (
            undoMasks.size () > 1
            && ( undoMasks.size () > 30 || undoMasks.size () * alpha.sizeInBytes () > 64LL * 1024 * 1024 )
        )
            undoMasks.removeFirst ();
        redoMasks.clear ();
        drawing  = true;
        previous = pt;
        mouseMoveEvent ( e );
    }
    void mouseMoveEvent ( QMouseEvent* e ) override
    {
        cursorPosition = e->position ();
        if ( drawing )
        {
            const auto here = pixel ( cursorPosition );
            const auto area = Background::brush ( alpha, previous, here, brushSize, restore );
            previous        = here;
            if ( !area.isEmpty () )
            {
                QPainter painter ( &picture );
                painter.setCompositionMode ( QPainter::CompositionMode_Source );
                painter.drawImage (
                    area.topLeft (),
                    Background::compose ( source.copy ( area ), alpha.copy ( area ), backdrop )
                );
            }
        }
        update ();
    }
    void mouseReleaseEvent ( QMouseEvent* e ) override
    {
        if ( drawing )
            mouseMoveEvent ( e );
        drawing = false;
    }
    void leaveEvent ( QEvent* ) override
    {
        cursorPosition = {};
        update ();
    }
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        p.setRenderHints ( QPainter::Antialiasing | QPainter::SmoothPixmapTransform );
        p.setPen ( Qt::NoPen );
        p.setBrush ( QColor ( "#15212c" ) );
        p.drawRoundedRect ( rect (), 12, 12 );
        const auto dest = target ();
        QPixmap    squares ( 20, 20 );
        squares.fill ( QColor ( "#4a5660" ) );
        QPainter tile ( &squares );
        tile.fillRect ( 0, 0, 10, 10, QColor ( "#3e4954" ) );
        tile.fillRect ( 10, 10, 10, 10, QColor ( "#3e4954" ) );
        tile.end ();
        p.fillRect ( dest, QBrush ( squares ) );
        p.drawImage ( dest, picture );
        if ( operation != 2 && dest.contains ( cursorPosition ) )
        {
            const auto r = brushSize * dest.width () / source.width () / 2;
            p.setBrush ( Qt::NoBrush );
            p.setPen ( QPen ( QColor ( 0, 0, 0, 130 ), 3 ) );
            p.drawEllipse ( cursorPosition, r, r );
            p.setPen ( QPen ( Qt::white, 1 ) );
            p.drawEllipse ( cursorPosition, r, r );
        }
    }
};
} // namespace

void Canvas::startCutout ()
{
    if ( selection.isEmpty () || input || drag != Idle || privacy )
        return;
    setTool ( Tool::Select );
    auto source = cleanCrop ();
    if ( source.isNull () )
        return;
    auto form = new QDialog ( this );
    form->setWindowTitle ( "消除背景" );
    form->setObjectName ( "cutoutDialog" );
    form->setAttribute ( Qt::WA_DeleteOnClose );
    auto layout = new QVBoxLayout ( form );
    layout->setContentsMargins ( 18, 16, 18, 16 );
    layout->setSpacing ( 12 );
    auto top     = new QHBoxLayout;
    auto preview = new CutoutPreview ( source );
    auto color   = new QComboBox;
    color->setObjectName ( "cutoutBackdrop" );
    color->addItems ( { "透明背景", "白色背景", "自定义颜色…" } );
    auto strength = new QSlider ( Qt::Horizontal );
    strength->setObjectName ( "cutoutStrength" );
    strength->setRange ( 0, 100 );
    strength->setValue ( 50 );
    strength->setMaximumWidth ( 170 );
    top->addWidget ( color );
    top->addSpacing ( 16 );
    top->addWidget ( label ( "容差" ) );
    top->addWidget ( strength, 1 );
    top->addStretch ();
    top->addWidget ( actionButton (
        Undo,
        "撤销笔刷  Ctrl+Z",
        [ preview ]
        {
            preview->undo ( false );
        }
    ) );
    top->addWidget ( actionButton (
        Redo,
        "恢复笔刷  Ctrl+Y",
        [ preview ]
        {
            preview->undo ( true );
        }
    ) );
    top->addWidget ( button (
        "重新识别",
        Rotate,
        "",
        [ preview ]
        {
            preview->sample = {};
            preview->resetMask ();
        }
    ) );
    layout->addLayout ( top );
    layout->addWidget ( preview, 1 );
    auto bottom = new QHBoxLayout;
    auto brush  = new QComboBox;
    brush->setObjectName ( "cutoutMode" );
    brush->addItems ( { "擦除", "还原", "取背景色" } );
    auto size = new QSpinBox;
    size->setRange ( 1, 480 );
    size->setValue ( preview->brushSize );
    size->setSuffix ( " px" );
    bottom->addWidget ( brush );
    bottom->addWidget ( size );
    bottom->addStretch ();
    bottom->addWidget ( button (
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
    apply->setObjectName ( "applyCutout" );
    apply->setDefault ( true );
    bottom->addWidget ( apply );
    layout->addLayout ( bottom );
    auto note = label ( "左键涂抹，右键执行相反操作。Ctrl 点击取背景色。改变容差或取色将重新识别。", "muted" );
    note->setWordWrap ( true );
    layout->addWidget ( note );
    auto refresh = new QTimer ( form );
    refresh->setSingleShot ( true );
    connect (
        strength,
        &QSlider::valueChanged,
        form,
        [ preview, refresh ] ( int v )
        {
            preview->strength = v;
            refresh->start ( 60 );
        }
    );
    connect (
        refresh,
        &QTimer::timeout,
        form,
        [ preview ]
        {
            preview->resetMask ();
        }
    );
    connect (
        brush,
        &QComboBox::currentIndexChanged,
        form,
        [ preview ] ( int v )
        {
            preview->operation = v;
        }
    );
    connect (
        size,
        &QSpinBox::valueChanged,
        form,
        [ preview ] ( int v )
        {
            preview->brushSize = v;
        }
    );
    connect (
        color,
        &QComboBox::currentIndexChanged,
        form,
        [ preview, color, form ] ( int i )
        {
            const QColor choice = i == 2 ? QColorDialog::getColor ( Qt::white, form, "背景色" )
                                         : QColor ( i == 1 ? Qt::white : Qt::transparent );
            if ( !choice.isValid () )
            {
                color->setCurrentIndex ( preview->backdrop.alpha () ? 1 : 0 );
                return;
            }
            preview->backdrop = choice;
            preview->refresh ();
        }
    );
    new QShortcut (
        QKeySequence::Undo,
        form,
        [ preview ]
        {
            preview->undo ( false );
        }
    );
    new QShortcut (
        QKeySequence::Redo,
        form,
        [ preview ]
        {
            preview->undo ( true );
        }
    );
    connect (
        form,
        &QDialog::accepted,
        this,
        [ this, preview, refresh ]
        {
            if ( refresh->isActive () )
                preview->resetMask ();
            if ( preview->picture.isNull () )
                return;
            Mark m;
            m.tool        = Tool::Cutout;
            m.start       = selection.topLeft ();
            m.end         = QRectF ( selection ).bottomRight ();
            m.replacement = preview->picture;
            marks.removeIf (
                [ & ] ( const Mark& old )
                {
                    return old.tool == Tool::Cutout && old.bounds () == m.bounds ();
                }
            );
            marks.prepend ( m );
            commit ();
            if ( pinEditor )
                emit requested ( Output::ApplyPin );
        }
    );
    form->resize ( QSize ( 890, 630 ).boundedTo ( screen ()->availableSize () ) );
    form->open ();
}
