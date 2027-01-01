// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "studio.h"
#include "ui.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileIconProvider>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>
#include <QScreen>
#include <QUrl>

namespace
{
constexpr int rowHeight = 46, margin = 7, summary = 30, scale = 2;

QString sizeText ( qint64 size )
{
    static const QStringList units{ "B", "KB", "MB", "GB", "TB", "PB" };
    double                   value = size;
    int                      unit  = 0;
    while ( value >= 1024 && unit + 1 < units.size () )
    {
        value /= 1024;
        ++unit;
    }
    return QString::number ( value, 'f', 2 ) + " " + units[ unit ];
}

QImage renderFiles ( const QStringList& files, QScreen* screen, QFont font )
{
    const auto area    = screen->availableGeometry ().size () / 3 - QSize ( 6, 6 );
    const int  width   = qBound ( 170, area.width (), 406 );
    const int  height  = qMax ( area.height (), 2 * margin + rowHeight + summary );
    const bool more    = files.size () * rowHeight + 2 * margin > height;
    const int  visible = qMin<int> ( files.size (), ( height - 2 * margin - ( more ? summary : 0 ) ) / rowHeight );
    const auto size    = QSize ( width, visible * rowHeight + 2 * margin + ( more ? summary : 0 ) );
    QImage     card ( size * scale, QImage::Format_ARGB32_Premultiplied );
    if ( card.isNull () )
        return {};
    const bool dark      = qApp->palette ().color ( QPalette::Window ).lightness () < 128;
    const auto secondary = QColor ( dark ? "#a6b6c6" : "#5c7083" );
    card.fill ( QColor ( dark ? "#20252b" : "#ffffff" ) );
    QPainter p ( &card );
    p.scale ( scale, scale );
    p.setRenderHints ( QPainter::Antialiasing | QPainter::SmoothPixmapTransform );
    font.setPixelSize ( 14 );
    auto small = font;
    small.setPixelSize ( 12 );
    QFileIconProvider icons;
    icons.setOptions ( QFileIconProvider::DontUseCustomDirectoryIcons );
    for ( int i = 0; i < visible; ++i )
    {
        const QFileInfo info ( files[ i ] );
        const int       top    = margin + i * rowHeight;
        const bool      exists = info.exists ();
        auto            name   = info.fileName ();
        if ( name.isEmpty () )
            name = QDir::toNativeSeparators ( info.absoluteFilePath () );
        auto icon = exists ? icons.icon ( info ) : icons.icon ( QFileIconProvider::File );
        if ( icon.isNull () )
            icon = glyph ( info.isDir () ? Open : Image, secondary );
        p.drawPixmap ( QRect ( margin + 9, top + 10, 26, 26 ), icon.pixmap ( 26 * scale ) );
        if ( i )
        {
            p.setPen ( QColor ( dark ? "#343b43" : "#e9eef2" ) );
            p.drawLine ( 52, top, width - margin - 8, top );
        }
        auto value = exists ? sizeText ( info.isDir () ? 0 : info.size () ) : QString ( "已失效" );
        p.setFont ( small );
        p.setPen ( exists ? secondary : QColor ( dark ? "#f2b3a9" : "#b44436" ) );
        const int   space   = p.fontMetrics ().horizontalAdvance ( value );
        const bool  compact = width < 240;
        const QRect amount =
            compact ? QRect ( 50, top + 24, width - 62, 18 ) : QRect ( width - space - 16, top, space + 1, rowHeight );
        p.drawText ( amount, Qt::AlignVCenter | ( compact ? Qt::AlignLeft : Qt::AlignRight ), value );
        p.setFont ( font );
        p.setPen ( exists ? QColor ( dark ? "#eff3f6" : "#172e40" ) : secondary );
        const QRect label =
            compact ? QRect ( 50, top + 3, width - 62, 21 ) : QRect ( 52, top, width - space - 82, rowHeight );
        p.drawText (
            label,
            Qt::AlignVCenter | Qt::AlignLeft,
            p.fontMetrics ().elidedText ( name, Qt::ElideMiddle, label.width () )
        );
    }
    if ( more )
    {
        p.setFont ( small );
        p.setPen ( secondary );
        p.drawText (
            QRect ( margin, margin + visible * rowHeight, width - 2 * margin, summary ),
            Qt::AlignCenter,
            QString ( "… 共 %1 项" ).arg ( files.size () )
        );
    }
    return card;
}
} // namespace

