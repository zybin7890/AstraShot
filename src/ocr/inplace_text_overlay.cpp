// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "inplace_text_overlay.h"

#include "icons.h"
#include "pintext.h"
#include "profile.h"
#include "theme.h"
#include "toolprocess.h"
#include "translation_daemon.h"
#include "ui.h"

#include <algorithm>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QSettings>

namespace
{
struct LineGroup
{
    QList<int> wordIndices;
    QRectF     bounds;
    QString    text;
};

QList<LineGroup> groupLines ( const PinWords& words )
{
    QList<int> order;
    for ( int i = 0; i < words.size (); ++i )
        order.append ( i );
    std::sort (
        order.begin (),
        order.end (),
        [ &words ] ( int a, int b )
        {
            return words[ a ].bounds.center ().y () < words[ b ].bounds.center ().y ();
        }
    );

    QList<LineGroup> lines;
    for ( int idx : order )
    {
        const QRectF r = words[ idx ].bounds;
        if ( lines.isEmpty ()
             || r.center ().y () - lines.last ().bounds.center ().y ()
                    > qMax ( 4.0, 0.62 * qMax ( lines.last ().bounds.height (), r.height () ) ) )
        {
            LineGroup g;
            g.wordIndices.append ( idx );
            g.bounds = r;
            lines.append ( g );
        }
        else
        {
            lines.last ().wordIndices.append ( idx );
            lines.last ().bounds = lines.last ().bounds.united ( r );
        }
    }
    for ( auto& g : lines )
    {
        std::sort (
            g.wordIndices.begin (),
            g.wordIndices.end (),
            [ &words ] ( int a, int b )
            {
                return words[ a ].bounds.left () < words[ b ].bounds.left ();
            }
        );
        PinWords slice;
        for ( int idx : g.wordIndices )
        {
            PinWord w = words[ idx ];
            w.line    = 1;
            w.before  = {};
            slice.append ( w );
        }
        g.text = textRange ( slice, 0, int ( slice.size () ) - 1 );
    }
    return lines;
}

double averageLuma ( const QImage& img )
{
    if ( img.isNull () )
        return 255.0;
    const QImage sample =
        img.convertToFormat ( QImage::Format_Grayscale8 )
            .scaled ( qMin ( 128, img.width () ), qMin ( 128, img.height () ), Qt::IgnoreAspectRatio );
    quint64   sum = 0;
    const int n   = sample.width () * sample.height ();
    for ( int y = 0; y < sample.height (); ++y )
    {
        const uchar* row = sample.constScanLine ( y );
        for ( int x = 0; x < sample.width (); ++x )
            sum += row[ x ];
    }
    return n > 0 ? double ( sum ) / n : 255.0;
}
} // namespace

