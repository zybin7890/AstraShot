// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "collage.h"

#include "theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDrag>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QInputDialog>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QScopedValueRollback>
#include <QScreen>
#include <QScrollArea>
#include <QShortcut>
#include <QSpinBox>

namespace
{
enum Arrangement
{
    Down,
    Across,
    Free
};
QIcon chevron ( QColor color, bool up )
{
    QPixmap mark ( 48, 48 );
    mark.fill ( Qt::transparent );
    QPainter p ( &mark );
    p.setRenderHint ( QPainter::Antialiasing );
    p.setPen ( QPen ( color, 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
    p.drawPolyline ( QPolygonF{ { 12., up ? 30. : 18. }, { 24., up ? 18. : 30. }, { 36., up ? 30. : 18. } } );
    p.end ();
    return QIcon ( mark );
}
QIcon swatch ( QColor color )
{
    QPixmap mark ( 48, 48 );
    mark.fill ( Qt::transparent );
    QPainter p ( &mark );
    p.setRenderHint ( QPainter::Antialiasing );
    p.setPen ( QPen ( QColor ( "#899fa8" ), 2 ) );
    p.setBrush ( color );
    p.drawRoundedRect ( QRectF ( 4, 4, 40, 40 ), 10, 10 );
    p.end ();
    return QIcon ( mark );
}
struct Layer
{
    QImage  image;
    QIcon   thumb;
    QString name;
    QRect   box;
    int     after = -1;
    QColor  edge;
};
struct Layout
{
    QSize        size;
    QList<QRect> boxes;
    qreal        scale = 1;
    QColor       background;
    bool         valid () const
    {
        return !size.isEmpty () && !boxes.isEmpty ();
    }
    bool saveOnly () const
    {
        return size.width () > 29000 || size.height () > 29000;
    }
};
QColor edgeColor ( const QImage& image )
{
    int        r = 0, g = 0, b = 0, weight = 0;
    const auto add = [ & ] ( int x, int y )
    {
        const auto c = image.pixelColor ( x, y );
        r += c.red () * c.alpha ();
        g += c.green () * c.alpha ();
        b += c.blue () * c.alpha ();
        weight += c.alpha ();
    };
    for ( int i = 0; i < 32; ++i )
    {
        const int x = i * ( image.width () - 1 ) / 31, y = i * ( image.height () - 1 ) / 31;
        add ( x, 0 );
        add ( x, image.height () - 1 );
        add ( 0, y );
        add ( image.width () - 1, y );
    }
    return weight ? QColor ( r / weight, g / weight, b / weight ) : QColor ( Qt::transparent );
}
struct Document
{
    QList<Layer> layers;
    Arrangement  mode      = Down;
    int          alignment = 1, gap = 0, width = 0, height = 0, background = 0;
    QMargins     padding;
    bool         linked = false, gaps = false, edges = false;
    QColor       custom = QColor ( "#def3ef" );
    QSize        freeSize;
    int          space ( int i ) const
    {
        return gaps && layers[ i ].after >= 0 ? layers[ i ].after : gap;
    }
    QColor fill () const
    {
        if ( background == 1 && !layers.isEmpty () )
        {
            int r = 0, g = 0, b = 0, n = 0;
            for ( const auto& l : layers )
                if ( l.edge.alpha () )
                {
                    r += l.edge.red ();
                    g += l.edge.green ();
                    b += l.edge.blue ();
                    ++n;
                }
            return n ? QColor ( r / n, g / n, b / n ) : QColor ( Qt::transparent );
        }
        if ( background == 2 )
            return Qt::white;
        if ( background == 3 )
            return Qt::black;
        return background == 4 ? custom : QColor ( Qt::transparent );
    }
    void grid ()
    {
        freeSize = {};
        if ( layers.isEmpty () )
            return;
        const int columns = qCeil ( std::sqrt ( double ( layers.size () ) ) );
        QSize     cell;
        for ( const auto& l : layers )
            cell = cell.expandedTo ( l.image.size () );
        for ( int i = 0; i < layers.size (); ++i )
        {
            auto&      l      = layers[ i ];
            const auto offset = ( cell - l.image.size () ) / 2;
            l.box             = QRect (
                QPoint (
                    ( cell.width () + gap ) * ( i % columns ) + offset.width (),
                    ( cell.height () + gap ) * ( i / columns ) + offset.height ()
                ),
                l.image.size ()
            );
        }
        const int rows = ( int ( layers.size () ) + columns - 1 ) / columns;
        freeSize       = { columns * ( cell.width () + gap ) - gap, rows * ( cell.height () + gap ) - gap };
    }

    // All dimensions here are output pixels. The preview supplies its own
    // transform and never becomes the source of an exported image.
    Layout arrange () const
    {
        if ( layers.isEmpty () )
            return {};
        const int  px = padding.left () + padding.right (), py = padding.top () + padding.bottom ();
        const bool vertical = mode == Down;
        qint64     w = 0, h = 0, spaces = 0;
        if ( mode == Free )
        {
            w = freeSize.width ();
            h = freeSize.height ();
            for ( const auto& l : layers )
            {
                w = qMax<qint64> ( w, l.box.right () + 1 );
                h = qMax<qint64> ( h, l.box.bottom () + 1 );
            }
        }
        else
        {
            for ( int i = 0; i < layers.size (); ++i )
            {
                const auto size = layers[ i ].image.size ();
                w               = vertical ? qMax<qint64> ( w, size.width () ) : w + size.width ();
                h               = vertical ? h + size.height () : qMax<qint64> ( h, size.height () );
                if ( i + 1 < layers.size () )
                    spaces += space ( i );
            }
        }
        const qint64 gx = mode == Across ? spaces : 0, gy = vertical ? spaces : 0;
        if ( w <= 0 || h <= 0 || ( width && width <= px + gx ) || ( height && height <= py + gy ) )
            return {};
        const qreal sx     = width ? ( width - px - gx ) / qreal ( w ) : 0;
        const qreal sy     = height ? ( height - py - gy ) / qreal ( h ) : 0;
        const qreal factor = sx && sy ? qMin ( sx, sy ) : sx || sy ? qMax ( sx, sy ) : 1;
        const auto  cw     = qMax<qint64> ( 1, qRound64 ( w * factor ) ) + gx;
        const auto  ch     = qMax<qint64> ( 1, qRound64 ( h * factor ) ) + gy;
        if ( cw + px > 1000000 || ch + py > 1000000 )
            return {};
        Layout result;
        result.size       = { width ? width : int ( cw ) + px, height ? height : int ( ch ) + py };
        result.scale      = factor;
        result.background = fill ();
        const int    rw = result.size.width () - px, rh = result.size.height () - py;
        const QPoint start ( padding.left (), padding.top () );
        qint64       length = 0;
        int          offset = vertical ? ( rh - ch ) / 2 : ( rw - cw ) / 2;
        for ( int i = 0; i < layers.size (); ++i )
        {
            const auto& l = layers[ i ];
            if ( mode == Free )
            {
                const auto origin = start + QPoint ( ( rw - cw ) / 2, ( rh - ch ) / 2 );
                result.boxes << QRect (
                    origin + l.box.topLeft () * factor,
                    ( l.box.size () * factor ).expandedTo ( QSize ( 1, 1 ) )
                );
                continue;
            }
            // Round cumulative bounds so independent rounding cannot shift
            // the last row off the edge of a fixed-size canvas.
            const int before = qRound ( length * factor );
            length += vertical ? l.image.height () : l.image.width ();
            const int span = qRound ( length * factor ) - before;
            if ( span < 1 )
                return {};
            const int  breadth = qMax ( 1, qRound ( ( vertical ? l.image.width () : l.image.height () ) * factor ) );
            const int  shift   = ( ( vertical ? rw : rh ) - breadth ) * alignment / 2;
            const auto rect =
                vertical ? QRect ( shift, offset, breadth, span ) : QRect ( offset, shift, span, breadth );
            result.boxes << rect.translated ( start );
            offset += span + space ( i );
        }
        return result;
    }
    void paint ( QPainter& p, const Layout& layout ) const
    {
        p.setRenderHint ( QPainter::SmoothPixmapTransform );
        // The top row of the list is the foreground layer.
        for ( int i = int ( layers.size () ) - 1; i >= 0; --i )
            p.drawImage ( layout.boxes[ i ], layers[ i ].image );
    }
    QImage render ( const Layout& layout ) const
    {
        if ( !layout.valid () || qint64 ( layout.size.width () ) * layout.size.height () > 128LL * 1024 * 1024 )
            return {};
        QImage result ( layout.size, QImage::Format_ARGB32_Premultiplied );
        if ( result.isNull () )
            return {};
        result.fill ( layout.background );
        // Qt's raster engine clips very large device coordinates. Render
        // long strips in tiles backed directly by the final image buffer.
        constexpr int tile = 16384;
        for ( int y = 0; y < result.height (); y += tile )
            for ( int x = 0; x < result.width (); x += tile )
            {
                QImage block (
                    result.scanLine ( y ) + x * 4,
                    qMin ( tile, result.width () - x ),
                    qMin ( tile, result.height () - y ),
                    result.bytesPerLine (),
                    result.format ()
                );
                QPainter painter ( &block );
                painter.translate ( -x, -y );
                paint ( painter, layout );
            }
        return result;
    }
};

class Layers final : public QListWidget
{
public:
    std::function<void ( int )> reorder;
    void                        startDrag ( Qt::DropActions ) override
    {
        QDrag drag ( this );
        drag.setMimeData ( model ()->mimeData ( selectedIndexes () ) );
        drag.exec ( Qt::MoveAction );
    }
    void dropEvent ( QDropEvent* e ) override
    {
        if ( e->source () != this )
        {
            e->ignore ();
            return;
        }
        auto item   = itemAt ( e->position ().toPoint () );
        int  target = item ? row ( item ) + ( e->position ().y () > visualItemRect ( item ).center ().y () ) : count ();
        reorder ( target );
        e->setDropAction ( Qt::MoveAction );
        e->accept ();
    }
};
} // namespace

struct Collage::Editor
{
    struct Preview final : QWidget
    {
        Editor& edit;
        explicit Preview ( Editor& editor )
            : edit ( editor )
        {
            setObjectName ( "collagePreview" );
            setMouseTracking ( true );
            setFocusPolicy ( Qt::StrongFocus );
            setMinimumSize ( 270, 210 );
            setSizePolicy ( QSizePolicy::Expanding, QSizePolicy::Expanding );
        }
        enum Drag
        {
            Idle,
            Pan,
            Move,
            Resize,
            SelectArea,
            Spacing
        } drag = Idle;
        Document      initial;
        QPointF       press, pan, oldPan, origin;
        QRectF        selection;
        int           index   = -1;
        bool          changed = false, fromLeft = false, fromTop = false;
        qreal         pressedScale = 1, pressedUnit = 1;
        qreal         scale = 1, zoom = 0;
        qreal         guideX = -1, guideY = -1;
        QList<QRectF> boxes, pills;
        QRectF        canvas;
        void          paintEvent ( QPaintEvent* ) override;
        void          mousePressEvent ( QMouseEvent* e ) override;
        void          mouseMoveEvent ( QMouseEvent* e ) override;
        void          mouseReleaseEvent ( QMouseEvent* e ) override;
        void          contextMenuEvent ( QContextMenuEvent* e ) override;
        void          wheelEvent ( QWheelEvent* e ) override;
        void          magnify ( qreal factor, QPointF pivot );
        void          fit ()
        {
            zoom = 0;
            pan  = {};
            update ();
        }
    };
    Collage*        q;
    Document        doc;
    Layout          layout;
    QList<Document> past, future;
    bool            adjusting = false, dirty = false;
    Layers*         list = new Layers;
    Preview*        preview;
    QFrame*         left  = new QFrame;
    QFrame*         right = new QFrame;
    QButtonGroup*   modes;
    QComboBox*      alignment  = new QComboBox;
    QComboBox*      background = new QComboBox;
    QCheckBox*      fixedW     = new QCheckBox ( "固定宽度" );
    QCheckBox*      fixedH     = new QCheckBox ( "固定高度" );
    QCheckBox*      separate   = new QCheckBox ( "逐个调整" );
    QCheckBox*      edges      = new QCheckBox ( "分别设置四边" );
    QSpinBox*       width;
    QSpinBox*       height;
    QSpinBox*       spacing;
    QSpinBox*       margin;
    QSpinBox*       sides[ 4 ]{};
    QWidget *       flow, *individual;
    QPushButton *   lock, *autoGrid, *color, *up, *down, *remove, *undo, *redo, *save, *copy, *pin, *edit;
    QAction *       afterCopy, *afterSave;
    QLabel*         dimensions = label ( "", "muted" );
    QLabel*         count      = label ( "图片" );
    QLabel*         percent    = label ( "", "muted" );
    QLabel*         status     = label ( "", "muted" );
    bool            dark;
    QColor          accent;
    explicit Editor ( Collage* dialog );
    QList<int> selection () const;
    void       select ( const QList<int>& selected );
    void       refresh ( bool rebuild = false );
    void       remember ( const Document& before );
    void       step ( bool back );
    void       append ( QList<Layer> images );
    void       files ( const QStringList& paths );
    void       receive ( const QMimeData* mime );
    void       reorder ( int position );
    void       erase ();
    void       align ( int method );
    void       output ( Output request );
    void       bindSettings ( QVBoxLayout* panel );
    template <class F>
    void change ( F operation )
    {
        if ( adjusting )
            return;
        remember ( doc );
        operation ();
        refresh ();
    }
    template <class F>
    void shortcut ( QKeySequence key, F callback )
    {
        new QShortcut ( key, q, callback );
    }
    QPushButton* tool ( Icon icon, QString tip, std::function<void ()> action )
    {
        auto b = actionButton ( icon, tip, std::move ( action ) );
        if ( dark )
            b->setIcon ( glyph ( icon, Theme::tokens ().textSecondary ) );
        return b;
    }
    QSpinBox* pixels ( QString name, int low, int high, std::function<void ( int )> action )
    {
        auto box = new QSpinBox;
        box->setRange ( low, high );
        box->setSuffix ( " px" );
        box->setObjectName ( name );
        box->setKeyboardTracking ( false );
        box->setSizePolicy ( QSizePolicy::Ignored, QSizePolicy::Fixed );
        QObject::connect (
            box,
            &QSpinBox::valueChanged,
            q,
            [ this, action ] ( int value )
            {
                if ( !adjusting )
                    action ( value );
            }
        );
        return box;
    }
};

Collage::Editor::Editor ( Collage* dialog )
    : q ( dialog )
    , preview ( new Preview ( *this ) )
{
    dark   = Theme::isDark ();
    accent = Theme::accentColor ();
    q->setObjectName ( "collage" );
    q->setWindowTitle ( "拼图" );
    q->setWindowIcon ( glyph ( Join, accent ) );
    q->setWindowFlags ( q->windowFlags () | Qt::WindowMinMaxButtonsHint );
    q->setAttribute ( Qt::WA_DeleteOnClose );
    q->setAcceptDrops ( true );
    q->setStyleSheet ( QString ( R"(
        QDialog#collage QPushButton {padding:6px 9px; border-radius:7px;}
        QDialog#collage QPushButton#primary {padding:7px 15px;}
        QDialog#collage QPushButton#icon {padding:0;}
        QDialog#collage QPushButton#mode {padding:6px 12px; background:transparent; border:1px solid transparent;}
        QDialog#collage QPushButton#mode:hover {background:%1;}
        QDialog#collage QPushButton#mode:focus {border-color:%2;}
        QDialog#collage QPushButton#mode:checked,QDialog#collage QPushButton#icon:checked
            {background:%1;color:%2;font-weight:600;}
        QDialog#collage QComboBox,QDialog#collage QSpinBox {padding:5px 7px; border-radius:6px;}
        QDialog#collage QListWidget {border:0; background:transparent; outline:none;}
        QDialog#collage QListWidget::item {padding:6px 4px; border-radius:6px;}
        QDialog#collage QListWidget::item:selected {background:%1;color:%3;}
        QDialog#collage QFrame#card {border-radius:9px;}
    )" )
            .arg (
                Theme::tokens ().accentSoft.name ( QColor::HexArgb ),
                Theme::tokens ().accentInk.name (),
                Theme::tokens ().textPrimary.name ()
            ) );
    auto body = new QVBoxLayout ( q );
    body->setContentsMargins ( 16, 16, 16, 16 );
    body->setSpacing ( 10 );
    auto main = new QHBoxLayout;
    main->setSpacing ( 12 );
    body->addLayout ( main, 1 );

    left->setObjectName ( "card" );
    left->setFixedWidth ( 208 );
    auto images = new QVBoxLayout ( left );
    images->setContentsMargins ( 10, 10, 10, 12 );
    auto listBar = new QHBoxLayout;
    listBar->setSpacing ( 0 );
    listBar->addWidget ( count, 1 );
    up = tool (
        Back,
        "上移",
        [ this ]
        {
            reorder ( selection ().value ( 0 ) - 1 );
        }
    );
    down = tool (
        Back,
        "下移",
        [ this ]
        {
            reorder ( selection ().last () + 2 );
        }
    );
    const QColor arrow ( Theme::tokens ().textSecondary );
    up->setIcon ( chevron ( arrow, true ) );
    down->setIcon ( chevron ( arrow, false ) );
    remove = tool (
        Trash,
        "移除选中图片",
        [ this ]
        {
            erase ();
        }
    );
    for ( auto b : { up, down, remove } )
    {
        b->setFixedSize ( 28, 30 );
        listBar->addWidget ( b );
    }
    images->addLayout ( listBar );
    list->setObjectName ( "layers" );
    list->setSelectionMode ( QAbstractItemView::ExtendedSelection );
    list->setIconSize ( QSize ( 52, 44 ) );
    list->setTextElideMode ( Qt::ElideMiddle );
    list->setHorizontalScrollBarPolicy ( Qt::ScrollBarAlwaysOff );
    list->setVerticalScrollMode ( QAbstractItemView::ScrollPerPixel );
    list->setDragDropMode ( QAbstractItemView::InternalMove );
    list->setDefaultDropAction ( Qt::MoveAction );
    list->reorder = [ this ] ( int row )
    {
        reorder ( row );
    };
    images->addWidget ( list, 1 );
    auto add = button (
        "添加图片",
        Plus,
        "",
        [ this ]
        {
            files (
                QFileDialog::getOpenFileNames (
                    q,
                    "添加图片",
                    {},
                    "图片 (*.png *.jpg *.jpeg *.webp *.bmp *.tif *.tiff *.gif);;所有文件 (*)"
                )
            );
        }
    );
    images->addWidget ( add );
    auto shot = button (
        "截图",
        Focus,
        "",
        [ this ]
        {
            emit q->captureRequested ();
        }
    );
    shot->setToolTip ( "截图并添加到拼图  Alt+D" );
    images->addWidget ( shot );
    main->addWidget ( left );

    auto center = new QVBoxLayout;
    center->setSpacing ( 7 );
    auto bar = new QHBoxLayout;
    bar->setSpacing ( 2 );
    auto hideList = tool (
        Image,
        "图片列表",
        [ this ]
        {
            left->setVisible ( left->isHidden () );
        }
    );
    hideList->setCheckable ( true );
    hideList->setChecked ( true );
    bar->addWidget ( hideList );
    bar->addStretch ();
    modes = new QButtonGroup ( q );
    for ( auto text : { "纵向", "横向", "自由" } )
    {
        auto mode = new QPushButton ( text );
        mode->setAutoDefault ( false );
        mode->setCheckable ( true );
        mode->setObjectName ( "mode" );
        mode->setCursor ( Qt::PointingHandCursor );
        modes->addButton ( mode, modes->buttons ().size () );
        bar->addWidget ( mode );
    }
    QObject::connect (
        modes,
        &QButtonGroup::idClicked,
        q,
        [ this ] ( int id )
        {
            if ( id == doc.mode )
                return;
            doc.mode = Arrangement ( id );
            if ( doc.mode == Free )
                doc.grid ();
            past.clear ();
            future.clear ();
            dirty = !doc.layers.isEmpty ();
            preview->fit ();
            refresh ();
        }
    );
    bar->addStretch ();
    undo = tool (
        Undo,
        "撤销",
        [ this ]
        {
            step ( true );
        }
    );
    redo = tool (
        Redo,
        "重做",
        [ this ]
        {
            step ( false );
        }
    );
    auto hideSettings = tool (
        Settings,
        "拼接设置",
        [ this ]
        {
            right->setVisible ( right->isHidden () );
        }
    );
    hideSettings->setCheckable ( true );
    hideSettings->setChecked ( true );
    bar->addWidget ( undo );
    bar->addWidget ( redo );
    bar->addWidget ( hideSettings );
    center->addLayout ( bar );
    center->addWidget ( preview, 1 );
    auto zoom = new QHBoxLayout;
    zoom->setSpacing ( 3 );
    zoom->addWidget ( dimensions, 1 );
    zoom->addWidget ( tool (
        Minus,
        "缩小",
        [ this ]
        {
            preview->magnify ( .8, preview->rect ().center () );
        }
    ) );
    percent->setAlignment ( Qt::AlignCenter );
    percent->setMinimumWidth ( 46 );
    zoom->addWidget ( percent );
    zoom->addWidget ( tool (
        Plus,
        "放大",
        [ this ]
        {
            preview->magnify ( 1.25, preview->rect ().center () );
        }
    ) );
    zoom->addWidget ( tool (
        Focus,
        "适应窗口",
        [ this ]
        {
            preview->fit ();
        }
    ) );
    center->addLayout ( zoom );
    main->addLayout ( center, 1 );

    right->setObjectName ( "card" );
    right->setFixedWidth ( 236 );
    auto outer = new QVBoxLayout ( right );
    outer->setContentsMargins ( 14, 16, 10, 12 );
    auto settingsTop = new QHBoxLayout;
    settingsTop->addWidget ( label ( "拼接设置" ), 1 );
    auto more = new QMenu ( q );
    afterSave = more->addAction ( "保存成功后关闭窗口" );
    afterCopy = more->addAction ( "复制成功后关闭窗口" );
    afterSave->setCheckable ( true );
    afterCopy->setCheckable ( true );
    auto options = tool (
        More,
        "输出后",
        [ more ]
        {
            more->exec ( QCursor::pos () );
        }
    );
    settingsTop->addWidget ( options );
    outer->addLayout ( settingsTop );
    auto area = new QScrollArea;
    area->setWidgetResizable ( true );
    area->setHorizontalScrollBarPolicy ( Qt::ScrollBarAlwaysOff );
    auto panel = new QWidget;
    area->setWidget ( panel );
    panel->setAutoFillBackground ( false );
    outer->addWidget ( area, 1 );
    auto settings = new QVBoxLayout ( panel );
    settings->setContentsMargins ( 0, 3, 6, 0 );
    settings->setSpacing ( 9 );
    bindSettings ( settings );
    main->addWidget ( right );

    auto footer = new QHBoxLayout;
    footer->setSpacing ( 9 );
    status->setWordWrap ( true );
    footer->addWidget ( status, 1 );
    edit = button (
        "进入编辑",
        Pen,
        "",
        [ this ]
        {
            output ( Output::Edit );
        }
    );
    pin = button (
        "贴图",
        Pin,
        "",
        [ this ]
        {
            output ( Output::Pin );
        }
    );
    save = button (
        "保存…",
        Save,
        "",
        [ this ]
        {
            output ( Output::Save );
        }
    );
    copy = button (
        "复制拼图",
        Copy,
        "primary",
        [ this ]
        {
            output ( Output::Copy );
        }
    );
    for ( auto b : { edit, pin, save, copy } )
        footer->addWidget ( b );
    body->addLayout ( footer );
    if ( dark )
    {
        for (
            const auto& pair :
            { std::pair ( edit, Pen ),
                std::pair ( pin, Pin ),
                std::pair ( save, Save ),
                std::pair ( shot, Focus ),
                std::pair ( add, Plus ) }
        )
            pair.first->setIcon ( glyph ( pair.second, Theme::tokens ().textPrimary ) );
    }
    shortcut (
        QKeySequence ( Qt::ALT | Qt::Key_D ),
        [ this ]
        {
            emit q->captureRequested ();
        }
    );
    shortcut (
        QKeySequence::Paste,
        [ this ]
        {
            receive ( QApplication::clipboard ()->mimeData () );
        }
    );
    shortcut (
        QKeySequence::Copy,
        [ this ]
        {
            copy->click ();
        }
    );
    shortcut (
        QKeySequence::Save,
        [ this ]
        {
            save->click ();
        }
    );
    shortcut (
        QKeySequence::Undo,
        [ this ]
        {
            step ( true );
        }
    );
    shortcut (
        QKeySequence::Redo,
        [ this ]
        {
            step ( false );
        }
    );
    shortcut (
        QKeySequence::SelectAll,
        [ this ]
        {
            list->selectAll ();
        }
    );
    for ( auto key : { Qt::Key_Delete, Qt::Key_Backspace } )
        shortcut (
            QKeySequence ( key ),
            [ this ]
            {
                erase ();
            }
        );
    QObject::connect (
        list,
        &QListWidget::itemSelectionChanged,
        q,
        [ this ]
        {
            const auto rows = selection ();
            remove->setEnabled ( !rows.isEmpty () );
            up->setEnabled ( !rows.isEmpty () && rows.first () > 0 );
            down->setEnabled ( !rows.isEmpty () && rows.last () + 1 < list->count () );
            preview->update ();
        }
    );
    q->resize ( QSize ( 1120, 723 ).boundedTo ( q->screen ()->availableGeometry ().size () - QSize ( 44, 84 ) ) );
    refresh ();
}

void Collage::Editor::bindSettings ( QVBoxLayout* panel )
{
    auto block = new QGridLayout;
    block->setHorizontalSpacing ( 6 );
    width = pixels (
        "canvasWidth",
        1,
        1000000,
        [ this ] ( int v )
        {
            change (
                [ & ]
                {
                    if ( doc.linked && doc.width )
                        doc.height = qBound ( 1, qRound ( doc.height * ( double ( v ) / doc.width ) ), 1000000 );
                    doc.width = v;
                }
            );
        }
    );
    height = pixels (
        "canvasHeight",
        1,
        1000000,
        [ this ] ( int v )
        {
            change (
                [ & ]
                {
                    if ( doc.linked && doc.height )
                        doc.width = qBound ( 1, qRound ( doc.width * ( double ( v ) / doc.height ) ), 1000000 );
                    doc.height = v;
                }
            );
        }
    );
    auto fix = [ this ]
    {
        change (
            [ & ]
            {
                doc.width  = fixedW->isChecked () ? width->value () : 0;
                doc.height = fixedH->isChecked () ? height->value () : 0;
                if ( !doc.width || !doc.height )
                    doc.linked = false;
            }
        );
    };
    QObject::connect ( fixedW, &QCheckBox::clicked, q, fix );
    QObject::connect ( fixedH, &QCheckBox::clicked, q, fix );
    auto sizeTitle = new QHBoxLayout;
    sizeTitle->addWidget ( label ( "画布尺寸", "muted" ), 1 );
    lock = tool (
        Unlock,
        "锁定画布宽高比",
        [ this ]
        {
            change (
                [ & ]
                {
                    doc.linked = !doc.linked;
                }
            );
        }
    );
    lock->setCheckable ( true );
    lock->setFixedSize ( 26, 26 );
    sizeTitle->addWidget ( lock );
    panel->addLayout ( sizeTitle );
    block->addWidget ( fixedW, 0, 0 );
    block->addWidget ( width, 0, 1 );
    block->addWidget ( fixedH, 1, 0 );
    block->addWidget ( height, 1, 1 );
    block->setColumnStretch ( 1, 1 );
    panel->addLayout ( block );
    panel->addSpacing ( 4 );
    flow        = new QWidget;
    auto linear = new QVBoxLayout ( flow );
    linear->setContentsMargins ( 0, 0, 0, 0 );
    linear->setSpacing ( 8 );
    linear->addWidget ( label ( "对齐方式", "muted" ) );
    alignment->setObjectName ( "alignment" );
    linear->addWidget ( alignment );
    QObject::connect (
        alignment,
        &QComboBox::currentIndexChanged,
        q,
        [ this ] ( int index )
        {
            change (
                [ & ]
                {
                    doc.alignment = index;
                }
            );
        }
    );
    auto gapRow = new QHBoxLayout;
    gapRow->addWidget ( label ( "图片间距", "muted" ), 1 );
    gapRow->addWidget ( separate );
    linear->addLayout ( gapRow );
    QObject::connect (
        separate,
        &QCheckBox::clicked,
        q,
        [ this ] ( bool checked )
        {
            change (
                [ & ]
                {
                    doc.gaps = checked;
                }
            );
        }
    );
    spacing = pixels (
        "spacing",
        0,
        8192,
        [ this ] ( int v )
        {
            change (
                [ & ]
                {
                    doc.gap = v;
                }
            );
        }
    );
    linear->addWidget ( spacing );
    panel->addWidget ( flow );
    autoGrid = button (
        "自动排列",
        RegionsSelect,
        "",
        [ this ]
        {
            change (
                [ & ]
                {
                    doc.grid ();
                }
            );
        }
    );
    if ( dark )
        autoGrid->setIcon ( glyph ( RegionsSelect, Theme::tokens ().textPrimary ) );
    panel->addWidget ( autoGrid );
    panel->addSpacing ( 4 );
    auto marginRow = new QHBoxLayout;
    marginRow->addWidget ( label ( "外边距", "muted" ), 1 );
    marginRow->addWidget ( edges );
    panel->addLayout ( marginRow );
    margin = pixels (
        "margin",
        0,
        8192,
        [ this ] ( int v )
        {
            change (
                [ & ]
                {
                    doc.padding = { v, v, v, v };
                }
            );
        }
    );
    panel->addWidget ( margin );
    individual = new QWidget;
    auto pad   = new QGridLayout ( individual );
    pad->setContentsMargins ( 0, 0, 0, 0 );
    int i = 0;
    for ( const auto text : { "左", "上", "右", "下" } )
    {
        sides[ i ] = pixels (
            "side" + QString::number ( i ),
            0,
            8192,
            [ this ] ( int )
            {
                change (
                    [ & ]
                    {
                        doc.padding =
                            { sides[ 0 ]->value (), sides[ 1 ]->value (), sides[ 2 ]->value (), sides[ 3 ]->value () };
                    }
                );
            }
        );
        sides[ i ]->setPrefix ( QString ( text ) + " " );
        sides[ i ]->setSuffix ( "" );
        pad->addWidget ( sides[ i ], i / 2, i % 2 );
        ++i;
    }
    panel->addWidget ( individual );
    QObject::connect (
        edges,
        &QCheckBox::clicked,
        q,
        [ this ] ( bool enabled )
        {
            change (
                [ & ]
                {
                    doc.edges = enabled;
                    if ( !enabled )
                    {
                        const auto value = doc.padding.left ();
                        doc.padding      = { value, value, value, value };
                    }
                }
            );
        }
    );
    panel->addSpacing ( 4 );
    panel->addWidget ( label ( "背景", "muted" ) );
    auto colors = new QHBoxLayout;
    background->setObjectName ( "background" );
    background->addItems ( { "透明", "自动取色", "白色", "黑色", "自定义" } );
    colors->addWidget ( background, 1 );
    color = tool (
        Palette,
        "自定义背景颜色和透明度",
        [ this ]
        {
            const auto value = QColorDialog::getColor ( doc.custom, q, "背景颜色", QColorDialog::ShowAlphaChannel );
            if ( value.isValid () )
                change (
                    [ & ]
                    {
                        doc.background = 4;
                        doc.custom     = value;
                    }
                );
        }
    );
    colors->addWidget ( color );
    panel->addLayout ( colors );
    QObject::connect (
        background,
        &QComboBox::currentIndexChanged,
        q,
        [ this ] ( int i )
        {
            change (
                [ & ]
                {
                    doc.background = i;
                }
            );
        }
    );
    panel->addStretch ();
}

QList<int> Collage::Editor::selection () const
{
    QList<int> result;
    for ( const auto row : list->selectionModel ()->selectedRows () )
        result << row.row ();
    std::sort ( result.begin (), result.end () );
    return result;
}
void Collage::Editor::select ( const QList<int>& selected )
{
    list->clearSelection ();
    for ( int i : selected )
        if ( auto item = list->item ( i ) )
            item->setSelected ( true );
    if ( !selected.isEmpty () )
        list->scrollToItem ( list->item ( selected.last () ) );
}
void Collage::Editor::refresh ( bool rebuild )
{
    QScopedValueRollback guard ( adjusting, true );
    layout = doc.arrange ();
    if ( rebuild )
    {
        list->clear ();
        for ( const auto& l : std::as_const ( doc.layers ) )
        {
            auto item = new QListWidgetItem ( l.thumb, l.name, list );
            item->setToolTip (
                QString ( "%1　%2 × %3" ).arg ( l.name ).arg ( l.image.width () ).arg ( l.image.height () )
            );
            item->setSizeHint ( QSize ( 158, 60 ) );
        }
    }
    count->setText ( QString ( "图片  %1" ).arg ( doc.layers.size () ) );
    modes->button ( doc.mode )->setChecked ( true );
    undo->setEnabled ( !past.isEmpty () );
    redo->setEnabled ( !future.isEmpty () );
    const auto sel = selection ();
    remove->setEnabled ( !sel.isEmpty () );
    up->setEnabled ( !sel.isEmpty () && sel.first () > 0 );
    down->setEnabled ( !sel.isEmpty () && sel.last () + 1 < list->count () );
    const auto size = layout.size;
    dimensions->setText (
        layout.valid () ? QString ( "%1 × %2 px" ).arg ( size.width () ).arg ( size.height () ) : ""
    );
    fixedW->setChecked ( doc.width > 0 );
    fixedH->setChecked ( doc.height > 0 );
    width->setEnabled ( doc.width > 0 );
    height->setEnabled ( doc.height > 0 );
    width->setValue ( doc.width ? doc.width : layout.valid () ? size.width () : 1280 );
    height->setValue ( doc.height ? doc.height : layout.valid () ? size.height () : 960 );
    lock->setEnabled ( doc.width && doc.height );
    lock->setChecked ( doc.linked );
    lock->setIcon ( glyph ( doc.linked ? Lock : Unlock, accent ) );
    flow->setVisible ( doc.mode != Free );
    autoGrid->setVisible ( doc.mode == Free );
    autoGrid->setEnabled ( !doc.layers.isEmpty () );
    if ( alignment->count () == 0 )
        alignment->addItems ( { "左对齐", "居中", "右对齐" } );
    alignment->setItemText ( 0, doc.mode == Down ? "左对齐" : "顶部对齐" );
    alignment->setItemText ( 2, doc.mode == Down ? "右对齐" : "底部对齐" );
    alignment->setCurrentIndex ( doc.alignment );
    separate->setChecked ( doc.gaps );
    spacing->setValue ( doc.gap );
    spacing->setVisible ( !doc.gaps );
    edges->setChecked ( doc.edges );
    margin->setVisible ( !doc.edges );
    individual->setVisible ( doc.edges );
    margin->setValue ( doc.padding.left () );
    sides[ 0 ]->setValue ( doc.padding.left () );
    sides[ 1 ]->setValue ( doc.padding.top () );
    sides[ 2 ]->setValue ( doc.padding.right () );
    sides[ 3 ]->setValue ( doc.padding.bottom () );
    background->setCurrentIndex ( doc.background );
    color->setIcon ( swatch ( doc.background ? doc.fill () : doc.custom ) );
    save->setEnabled ( layout.valid () );
    for ( auto b : { copy, edit, pin } )
        b->setEnabled ( layout.valid () && !layout.saveOnly () );
    if ( !layout.valid () && !doc.layers.isEmpty () )
        status->setText ( "画布放不下这些图片，请调整尺寸或间距。" );
    else if ( layout.saveOnly () )
        status->setText ( "边长超过 29,000 像素，仅支持保存。" );
    else if ( doc.mode == Free )
        status->setText ( "拖动移动，拖角缩放，按住 Ctrl 暂停吸附。" );
    else if ( doc.gaps )
        status->setText ( "点击间距输入数值，或拖动间距调整。" );
    else
        status->setText ( "拖入图片或按 Ctrl+V 粘贴，Alt+D 添加截图。" );
    preview->update ();
}

void Collage::Editor::remember ( const Document& before )
{
    past.append ( before );
    if ( past.size () > 32 )
        past.removeFirst ();
    future.clear ();
    dirty = true;
    undo->setEnabled ( true );
    redo->setEnabled ( false );
}
void Collage::Editor::step ( bool back )
{
    auto& source = back ? past : future;
    if ( source.isEmpty () )
        return;
    ( back ? future : past ).append ( doc );
    doc   = source.takeLast ();
    dirty = true;
    refresh ( true );
}
void Collage::Editor::append ( QList<Layer> images )
{
    if ( images.isEmpty () )
        return;
    remember ( doc );
    const int first  = doc.layers.size ();
    int       bottom = 0;
    if ( doc.mode == Free )
        for ( const auto& l : std::as_const ( doc.layers ) )
            bottom = qMax ( bottom, l.box.bottom () + 1 + doc.gap );
    for ( auto& l : images )
    {
        l.image.setDevicePixelRatio ( 1 );
        l.thumb =
            QIcon ( QPixmap::fromImage ( l.image.scaled ( 104, 88, Qt::KeepAspectRatio, Qt::SmoothTransformation ) ) );
        l.edge = edgeColor ( l.image );
        if ( l.name.isEmpty () )
            l.name = QString ( "图片 %1" ).arg ( doc.layers.size () + 1 );
        if ( doc.mode == Free )
        {
            l.box = QRect ( QPoint ( 0, bottom ), l.image.size () );
            bottom += l.image.height () + doc.gap;
        }
        doc.layers << std::move ( l );
    }
    if ( doc.mode == Free && first == 0 )
        doc.grid ();
    if ( first == 0 )
        preview->fit ();
    refresh ( true );
    select ( { int ( doc.layers.size () ) - 1 } );
}
void Collage::Editor::files ( const QStringList& paths )
{
    QList<Layer> batch;
    for ( const auto& path : paths )
    {
        Layer l;
        l.image = loadPicture ( path );
        if ( l.image.isNull () )
            continue;
        l.name = QFileInfo ( path ).fileName ();
        batch << std::move ( l );
    }
    const int skipped = paths.size () - batch.size ();
    append ( std::move ( batch ) );
    if ( skipped )
        status->setText ( QString ( "无法打开 %1 个文件。" ).arg ( skipped ) );
}
void Collage::Editor::receive ( const QMimeData* mime )
{
    if ( !mime )
        return;
    if ( mime->hasImage () )
    {
        const auto image = qvariant_cast<QImage> ( mime->imageData () );
        if ( !image.isNull () )
        {
            q->addImage ( image );
            return;
        }
    }
    QStringList paths;
    for ( const auto& url : mime->urls () )
        if ( url.isLocalFile () )
            paths << url.toLocalFile ();
    files ( paths );
}
void Collage::Editor::reorder ( int position )
{
    const auto selected = selection ();
    if ( selected.isEmpty () )
        return;
    remember ( doc );
    int          row = qBound ( 0, position, list->count () );
    QList<Layer> moving;
    for ( auto i = selected.crbegin (); i != selected.crend (); ++i )
    {
        moving.prepend ( doc.layers.takeAt ( *i ) );
        if ( *i < position )
            --row;
    }
    QList<int> next;
    for ( auto& layer : moving )
    {
        next << row;
        doc.layers.insert ( row++, std::move ( layer ) );
    }
    refresh ( true );
    select ( next );
}
void Collage::Editor::erase ()
{
    const auto selected = selection ();
    if ( selected.isEmpty () )
        return;
    remember ( doc );
    for ( auto i = selected.crbegin (); i != selected.crend (); ++i )
        doc.layers.removeAt ( *i );
    refresh ( true );
    if ( list->count () )
        select ( { qMin ( selected.first (), list->count () - 1 ) } );
}
void Collage::Editor::output ( Output request )
{
    auto image = doc.render ( layout );
    if ( image.isNull () )
    {
        status->setText ( "图片过大，请减小画布尺寸。" );
        return;
    }
    QPointer<Collage> owner ( q );
    emit              q->action ( request, std::move ( image ) );
    if ( owner && request == Output::Edit )
        owner->outputFinished ( request, true );
}

void Collage::Editor::align ( int method )
{
    auto active = selection ();
    if ( active.size () < 2 )
        return;
    QRect bounds;
    for ( int i : active )
        bounds = bounds.united ( doc.layers[ i ].box );
    remember ( doc );
    if ( method >= 6 )
    {
        const bool horizontal = method == 6;
        std::sort (
            active.begin (),
            active.end (),
            [ & ] ( int a, int b )
            {
                const auto& first  = doc.layers[ a ].box;
                const auto& second = doc.layers[ b ].box;
                return horizontal ? first.x () < second.x () : first.y () < second.y ();
            }
        );
        int space = horizontal ? bounds.width () : bounds.height ();
        for ( int i : active )
            space -= horizontal ? doc.layers[ i ].box.width () : doc.layers[ i ].box.height ();
        const qreal gap    = space / qreal ( active.size () - 1 );
        qreal       cursor = horizontal ? bounds.left () : bounds.top ();
        for ( int i : active )
        {
            auto& box = doc.layers[ i ].box;
            if ( horizontal )
                box.moveLeft ( qMax ( 0, qRound ( cursor ) ) );
            else
                box.moveTop ( qMax ( 0, qRound ( cursor ) ) );
            cursor += gap + ( horizontal ? box.width () : box.height () );
        }
    }
    else
    {
        for ( int i : active )
        {
            auto& box = doc.layers[ i ].box;
            switch ( method )
            {
            case 0:
                box.moveLeft ( bounds.left () );
                break;
            case 1:
                box.moveLeft ( bounds.left () + ( bounds.width () - box.width () ) / 2 );
                break;
            case 2:
                box.moveRight ( bounds.right () );
                break;
            case 3:
                box.moveTop ( bounds.top () );
                break;
            case 4:
                box.moveTop ( bounds.top () + ( bounds.height () - box.height () ) / 2 );
                break;
            case 5:
                box.moveBottom ( bounds.bottom () );
                break;
            }
        }
    }
    refresh ();
}

void Collage::Editor::Preview::paintEvent ( QPaintEvent* )
{
    QPainter p ( this );
    p.setRenderHint ( QPainter::Antialiasing );
    p.setPen ( Qt::NoPen );
    p.setBrush ( edit.dark ? QColor ( "#101317" ) : QColor ( "#e4ebef" ) );
    p.drawRoundedRect ( rect (), 12, 12 );
    const auto& plan = edit.layout;
    const auto& doc  = edit.doc;
    boxes.clear ();
    pills.clear ();
    if ( !plan.valid () )
    {
        edit.percent->setText ( "—" );
        if ( doc.layers.isEmpty () )
        {
            const auto center = rect ().center ();
            p.drawPixmap ( center.x () - 24, center.y () - 60, 48, 48, glyph ( Image, edit.accent ).pixmap ( 96 ) );
            p.setPen ( palette ().color ( QPalette::WindowText ) );
            p.drawText ( rect ().translated ( 0, 16 ), Qt::AlignCenter, "拖入、粘贴或添加图片" );
        }
        return;
    }
    const qreal factor = qMin ( ( width () - 52. ) / plan.size.width (), ( height () - 52. ) / plan.size.height () );
    scale              = zoom > 0 ? zoom : qMin ( 2., factor );
    const auto size    = QSizeF ( plan.size ) * scale;
    origin             = QPointF ( ( width () - size.width () ) / 2, ( height () - size.height () ) / 2 ) + pan;
    canvas             = QRectF ( origin, size );
    edit.percent->setText ( QString::number ( scale * 100, 'f', scale < .1 ? 1 : 0 ) + "%" );
    p.save ();
    p.setClipRect ( canvas );
    if ( plan.background.alpha () != 255 )
    {
        QPixmap pattern ( 18, 18 );
        pattern.fill ( edit.dark ? QColor ( "#333a41" ) : Qt::white );
        QPainter   checker ( &pattern );
        const auto tint = edit.dark ? QColor ( "#424950" ) : QColor ( "#edf1f3" );
        checker.fillRect ( 0, 0, 9, 9, tint );
        checker.fillRect ( 9, 9, 9, 9, tint );
        checker.end ();
        p.fillRect ( canvas, QBrush ( pattern ) );
    }
    p.fillRect ( canvas, plan.background );
    p.translate ( origin );
    p.scale ( scale, scale );
    doc.paint ( p, plan );
    for ( const auto& b : plan.boxes )
        boxes << p.transform ().mapRect ( QRectF ( b ) );
    p.restore ();
    const auto selected = edit.selection ();
    for ( int i : selected )
    {
        if ( i < 0 || i >= boxes.size () )
            continue;
        p.setPen ( QPen ( edit.accent, 1.7 ) );
        p.setBrush ( Qt::NoBrush );
        p.drawRect ( boxes[ i ] );
        if ( doc.mode == Free && selected.size () == 1 )
        {
            p.setBrush ( Qt::white );
            for (
                auto corner :
                { boxes[ i ].topLeft (), boxes[ i ].topRight (), boxes[ i ].bottomLeft (), boxes[ i ].bottomRight () }
            )
                p.drawRoundedRect ( QRectF ( corner - QPointF ( 4, 4 ), QSizeF ( 8, 8 ) ), 2, 2 );
        }
    }
    if ( doc.mode != Free && doc.gaps )
    {
        for ( int i = 0; i + 1 < boxes.size (); ++i )
        {
            auto center = canvas.center ();
            if ( doc.mode == Down )
                center.setY ( ( boxes[ i ].bottom () + boxes[ i + 1 ].top () ) / 2 );
            else
                center.setX ( ( boxes[ i ].right () + boxes[ i + 1 ].left () ) / 2 );
            QRectF pill ( 0, 0, 60, 25 );
            pill.moveCenter ( center );
            pills << pill;
            p.setPen ( Qt::NoPen );
            p.setBrush ( edit.accent );
            p.drawRoundedRect ( pill, 7, 7 );
            p.setPen ( Qt::white );
            p.drawText ( pill, Qt::AlignCenter, QString::number ( doc.space ( i ) ) + " px" );
        }
    }
    p.setPen ( QPen ( edit.accent, 1, Qt::DashLine ) );
    if ( guideX >= 0 )
        p.drawLine ( QPointF ( guideX, 0 ), QPointF ( guideX, height () ) );
    if ( guideY >= 0 )
        p.drawLine ( QPointF ( 0, guideY ), QPointF ( width (), guideY ) );
    if ( drag == SelectArea )
    {
        QColor fill = edit.accent;
        fill.setAlpha ( 42 );
        p.setBrush ( fill );
        p.drawRect ( selection );
    }
}
void Collage::Editor::Preview::magnify ( qreal factor, QPointF pivot )
{
    if ( !edit.layout.valid () )
        return;
    zoom              = qBound ( qMin ( scale, .02 ), scale * factor, 16. );
    const auto center = QRectF ( rect () ).center ();
    pan               = pivot - center - ( pivot - center - pan ) * ( zoom / scale );
    update ();
}
void Collage::Editor::Preview::wheelEvent ( QWheelEvent* e )
{
    magnify ( std::pow ( 1.2, e->angleDelta ().y () / 120. ), e->position () );
    e->accept ();
}
void Collage::Editor::Preview::mousePressEvent ( QMouseEvent* e )
{
    if ( !edit.layout.valid () || boxes.size () != edit.doc.layers.size () )
        return;
    setFocus ();
    press           = e->position ();
    initial         = edit.doc;
    pressedScale    = scale;
    pressedUnit     = scale * edit.layout.scale;
    changed         = false;
    index           = -1;
    oldPan          = pan;
    const bool free = edit.doc.mode == Free;
    if ( e->button () == Qt::MiddleButton )
    {
        drag = Pan;
        return;
    }
    if ( e->button () != Qt::LeftButton )
        return;
    for ( int i = 0; i < pills.size (); ++i )
    {
        if ( pills[ i ].contains ( press ) )
        {
            index = i;
            drag  = Spacing;
            return;
        }
    }
    const auto selected = edit.selection ();
    if ( free && selected.size () == 1 )
    {
        const auto b = boxes[ selected.first () ];
        for ( auto corner : { b.topLeft (), b.topRight (), b.bottomLeft (), b.bottomRight () } )
            if ( QLineF ( press, corner ).length () <= 9 )
            {
                index    = selected.first ();
                fromLeft = corner.x () == b.left ();
                fromTop  = corner.y () == b.top ();
                drag     = Resize;
                return;
            }
    }
    for ( int i = 0; i < boxes.size (); ++i )
    {
        if ( !boxes[ i ].contains ( press ) )
            continue;
        if ( e->modifiers () & Qt::ShiftModifier )
            edit.list->item ( i )->setSelected ( !selected.contains ( i ) );
        else if ( !selected.contains ( i ) )
            edit.select ( { i } );
        index = i;
        drag  = free && edit.list->item ( i )->isSelected () ? Move : Pan;
        return;
    }
    edit.list->clearSelection ();
    selection = QRectF ( press, press );
    drag      = free ? SelectArea : Pan;
}
void Collage::Editor::Preview::mouseMoveEvent ( QMouseEvent* e )
{
    const auto pos = e->position ();
    if ( drag == Idle )
    {
        auto cursor = Qt::ArrowCursor;
        for ( const auto& pill : std::as_const ( pills ) )
            if ( pill.contains ( pos ) )
                cursor = edit.doc.mode == Down ? Qt::SizeVerCursor : Qt::SizeHorCursor;
        if ( edit.doc.mode == Free )
        {
            for ( const auto& b : std::as_const ( boxes ) )
                if ( b.contains ( pos ) )
                    cursor = Qt::SizeAllCursor;
            const auto active = edit.selection ();
            if ( active.size () == 1 && active.first () < boxes.size () )
            {
                const auto rect = boxes[ active.first () ];
                if ( QLineF ( pos, rect.topLeft () ).length () < 9
                     || QLineF ( pos, rect.bottomRight () ).length () < 9 )
                    cursor = Qt::SizeFDiagCursor;
                if ( QLineF ( pos, rect.topRight () ).length () < 9
                     || QLineF ( pos, rect.bottomLeft () ).length () < 9 )
                    cursor = Qt::SizeBDiagCursor;
            }
        }
        setCursor ( cursor );
        return;
    }
    if ( drag == Pan )
    {
        pan = oldPan + pos - press;
        update ();
        return;
    }
    if ( drag == SelectArea )
    {
        selection = QRectF ( press, pos ).normalized ();
        QList<int> active;
        for ( int i = 0; i < boxes.size (); ++i )
            if ( selection.intersects ( boxes[ i ] ) )
                active << i;
        edit.select ( active );
        update ();
        return;
    }
    if ( initial.layers.size () != edit.doc.layers.size () || index < 0 || index >= initial.layers.size () )
        return;
    if ( !changed && ( pos - press ).manhattanLength () < 3 )
        return;
    changed             = true;
    auto&      doc      = edit.doc;
    const auto unit     = pressedUnit;
    auto       delta    = ( ( pos - press ) / unit ).toPoint ();
    const auto original = initial.layers[ index ].box;
    guideX = guideY = -1;
    if ( drag == Spacing )
    {
        const auto dist           = doc.mode == Down ? pos.y () - press.y () : pos.x () - press.x ();
        doc.layers[ index ].after = qBound ( 0, initial.space ( index ) + qRound ( dist / pressedScale ), 8192 );
    }
    else if ( drag == Resize )
    {
        auto&      box = doc.layers[ index ].box;
        const auto sx  = ( fromLeft ? -delta.x () : delta.x () ) / qreal ( original.width () );
        const auto sy  = ( fromTop ? -delta.y () : delta.y () ) / qreal ( original.height () );
        const auto f   = qBound ( 0.001, 1. + ( qAbs ( sx ) > qAbs ( sy ) ? sx : sy ), 64. );
        box            = QRect ( original.topLeft (), ( original.size () * f ).expandedTo ( QSize ( 1, 1 ) ) );
        if ( fromLeft )
            box.moveLeft ( qMax ( 0, original.right () - box.width () + 1 ) );
        if ( fromTop )
            box.moveTop ( qMax ( 0, original.bottom () - box.height () + 1 ) );
    }
    else if ( drag == Move )
    {
        const auto selected = edit.selection ();
        QRect      group;
        for ( int i : selected )
            group = group.united ( initial.layers[ i ].box );
        if ( !( e->modifiers () & Qt::ControlModifier ) )
        {
            const auto snap = [ & ] ( bool horizontal, int movement, qreal& guide )
            {
                auto edges = [ horizontal ] ( QRect box )
                {
                    const int a    = horizontal ? box.x () : box.y ();
                    const int span = horizontal ? box.width () : box.height ();
                    return std::array<int, 3>{ a, a + span / 2, a + span };
                };
                int   shift = 0;
                qreal best  = 6;
                for ( int i = 0; i < initial.layers.size (); ++i )
                {
                    if ( selected.contains ( i ) )
                        continue;
                    for ( int edge : edges ( group ) )
                        for ( int target : edges ( initial.layers[ i ].box ) )
                        {
                            const int  difference = target - ( edge + movement );
                            const auto distance   = qAbs ( difference * unit );
                            if ( distance >= best )
                                continue;
                            best             = distance;
                            shift            = difference;
                            const auto start = initial.layers[ i ].box.topLeft ();
                            guide            = horizontal ? boxes[ i ].left () + ( target - start.x () ) * unit
                                                          : boxes[ i ].top () + ( target - start.y () ) * unit;
                        }
                }
                return movement + shift;
            };
            delta.setX ( snap ( true, delta.x (), guideX ) );
            delta.setY ( snap ( false, delta.y (), guideY ) );
        }
        delta.setX ( qMax ( delta.x (), -group.x () ) );
        delta.setY ( qMax ( delta.y (), -group.y () ) );
        for ( int i : selected )
            doc.layers[ i ].box = initial.layers[ i ].box.translated ( delta );
    }
    edit.layout = doc.arrange ();
    update ();
}
void Collage::Editor::Preview::mouseReleaseEvent ( QMouseEvent* )
{
    const auto adjustGap = drag == Spacing && !changed && index >= 0 && index + 1 < edit.doc.layers.size ();
    drag                 = Idle;
    guideX = guideY = -1;
    if ( adjustGap )
    {
        bool      ok = false;
        const int value =
            QInputDialog::getInt ( this, "图片间距", "间距（像素）", initial.space ( index ), 0, 8192, 1, &ok );
        if ( ok )
        {
            edit.doc.layers[ index ].after = value;
            changed                        = true;
        }
    }
    if ( changed )
    {
        edit.remember ( initial );
        edit.refresh ();
    }
    initial = {};
    changed = false;
    update ();
}
void Collage::Editor::Preview::contextMenuEvent ( QContextMenuEvent* e )
{
    const auto selected = edit.selection ();
    if ( edit.doc.mode != Free || selected.isEmpty () )
        return;
    QMenu menu ( this );
    menu.addAction (
        "置于顶层",
        [ this ]
        {
            edit.reorder ( 0 );
        }
    );
    menu.addAction (
        "置于底层",
        [ this ]
        {
            edit.reorder ( edit.list->count () );
        }
    );
    if ( selected.size () > 1 )
    {
        menu.addSeparator ();
        int mode = 0;
        for (
            auto text : { "左对齐", "水平居中", "右对齐", "顶部对齐", "垂直居中", "底部对齐", "水平分布", "垂直分布" }
        )
        {
            menu.addAction (
                text,
                [ this, mode ]
                {
                    edit.align ( mode );
                }
            );
            ++mode;
        }
    }
    menu.addSeparator ();
    menu.addAction (
        "移除",
        [ this ]
        {
            edit.erase ();
        }
    );
    menu.exec ( e->globalPos () );
}

Collage::Collage ( QWidget* parent )
    : QDialog ( parent )
    , editor ( std::make_unique<Editor> ( this ) )
{
}
Collage::~Collage () = default;

void Collage::addImage ( QImage image, QString name )
{
    if ( image.isNull () )
        return;
    Layer layer;
    layer.image = std::move ( image );
    layer.name  = std::move ( name );
    editor->append ( { std::move ( layer ) } );
}
void Collage::dragEnterEvent ( QDragEnterEvent* event )
{
    if ( event->mimeData ()->hasImage () || event->mimeData ()->hasUrls () )
    {
        event->setDropAction ( Qt::CopyAction );
        event->accept ();
    }
}
void Collage::dropEvent ( QDropEvent* event )
{
    editor->receive ( event->mimeData () );
    event->setDropAction ( Qt::CopyAction );
    event->accept ();
}
void Collage::outputFinished ( Output request, bool success )
{
    if ( !success )
        return;
    editor->dirty = false;
    if ( request == Output::Edit || ( request == Output::Save && editor->afterSave->isChecked () )
         || ( request == Output::Copy && editor->afterCopy->isChecked () ) )
        close ();
}
void Collage::reject ()
{
    if ( editor->dirty && !editor->doc.layers.isEmpty () )
    {
        QMessageBox confirm (
            QMessageBox::Question,
            "关闭拼图",
            "拼图尚未输出，确定要关闭吗？",
            QMessageBox::Discard | QMessageBox::Cancel,
            this
        );
        confirm.button ( QMessageBox::Discard )->setText ( "放弃拼图" );
        confirm.setDefaultButton ( QMessageBox::Cancel );
        if ( confirm.exec () != QMessageBox::Discard )
            return;
    }
    QDialog::reject ();
}
