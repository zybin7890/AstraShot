#include "qrui.h"
#include "ui.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QPlainTextEdit>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QUrl>
#include <QtConcurrentRun>
#include <utility>

namespace
{
class QrChoice final : public QComboBox
{
protected:
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        p.setRenderHint ( QPainter::Antialiasing );
        const QColor ink ( "#234350" );
        const bool active = underMouse () || hasFocus ();
        p.setBrush ( active ? QColor ( "#ecf8f5" ) : QColor ( "#ffffff" ) );
        p.setPen ( QPen ( active ? QColor ( "#48a59b" ) : QColor ( "#cee0e5" ), 1 ) );
        p.drawRoundedRect ( QRectF ( rect () ).adjusted ( .5, .5, -.5, -.5 ), 8, 8 );
        p.setPen ( ink );
        p.drawText ( rect ().adjusted ( 10, 0, -30, 0 ), Qt::AlignCenter, currentText () );
        p.translate ( width () - 17, height () / 2. );
        p.setPen ( QPen ( ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
        p.drawPolyline ( QPolygonF{ { -4, -2 }, { 0, 2 }, { 4, -2 } } );
    }
};

QIcon webLinkIcon ()
{
    QPixmap image ( 88, 88 );
    image.fill ( Qt::transparent );
    QPainter p ( &image );
    p.scale ( 4, 4 );
    p.setRenderHint ( QPainter::Antialiasing );
    p.setPen ( QPen ( QColor ( "#29434e" ), 1.65, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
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
        : QDialog ( parent ), image ( std::move ( frame ) )
    {
        setAttribute ( Qt::WA_DeleteOnClose );
        setWindowTitle ( "AstraShot · 二维码" );
        setWindowModality ( Qt::WindowModal );
        setMinimumSize ( 388, 252 );
        resize ( 454, 294 );
        auto layout = new QVBoxLayout ( this );
        layout->setContentsMargins ( 20, 18, 20, 18 );
        layout->setSpacing ( 14 );
        auto heading = new QHBoxLayout;
        heading->setSpacing ( 12 );
        preview = label ( "" );
        preview->setFixedSize ( 54, 54 );
        preview->setAlignment ( Qt::AlignCenter );
        preview->setPixmap ( glyph ( QrScan, "#008477" ).pixmap ( 32, 32 ) );
        heading->addWidget ( preview );
        auto text = new QVBoxLayout;
        text->setSpacing ( 3 );
        title = label ( "正在识别二维码…", "section" );
        hint = label ( "本机识别", "muted" );
        text->addWidget ( title );
        text->addWidget ( hint );
        heading->addLayout ( text, 1 );
        choice = new QrChoice;
        choice->setCursor ( Qt::PointingHandCursor );
        choice->setAccessibleName ( "选择二维码" );
        choice->setMinimumWidth ( 96 );
        choice->hide ();
        heading->addWidget ( choice );
        layout->addLayout ( heading );
        body = new QPlainTextEdit;
        body->setAccessibleName ( "二维码内容" );
        body->setReadOnly ( true );
        body->setTabChangesFocus ( true );
        body->setWordWrapMode ( QTextOption::WrapAnywhere );
        layout->addWidget ( body, 1 );
        auto footer = new QHBoxLayout;
        link = button ( "打开链接", Open, "", [ this ] {
            if ( !url.isEmpty () && !QDesktopServices::openUrl ( url ) )
                hint->setText ( "无法打开链接，可复制后使用" );
        } );
        link->setIcon ( webLinkIcon () );
        link->hide ();
        footer->addWidget ( link );
        footer->addStretch ();
        footer->addWidget ( button ( "关闭", Close, "", [ this ] { close (); } ) );
        copy = button ( "复制内容", Copy, "primary", [ this ] {
            const int index = choice->currentIndex ();
            if ( index < 0 || index >= values.size () )
                return;
            qApp->clipboard ()->setText ( values.at ( index ).text );
            copy->setText ( "已复制" );
            copy->setIcon ( glyph ( Check, Qt::white ) );
        } );
        copy->setMinimumWidth ( 104 );
        copy->setEnabled ( false );
        footer->addWidget ( copy );
        layout->addLayout ( footer );
        connect ( choice, &QComboBox::currentIndexChanged, this, [ this ] ( int i ) { display ( i ); } );
        if ( !found.isEmpty () )
            setResults ( std::move ( found ) );
        else
        {
            connect ( &scan, &QFutureWatcherBase::finished, this, [ this ] { setResults ( scan.result () ); } );
            scan.setFuture ( QtConcurrent::run ( readQrCodes, image ) );
        }
    }

private:
    QImage                       image;
    QList<QrCode>                values;
    QFutureWatcher<QList<QrCode>> scan;
    QUrl                         url;
    QLabel *preview, *title, *hint;
    QComboBox* choice;
    QPlainTextEdit* body;
    QPushButton *copy, *link;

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
        const auto area = code.corners.boundingRect ().toAlignedRect ().intersected ( image.rect () );
        if ( !area.isEmpty () )
            preview->setPixmap ( QPixmap::fromImage ( image.copy ( area ).scaled ( 50, 50, Qt::KeepAspectRatio ) ) );
        // Never render decoded markup or follow a link on detection.
        url = QUrl ( code.text, QUrl::StrictMode );
        if ( !url.isValid () || url.host ().isEmpty () || !url.userInfo ().isEmpty ()
             || ( url.scheme () != "https" && url.scheme () != "http" ) )
            url.clear ();
        link->setVisible ( !url.isEmpty () );
        title->setText ( url.isEmpty () ? "二维码文本" : "网页链接" );
        hint->setText ( QString ( "%1 个字符" ).arg ( code.text.toUcs4 ().size () ) );
        body->setPlainText ( code.text );
        copy->setText ( "复制内容" );
        copy->setIcon ( glyph ( Copy, Qt::white ) );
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
    : QObject ( parent ), owner ( parent ), pixels ( std::move ( source ) )
{
    chip = button ( "识别二维码", QrScan, "qrResult", [ this ] { inspect (); } );
    chip->setParent ( owner );
    chip->setFocusPolicy ( Qt::NoFocus );
    chip->setIcon ( glyph ( QrScan, Qt::white ) );
    chip->setStyleSheet (
        "QPushButton#qrResult{color:white;background:#11665f;border:1px solid #42c5b5;"
        "border-radius:8px;padding:5px 10px;font-size:13px;font-weight:600;}"
        "QPushButton#qrResult:hover{background:#067f71;}QPushButton#qrResult:pressed{background:#0a524b;}"
    );
    chip->setToolTip ( "查看二维码内容  Shift+D\n切换自动识别  Q" );
    chip->hide ();
    delay.setSingleShot ( true );
    connect ( &delay, &QTimer::timeout, this, [ this ] {
        if ( busy || !owner->isVisible () )
            return;
        QImage frame = pixels ();
        if ( frame.isNull () )
            return;
        busy = true;
        stale = false;
        scanner.setFuture ( QtConcurrent::run ( readQrCodes, std::move ( frame ) ) );
    } );
    connect ( &scanner, &QFutureWatcherBase::finished, this, [ this ] {
        busy = false;
        if ( stale )
        {
            schedule ();
            return;
        }
        ready = true;
        codes = scanner.result ();
        place ();
    } );
}
void SelectionQr::invalidate ()
{
    delay.stop ();
    stale = true;
    ready = false;
    codes.clear ();
    chip->hide ();
}
void SelectionQr::position ( const QRect& crop, const QRect& visible, const QRect& toolbar )
{
    if ( area != crop )
    {
        invalidate ();
        area = crop;
    }
    screen = visible;
    tools = toolbar;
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
        return;
    }
    chip->setText ( codes.size () == 1 ? "识别二维码" : QString ( "识别 %1 个二维码" ).arg ( codes.size () ) );
    chip->adjustSize ();
    const int x = qBound ( 8, screen.right () - chip->width (), qMax ( 8, owner->width () - chip->width () - 8 ) );
    const int h = chip->height ();
    for ( int y : { screen.top () - h - 12, screen.top () + 12, screen.bottom () - h - 12, 8 } )
    {
        if ( y >= 6 && y + h <= owner->height () - 6 && !QRect ( x, y, chip->width (), h ).intersects ( tools ) )
        {
            chip->move ( x, y );
            chip->show ();
            chip->raise ();
            return;
        }
    }
    chip->hide ();
}
void SelectionQr::toggle ()
{
    enabled = !enabled;
    if ( enabled )
        schedule ();
    else
        delay.stop ();
    place ();
    QToolTip::showText ( owner->mapToGlobal ( QPoint ( owner->width () / 2, 40 ) ),
        enabled ? "二维码自动识别已开启" : "二维码自动识别已关闭", owner, {}, 1200 );
}
void SelectionQr::inspect ()
{
    inspectQr ( owner, pixels (), codes );
}