bool Studio::pinFiles ( const QStringList& paths, bool editSingle )
{
    QStringList local;
    for ( const auto& path : paths )
        if ( QDir::isAbsolutePath ( path ) && !path.startsWith ( ':' ) )
            local << QDir::cleanPath ( path );
    if ( local.isEmpty () )
        return false;
    if ( local.size () == 1 && QFileInfo ( local.first () ).isFile () )
    {
        const auto& path = local.first ();
        if ( tryAnimation ( path ) )
            return true;
        if ( auto frame = loadPicture ( path ); !frame.isNull () )
        {
            if ( editSingle )
                editor ( frame, true );
            else
                pin ( frame );
            return true;
        }
    }
    // Build the list before showing the pin. Its stored image contains names and sizes, never full paths.
    QImage seed ( 1, 1, QImage::Format_ARGB32 );
    seed.fill ( Qt::transparent );
    auto window = pin ( seed, {}, {}, false );
    if ( !window )
        return false;
    window->setFiles ( local );
    window->show ();
    return true;
}

void PinWindow::setFiles ( const QStringList& paths )
{
    // A file link must not survive on a redacted image, annotation layer, note or animation.
    if ( paths.isEmpty () || animation || stream || pinCanvas || !words.isEmpty () || !note.isEmpty ()
         || !html.isEmpty () || !layers.base.isNull () || !layers.marks.isEmpty () || !layers.clip.isEmpty ()
         || layers.hidden )
        return;
    for ( const auto& path : paths )
        if ( !QDir::isAbsolutePath ( path ) || path.startsWith ( ':' ) )
            return;
    auto card = renderFiles ( paths, screen (), font () );
    if ( card.isNull () )
        return;
    const bool rebuild = isFilePin ();
    files              = paths;
    image              = std::move ( card );
    setWindowTitle ( title.isEmpty () ? "AstraShot · 文件贴图" : title + " · AstraShot" );
    setMouseTracking ( true );
    hoveredFile = -1;
    thumbnail   = false;
    tools->hide ();
    const auto limit = screen ()->availableGeometry ().size () / 3 - QSize ( 6, 6 );
    setZoom (
        rebuild ? zoom
                : qMin (
                      1. / scale,
                      qMin ( qreal ( limit.width () ) / image.width (), qreal ( limit.height () ) / image.height () )
                  )
    );
    emit statusChanged ();
}

int PinWindow::fileAt ( QPointF point ) const
{
    if ( !contentRect ().contains ( point ) || !imageRect ().contains ( point ) )
        return -1;
    const auto y       = ( point.y () - imageRect ().top () ) / ( zoomLevel () * scale ) - margin;
    const int  visible = ( image.height () / scale - 2 * margin ) / rowHeight;
    return y >= 0 && y < visible * rowHeight ? int ( y / rowHeight ) : -1;
}

void PinWindow::drawFileHover ( QPainter& p ) const
{
    if ( hoveredFile < 0 )
        return;
    p.save ();
    p.translate ( imageRect ().topLeft () );
    p.scale ( zoomLevel () * scale, zoomLevel () * scale );
    p.setPen ( Qt::NoPen );
    p.setBrush ( QColor ( 15, 176, 152, 28 ) );
    p.drawRoundedRect (
        QRect ( margin, margin + hoveredFile * rowHeight, image.width () / scale - 2 * margin, rowHeight ),
        8,
        8
    );
    p.restore ();
}

void PinWindow::openFile ( int index, bool locate )
{
    if ( index < 0 || index >= files.size () )
        return;
    const auto path = files[ index ];
    if ( !QFileInfo::exists ( path ) )
    {
        setFiles ( files );
        return hint ( "找不到文件，可能已移动或删除。" );
    }
    if ( locate )
        emit locateFileRequested ( path );
    else if ( !QDesktopServices::openUrl ( QUrl::fromLocalFile ( path ) ) )
        hint ( "无法打开文件。" );
}

