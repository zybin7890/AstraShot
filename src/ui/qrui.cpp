#include "qrui.h"

#include "canvas.h"
#include "theme.h"
#include "ui.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QStyle>
#include <QtConcurrentRun>
#include <QTextBrowser>
#include <QToolTip>
#include <QUrl>
#include <utility>
#ifdef Q_OS_LINUX
#include <QtGui/qguiapplication_platform.h>
#include <memory>
#include <wayland-client.h>
#endif

namespace
{
// Preserve the original payload for copying. Only promote a single web address.
QUrl webAddress ( QString text )
{
    static const QRegularExpression ends ( R"(^[\s\x{FEFF}\x{200B}]+|[\s\x{FEFF}\x{200B}]+$)" );
    static const QRegularExpression unsafe ( R"([\x00-\x1f\x7f\\\x{202A}-\x{202E}\x{2066}-\x{2069}])" );
    text.remove ( ends );
    if ( text.isEmpty () || text.contains ( unsafe ) )
        return {};
    const bool explicitScheme =
        text.startsWith ( "https://", Qt::CaseInsensitive ) || text.startsWith ( "http://", Qt::CaseInsensitive );
    if ( !explicitScheme )
        text.prepend ( text.startsWith ( "//" ) ? "https:" : "https://" );
    const QUrl    result ( text, QUrl::StrictMode );
    const QString host = result.host ();
    if ( !result.isValid () || host.isEmpty () || result.authority ().contains ( '@' )
         || ( result.scheme () != "https" && result.scheme () != "http" ) )
        return {};
    if ( !explicitScheme && ( !host.contains ( '.' ) || host.endsWith ( '.' ) ) )
        return {};
    return result;
}

bool openWeb ( const QUrl& url, QWidget* owner, QDialog* dialog = nullptr )
{
    if ( url.isEmpty () )
        return false;
    QPointer<Canvas>  canvas = qobject_cast<Canvas*> ( owner );
    QPointer<QDialog> sheet  = dialog;
    auto finish = [ canvas, sheet ]
    {
        if ( sheet )
            sheet->accept ();
        if ( canvas )
            canvas->finishWebLink ();
    };
#ifdef Q_OS_LINUX
    if ( auto* wayland = qApp->nativeInterface<QNativeInterface::QWaylandApplication> () )
    {
        // Qt requests an activation token from the focused shell surface.
        // Keep that surface alive through the compositor's reply. A queued
        // close alone can run before the Wayland server sees the request.
        if ( !QDesktopServices::openUrl ( url ) )
            return false;
        if ( auto* sync = wl_display_sync ( wayland->display () ) )
        {
            using Finish = decltype ( finish );
            static const wl_callback_listener listener{
                [] ( void* data, wl_callback* reply, uint32_t )
                {
                    std::unique_ptr<Finish> done ( static_cast<Finish*> ( data ) );
                    wl_callback_destroy ( reply );
                    ( *done ) ();
                }
            };
            wl_callback_add_listener ( sync, &listener, new Finish ( finish ) );
        }
        else
            finish ();
        return true;
    }
#endif
    // On Windows, unmap the topmost surfaces before opening the browser so
    // that closing a modal cannot reactivate its owner over the new window.
    if ( sheet )
        sheet->hide ();
    if ( canvas )
        canvas->hide ();
    if ( !QDesktopServices::openUrl ( url ) )
    {
        if ( canvas )
            canvas->show ();
        if ( sheet )
            sheet->show ();
        return false;
    }
    finish ();
    return true;
}

class QrChoice final : public QComboBox
{
protected:
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        p.setRenderHint ( QPainter::Antialiasing );
        const QColor ink    = Theme::tokens ().textPrimary;
        const bool   active = underMouse () || hasFocus ();
        p.setBrush ( active ? Theme::tokens ().hoverBg : Theme::tokens ().inputBg );
        p.setPen ( QPen ( active ? Theme::accentColor () : Theme::tokens ().borderStrong, 1 ) );
        p.drawRoundedRect ( QRectF ( rect () ).adjusted ( .5, .5, -.5, -.5 ), 8, 8 );
        p.setPen ( ink );
        p.drawText ( rect ().adjusted ( 10, 0, -30, 0 ), Qt::AlignCenter, currentText () );
        p.translate ( width () - 17, height () / 2. );
        p.setPen ( QPen ( ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
        p.drawPolyline ( QPolygonF{ { -4, -2 }, { 0, 2 }, { 4, -2 } } );
    }
};

QIcon webLinkIcon ( QColor ink )
{
    QPixmap image ( 88, 88 );
    image.fill ( Qt::transparent );
    QPainter p ( &image );
    p.scale ( 4, 4 );
    p.setRenderHint ( QPainter::Antialiasing );
    p.setPen ( QPen ( ink, 1.65, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
    QPainterPath outline;
    outline.moveTo ( 9, 5 );
    outline.lineTo ( 5, 5 );
    outline.quadTo ( 3, 5, 3, 7 );
    outline.lineTo ( 3, 17 );
    outline.quadTo ( 3, 19, 5, 19 );
    outline.lineTo ( 15, 19 );
    outline.quadTo ( 17, 19, 17, 17 );
    outline.lineTo ( 17, 13 );
    p.drawPath ( outline );
    p.drawPolyline ( QPolygonF{ { 13, 3 }, { 19, 3 }, { 19, 9 } } );
    p.drawLine ( 10, 12, 19, 3 );
    return QIcon ( image );
}

class QrResults final : public QDialog
{
public:
    QrResults ( QWidget* parent, QImage frame, QList<QrCode> found )
        : QDialog ( parent )
        , image ( std::move ( frame ) )
    {
        setAttribute ( Qt::WA_DeleteOnClose );
        setWindowTitle ( "AstraShot · 二维码" );
        setWindowModality ( Qt::WindowModal );
        setMinimumSize ( 390, 220 );
        resize ( 474, 254 );
        auto layout = new QVBoxLayout ( this );
        layout->setContentsMargins ( 20, 18, 20, 18 );
        layout->setSpacing ( 16 );
        auto heading = new QHBoxLayout;
        heading->setSpacing ( 12 );
        preview = label ( "", "qrPreview" );
        preview->setFixedSize ( 54, 54 );
        preview->setAlignment ( Qt::AlignCenter );
        preview->setPixmap ( Icons::pixmap ( QrScan, { 30, 30 }, devicePixelRatioF (), Theme::tokens ().accentInk ) );
        heading->addWidget ( preview );
        auto text = new QVBoxLayout;
        text->setSpacing ( 4 );
        text->setAlignment ( Qt::AlignVCenter );
        title = label ( "正在识别二维码…", "subheading" );
        hint  = label ( "本机识别", "muted" );
        text->addWidget ( title );
        text->addWidget ( hint );
        heading->addLayout ( text, 1 );
        choice = new QrChoice;
        choice->setCursor ( Qt::PointingHandCursor );
        choice->setAccessibleName ( "选择二维码" );
        choice->setMinimumSize ( 96, 34 );
        choice->hide ();
        heading->addWidget ( choice );
        layout->addLayout ( heading );
        body = new QTextBrowser;
        body->setObjectName ( "qrBody" );
        body->setOpenLinks ( false );
        body->setOpenExternalLinks ( false );
        body->setAccessibleName ( "二维码内容" );
        body->setReadOnly ( true );
        body->setTabChangesFocus ( true );
        body->setWordWrapMode ( QTextOption::WrapAnywhere );
        layout->addWidget ( body, 1 );
        auto footer = new QHBoxLayout;
        footer->setSpacing ( 9 );
        link        = button (
            "打开链接",
            Open,
            "",
            [ this ]
            {
                if ( !openWeb ( url, parentWidget (), this ) )
                    failed ();
            }
        );
        link->setIcon ( webLinkIcon ( Qt::white ) );
        link->setObjectName ( "qrVisit" );
        connect ( body, &QTextBrowser::anchorClicked, link, &QPushButton::click );
        link->hide ();
        footer->addWidget ( button (
            "关闭",
            Close,
            "",
            [ this ]
            {
                close ();
            }
        ) );
        footer->addStretch ();
        copy = button (
            "复制内容",
            Copy,
            "primary",
            [ this ]
            {
                const int index = choice->currentIndex ();
                if ( index < 0 || index >= values.size () )
                    return;
                qApp->clipboard ()->setText ( values.at ( index ).text );
                copy->setText ( "已复制" );
                copy->setIcon ( glyph ( Check, url.isEmpty () ? QColor ( Qt::white ) : Theme::tokens ().success ) );
            }
        );
        copy->setMinimumWidth ( 104 );
        copy->setEnabled ( false );
        footer->addWidget ( copy );
        footer->addWidget ( link );
        layout->addLayout ( footer );
        connect (
            choice,
            &QComboBox::currentIndexChanged,
            this,
            [ this ] ( int i )
            {
                display ( i );
            }
        );
        if ( !found.isEmpty () )
            setResults ( std::move ( found ) );
        else
        {
            connect (
                &scan,
                &QFutureWatcherBase::finished,
                this,
                [ this ]
                {
                    setResults ( scan.result () );
                }
            );
            scan.setFuture ( QtConcurrent::run ( readQrCodes, image ) );
        }
    }

private:
    QImage                        image;
    QList<QrCode>                 values;
    QFutureWatcher<QList<QrCode>> scan;
    QUrl                          url;
    QLabel *                      preview, *title, *hint;
    QComboBox*                    choice;
    QTextBrowser*                 body;
    QPushButton *                 copy, *link;

    void setResults ( QList<QrCode> list )
    {
        values = std::move ( list );
        if ( values.isEmpty () )
        {
            title->setText ( "未找到完整二维码" );
            hint->setText ( "请保留四个角和周围的空白，再试一次。" );
            body->hide ();
            copy->hide ();
            setMinimumHeight ( 0 );
            adjustSize ();
            return;
        }
        for ( int i = 0; i < values.size (); ++i )
            choice->addItem ( QString ( "%1 / %2" ).arg ( i + 1 ).arg ( values.size () ) );
        choice->setVisible ( values.size () > 1 );
        copy->setEnabled ( true );
    }
    void display ( int i )
    {
        if ( i < 0 || i >= values.size () )
            return;
        const auto& code = values.at ( i );
        const auto  area = code.corners.boundingRect ().toAlignedRect ().intersected ( image.rect () );
        if ( !area.isEmpty () )
        {
            const qreal ratio = devicePixelRatioF ();
            auto thumb = QPixmap::fromImage ( image.copy ( area ).scaled ( QSize ( 44, 44 ) * ratio, Qt::KeepAspectRatio ) );
            thumb.setDevicePixelRatio ( ratio );
            preview->setPixmap ( thumb );
        }
        else
            preview->setPixmap ( Icons::pixmap ( QrScan, { 30, 30 }, devicePixelRatioF (), Theme::tokens ().accentInk ) );
        preview->setObjectName ( area.isEmpty () ? "qrPreview" : "qrThumbnail" );
        preview->style ()->polish ( preview );
        url = webAddress ( code.text );
        link->setVisible ( !url.isEmpty () );
        link->setDefault ( !url.isEmpty () );
        title->setText ( url.isEmpty () ? "二维码文本" : "网页链接" );
        hint->setText (
            url.isEmpty () ? QString ( "%1 个字符" ).arg ( code.text.toUcs4 ().size () )
                           : "点击网址，在默认浏览器中打开"
        );
        // Use a char format and plain text. No decoded content becomes HTML.
        body->clear ();
        QTextCharFormat style;
        if ( !url.isEmpty () )
        {
            style.setAnchor ( true );
            style.setAnchorHref ( url.toString ( QUrl::FullyEncoded ) );
            style.setForeground ( Theme::tokens ().accentInk );
            style.setFontUnderline ( true );
        }
        QTextCursor cursor ( body->document () );
        cursor.insertText ( code.text, style );
        cursor.movePosition ( QTextCursor::Start );
        body->setTextCursor ( cursor );
        body->setToolTip ( url.isEmpty () ? QString () : url.toDisplayString () );
        copy->setText ( "复制内容" );
        copy->setIcon ( glyph ( Copy, url.isEmpty () ? QColor ( Qt::white ) : Theme::tokens ().textPrimary ) );
        copy->setObjectName ( url.isEmpty () ? "primary" : "qrCopy" );
        copy->style ()->polish ( copy );
    }

public:
    void failed ()
    {
        hint->setText ( "浏览器未打开，请重试或复制链接" );
    }
};
} // namespace

void inspectQr ( QWidget* parent, QImage pixels, QList<QrCode> cached )
{
    if ( pixels.isNull () )
        return;
    auto dialog = new QrResults ( parent, std::move ( pixels ), std::move ( cached ) );
    dialog->open ();
}

SelectionQr::SelectionQr ( QWidget* parent, std::function<QImage ()> source )
    : QObject ( parent )
    , owner ( parent )
    , pixels ( std::move ( source ) )
{
    chip = button (
        "识别二维码",
        QrScan,
        "qrResult",
        [ this ]
        {
            inspect ();
        }
    );
    chip->setParent ( owner );
    chip->setFocusPolicy ( Qt::NoFocus );
    chip->setIcon ( glyph ( QrScan, Theme::tokens ().accentInk ) );
    chip->setToolTip ( "查看二维码内容  Shift+D\n切换自动识别  Q" );
    chip->hide ();
    jump = button (
        "打开链接",
        Open,
        "qrJump",
        [ this ]
        {
            if ( !ready || codes.size () != 1 )
                return;
            const auto target = webAddress ( codes.first ().text );
            if ( target.isEmpty () || openWeb ( target, owner ) )
                return;
            auto dialog = new QrResults ( owner, pixels (), codes );
            dialog->failed ();
            dialog->open ();
        }
    );
    jump->setParent ( owner );
    jump->setFocusPolicy ( Qt::NoFocus );
    jump->setIcon ( webLinkIcon ( Qt::white ) );
    jump->hide ();
    delay.setSingleShot ( true );
    connect (
        &delay,
        &QTimer::timeout,
        this,
        [ this ]
        {
            if ( busy || !owner->isVisible () )
                return;
            QImage frame = pixels ();
            if ( frame.isNull () )
                return;
            busy  = true;
            stale = false;
            scanner.setFuture ( QtConcurrent::run ( readQrCodes, std::move ( frame ) ) );
        }
    );
    connect (
        &scanner,
        &QFutureWatcherBase::finished,
        this,
        [ this ]
        {
            busy = false;
            if ( stale )
            {
                schedule ();
                return;
            }
            ready = true;
            codes = scanner.result ();
            place ();
        }
    );
}
void SelectionQr::invalidate ()
{
    delay.stop ();
    stale = true;
    ready = false;
    codes.clear ();
    chip->hide ();
    jump->hide ();
}
void SelectionQr::position ( const QRect& crop, const QRect& visible, const QRect& toolbar )
{
    if ( area != crop )
    {
        invalidate ();
        area = crop;
    }
    screen = visible;
    tools  = toolbar;
    place ();
    schedule ();
}
void SelectionQr::schedule ()
{
    if ( enabled && !ready && !busy && !delay.isActive () && !screen.isEmpty ()
         && qMin ( area.width (), area.height () ) >= 21 )
        delay.start ( 70 );
}
void SelectionQr::place ()
{
    if ( !enabled || screen.isEmpty () || codes.isEmpty () )
    {
        chip->hide ();
        jump->hide ();
        return;
    }
    chip->setText ( codes.size () == 1 ? "查看二维码" : QString ( "查看 %1 个二维码" ).arg ( codes.size () ) );
    chip->adjustSize ();
    const auto target = codes.size () == 1 ? webAddress ( codes.first ().text ) : QUrl ();
    jump->adjustSize ();
    const bool quick = !target.isEmpty () && chip->width () + jump->width () + 22 <= owner->width ();
    const int  width = chip->width () + ( quick ? 6 + jump->width () : 0 );
    const int  x     = qBound ( 8, screen.right () - width, qMax ( 8, owner->width () - width - 8 ) );
    const int  h     = qMax ( chip->height (), quick ? jump->height () : 0 );
    for ( int y : { screen.top () - h - 12, screen.top () + 12, screen.bottom () - h - 12, 8 } )
    {
        if ( y >= 6 && y + h <= owner->height () - 6 && !QRect ( x, y, width, h ).intersects ( tools ) )
        {
            chip->move ( x, y );
            chip->show ();
            chip->raise ();
            if ( quick )
            {
                jump->move ( x + chip->width () + 6, y );
                jump->setToolTip ( "在默认浏览器中打开 " + target.host () );
                jump->show ();
                jump->raise ();
            }
            else
                jump->hide ();
            return;
        }
    }
    chip->hide ();
    jump->hide ();
}
void SelectionQr::toggle ()
{
    enabled = !enabled;
    if ( enabled )
        schedule ();
    else
        delay.stop ();
    place ();
    QToolTip::showText (
        owner->mapToGlobal ( QPoint ( owner->width () / 2, 40 ) ),
        enabled ? "二维码自动识别已开启" : "二维码自动识别已关闭",
        owner,
        {},
        1200
    );
}
void SelectionQr::inspect ()
{
    inspectQr ( owner, pixels (), codes );
}