QImage InplaceTextOverlay::preprocessForOcr ( const QImage& input, double& scaleOut )
{
    scaleOut = 1.0;
    if ( input.isNull () )
        return {};
    QImage work = input;
    if ( work.hasAlphaChannel () )
    {
        QImage flat ( work.size (), QImage::Format_RGB32 );
        flat.fill ( averageLuma ( work ) < 110.0 ? QColor ( "#16181c" ) : Qt::white );
        QPainter p ( &flat );
        p.drawImage ( 0, 0, work );
        work = flat;
    }
    // Invert dark UI screenshots so Tesseract reads crisp dark-on-light glyphs.
    if ( averageLuma ( work ) < 115.0 )
    {
        work = work.convertToFormat ( QImage::Format_RGB32 );
        work.invertPixels ();
    }
    // Upscale compact UI regions for sharper small-font recognition.
    if ( qMax ( work.width (), work.height () ) < 900 )
    {
        scaleOut = 2.0;
        work     = work.scaled ( work.size () * 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
    }
    return work;
}

InplaceTextOverlay::InplaceTextOverlay ( const QImage& src, QRect area, Mode initialMode, QWidget* parent )
    : QWidget ( parent )
    , source ( src )
    , targetRect ( area )
    , mode ( initialMode )
{
    setAttribute ( Qt::WA_StyledBackground, false );
    setMouseTracking ( true );
    setFocusPolicy ( Qt::StrongFocus );
    setCursor ( Qt::IBeamCursor );
    buildHud ();
    runOcr ();
}

void InplaceTextOverlay::buildHud ()
{
    hud       = strip ( this );
    auto* row = new QHBoxLayout ( hud );
    row->setContentsMargins ( 8, 5, 8, 5 );
    row->setSpacing ( 6 );

    statusLabel = new QLabel ( mode == Mode::Translate ? "正在识别并翻译…" : "正在识别文字…", hud );
    statusLabel->setObjectName ( "muted" );
    row->addWidget ( statusLabel );

    copyBtn = button ( "复制", hud );
    copyBtn->setIcon ( glyph ( Copy ) );
    copyBtn->setFixedHeight ( 30 );
    copyBtn->setCursor ( Qt::PointingHandCursor );
    connect ( copyBtn, &QPushButton::clicked, this, &InplaceTextOverlay::copySelection );
    row->addWidget ( copyBtn );

    modeToggleBtn = button ( mode == Mode::Translate ? "选字" : "翻译 F", hud );
    modeToggleBtn->setIcon ( glyph ( Translate ) );
    modeToggleBtn->setFixedHeight ( 30 );
    modeToggleBtn->setCursor ( Qt::PointingHandCursor );
    connect (
        modeToggleBtn,
        &QPushButton::clicked,
        this,
        [ this ]
        {
            if ( mode == Mode::Translate )
            {
                mode = Mode::SelectText;
                modeToggleBtn->setText ( "翻译 F" );
                bilingualBtn->setVisible ( false );
                statusLabel->setText ( QString ( "已识别 %1 处文字 · 拖选复制" ).arg ( words.size () ) );
            }
            else
            {
                mode = Mode::Translate;
                modeToggleBtn->setText ( "选字" );
                bilingualBtn->setVisible ( true );
                runTranslate ();
            }
            layoutHud ();
            update ();
        }
    );
    row->addWidget ( modeToggleBtn );

    bilingualBtn = button ( "双语对照", hud );
    bilingualBtn->setCheckable ( true );
    bilingualBtn->setFixedHeight ( 30 );
    bilingualBtn->setVisible ( mode == Mode::Translate );
    bilingualBtn->setCursor ( Qt::PointingHandCursor );
    connect (
        bilingualBtn,
        &QPushButton::toggled,
        this,
        [ this ] ( bool on )
        {
            bilingual = on;
            update ();
        }
    );
    row->addWidget ( bilingualBtn );

    auto* reviewBtn = button ( "校对 / 导出", hud );
    reviewBtn->setFixedHeight ( 30 );
    reviewBtn->setCursor ( Qt::PointingHandCursor );
    connect (
        reviewBtn,
        &QPushButton::clicked,
        this,
        [ this ]
        {
            emit openFullReview ( source, mode == Mode::Translate );
            emit finished ();
        }
    );
    for ( auto* b : { copyBtn, modeToggleBtn, bilingualBtn, reviewBtn } )
        b->setProperty ( "hudText", true );
    row->addWidget ( reviewBtn );

    auto* closeBtn = actionButton (
        Close,
        "退出  Esc",
        [ this ]
        {
            emit finished ();
        }
    );
    closeBtn->setFixedSize ( 26, 26 );
    row->addWidget ( closeBtn );
}

void InplaceTextOverlay::layoutHud ()
{
    if ( !hud )
        return;
    hud->adjustSize ();
    const int x = qBound ( 8, targetRect.center ().x () - hud->width () / 2, qMax ( 8, width () - hud->width () - 8 ) );
    int       y = targetRect.bottom () + 10;
    if ( y + hud->height () > height () - 8 )
        y = qMax ( 8, targetRect.top () - hud->height () - 10 );
    hud->move ( x, y );
    hud->show ();
    hud->raise ();
}

void InplaceTextOverlay::resizeEvent ( QResizeEvent* )
{
    layoutHud ();
}

void InplaceTextOverlay::runOcr ()
{
    const QString exe = tesseractExecutable ();
    if ( exe.isEmpty () )
    {
        busy = false;
        statusLabel->setText ( "未找到 Tesseract OCR 引擎" );
        layoutHud ();
        update ();
        return;
    }

    double       scale   = 1.0;
    const QImage prepped = preprocessForOcr ( source, scale );
    QByteArray   png;
    {
        QBuffer buf ( &png );
        buf.open ( QIODevice::WriteOnly );
        prepped.save ( &buf, "PNG" );
    }
    const QString lang = QSettings ().value ( "language", "chi_sim+eng" ).toString ();
    auto*         proc = new QProcess ( this );
    connect (
        this,
        &QObject::destroyed,
        proc,
        [ proc ] ( QObject* owner )
        {
            cancelToolProcess ( proc, owner );
        }
    );
    proc->setStandardErrorFile ( QProcess::nullDevice () );

    connect (
        proc,
        &QProcess::errorOccurred,
        this,
        [ this, proc ] ( QProcess::ProcessError e )
        {
            if ( e == QProcess::FailedToStart )
            {
                busy = false;
                statusLabel->setText ( "无法启动 OCR 引擎" );
                proc->deleteLater ();
                layoutHud ();
                update ();
            }
        }
    );
    connect (
        proc,
        &QProcess::finished,
        this,
        [ this, proc, scale, sz = prepped.size () ] ( int code, QProcess::ExitStatus st )
        {
            const QByteArray tsv =
                ( code == 0 && st == QProcess::NormalExit ) ? proc->readAllStandardOutput () : QByteArray ();
            proc->deleteLater ();
            busy = false;
            if ( code != 0 || st != QProcess::NormalExit )
            {
                statusLabel->setText ( "OCR 识别失败，请检查语言包" );
                layoutHud ();
                update ();
                return;
            }
            words = readPinWords ( tsv, sz );
            for ( auto& w : words )
            {
                if ( scale > 1.0 )
                    w.bounds = QRectF (
                        w.bounds.x () / scale,
                        w.bounds.y () / scale,
                        w.bounds.width () / scale,
                        w.bounds.height () / scale
                    );
            }
            if ( words.isEmpty () )
            {
                statusLabel->setText ( "未检测到文字" );
                layoutHud ();
                update ();
                return;
            }
            if ( mode == Mode::Translate )
                runTranslate ();
            else
                statusLabel->setText ( QString ( "已识别 %1 处文字 · 拖选后 Ctrl+C" ).arg ( words.size () ) );
            layoutHud ();
            update ();
        }
    );
    connect (
        proc,
        &QProcess::started,
        this,
        [ proc, png ]
        {
            if ( !png.isEmpty () )
                proc->write ( png );
            proc->closeWriteChannel ();
        }
    );
    startTesseract ( proc, exe, lang );
}

void InplaceTextOverlay::runTranslate ()
{
    if ( words.isEmpty () )
        return;
    const auto lines = groupLines ( words );
    sourceLines.clear ();
    translatedBoxes.clear ();
    translatedLines.clear ();
    for ( const auto& g : lines )
    {
        sourceLines.append ( g.text );
        translatedBoxes.append ( g.bounds );
    }
    const QString combined = sourceLines.join ( '\n' );
    const bool    fallback = PixProfile::value ( "System.Translate.FallbackLanguage", true ).toBool ();
    auto&         daemon   = TranslationDaemon::instance ();
    if ( !daemon.isAvailable () )
    {
        statusLabel->setText ( "未安装离线翻译组件，可先复制识别文字" );
        layoutHud ();
        return;
    }
    currentModel = daemon.chooseBestModel ( combined, fallback );
    if ( currentModel < 0 )
    {
        statusLabel->setText ( "未找到匹配的本地语言包" );
        layoutHud ();
        return;
    }
    busy = true;
    statusLabel->setText ( "正在离线翻译…" );
    layoutHud ();
    daemon.translate (
        combined,
        currentModel,
        [ this, guard = QPointer<InplaceTextOverlay> ( this ) ] ( const QString& result, const QString& err )
        {
            if ( !guard )
                return;
            busy = false;
            if ( !err.isEmpty () )
            {
                statusLabel->setText ( err );
            }
            else
            {
                translatedLines = result.split ( '\n' );
                statusLabel->setText ( QString ( "原位翻译完成 · %1 行" ).arg ( translatedLines.size () ) );
            }
            layoutHud ();
            update ();
        }
    );
}

QRectF InplaceTextOverlay::wordScreenRect ( int index ) const
{
    if ( index < 0 || index >= words.size () || source.isNull () )
        return {};
    const double sx = double ( targetRect.width () ) / qMax ( 1, source.width () );
    const double sy = double ( targetRect.height () ) / qMax ( 1, source.height () );
    const QRectF b  = words[ index ].bounds;
    return QRectF (
        targetRect.left () + b.left () * sx,
        targetRect.top () + b.top () * sy,
        b.width () * sx,
        b.height () * sy
    );
}

int InplaceTextOverlay::wordAt ( QPointF pos ) const
{
    for ( int i = 0; i < words.size (); ++i )
    {
        if ( wordScreenRect ( i ).adjusted ( -2, -2, 2, 2 ).contains ( pos ) )
            return i;
    }
    return -1;
}

QString InplaceTextOverlay::selectedText () const
{
    if ( anchorIdx < 0 || endIdx < 0 || words.isEmpty () )
        return {};
    const int lo = qMin ( anchorIdx, endIdx );
    const int hi = qMax ( anchorIdx, endIdx );
    return textRange ( words, lo, qMin ( hi, int ( words.size () ) - 1 ) );
}

QString InplaceTextOverlay::allText () const
{
    if ( mode == Mode::Translate && !translatedLines.isEmpty () )
        return translatedLines.join ( '\n' );
    const auto  lines = groupLines ( words );
    QStringList out;
    for ( const auto& g : lines )
        out.append ( g.text );
    return out.join ( '\n' );
}

void InplaceTextOverlay::copySelection ()
{
    const QString text = selectedText ().isEmpty () ? allText () : selectedText ();
    if ( !text.isEmpty () )
    {
        QGuiApplication::clipboard ()->setText ( text );
        statusLabel->setText ( "已复制到剪贴板" );
        layoutHud ();
    }
}

void InplaceTextOverlay::paintEvent ( QPaintEvent* )
{
    QPainter p ( this );
    p.setRenderHint ( QPainter::Antialiasing, true );
    const QColor accent = Theme::accentColor ();

    if ( mode == Mode::SelectText )
    {
        const int lo = ( anchorIdx >= 0 && endIdx >= 0 ) ? qMin ( anchorIdx, endIdx ) : -1;
        const int hi = ( anchorIdx >= 0 && endIdx >= 0 ) ? qMax ( anchorIdx, endIdx ) : -1;
        for ( int i = 0; i < words.size (); ++i )
        {
            const QRectF r   = wordScreenRect ( i );
            const bool   sel = lo >= 0 && i >= lo && i <= hi;
            p.setPen (
                sel ? QPen ( accent, 1.2 ) : QPen ( QColor ( accent.red (), accent.green (), accent.blue (), 95 ), 0.8 )
            );
            p.setBrush (
                sel ? QColor ( accent.red (), accent.green (), accent.blue (), 88 )
                    : QColor ( accent.red (), accent.green (), accent.blue (), 24 )
            );
            p.drawRoundedRect ( r, 2, 2 );
        }
        return;
    }

    // In-place translation overlay blocks
    const double sx = double ( targetRect.width () ) / qMax ( 1, source.width () );
    const double sy = double ( targetRect.height () ) / qMax ( 1, source.height () );
    for ( int i = 0; i < translatedBoxes.size () && i < translatedLines.size (); ++i )
    {
        const QString lineText = translatedLines[ i ].trimmed ();
        if ( lineText.isEmpty () )
            continue;
        const QRectF b = translatedBoxes[ i ];
        QRectF       drawRect (
            targetRect.left () + b.left () * sx,
            targetRect.top () + b.top () * sy,
            qMax ( 60.0, b.width () * sx + 12.0 ),
            qMax ( 18.0, b.height () * sy + 4.0 )
        );
        if ( bilingual )
            drawRect.moveTop ( drawRect.bottom () + 2 );
        p.setPen ( QPen ( QColor ( 255, 255, 255, 38 ), 1 ) );
        p.setBrush ( QColor ( 22, 25, 32, 232 ) );
        p.drawRoundedRect ( drawRect, 4, 4 );
        p.setPen ( QColor ( "#f1f5f9" ) );
        QFont f = font ();
        f.setPixelSize ( qBound ( 10, int ( b.height () * sy * 0.72 ), 18 ) );
        p.setFont ( f );
        p.drawText (
            drawRect.adjusted ( 5, 1, -5, -1 ),
            Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap,
            lineText
        );
    }
}

void InplaceTextOverlay::mousePressEvent ( QMouseEvent* event )
{
    if ( event->button () != Qt::LeftButton || mode != Mode::SelectText )
        return;
    const int idx = wordAt ( event->position () );
    anchorIdx     = idx;
    endIdx        = idx;
    selecting     = idx >= 0;
    update ();
}

void InplaceTextOverlay::mouseMoveEvent ( QMouseEvent* event )
{
    if ( !selecting || mode != Mode::SelectText )
        return;
    const int idx = wordAt ( event->position () );
    if ( idx >= 0 && idx != endIdx )
    {
        endIdx = idx;
        update ();
    }
}

void InplaceTextOverlay::mouseReleaseEvent ( QMouseEvent* )
{
    selecting = false;
}

bool InplaceTextOverlay::handleKey ( QKeyEvent* event )
{
    if ( event->key () == Qt::Key_Escape )
    {
        emit finished ();
        return true;
    }
    if ( event->modifiers ().testFlag ( Qt::ControlModifier ) && event->key () == Qt::Key_A )
    {
        if ( !words.isEmpty () )
        {
            anchorIdx = 0;
            endIdx    = words.size () - 1;
            update ();
        }
        return true;
    }
    if ( event->modifiers ().testFlag ( Qt::ControlModifier ) && event->key () == Qt::Key_C )
    {
        copySelection ();
        return true;
    }
    if ( !event->modifiers () && event->key () == Qt::Key_F && mode == Mode::SelectText )
    {
        modeToggleBtn->click ();
        return true;
    }
    return false;
}

void InplaceTextOverlay::keyPressEvent ( QKeyEvent* event )
{
    if ( !handleKey ( event ) )
        QWidget::keyPressEvent ( event );
}