void PinWindow::copyFiles ( int index, bool pathsOnly )
{
    if ( index >= files.size () )
        return;
    auto selection = index < 0 ? files : QStringList{ files[ index ] };
    if ( pathsOnly )
    {
        for ( auto& path : selection )
            path = QDir::toNativeSeparators ( path );
        qApp->clipboard ()->setText ( selection.join ( '\n' ) );
        return hint ( "已复制文件路径" );
    }
    QList<QUrl> urls;
    for ( const auto& path : selection )
    {
        if ( !QFileInfo::exists ( path ) )
        {
            setFiles ( files );
            return hint ( "有文件已移动或删除，剪贴板未更改。" );
        }
        urls << QUrl::fromLocalFile ( path );
    }
    auto mime = new QMimeData;
    mime->setUrls ( urls );
    qApp->clipboard ()->setMimeData ( mime );
    hint ( QString ( "已复制 %1 项" ).arg ( urls.size () ) );
}

bool PinWindow::handleFileKey ( QKeyEvent* event )
{
    const auto key  = event->key ();
    const auto mods = event->modifiers ();
    if ( event->matches ( QKeySequence::Copy ) )
        copyFiles ( -1, false );
    else if ( key == Qt::Key_C && mods == ( Qt::ControlModifier | Qt::ShiftModifier ) )
        copyFiles ( -1, true );
    else if (
        key == Qt::Key_Escape || key == Qt::Key_L || key == Qt::Key_T || key == Qt::Key_G || key == Qt::Key_F2
        || key == Qt::Key_V || key == Qt::Key_Y || ( key >= Qt::Key_Left && key <= Qt::Key_Down )
        || ( key == Qt::Key_D && mods == Qt::ControlModifier ) || ( key == Qt::Key_B && !mods )
        || ( key == Qt::Key_A && mods == Qt::ShiftModifier ) || ( key == Qt::Key_3 && mods == Qt::ControlModifier )
        || ( key == Qt::Key_P && mods == ( Qt::ControlModifier | Qt::ShiftModifier ) )
    )
        return false;
    return true;
}

void PinWindow::fileMenu ( QPoint global )
{
    const int  row  = fileAt ( mapFromGlobal ( global ) );
    const bool many = files.size () > 1;
    QMenu      popup ( this );
    if ( row >= 0 )
    {
        const auto available = QFileInfo::exists ( files[ row ] );
        popup
            .addAction (
                glyph ( Open ),
                "打开",
                [ this, row ]
                {
                    openFile ( row, false );
                }
            )
            ->setEnabled ( available );
        popup.addSeparator ();
        popup
            .addAction (
                glyph ( Copy ),
                many ? "复制此文件" : "复制文件",
                [ this, row ]
                {
                    copyFiles ( row, false );
                }
            )
            ->setEnabled ( available );
    }
    if ( many || row < 0 )
        popup.addAction (
            "复制所有文件\tCtrl+C",
            [ this ]
            {
                copyFiles ( -1, false );
            }
        );
    if ( row >= 0 )
        popup.addAction (
            glyph ( Text ),
            many ? "复制此文件路径" : "复制文件路径",
            [ this, row ]
            {
                copyFiles ( row, true );
            }
        );
    if ( many || row < 0 )
        popup.addAction (
            "复制所有文件路径\tCtrl+Shift+C",
            [ this ]
            {
                copyFiles ( -1, true );
            }
        );
    if ( row >= 0 )
    {
        popup.addSeparator ();
        popup
            .addAction (
                glyph ( Focus ),
                "在资源管理器中查看",
                [ this, row ]
                {
                    openFile ( row, true );
                }
            )
            ->setEnabled ( QFileInfo::exists ( files[ row ] ) );
    }
    popup.addSeparator ();
    popup.addAction (
        glyph ( Palette, border ),
        "移动或管理分组",
        [ this ]
        {
            emit groups ();
        }
    );
    auto top = popup.addAction (
        "窗口置顶\tT",
        [ this ]
        {
            pinTop ();
        }
    );
    top->setCheckable ( true );
    top->setChecked ( windowFlags ().testFlag ( Qt::WindowStaysOnTopHint ) );
    popup.addAction (
        glyph ( isLocked () ? Unlock : Lock ),
        isLocked () ? "解锁\tL" : "锁定\tL",
        [ this ]
        {
            toggle ();
        }
    );
    popup.addAction ( glyph ( Close ), "关闭\tEsc", this, &QWidget::close )->setEnabled ( !isLocked () );
    popup.exec ( global );
}
