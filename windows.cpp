#include "windows.h"

#include "capture.h"
#include "profile.h"
#include "qrui.h"
#include "scrollpage.h"
#include "toolprocess.h"

#include <cmath>
#include <cstring>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainterPath>
#include <QProcess>
#include <QScreen>
#include <QScrollBar>
#include <QSettings>
#include <QStackedLayout>
#include <QStandardPaths>
#include <QTimer>
#include <QToolTip>
#include <QWindow>
#include <utility>

QStringList selectImages ( QWidget* parent, bool many, bool horizontal )
{
    auto filter = QString ( "图片 (*.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff);;所有文件 (*)" );
    if ( many )
        return QFileDialog::getOpenFileNames (
            parent,
            horizontal ? "按从左到右的顺序选择图片" : "按从上到下的顺序选择图片",
            {},
            filter
        );
    auto path = QFileDialog::getOpenFileName ( parent, "打开图片", {}, filter );
    return path.isEmpty () ? QStringList{} : QStringList{ path };
}

bool saveAs ( QWidget* parent, const QImage& image, bool quick )
{
    QDir dir (
        QSettings ()
            .value ( "folder", QStandardPaths::writableLocation ( QStandardPaths::PicturesLocation ) )
            .toString ()
    );
    auto path = dir.absoluteFilePath (
        "AstraShot_" + QDateTime::currentDateTime ().toString ( "yyyyMMdd_HHmmss_zzz" ) + ".png"
    );
    if ( quick )
    {
        if ( !dir.mkpath ( "." ) )
        {
            QMessageBox::warning ( parent, "无法创建图片目录", dir.absolutePath () );
            return false;
        }
    }
    else
    {
        QString format;
        path = QFileDialog::getSaveFileName ( parent, "保存图片", path, "PNG (*.png);;JPEG (*.jpg *.jpeg)", &format );
        if ( path.isEmpty () )
            return false;
        if ( QFileInfo ( path ).suffix ().isEmpty () )
            path += format.startsWith ( "JPEG" ) ? ".jpg" : ".png";
    }
    QString error;
    if ( writePicture ( image, path, error ) )
    {
        if ( PixProfile::copyAfterSave () )
            qApp->clipboard ()->setImage ( image );
        return true;
    }
    QMessageBox::warning ( parent, "无法保存图片", error );
    return false;
}

