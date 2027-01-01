// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "history_gallery.h"

#include "icons.h"
#include "theme.h"
#include "ui.h"

#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QImageReader>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QResizeEvent>
#include <QVBoxLayout>

namespace
{
class EmptyHistory final : public QWidget
{
public:
    EmptyHistory ()
    {
        setFixedSize ( 104, 80 );
    }

protected:
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter painter ( this );
        painter.setRenderHint ( QPainter::Antialiasing );
        const auto& t = Theme::tokens ();
        painter.setPen ( Qt::NoPen );
        painter.setBrush ( t.accentSoft );
        painter.translate ( 46, 36 );
        painter.rotate ( -12 );
        painter.drawRoundedRect ( QRectF ( -32, -24, 64, 48 ), 9, 9 );
        painter.resetTransform ();
        painter.setPen ( QPen ( t.accentInk, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
        painter.setBrush ( t.cardBg );
        painter.drawRoundedRect ( QRectF ( 25, 19, 62, 46 ), 8, 8 );
        painter.drawEllipse ( QPointF ( 44, 34 ), 4, 4 );
        painter.setBrush ( t.accentSoft );
        painter.drawPolygon ( QPolygonF{ { 34, 55 }, { 45, 44 }, { 52, 50 }, { 65, 36 }, { 78, 55 } } );
    }
};

QPixmap roundedThumb ( const QString& path, const QSize& box, qreal dpr )
{
    QImageReader reader ( path );
    reader.setAutoTransform ( true );
    const QSize orig   = reader.size ();
    const QSize target = orig.isValid () ? orig.scaled ( box * dpr, Qt::KeepAspectRatio ) : box * dpr;
    if ( !target.isEmpty () )
        reader.setScaledSize ( target );
    const QImage img = reader.read ();

    QPixmap out ( box * dpr );
    out.fill ( Qt::transparent );
    out.setDevicePixelRatio ( dpr );
    QPainter p ( &out );
    p.setRenderHints ( QPainter::Antialiasing | QPainter::SmoothPixmapTransform );
    QPainterPath clip;
    clip.addRoundedRect ( QRectF ( QPointF ( 0, 0 ), box ), 6, 6 );
    p.setClipPath ( clip );
    p.fillRect ( QRectF ( QPointF ( 0, 0 ), box ), Theme::tokens ().surfaceBg );
    if ( !img.isNull () )
    {
        const QSizeF draw = QSizeF ( img.size () ).scaled ( box, Qt::KeepAspectRatio );
        const QRectF dst (
            ( box.width () - draw.width () ) / 2.0,
            ( box.height () - draw.height () ) / 2.0,
            draw.width (),
            draw.height ()
        );
        p.drawImage ( dst, img );
    }
    p.end ();
    return out;
}
} // namespace

QWidget* HistoryGallery::artwork ()
{
    return new EmptyHistory;
}

HistoryGallery::HistoryGallery ( QWidget* parent )
    : QDialog ( parent )
{
    setWindowTitle ( "AstraShot · 截图历史" );
    setObjectName ( "home" );
    resize ( 820, 560 );
    setMinimumSize ( 620, 420 );

    auto* root = new QVBoxLayout ( this );
    root->setContentsMargins ( 22, 18, 22, 18 );
    root->setSpacing ( 12 );

    auto* header = new QHBoxLayout;
    header->setSpacing ( 8 );
    auto* iconLbl = new QLabel ( this );
    iconLbl->setPixmap ( Icons::pixmap ( History, { 24, 24 }, devicePixelRatioF (), Theme::tokens ().accentInk ) );
    header->addWidget ( iconLbl );
    header->addWidget ( label ( "截图历史", "pageTitle" ) );
    countLabel = label ( "0 张", "shotCount" );
    header->addWidget ( countLabel, 0, Qt::AlignVCenter );
    header->addStretch ();

    auto* captureBtn = button (
        "截图",
        Focus,
        "primary",
        [ this ]
        {
            emit captureRequested ();
        }
    );
    captureBtn->setFixedHeight ( 34 );
    header->addWidget ( captureBtn );

    clearBtn = button (
        "清空",
        Trash,
        "dangerSoft",
        [ this ]
        {
            if ( QMessageBox::question ( this, "清空历史", "删除全部本地截图历史？已另存的文件会保留。" )
                 == QMessageBox::Yes )
                emit clearAllRequested ();
        }
    );
    clearBtn->setFixedHeight ( 34 );
    header->addWidget ( clearBtn );
    root->addLayout ( header );

    auto* scroll = new QScrollArea ( this );
    scroll->setWidgetResizable ( true );
    gridHost = new QWidget ( scroll );
    grid     = new QGridLayout ( gridHost );
    grid->setContentsMargins ( 2, 2, 2, 2 );
    grid->setSpacing ( 10 );
    grid->setAlignment ( Qt::AlignTop | Qt::AlignLeft );
    scroll->setWidget ( gridHost );
    root->addWidget ( scroll, 1 );
}

void HistoryGallery::resizeEvent ( QResizeEvent* event )
{
    QDialog::resizeEvent ( event );
    arrange ();
}

void HistoryGallery::arrange ()
{
    if ( !columns )
        return;
    // Match the card width and spacing while reserving room for the scrollbar.
    const int next = qMax ( 1, ( width () - 44 - 12 + 10 ) / ( 244 + 10 ) );
    if ( columns == next )
        return;
    columns = next;
    for ( int i = 0, n = grid->count (); i < n; ++i )
        grid->addItem ( grid->takeAt ( 0 ), i / columns, i % columns );
}

void HistoryGallery::reload ( const QStringList& files )
{
    columns = 0;
    while ( auto* item = grid->takeAt ( 0 ) )
    {
        if ( auto* w = item->widget () )
        {
            w->hide ();
            w->deleteLater ();
        }
        delete item;
    }

    countLabel->setText ( QString ( "%1 张" ).arg ( files.size () ) );
    clearBtn->setEnabled ( !files.isEmpty () );

    if ( files.isEmpty () )
    {
        grid->setAlignment ( Qt::Alignment () );
        grid->setColumnStretch ( 0, 1 );
        grid->setRowStretch ( 0, 1 );
        auto* empty = new QFrame ( gridHost );
        empty->setObjectName ( "settingsCard" );
        empty->setSizePolicy ( QSizePolicy::Expanding, QSizePolicy::Expanding );
        auto* col = new QVBoxLayout ( empty );
        col->setAlignment ( Qt::AlignCenter );
        col->setSpacing ( 8 );
        col->addWidget ( artwork (), 0, Qt::AlignCenter );
        auto* t = label ( "暂无截图历史", "subheading" );
        t->setAlignment ( Qt::AlignCenter );
        col->addWidget ( t );
        auto* s = label ( "复制、保存或贴出的截图会保存在这里", "muted" );
        s->setAlignment ( Qt::AlignCenter );
        col->addWidget ( s );
        grid->addWidget ( empty, 0, 0 );
        return;
    }

    grid->setAlignment ( Qt::AlignTop | Qt::AlignLeft );
    grid->setColumnStretch ( 0, 0 );
    grid->setRowStretch ( 0, 0 );

    columns = 1;
    arrange ();
    const qreal dpr  = devicePixelRatioF ();
    for ( int i = 0; i < files.size (); ++i )
    {
        const QString   path = files[ i ];
        const QFileInfo info ( path );
        auto*           card = new QFrame ( gridHost );
        card->setObjectName ( "settingsCard" );
        card->setFixedWidth ( 244 );
        auto* v = new QVBoxLayout ( card );
        v->setContentsMargins ( 8, 8, 8, 8 );
        v->setSpacing ( 6 );

        auto* thumb = new QPushButton ( card );
        thumb->setObjectName ( "icon" );
        thumb->setFixedSize ( 228, 134 );
        thumb->setIcon ( QIcon ( roundedThumb ( path, { 228, 134 }, dpr ) ) );
        thumb->setIconSize ( { 228, 134 } );
        thumb->setCursor ( Qt::PointingHandCursor );
        thumb->setToolTip ( "点击编辑标注" );
        thumb->setAccessibleName ( "编辑截图" );
        connect (
            thumb,
            &QPushButton::clicked,
            this,
            [ this, path ]
            {
                emit openFileRequested ( path );
            }
        );
        v->addWidget ( thumb );

        QImageReader r ( path );
        const QSize  sz   = r.size ();
        auto*        meta = new QLabel (
            QString ( "%1 · %2×%3" )
                .arg ( info.lastModified ().toString ( "MM-dd HH:mm" ) )
                .arg ( sz.isValid () ? sz.width () : 0 )
                .arg ( sz.isValid () ? sz.height () : 0 ),
            card
        );
        meta->setObjectName ( "hint" );
        v->addWidget ( meta );

        auto* ops = new QHBoxLayout;
        ops->setSpacing ( 4 );
        auto* copyBtn = actionButton (
            Copy,
            "复制",
            [ this, path ]
            {
                emit copyFileRequested ( path );
            }
        );
        auto* pinBtn = actionButton (
            Pin,
            "贴图",
            [ this, path ]
            {
                emit pinFileRequested ( path );
            }
        );
        auto* editBtn = actionButton (
            Pen,
            "标注",
            [ this, path ]
            {
                emit openFileRequested ( path );
            }
        );
        auto* delBtn = actionButton (
            Trash,
            "移除",
            [ this, path ]
            {
                emit removeFileRequested ( path );
            }
        );
        for ( auto* b : { copyBtn, pinBtn, editBtn, delBtn } )
            b->setFocusPolicy ( Qt::StrongFocus );
        ops->addWidget ( copyBtn );
        ops->addWidget ( pinBtn );
        ops->addWidget ( editBtn );
        ops->addStretch ();
        ops->addWidget ( delBtn );
        v->addLayout ( ops );

        grid->addWidget ( card, i / columns, i % columns );
    }
}