PinWindow::PinWindow ( QImage frame, PinWords mapped )
    : image ( std::move ( frame ) )
    , words ( std::move ( mapped ) )
{
    setWindowTitle ( "AstraShot · 贴图" );
    setWindowFlags ( Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint );
    setAttribute ( Qt::WA_TranslucentBackground );
    setAttribute ( Qt::WA_DeleteOnClose );
    setCursor ( Qt::OpenHandCursor );
    tools    = strip ( this );
    auto row = new QHBoxLayout ( tools );
    row->setContentsMargins ( 4, 4, 4, 4 );
    row->setSpacing ( 0 );
    identify = actionButton (
        Scan,
        "直接选字  I",
        [ this ]
        {
            toggleText ();
        }
    );
    identify->setCheckable ( true );
    row->addWidget ( identify );
    row->addWidget ( actionButton (
        Pen,
        "编辑标注  Space",
        [ this ]
        {
            emit edit ( image );
        }
    ) );
    lock = actionButton (
        Lock,
        "锁定位置  L",
        [ this ]
        {
            toggle ();
        }
    );
    row->addWidget ( lock );
    row->addWidget ( actionButton (
        More,
        "更多操作",
        [ this ]
        {
            menu ( tools->mapToGlobal ( QPoint ( 0, tools->height () ) ) );
        }
    ) );
    row->addWidget ( actionButton (
        Close,
        "关闭贴图  Esc",
        [ this ]
        {
            if ( !isLocked () )
                close ();
            else
                hint ( groupLocked ? "按 G 管理分组锁定" : "按 L 解锁后关闭" );
        }
    ) );
    tools->adjustSize ();
    tools->hide ();
    auto fit = screen ()->availableGeometry ().size () * 0.8;
    setZoom (
        qMin ( 1., qMin ( double ( fit.width () ) / image.width (), double ( fit.height () ) / image.height () ) )
    );
    setAlpha ( QSettings ().value ( "opacity", 100 ).toInt () / 100. );
    if ( !words.isEmpty () )
        setTextMode ( true );
}
void PinWindow::setZoom ( double v )
{
    if ( thumbnail )
    {
        detail = qBound ( .02, v, 16. );
        clampFocus ();
        update ();
    }
    else
    {
        zoom = qBound ( 0.02, v, qMin ( 8., 16000. / qMax ( image.width (), image.height () ) ) );
        refreshSize ();
    }
}
void PinWindow::setAlpha ( double v )
{
    alpha = qBound ( .15, v, 1. );
    // Apply in the backing store too on Wayland where window opacity is unsupported.
    update ();
}
void PinWindow::toggle ()
{
    if ( groupLocked )
    {
        emit groups ();
        return;
    }
    locked = !locked;
    updateLock ();
    emit statusChanged ();
}
void PinWindow::rotate ( int angle )
{
    cancelRecognition ();
    const auto transform = QTransform ().rotate ( angle );
    const auto map       = QImage::trueMatrix ( transform, image.width (), image.height () );
    for ( auto& word : words )
        word.bounds = map.mapRect ( word.bounds );
    if ( tile.isValid () )
    {
        focus = map.map ( focus );
        tile.transpose ();
    }
    image = image.transformed ( transform );
    refreshSize ();
}
void PinWindow::closeEvent ( QCloseEvent* event )
{
    stopPassing ();
    cancelRecognition ();
    emit closing ( image );
    QWidget::closeEvent ( event );
}
void PinWindow::paintEvent ( QPaintEvent* )
{
    QPainter p ( this );
    p.setRenderHints ( QPainter::Antialiasing | QPainter::SmoothPixmapTransform );
    p.setOpacity ( passing ? passAlpha : alpha );
    QRectF       r = QRectF ( rect () ).adjusted ( 2, 2, -2, -2 );
    QPainterPath mask;
    mask.addRoundedRect ( r, 9, 9 );
    p.setClipPath ( mask );
    p.fillPath ( mask, QColor ( 255, 255, 255, 35 ) );
    p.save ();
    p.setClipRect ( contentRect (), Qt::IntersectClip );
    const auto target = imageRect ();
    p.drawImage ( target, image );
    if ( textMode )
    {
        p.save ();
        p.translate ( target.topLeft () );
        p.scale ( zoomLevel (), zoomLevel () );
        p.setPen ( Qt::NoPen );
        for ( int i = 0; i < words.size (); ++i )
        {
            auto b = words[ i ].bounds;
            if ( anchor >= 0 && i >= qMin ( anchor, extent ) && i <= qMax ( anchor, extent ) )
            {
                p.setBrush ( QColor ( 56, 154, 255, 106 ) );
                p.drawRoundedRect ( b.adjusted ( -1, -1, 1, 1 ), 2, 2 );
            }
            else
            {
                p.fillRect (
                    QRectF ( b.left (), b.bottom (), b.width (), 1.5 / zoomLevel () ),
                    QColor ( 0, 164, 146, 174 )
                );
            }
        }
        p.restore ();
    }
    if ( framing )
    {
        QPainterPath shade;
        shade.addRect ( contentRect () );
        shade.addRect ( QRectF ( dragStart, dragEnd ).normalized ().intersected ( contentRect () ) );
        p.fillPath ( shade, QColor ( 9, 29, 44, 132 ) );
        p.setPen ( QPen ( QColor ( "#22e0bd" ), 2 ) );
        p.setBrush ( Qt::NoBrush );
        p.drawRect ( QRectF ( dragStart, dragEnd ).normalized () );
    }
    p.restore ();
    if ( !title.isEmpty () )
    {
        QRectF band ( r.left (), r.bottom () - 32, r.width (), 32 );
        p.fillRect ( band, QColor ( "#f0f7f7" ) );
        p.setPen ( QColor ( "#174549" ) );
        p.drawText ( band, Qt::AlignCenter, fontMetrics ().elidedText ( title, Qt::ElideRight, width () - 20 ) );
    }
    p.setClipping ( false );
    p.setOpacity ( 1. );
    p.setPen ( QPen ( passing ? QColor ( "#13c971" ) : border, passing || isLocked () ? 3 : 2 ) );
    p.drawPath ( mask );
}
void PinWindow::enterEvent ( QEnterEvent* )
{
    if ( !thumbnail && !passing && width () > tools->width () + 12 && height () > tools->height () + 15 )
        tools->show ();
}
void PinWindow::leaveEvent ( QEvent* )
{
    tools->hide ();
}
void PinWindow::mousePressEvent ( QMouseEvent* e )
{
    if ( passing )
        return;
    if ( e->button () == Qt::RightButton && !isLocked () )
    {
        dragStart = dragEnd = e->position ();
        framing             = true;
        tools->hide ();
        return;
    }
    if ( e->button () != Qt::LeftButton )
        return;
    if ( thumbnail && !isLocked () && e->modifiers ().testFlag ( Qt::ShiftModifier ) )
    {
        panning   = true;
        panStart  = focus;
        dragStart = e->position ();
        setCursor ( Qt::ClosedHandCursor );
        return;
    }
    if ( textMode && !e->modifiers ().testFlag ( Qt::AltModifier ) )
    {
        anchor = extent = hitWord ( e->position () );
        selecting       = anchor >= 0;
        update ();
        if ( selecting )
        {
            tools->hide ();
            return;
        }
    }
    if ( isLocked () )
        return;
    offset = e->position ().toPoint ();
    moving = true;
    setCursor ( Qt::ClosedHandCursor );
}
void PinWindow::mouseMoveEvent ( QMouseEvent* e )
{
    if ( framing )
    {
        dragEnd = e->position ();
        update ();
        return;
    }
    if ( panning )
    {
        focus = panStart - ( e->position () - dragStart ) / detail;
        clampFocus ();
        update ();
        return;
    }
    if ( selecting )
    {
        int i = hitWord ( e->position (), 26 );
        if ( i >= 0 && i != extent )
        {
            extent = i;
            update ();
        }
        return;
    }
    if ( !moving || isLocked () || !( e->buttons () & Qt::LeftButton ) )
        return;
    if ( windowHandle () && windowHandle ()->startSystemMove () )
    {
        moving = false;
        setCursor ( textMode ? Qt::IBeamCursor : Qt::OpenHandCursor );
    }
    else
        move ( e->globalPosition ().toPoint () - offset );
}
void PinWindow::mouseReleaseEvent ( QMouseEvent* e )
{
    if ( e->button () == Qt::RightButton && !passing )
    {
        auto area = QRectF ( dragStart, e->position () )
                        .normalized ()
                        .intersected ( contentRect () )
                        .intersected ( imageRect () );
        bool pick = framing && !isLocked () && area.width () >= 6 && area.height () >= 6;
        framing   = false;
        update ();
        if ( !pick )
        {
            menu ( e->globalPosition ().toPoint () );
            return;
        }
        focus       = ( area.center () - imageRect ().topLeft () ) / zoomLevel ();
        auto source = area.size () / zoomLevel ();
        detail      = qBound ( .02, qMin ( 320. / source.width (), 200. / source.height () ), 16. );
        tile        = ( source * detail ).toSize ().expandedTo ( QSize ( 64, 44 ) );
        thumbnail   = true;
        anchor = extent = -1;
        refreshSize ();
        emit statusChanged ();
        return;
    }
    moving = selecting = panning = false;
    setCursor ( textMode ? Qt::IBeamCursor : isLocked () ? Qt::ArrowCursor : Qt::OpenHandCursor );
}
void PinWindow::mouseDoubleClickEvent ( QMouseEvent* e )
{
    if ( e->button () != Qt::LeftButton )
        return;
    if ( e->modifiers ().testFlag ( Qt::ShiftModifier ) )
    {
        toggleThumbnail ( e->position () );
        return;
    }
    if ( textMode )
    {
        int i = hitWord ( e->position () );
        if ( i < 0 )
            return;
        anchor = extent = i;
        while ( anchor > 0 && words[ anchor - 1 ].line == words[ i ].line )
            --anchor;
        while ( extent + 1 < words.size () && words[ extent + 1 ].line == words[ i ].line )
            ++extent;
        update ();
        return;
    }
    if ( !isLocked () )
        close ();
}
void PinWindow::wheelEvent ( QWheelEvent* e )
{
    if ( isLocked () )
        return;
    const double ticks = e->angleDelta ().y () / 120.;
    if ( e->modifiers () & ( Qt::ControlModifier | Qt::ShiftModifier ) )
        setAlpha ( alpha + ticks * .05 );
    else
    {
        const auto pixel = ( e->position () - imageRect ().topLeft () ) / zoomLevel ();
        const auto step = e->modifiers ().testFlag ( Qt::AltModifier ) ? .01 : .10;
        setZoom ( zoomLevel () + ticks * step );
        if ( thumbnail )
        {
            focus = pixel - ( e->position () - contentRect ().center () ) / detail;
            clampFocus ();
            update ();
        }
    }
    QToolTip::showText (
        e->globalPosition ().toPoint (),
        QString ( "缩放 %1%    不透明度 %2%" ).arg ( qRound ( zoomLevel () * 100 ) ).arg ( qRound ( alpha * 100 ) ),
        this,
        {},
        850
    );
}
QRectF PinWindow::imageRect () const
{
    const auto content = contentRect ();
    if ( thumbnail )
        return { content.center () - focus * detail, QSizeF ( image.size () ) * detail };
    const auto sz = QSizeF ( image.size () ) * zoom;
    return QRectF ( content.center () - QPointF ( sz.width () / 2, sz.height () / 2 ), sz );
}
int PinWindow::hitWord ( QPointF point, double tolerance ) const
{
    if ( !contentRect ().contains ( point ) )
        return -1;
    return wordAt ( words, ( point - imageRect ().topLeft () ) / zoomLevel (), tolerance / zoomLevel () );
}
QString PinWindow::selectedText () const
{
    return textMode ? textRange ( words, anchor, extent ) : QString ();
}
void PinWindow::setTextMode ( bool enabled )
{
    textMode = enabled && !words.isEmpty ();
    anchor = extent = -1;
    selecting       = false;
    identify->setChecked ( textMode );
    identify->setToolTip ( textMode ? "退出选字  I" : "直接选字  I" );
    identify->setIcon ( glyph ( Scan, textMode ? QColor ( "#00836c" ) : QColor ( "#263d4a" ) ) );
    setCursor ( textMode ? Qt::IBeamCursor : isLocked () ? Qt::ArrowCursor : Qt::OpenHandCursor );
    update ();
}
void PinWindow::hint ( const QString& text )
{
    QToolTip::showText ( mapToGlobal ( QPoint ( 8, height () - 12 ) ), text, this, {}, 2300 );
}
void PinWindow::cancelRecognition ()
{
    if ( !recognizer )
        return;
    auto process = recognizer;
    recognizer   = nullptr;
    cancelToolProcess ( process, this );
    identify->setChecked ( false );
    identify->setToolTip ( "直接选字  I" );
}
void PinWindow::toggleText ()
{
    if ( recognizer )
    {
        cancelRecognition ();
        return;
    }
    if ( !words.isEmpty () )
    {
        setTextMode ( !textMode );
        return;
    }
    identify->setChecked ( false );
    const auto exe = tesseractExecutable ();
    if ( exe.isEmpty () )
    {
        hint ( "请先安装 tesseract-ocr 和语言包" );
        return;
    }
    QBuffer input;
    input.open ( QIODevice::WriteOnly );
    if ( !image.save ( &input, "PNG" ) )
    {
        hint ( "无法读取贴图" );
        return;
    }
    auto process = new QProcess ( this );
    recognizer   = process;
    identify->setToolTip ( "正在本机识别，点击取消" );
    identify->setChecked ( true );
    hint ( "正在本机识别文字…" );
    connect (
        process,
        &QProcess::errorOccurred,
        this,
        [ this, process ]
        {
            if ( process != recognizer )
                return;
            cancelRecognition ();
            hint ( "无法运行 Tesseract，请检查语言包" );
        }
    );
    connect (
        process,
        &QProcess::finished,
        this,
        [ this, process ] ( int code, QProcess::ExitStatus status )
        {
            if ( process != recognizer )
                return;
            if ( !code && status == QProcess::NormalExit )
                words = readPinWords ( process->readAllStandardOutput (), image.size () );
            cancelRecognition ();
            setTextMode ( !words.isEmpty () );
            if ( code || status != QProcess::NormalExit )
                hint ( "识别失败，请检查所选语言包" );
            else
                hint ( textMode ? "拖选文字后按 Ctrl+C 复制，按住 Alt 拖动贴图" : "没有识别到可选文字" );
        }
    );
    const auto language = QSettings ().value ( "language", "chi_sim+eng" ).toString ();
    startTesseract ( process, exe, language );
    process->write ( input.data () );
    process->closeWriteChannel ();
}
void PinWindow::setCaption ( QString text )
{
    title = text.simplified ().left ( 120 );
    setWindowTitle ( title.isEmpty () ? "AstraShot · 贴图" : title + " · AstraShot" );
    refreshSize ();
    emit statusChanged ();
}
void PinWindow::rename ()
{
    QInputDialog dialog ( this );
    dialog.setObjectName ( "pinName" );
    dialog.setWindowTitle ( "贴图名称" );
    dialog.setWindowFlag ( Qt::WindowContextHelpButtonHint, false );
    dialog.setLabelText ( "名称留空时隐藏标题" );
    dialog.setTextValue ( title );
    dialog.setOkButtonText ( "重命名" );
    dialog.setCancelButtonText ( "取消" );
    if ( auto* layout = dialog.layout () )
    {
        layout->setContentsMargins ( 18, 16, 18, 16 );
        layout->setSpacing ( 12 );
    }
    if ( auto* field = dialog.findChild<QLineEdit*> () )
    {
        field->setMinimumSize ( 336, 34 );
        field->selectAll ();
    }
    if ( auto* row = dialog.findChild<QDialogButtonBox*> () )
    {
        row->layout ()->setSpacing ( 8 );
        for ( auto* action : row->buttons () )
            action->setFixedSize ( 96, 32 );
    }
    if ( dialog.exec () == QDialog::Accepted )
        setCaption ( dialog.textValue () );
}
void PinWindow::pinTop ()
{
    const auto posNow = pos ();
    setWindowFlag ( Qt::WindowStaysOnTopHint, !windowFlags ().testFlag ( Qt::WindowStaysOnTopHint ) );
    move ( posNow );
    show ();
    raise ();
}
bool PinWindow::focusNextPrevChild ( bool forward )
{
    emit cycle ( forward ? 1 : -1 );
    return true;
}
void PinWindow::keyPressEvent ( QKeyEvent* e )
{
    const auto translate = PixProfile::translationKey ();
    if ( !e->modifiers () && !translate.isEmpty () && e->key () == translate.front ().unicode () )
    {
        if ( !e->isAutoRepeat () )
            emit action ( Output::Translate, image );
    }
    else if ( e->modifiers () == Qt::ShiftModifier && e->key () == Qt::Key_D )
    {
        if ( !e->isAutoRepeat () )
            inspectQr ( this, image );
    }
    else if ( e->modifiers () == Qt::ShiftModifier && ( e->key () == Qt::Key_C || e->key () == Qt::Key_F ) )
    {
        if ( !e->isAutoRepeat () )
            emit action ( e->key () == Qt::Key_C ? Output::CopyText : Output::Formula, image );
    }
    else if ( e->matches ( QKeySequence::Copy ) )
    {
        const auto value = selectedText ();
        if ( value.isEmpty () )
            emit action ( Output::Copy, image );
        else
        {
            qApp->clipboard ()->setText ( value );
            hint ( "文字已复制" );
        }
    }
    else if ( e->matches ( QKeySequence::SelectAll ) && textMode )
    {
        anchor = 0;
        extent = int ( words.size () ) - 1;
        update ();
    }
    else if ( e->key () == Qt::Key_S && e->modifiers () == ( Qt::ControlModifier | Qt::ShiftModifier ) )
        emit action ( Output::QuickSave, image );
    else if ( e->matches ( QKeySequence::Save ) )
        emit action ( Output::Save, image );
    else if ( e->key () == Qt::Key_Escape )
    {
        if ( recognizer )
            cancelRecognition ();
        else if ( textMode )
            setTextMode ( false );
        else if ( !isLocked () )
            close ();
        else
            hint ( groupLocked ? "按 G 管理分组锁定" : "按 L 解锁后关闭" );
    }
    else if ( e->key () == Qt::Key_L )
        toggle ();
    else if ( e->key () == Qt::Key_E )
        emit action ( e->modifiers ().testFlag ( Qt::ShiftModifier ) ? Output::Formula : Output::OCR, image );
    else if ( e->key () == Qt::Key_I )
        toggleText ();
    else if ( e->key () == Qt::Key_Space )
        emit edit ( image );
    else if ( e->key () == Qt::Key_F2 )
        rename ();
    else if ( e->key () == Qt::Key_T )
        pinTop ();
    else if ( e->key () == Qt::Key_V && !e->modifiers () )
        emit isolate ();
    else if ( e->key () == Qt::Key_G && !e->modifiers () )
        emit groups ();
    else if ( e->key () == Qt::Key_3 && e->modifiers () == Qt::ControlModifier )
        emit restore ();
    else if ( !isLocked () && e->key () == Qt::Key_0 )
        setZoom ( 1 );
    else if ( !isLocked () && e->key () == Qt::Key_R && !e->modifiers () )
        toggleThumbnail ();
    else if ( !isLocked () && !e->modifiers () && ( e->key () == Qt::Key_1 || e->key () == Qt::Key_2 ) )
        rotate ( e->key () == Qt::Key_1 ? 90 : -90 );
    else if ( !isLocked () && e->key () >= Qt::Key_Left && e->key () <= Qt::Key_Down )
    {
        if ( QGuiApplication::platformName ().startsWith ( "wayland" ) )
        {
            hint ( "Wayland 下请按住 Alt 拖动贴图" );
            return;
        }
        const int step = e->modifiers ().testFlag ( Qt::ShiftModifier ) ? 10 : 1;
        move (
            pos ()
            + QPoint (
                  ( e->key () == Qt::Key_Right ) - ( e->key () == Qt::Key_Left ),
                  ( e->key () == Qt::Key_Down ) - ( e->key () == Qt::Key_Up )
              ) * step
        );
    }
    else
        QWidget::keyPressEvent ( e );
}
void PinWindow::menu ( QPoint pos )
{
    QMenu popup ( this );
    auto  selected = selectedText ();
    if ( !selected.isEmpty () )
        popup.addAction (
            "复制所选文字\tCtrl+C",
            [ selected ]
            {
                qApp->clipboard ()->setText ( selected );
            }
        );
    popup.addAction (
        selected.isEmpty () ? "复制图片\tCtrl+C" : "复制图片",
        [ this ]
        {
            emit action ( Output::Copy, image );
        }
    );
    popup.addAction (
        recognizer ? "取消识别\tI"
        : textMode ? "退出选字\tI"
                   : "直接选字\tI",
        [ this ]
        {
            toggleText ();
        }
    );
    popup.addAction (
        "另存为        Ctrl+S",
        [ this ]
        {
            emit action ( Output::Save, image );
        }
    );
    popup.addAction (
        "编辑标注\tSpace",
        [ this ]
        {
            emit edit ( image );
        }
    );
    popup.addAction ( glyph ( QrScan ), "识别二维码\tShift+D", [ this ] { inspectQr ( this, image ); } );
    popup.addAction (
        "文字识别    E",
        [ this ]
        {
            emit action ( Output::OCR, image );
        }
    );
    popup.addAction (
        "识别并复制文字\tShift+C",
        [ this ]
        {
            emit action ( Output::CopyText, image );
        }
    );
    const auto translate = PixProfile::translationKey ();
    popup.addAction (
        translate.isEmpty () ? QString ( "翻译" ) : "翻译\t" + translate,
        [ this ]
        {
            emit action ( Output::Translate, image );
        }
    );
    popup.addAction (
        "公式识别\tShift+F",
        [ this ]
        {
            emit action ( Output::Formula, image );
        }
    );
    popup.addSeparator ();
    popup.addAction (
        glyph ( Palette, border ),
        "移动或管理分组 · " + QString ( groupName ).replace ( "&", "&&" ) + "\tG",
        [ this ]
        {
            emit groups ();
        }
    );
    popup
        .addAction (
            glyph ( Focus ),
            thumbnail ? "恢复完整贴图\tR" : "聚焦缩略图\tR",
            [ this ]
            {
                toggleThumbnail ();
            }
        )
        ->setEnabled ( !isLocked () );
    popup
        .addAction (
            glyph ( Select ),
            "开启鼠标穿透…",
            [ this ]
            {
                beginPassing ();
            }
        )
        ->setEnabled ( !isLocked () && !passing );
    popup.addAction (
        groupLocked ? "本组已锁定 · 管理分组"
        : locked    ? "解锁位置    L"
                    : "锁定位置    L",
        [ this ]
        {
            toggle ();
        }
    );
    popup.addAction (
        "贴图名称\tF2",
        [ this ]
        {
            rename ();
        }
    );
    popup.addAction (
        windowFlags ().testFlag ( Qt::WindowStaysOnTopHint ) ? "取消置顶\tT" : "贴图置顶\tT",
        [ this ]
        {
            pinTop ();
        }
    );
    popup.addAction (
        "仅显示此贴图\tV",
        [ this ]
        {
            emit isolate ();
        }
    );
    popup
        .addAction (
            "实际大小\t0",
            [ this ]
            {
                setZoom ( 1 );
            }
        )
        ->setEnabled ( !isLocked () );
    auto transform = popup.addMenu ( "旋转与不透明度" );
    transform->setEnabled ( !isLocked () );
    transform->addAction (
        "顺时针旋转\t1",
        [ this ]
        {
            rotate ();
        }
    );
    transform->addAction (
        "逆时针旋转\t2",
        [ this ]
        {
            rotate ( -90 );
        }
    );
    transform->addSeparator ();
    for ( int n : { 100, 90, 75, 50, 25 } )
        transform->addAction (
            QString ( "不透明度 %1%" ).arg ( n ),
            [ this, n ]
            {
                setAlpha ( n / 100. );
            }
        );
    popup.addSeparator ();
    popup
        .addAction (
            "关闭贴图\tEsc",
            [ this ]
            {
                close ();
            }
        )
        ->setEnabled ( !isLocked () );
    popup.exec ( pos );
}
void PinWindow::contextMenuEvent ( QContextMenuEvent* e )
{
    // On Linux the mouse context event can arrive on press. Defer that menu
    // to release so a right drag can frame the thumbnail.
    if ( e->reason () != QContextMenuEvent::Mouse )
        menu ( mapToGlobal ( rect ().center () ) );
    e->accept ();
}
LongWindow::LongWindow ( QImage first, QRect selection, QSize size, std::function<QImage ()> provider )
    : region ( selection )
    , full ( size )
{
    setAttribute ( Qt::WA_DeleteOnClose );
    setWindowTitle ( "AstraShot · 长截图" );
    setWindowFlag ( Qt::WindowMinimizeButtonHint );
    resize ( 848, 635 );
    pages           = new QStackedLayout ( this );
    auto manualPage = new QWidget;
    pages->addWidget ( manualPage );
    automatic = new ScrollPage ( this, std::move ( provider ) );
    pages->addWidget ( automatic );
    connect (
        automatic,
        &ScrollPage::back,
        this,
        [ this ]
        {
            pages->setCurrentIndex ( 0 );
            setWindowTitle ( "AstraShot · 长截图" );
            emit scrollStatus ( {} );
        }
    );
    connect (
        automatic,
        &ScrollPage::statusChanged,
        this,
        [ this ] ( const QString& status )
        {
            setWindowTitle ( status + " · AstraShot" );
            emit scrollStatus ( status );
        }
    );
    connect (
        automatic,
        &ScrollPage::save,
        this,
        [ this ] ( const QImage& image )
        {
            emit action ( Output::Save, image );
        }
    );
    connect (
        automatic,
        &ScrollPage::copy,
        this,
        [ this ] ( const QImage& image )
        {
            emit action ( Output::Copy, image );
        }
    );
    connect (
        automatic,
        &ScrollPage::edit,
        this,
        [ this ] ( const QImage& image )
        {
            emit edit ( image );
            close ();
        }
    );
    auto layout = new QHBoxLayout ( manualPage );
    layout->setContentsMargins ( 20, 20, 20, 20 );
    layout->setSpacing ( 20 );
    scroll  = new QScrollArea;
    preview = new StitchPreview ( scroll, frames, false );
    layout->addWidget ( scroll, 1 );
    auto side = stitchControls ( layout, 267 );
    auto top  = new QHBoxLayout;
    top->addWidget ( label ( "长截图", "title" ) );
    top->addStretch ();
    direction = new StitchDirection (
        "manual",
        [ this ] ( StitchAxis mode )
        {
            if ( !canvas.isEmpty () && !mode.fits ( canvas ) )
            {
                direction->select ( axis );
                status->setText ( "所选方向超过 32,000 像素，请先移除原图。" );
                return;
            }
            axis = mode;
            refresh ();
        }
    );
    top->addWidget ( direction );
    side->addLayout ( top );
    info = label ( "按顺序拼接同宽图片", "muted" );
    side->addWidget ( info );
    side->addWidget ( button (
        "滚动自动拼接",
        Join,
        "primary",
        [ this ]
        {
            pages->setCurrentWidget ( automatic );
            automatic->enter ( region, full, axis, autoCrop->isChecked () );
        }
    ) );
    directions = label ( "", "muted" );
    directions->setWordWrap ( true );
    side->addWidget ( directions );
    side->addWidget ( button (
        "截下一屏   ·   3 秒",
        Focus,
        "",
        [ this ]
        {
            emit captureNext ();
        }
    ) );
    side->addWidget ( button (
        "从文件添加",
        Open,
        "",
        [ this ]
        {
            import ();
        }
    ) );
    autoCrop = new QCheckBox ( "回滚时自动裁剪" );
    autoCrop->setObjectName ( "manualAutoCrop" );
    autoCrop->setChecked ( PixProfile::values ().value ( "Screenshot.Long Screenshot.AutoCrop" ).toBool () );
    autoCrop->setToolTip ( "截下一屏时仅裁剪能完整匹配的位置。导入文件不会触发裁剪。" );
    side->addWidget ( autoCrop );
    auto row = new QHBoxLayout;
    row->addWidget ( label ( "末段重叠" ) );
    row->setSpacing ( 3 );
    row->addStretch ();
    overlap = new QSpinBox;
    overlap->setObjectName ( "manualOverlap" );
    overlap->setAccessibleName ( "末段重叠像素" );
    overlap->setSuffix ( " px" );
    overlap->setAlignment ( Qt::AlignCenter );
    overlap->setButtonSymbols ( QAbstractSpinBox::NoButtons );
    overlap->setFixedWidth ( 96 );
    less = actionButton (
        Minus,
        "减少重叠 1 px",
        [ this ]
        {
            overlap->stepDown ();
        }
    );
    more = actionButton (
        Plus,
        "增加重叠 1 px",
        [ this ]
        {
            overlap->stepUp ();
        }
    );
    less->setAutoRepeat ( true );
    more->setAutoRepeat ( true );
    row->addWidget ( less );
    row->addWidget ( overlap );
    row->addWidget ( more );
    side->addLayout ( row );
    connect (
        overlap,
        &QSpinBox::valueChanged,
        this,
        [ this ] ( int value )
        {
            if ( frames.size () < 2 )
                return;
            frames.last ().skip = value;
            refresh ();
        }
    );
    status = label ( "", "muted" );
    status->setWordWrap ( true );
    side->addWidget ( status );
    undo = button (
        "移除末段",
        Undo,
        "",
        [ this ]
        {
            if ( frames.isEmpty () )
                return;
            frames.removeLast ();
            refresh ();
        }
    );
    side->addWidget ( undo );
    side->addStretch ();
    auto out = new QHBoxLayout;
    copy     = button (
        "复制",
        Copy,
        "",
        [ this ]
        {
            send ( false, Output::Copy );
        }
    );
    save = button (
        "保存",
        Save,
        "",
        [ this ]
        {
            send ( false, Output::Save );
        }
    );
    out->addWidget ( copy );
    out->addWidget ( save );
    side->addLayout ( out );
    done = button (
        "继续标注",
        Pen,
        "primary",
        [ this ]
        {
            send ( true );
        }
    );
    side->addWidget ( done );
    refresh ();
    if ( !first.isNull () )
        append ( first );
}
QImage LongWindow::result () const
{
    return pages->currentWidget () == automatic ? automatic->result () : stitch ( frames, axis, canvas );
}
void LongWindow::send ( bool annotate, Output request )
{
    auto image = result ();
    if ( image.isNull () )
    {
        status->setText ( "内存不足，请移除末段后再试。" );
        return;
    }
    if ( annotate )
    {
        emit edit ( image );
        close ();
    }
    else
        emit action ( request, image );
}
bool LongWindow::autoActive () const
{
    return automatic && automatic->inProgress ();
}
void LongWindow::finishScroll ()
{
    automatic->stop ();
}
void LongWindow::changeEvent ( QEvent* event )
{
    QDialog::changeEvent ( event );
    if ( event->type () == QEvent::WindowStateChange && automatic && automatic->running () && !isMinimized ()
         && ( static_cast<QWindowStateChangeEvent*> ( event )->oldState () & Qt::WindowMinimized ) )
        automatic->pause ();
}
void LongWindow::reject ()
{
    automatic->leave ();
    QDialog::reject ();
}
void LongWindow::import ()
{
    const auto paths = selectImages ( this, true, axis.horizontal () );
    for ( const auto& file : paths )
        append ( loadPicture ( file ) );
}
void LongWindow::captured ( const QImage& image )
{
    auto next = !region.isEmpty () && image.size () == full ? image.copy ( region ) : image;
    if ( frames.size () > 1 && next.size () == frames.constLast ().source.size () )
    {
        next = next.convertToFormat ( QImage::Format_ARGB32_Premultiplied );
        if ( !next.isNull () && rollback ( next ) )
            return;
    }
    append ( std::move ( next ) );
}
bool LongWindow::rollback ( const QImage& next )
{
    // Verify every returning pixel against the existing bands without copying
    // the whole canvas (or even constructing a full-sized comparison frame).
    const auto& last  = frames.constLast ();
    const int   match = overlapRows ( next, last.source, axis );
    const int   span = axis.span ( canvas ), length = axis.length ( next.size () );
    const int   back = length - match, top = axis.length ( canvas ) - length - back;
    if ( match <= 0 || top < 0 )
        return false;
    int start = 0;
    for ( const auto& frame : std::as_const ( frames ) )
    {
        int end   = start + frame.length ( axis );
        int first = qMax ( start, top ), count = qMin ( end, top + length ) - first;
        if ( count > 0 )
        {
            const auto src  = axis.band ( first - start + frame.skip, count, span );
            const auto dest = axis.band ( first - top, count, span );
            for ( int i = 0; i < src.height (); ++i )
            {
                if ( std::memcmp (
                         frame.source.constScanLine ( src.y () + i ) + src.x () * 4,
                         next.constScanLine ( dest.y () + i ) + dest.x () * 4,
                         size_t ( src.width () ) * 4
                     ) )
                    return false;
            }
        }
        start = end;
        if ( start >= top + length )
            break;
    }
    if ( !back )
    {
        status->setText ( "画面未变化，未重复添加。" );
        return true;
    }
    if ( !autoCrop->isChecked () )
    {
        status->setText ( "检测到回滚，已保留原图。" );
        return true;
    }
    int remove = back, retained = int ( frames.size () );
    while ( retained > 1 && remove >= frames.at ( retained - 1 ).length ( axis ) )
    {
        remove -= frames.at ( retained - 1 ).length ( axis );
        --retained;
    }
    if ( remove > 0 )
    {
        const auto& source = frames.at ( retained - 1 );
        const int   keep   = source.length ( axis ) - remove;
        if ( source.source.size () == next.size () && retained > 1
             && length - keep <= axis.length ( frames.at ( retained - 2 ).source.size () ) )
            frames[ retained - 1 ] = { next, length - keep };
        else
        {
            auto prefix = source.source.copy ( axis.band ( 0, source.skip + keep, span ) );
            if ( prefix.isNull () )
            {
                status->setText ( "内存不足，原图已保留。" );
                return true;
            }
            frames[ retained - 1 ].source = std::move ( prefix );
        }
    }
    frames.resize ( retained );
    refresh ();
    status->setText ( axis.horizontal () ? "已按回滚位置裁剪右侧。" : "已按回滚位置裁剪末段。" );
    return true;
}
void LongWindow::append ( QImage image )
{
    const int span = axis.span ( image.size () );
    if ( image.isNull () || ( !frames.isEmpty () && span != axis.span ( canvas ) ) )
    {
        status->setText (
            axis.horizontal () ? "无法添加。请确认图片可读取，且各段高度相同。"
                               : "无法添加。请确认图片可读取，且各段宽度相同。"
        );
        return;
    }
    // Full manual frames remain adjustable after undo. Bound their storage,
    // even if most of every new image overlaps an earlier one.
    qint64 held = 0;
    for ( const auto& frame : std::as_const ( frames ) )
        held += frame.source.sizeInBytes ();
    if ( !axis.fits ( image.size () )
         || held + qint64 ( image.width () ) * image.height () * 4 > 90000000LL * 4 + 48LL * 1024 * 1024 )
    {
        status->setText ( "图片过大或保留的原图过多，请移除末段或缩小选区。" );
        return;
    }
    image = image.convertToFormat ( QImage::Format_ARGB32_Premultiplied );
    if ( image.isNull () )
    {
        status->setText ( "内存不足，原图已保留。" );
        return;
    }
    if ( image.devicePixelRatio () != 1 )
        image.setDevicePixelRatio ( 1 );
    const int skip   = frames.isEmpty () ? 0 : overlapRows ( frames.constLast ().source, image, axis );
    const int length = ( frames.isEmpty () ? 0 : axis.length ( canvas ) ) + axis.length ( image.size () ) - skip;
    if ( !axis.fits ( axis.size ( length, span ) ) )
    {
        status->setText (
            axis.horizontal () ? "超过 32,000 列或 9,000 万像素，未添加。" : "超过 32,000 行或 9,000 万像素，未添加。"
        );
        return;
    }
    frames.append ( { std::move ( image ), skip } );
    refresh ();
}
void LongWindow::refresh ()
{
    const bool several = frames.size () > 1;
    direction->setEnabled ( !several );
    directions->setText (
        axis.horizontal () ? "向右滚动，或从左到右添加同高图片。" : "向下滚动，或从上到下添加同宽图片。"
    );
    int length = 0;
    for ( const auto& part : std::as_const ( frames ) )
        length += part.length ( axis );
    const int span = frames.isEmpty () ? 0 : axis.span ( frames.constFirst ().source.size () );
    canvas         = frames.isEmpty () ? QSize () : axis.size ( length, span );
    const QSignalBlocker blocked ( overlap );
    overlap->setEnabled ( several );
    const auto skip      = several ? frames.constLast ().skip : 0;
    const int  maxLength = span ? qMin ( 32000, 90000000 / span ) : 0;
    const int  maximum   = several ? qMin (
                                         axis.length ( frames.constLast ().source.size () ),
                                         axis.length ( frames.at ( frames.size () - 2 ).source.size () )
                                     )
                                   : 0;
    overlap->setRange ( qMax ( 0, length + skip - maxLength ), maximum );
    overlap->setValue ( skip );
    less->setEnabled ( several && skip > overlap->minimum () );
    more->setEnabled ( several && skip < maximum );
    for ( auto* b : { undo, done, copy, save } )
        b->setEnabled ( !frames.isEmpty () );
    preview->display ( canvas, axis );
    status->clear ();
    if ( frames.isEmpty () )
    {
        info->setText ( axis.horizontal () ? "按顺序拼接同高图片" : "按顺序拼接同宽图片" );
        return;
    }
    info->setText (
        QString ( "%1 段    ·    %2 × %3 px" ).arg ( frames.size () ).arg ( canvas.width () ).arg ( canvas.height () )
    );
    if ( several )
    {
        if ( !skip )
            status->setText ( "当前为直接拼接，可手动增加重叠。" );
        else if ( !frames.constLast ().length ( axis ) )
            status->setText ( "末段可能重复，请检查预览。" );
        else
            status->setText ( "虚线标出接缝，调整重叠可微调。" );
    }
}
