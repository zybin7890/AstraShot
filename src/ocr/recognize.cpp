// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "inplace_text_overlay.h"
#include "pin_window.h"
#include "profile.h"
#include "recognition.h"
#include "theme.h"
#include "toolprocess.h"
#include "translate.h"
#include "ui.h"

#include <cmath>
#include <QApplication>
#include <QBuffer>
#include <QButtonGroup>
#include <QClipboard>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTableWidget>
#include <QtConcurrent/QtConcurrentRun>
#include <QTextDocumentFragment>
#include <QWheelEvent>

namespace
{
class Original final : public QWidget
{
    QImage  image;
    QPointF offset, press;
    qreal   zoom = 1;
    QRectF  area () const
    {
        return QRectF ( rect () ).adjusted ( 8, 8, -8, -8 );
    }
    QSizeF scaled () const
    {
        return QSizeF ( image.size () ).scaled ( area ().size (), Qt::KeepAspectRatio ) * zoom;
    }
    void constrain ()
    {
        const auto extra = ( scaled () - area ().size () ) * .5;
        const auto x = qMax ( 0., extra.width () ), y = qMax ( 0., extra.height () );
        offset = { qBound ( -x, offset.x (), x ), qBound ( -y, offset.y (), y ) };
    }
    void magnify ( QPointF anchor, qreal factor )
    {
        const qreal next     = qBound ( 1., factor, 12. );
        const auto  relative = anchor - area ().center ();
        offset               = relative - ( relative - offset ) * ( next / zoom );
        zoom                 = next;
        constrain ();
        update ();
        setCursor ( zoom > 1 ? Qt::OpenHandCursor : Qt::ArrowCursor );
    }

public:
    explicit Original ()
    {
        setMinimumHeight ( 64 );
        setObjectName ( "referenceImage" );
        setAccessibleName ( "原图对照" );
        setToolTip ( "滚轮缩放，拖动查看细节，双击放大或还原" );
    }
    void setImage ( const QImage& source )
    {
        image  = source;
        offset = {};
        zoom   = 1;
        update ();
    }
    const QImage& picture () const
    {
        return image;
    }
    void wheelEvent ( QWheelEvent* e ) override
    {
        auto delta = e->angleDelta ().y ();
        if ( !delta )
            delta = e->pixelDelta ().y () * 2;
        if ( !delta )
            return e->ignore ();
        magnify ( e->position (), zoom * std::pow ( 1.25, delta / 120. ) );
        e->accept ();
    }
    void mouseDoubleClickEvent ( QMouseEvent* e ) override
    {
        if ( e->button () == Qt::LeftButton )
            magnify ( e->position (), zoom > 1 ? 1. : 3. );
    }
    void mousePressEvent ( QMouseEvent* e ) override
    {
        if ( e->button () == Qt::LeftButton && zoom > 1 )
        {
            press = e->position () - offset;
            setCursor ( Qt::ClosedHandCursor );
        }
    }
    void mouseMoveEvent ( QMouseEvent* e ) override
    {
        if ( e->buttons ().testFlag ( Qt::LeftButton ) && cursor ().shape () == Qt::ClosedHandCursor )
        {
            offset = e->position () - press;
            constrain ();
            update ();
        }
    }
    void mouseReleaseEvent ( QMouseEvent* e ) override
    {
        if ( e->button () == Qt::LeftButton )
            setCursor ( zoom > 1 ? Qt::OpenHandCursor : Qt::ArrowCursor );
    }
    void resizeEvent ( QResizeEvent* ) override
    {
        if ( !image.isNull () )
            constrain ();
    }
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter painter ( this );
        painter.setRenderHint ( QPainter::Antialiasing );
        painter.setPen ( Theme::tokens ().borderStrong );
        painter.setBrush ( Theme::tokens ().cardBg );
        painter.drawRoundedRect ( QRectF ( rect () ).adjusted ( .5, .5, -.5, -.5 ), 9, 9 );
        if ( image.isNull () || area ().isEmpty () )
            return;
        painter.setClipRect ( area () );
        QRectF target ( QPointF (), scaled () );
        target.moveCenter ( area ().center () + offset );
        painter.setRenderHint ( QPainter::SmoothPixmapTransform );
        painter.drawImage ( target, image );
    }
};

class RecognitionDialog : public QDialog
{
    QPointer<QProcess> active;
    void               cancel ()
    {
        cancelToolProcess ( active.data (), this );
        active.clear ();
    }

protected:
    explicit RecognitionDialog ( QWidget* parent )
        : QDialog ( parent )
    {
        connect (
            this,
            &QDialog::finished,
            this,
            [ this ]
            {
                cancel ();
            }
        );
    }
    ~RecognitionDialog () override
    {
        cancel ();
    }
    QProcess* newWorker ()
    {
        active = new QProcess ( this );
        return active.data ();
    }
};

class FormulaReview final : public RecognitionDialog
{
    Original*       original = new Original;
    QPlainTextEdit* source   = new QPlainTextEdit;
    QLabel*         status   = label ( "准备识别…", "muted" );
    QButtonGroup*   modes    = new QButtonGroup ( this );
    QPushButton*    copy;
    void            finish ( QString message, QString tex = {} )
    {
        source->setReadOnly ( false );
        source->setPlainText ( tex );
        source->setPlaceholderText ( "输入或粘贴 LaTeX" );
        source->setFocus ();
        status->setText ( message );
    }
    void run ( const QString& exe, const QByteArray& png )
    {
        if ( !isVisible () )
            return;
        if ( png.isEmpty () )
            return finish ( "无法读取原图，请重新框选公式。" );
        auto* worker = newWorker ();
        worker->setStandardErrorFile ( QProcess::nullDevice () );
        connect (
            worker,
            &QProcess::errorOccurred,
            this,
            [ this ] ( auto err )
            {
                if ( err == QProcess::FailedToStart )
                    finish ( "无法启动识别器，请检查 astrashot-formula。" );
            }
        );
        connect (
            worker,
            &QProcess::finished,
            this,
            [ this, worker ] ( int code, QProcess::ExitStatus state )
            {
                const auto text = QString::fromUtf8 ( worker->readAllStandardOutput () ).trimmed ();
                worker->deleteLater ();
                if ( state != QProcess::NormalExit || code == 4 )
                    return finish ( "模型加载失败，请检查公式组件。" );
                if ( code || text.isEmpty () )
                    return finish ( "未识别出公式，请只框选单行公式重试。" );
                finish ( "已识别，请对照原图校对。", text );
            }
        );
        status->setText ( "正在本机识别…" );
        worker->start ( exe, QStringList{} );
        worker->write ( png );
        worker->closeWriteChannel ();
    }
    void copyResult ()
    {
        auto text = source->toPlainText ().trimmed ();
        if ( text.isEmpty () )
            return;
        if ( modes->checkedId () == 1 )
            text = "$" + text + "$";
        else if ( modes->checkedId () == 2 )
            text = "\\[\n" + text + "\n\\]";
        QApplication::clipboard ()->setText ( text );
        status->setText ( "已复制到剪贴板。" );
    }

public:
    explicit FormulaReview ( QWidget* parent )
        : RecognitionDialog ( parent )
    {
        setWindowTitle ( "AstraShot · 公式识别" );
        setObjectName ( "formulaRecognition" );
        setAttribute ( Qt::WA_DeleteOnClose );
        resize ( 686, 460 );
        auto* box = new QVBoxLayout ( this );
        box->setContentsMargins ( 22, 20, 22, 20 );
        box->setSpacing ( 13 );
        auto* top = new QHBoxLayout;
        top->addWidget ( label ( "公式识别", "title" ) );
        top->addSpacing ( 5 );
        top->addWidget ( label ( "本机处理", "badge" ) );
        top->addStretch ();
        top->addWidget ( label ( "滚轮缩放原图", "hint" ) );
        box->addLayout ( top );
        box->addWidget ( original, 5 );
        auto* row = new QHBoxLayout;
        row->addWidget ( label ( "LaTeX", "section" ) );
        row->addStretch ();
        auto* picker = new QWidget;
        picker->setObjectName ( "formulaPicker" );
        picker->setStyleSheet ( QString (
            "QWidget#formulaPicker{background:%1;border:1px solid %2;border-radius:7px;}"
            "QPushButton{background:transparent;color:%3;padding:4px 12px;border:none;border-radius:5px;}"
            "QPushButton:hover{color:%4;background:%5;}"
            "QPushButton:checked{background:%6;color:#ffffff;font-weight:600;}"
        )
                .arg (
                    Theme::tokens ().surfaceBg.name (),
                    Theme::tokens ().border.name ( QColor::HexArgb ),
                    Theme::tokens ().textSecondary.name (),
                    Theme::tokens ().textPrimary.name (),
                    Theme::tokens ().hoverBg.name (),
                    Theme::accentColor ().name ()
                ) );
        auto* bar = new QHBoxLayout ( picker );
        bar->setContentsMargins ( 3, 3, 3, 3 );
        bar->setSpacing ( 1 );
        for ( auto mode : QStringList{ "源码", "行内", "独立行" } )
        {
            const int i = modes->buttons ().size ();
            auto*     b = new QPushButton ( mode );
            b->setCheckable ( true );
            b->setAutoDefault ( false );
            b->setCursor ( Qt::PointingHandCursor );
            b->setToolTip ( QStringList{ "仅复制公式内容", "复制为 $…$", "复制为 \\[…\\]" }[ i ] );
            modes->addButton ( b, i );
            bar->addWidget ( b );
            b->setChecked ( !i );
        }
        connect (
            modes,
            &QButtonGroup::idClicked,
            this,
            [ this ] ( int id )
            {
                if ( copy->isEnabled () )
                    status->setText ( modes->button ( id )->toolTip () );
            }
        );
        row->addWidget ( picker );
        box->addLayout ( row );
        source->setObjectName ( "formulaSource" );
        source->setAccessibleName ( "LaTeX 源码" );
        source->setStyleSheet ( QString (
            "QPlainTextEdit{padding:12px;font-family:'DejaVu Sans Mono',Consolas,monospace;font-size:15px;}"
            "QPlainTextEdit:focus{border-color:%1;}"
        )
                .arg ( Theme::accentColor ().name () ) );
        source->setReadOnly ( true );
        source->setTabChangesFocus ( true );
        source->setPlaceholderText ( "识别完成后，可在这里修改公式" );
        source->setMinimumHeight ( 68 );
        box->addWidget ( source, 3 );
        auto* bottom = new QHBoxLayout;
        status->setObjectName ( "formulaStatus" );
        status->setStyleSheet ( QString ( "font-size:12px;color:%1;" ).arg ( Theme::tokens ().textSecondary.name () ) );
        status->setWordWrap ( true );
        bottom->addWidget ( status, 1 );
        bottom->addWidget ( button (
            "关闭",
            Close,
            "",
            [ this ]
            {
                close ();
            }
        ) );
        copy = button (
            "复制公式",
            Copy,
            "primary",
            [ this ]
            {
                copyResult ();
            }
        );
        copy->setEnabled ( false );
        copy->setMinimumWidth ( 112 );
        copy->setToolTip ( "复制公式   Ctrl+Enter" );
        bottom->addWidget ( copy );
        box->addLayout ( bottom );
        connect (
            source,
            &QPlainTextEdit::textChanged,
            this,
            [ this ]
            {
                copy->setEnabled ( !source->toPlainText ().trimmed ().isEmpty () );
                if ( source->document ()->isModified () )
                    status->setText ( "校对后按 Ctrl+Enter 复制。" );
            }
        );
        for ( auto key : { Qt::Key_Enter, Qt::Key_Return } )
            connect (
                new QShortcut ( QKeySequence ( Qt::CTRL | key ), this ),
                &QShortcut::activated,
                copy,
                &QPushButton::click
            );
    }
    void start ( QImage image )
    {
        original->setImage ( image );
        if ( image.isNull () || qint64 ( image.width () ) * image.height () > 16000000 )
            return finish ( "请把选区缩小到一行公式后重试。" );
#ifdef Q_OS_WIN
        const auto exe = QCoreApplication::applicationDirPath () + "/astrashot-formula.exe";
#else
        const QString exe = "/usr/lib/astrashot/astrashot-formula";
#endif
        if ( !QFileInfo ( exe ).isExecutable () )
            return finish ( "自动识别需安装 astrashot-formula 组件。" );
        auto* work = new QFutureWatcher<QByteArray> ( this );
        connect (
            work,
            &QFutureWatcherBase::finished,
            this,
            [ this, work, exe ]
            {
                work->deleteLater ();
                run ( exe, work->result () );
            }
        );
        work->setFuture (
            QtConcurrent::run (
                [ image = std::move ( image ) ]
                {
                    double       scale   = 1.0;
                    const QImage prepped = InplaceTextOverlay::preprocessForOcr ( image, scale );
                    QByteArray   result;
                    QBuffer      buffer ( &result );
                    if ( !buffer.open ( QIODevice::WriteOnly ) || !prepped.save ( &buffer, "PNG" ) )
                        return QByteArray{};
                    return result;
                }
            )
        );
    }
};

class Review final : public RecognitionDialog
{
    Original*       original = new Original;
    QSplitter*      splitter = new QSplitter ( Qt::Vertical );
    QStackedWidget* pages    = new QStackedWidget;
    QPlainTextEdit* document = new QPlainTextEdit;
    QTableWidget*   grid     = new QTableWidget;
    QLabel*         notice   = label ( "正在本机识别…", "muted" );
    QLabel*         count    = label ( {}, "muted" );
    QPushButton*    copy;
    QPushButton*    save;
    QPushButton*    tables;
    QPushButton*    translate;
    QString         language = QSettings ().value ( "language", "chi_sim+eng" ).toString ();
    bool            loaded   = false;
    const Output    action;

    bool tableMode () const
    {
        return pages->currentIndex () == 1;
    }
    void refresh ()
    {
        const bool table = tableMode ();
        count->setText (
            table ? QString ( "%1 行   %2 列" ).arg ( grid->rowCount () ).arg ( grid->columnCount () )
                  : QString ( "%1 字符" ).arg ( document->document ()->characterCount () - 1 )
        );
        copy->setText ( table ? "复制表格" : "复制文字" );
        save->setText ( table ? "导出 Excel" : "导出 Word" );
        bool ready = loaded && ( table ? grid->rowCount () > 0 : !document->document ()->isEmpty () );
        copy->setEnabled ( ready );
        save->setEnabled ( ready );
        translate->setEnabled ( ready );
        if ( loaded )
            notice->setText ( table ? "双击编辑单元格。文字和表格可分别校对。" : "可在下方校对文字，或选中一段复制。" );
    }
    recognition::Sheet cells ( bool selection ) const
    {
        const auto ranges = grid->selectedRanges ();
        const bool some   = selection && !ranges.isEmpty ();
        const auto area   = some ? ranges.constFirst ()
                                 : QTableWidgetSelectionRange ( 0, 0, grid->rowCount () - 1, grid->columnCount () - 1 );
        recognition::Sheet result;
        for ( int r = area.topRow (); r <= area.bottomRow (); ++r )
        {
            QStringList row;
            for ( int c = area.leftColumn (); c <= area.rightColumn (); ++c )
            {
                const auto item = grid->item ( r, c );
                row.append ( item ? item->text () : QString () );
            }
            result.append ( row );
        }
        return result;
    }
    QString resultText ( bool selection ) const
    {
        if ( !loaded )
            return {};
        const auto cursor = document->textCursor ();
        return tableMode ()           ? recognition::tabbed ( cells ( selection ) )
             : cursor.hasSelection () ? cursor.selection ().toPlainText ()
                                      : document->toPlainText ();
    }
    void copyResult ( bool selection )
    {
        const auto text = resultText ( selection );
        if ( text.isEmpty () )
            return;
        qApp->clipboard ()->setText ( text );
        notice->setText ( "已复制到剪贴板" );
    }
    void exportResult ()
    {
        const bool  table  = tableMode ();
        const auto  suffix = table ? QString ( ".xlsx" ) : QString ( ".docx" );
        auto        dir    = QStandardPaths::writableLocation ( QStandardPaths::DocumentsLocation );
        const auto  base   = "AstraShot_" + QDateTime::currentDateTime ().toString ( "yyyyMMdd_HHmmss" );
        QFileDialog dialog ( this, table ? "导出 Excel 表格" : "导出 Word 文档", dir );
        dialog.setAcceptMode ( QFileDialog::AcceptSave );
        dialog.setDefaultSuffix ( suffix.mid ( 1 ) );
        dialog.setNameFilter ( table ? "Excel 工作簿 (*.xlsx)" : "Word 文档 (*.docx)" );
        dialog.selectFile ( base + suffix );
        if ( dialog.exec () != QDialog::Accepted || dialog.selectedFiles ().isEmpty () )
            return;
        const auto path = dialog.selectedFiles ().constFirst ();
        if ( !path.endsWith ( suffix, Qt::CaseInsensitive ) )
        {
            notice->setText ( "请使用 " + suffix + " 扩展名。" );
            return;
        }
        QString error;
        bool    ok = table ? recognition::saveExcel ( path, cells ( false ), error )
                           : recognition::saveWord ( path, document->toPlainText (), error );
        notice->setText ( ok ? "已保存 " + QFileInfo ( path ).fileName () : "导出失败，" + error );
    }
    void insert ( bool horizontal )
    {
        if ( grid->columnCount () + horizontal > 128 || grid->rowCount () + !horizontal > 4096
             || ( grid->columnCount () + horizontal ) * ( grid->rowCount () + !horizontal ) > 120000 )
        {
            notice->setText ( "表格较大，请缩小选区后再试。" );
            return;
        }
        int r = grid->currentRow (), c = grid->currentColumn ();
        if ( horizontal )
        {
            c = c < 0 ? grid->columnCount () : c + 1;
            grid->insertColumn ( c );
        }
        else
        {
            r = r < 0 ? grid->rowCount () : r + 1;
            grid->insertRow ( r );
        }
        grid->setCurrentCell ( qMax ( 0, r ), qMax ( 0, c ) );
        refresh ();
    }
    void gridMenu ( QPoint position )
    {
        auto index = grid->indexAt ( position );
        if ( !index.isValid () )
            return;
        if ( !grid->selectionModel ()->isSelected ( index ) )
            grid->setCurrentIndex ( index );
        QMenu menu ( this );
        menu.addAction (
            "复制选区",
            this,
            [ this ]
            {
                copyResult ( true );
            }
        );
        menu.addSeparator ();
        menu.addAction (
            "在下方插入行",
            this,
            [ this ]
            {
                insert ( false );
            }
        );
        menu.addAction (
            "在右边插入列",
            this,
            [ this ]
            {
                insert ( true );
            }
        );
        menu.addSeparator ();
        menu.addAction (
                "删除本行",
                this,
                [ this, index ]
                {
                    grid->removeRow ( index.row () );
                    refresh ();
                }
        )->setEnabled ( grid->rowCount () > 1 );
        menu.addAction (
                "删除本列",
                this,
                [ this, index ]
                {
                    grid->removeColumn ( index.column () );
                    refresh ();
                }
        )->setEnabled ( grid->columnCount () > 1 );
        menu.exec ( grid->viewport ()->mapToGlobal ( position ) );
    }
    void adjustColumns ()
    {
        if ( grid->columnCount () < 1 )
            return;
        // A vertical scrollbar can appear later when the reference is opened.
        const auto* bar   = grid->verticalScrollBar ();
        const int   width = grid->viewport ()->width () - ( bar->isVisible () ? 0 : bar->sizeHint ().width () );
        const int   unit  = qMax ( 104, ( width - 2 ) / grid->columnCount () );
        // Measure the last column before Qt stretches it to the viewport.
        grid->horizontalHeader ()->setStretchLastSection ( false );
        grid->resizeColumnsToContents ();
        for ( int i = 0; i < grid->columnCount (); ++i )
            grid->setColumnWidth ( i, qBound ( unit, grid->columnWidth ( i ) + 18, qMax ( unit, 340 ) ) );
        grid->horizontalHeader ()->setStretchLastSection ( true );
    }
    void fill ( const PinWords& words, const recognition::Lines& rules )
    {
        const auto data = recognition::assemble ( words, rules );
        if ( !data.isEmpty () )
        {
            grid->setUpdatesEnabled ( false );
            grid->setColumnCount ( int ( data.first ().size () ) );
            grid->setRowCount ( int ( data.size () ) );
            for ( int r = 0; r < data.size (); ++r )
                for ( int c = 0; c < data[ r ].size (); ++c )
                    if ( !data[ r ][ c ].isEmpty () )
                        grid->setItem ( r, c, new QTableWidgetItem ( data[ r ][ c ] ) );
            grid->setUpdatesEnabled ( true );
        }
        loaded = true;
        tables->setEnabled ( !data.isEmpty () );
        document->setReadOnly ( false );
        document->setPlainText (
            !data.isEmpty () && data.first ().size () > 1 ? recognition::tabbed ( data )
                                                          : textRange ( words, 0, int ( words.size () ) - 1 )
        );
        refresh ();
        if ( words.isEmpty () )
            notice->setText ( "未检测到文字，请缩小选区后再试。" );
        else if ( data.isEmpty () )
            notice->setText ( "已保留文字。表格较大，可分区识别。" );
    }
    void launch ( const QString& engine, recognition::Input input )
    {
        if ( !isVisible () )
            return;
        if ( input.png.isEmpty () )
        {
            notice->setText ( "无法读取这张图片。" );
            return;
        }
        auto process = newWorker ();
        connect (
            process,
            &QProcess::errorOccurred,
            this,
            [ this, process ]
            {
                notice->setText ( "无法运行识别器。" + process->errorString () );
            }
        );
        connect (
            process,
            &QProcess::finished,
            this,
            [ this, process, size = input.size, rules = input.lines ] ( int code, QProcess::ExitStatus state )
            {
                if ( code || state != QProcess::NormalExit )
                {
                    notice->setText ( "识别失败，请确认已安装所选语言包。" );
                    notice->setToolTip ( QString::fromUtf8 ( process->readAllStandardError () ).trimmed () );
                }
                else
                {
                    fill ( readPinWords ( process->readAllStandardOutput (), size ), rules );
                    if ( isVisible () && translate->isEnabled () && action == Output::Translate )
                        translate->click ();
                    else if (
                        isVisible () && copy->isEnabled () && action == Output::CopyText
                        && !(
                            qobject_cast<PinWindow*> ( parentWidget () )
                            && PixProfile::values ().value ( "System.Text Recognition.CopyTextConfirmation" ).toInt ()
                                   == 4
                        )
                    )
                        copy->click ();
                    else if ( isVisible () && tables->isEnabled () && action == Output::Table )
                        tables->click ();
                }
                process->deleteLater ();
            }
        );
        startTesseract ( process, engine, language );
        process->write ( input.png );
        process->closeWriteChannel ();
    }

public:
    Review ( QWidget* parent, Output requested )
        : RecognitionDialog ( parent )
        , action ( requested )
    {
        const QString title = action == Output::Translate ? "截图翻译" : "文字识别";
        setWindowTitle ( "AstraShot · " + title );
        setAttribute ( Qt::WA_DeleteOnClose );
        setObjectName ( "recognition" );
        resize ( 766, 580 );
        auto* box = new QVBoxLayout ( this );
        box->setContentsMargins ( 22, 20, 22, 20 );
        box->setSpacing ( 12 );
        auto* top = new QHBoxLayout;
        top->addWidget ( label ( title, "title" ) );
        top->addSpacing ( 5 );
        top->addWidget ( label ( "本机处理", "badge" ) );
        top->addStretch ();
        auto* formula = button (
            "公式",
            Formula,
            "",
            [ this ]
            {
                recognizeFormula ( original->picture (), this );
            }
        );
        formula->setToolTip ( "识别原图中的公式，截图选区内可按 Shift+F 直接打开" );
        formula->setStyleSheet ( "QPushButton{padding:6px 9px;}" );
        top->addWidget ( formula );
        auto* compare = button (
            "对照原图",
            Eye,
            "",
            [ this ]
            {
                const bool show = original->isHidden ();
                original->setVisible ( show );
                if ( show )
                    splitter->setSizes ( { splitter->height () / 3, splitter->height () * 2 / 3 } );
            }
        );
        compare->setCheckable ( true );
        compare->setStyleSheet ( QString (
            "QPushButton{padding:6px 10px;}QPushButton:checked{color:#ffffff;background:%1;border-color:%1;}"
        )
                .arg ( Theme::accentColor ().name () ) );
        top->addWidget ( compare );
        top->addSpacing ( 4 );
        auto* picker = new QWidget;
        picker->setObjectName ( "picker" );
        picker->setStyleSheet ( QString (
            "QWidget#picker{background:%1;border:1px solid %2;border-radius:8px;}"
            "QPushButton{background:transparent;color:%3;padding:5px 14px;border:none;border-radius:6px;}"
            "QPushButton:hover{color:%4;background:%5;}"
            "QPushButton:checked{background:%6;color:#ffffff;font-weight:600;}"
        )
                .arg (
                    Theme::tokens ().surfaceBg.name (),
                    Theme::tokens ().border.name ( QColor::HexArgb ),
                    Theme::tokens ().textSecondary.name (),
                    Theme::tokens ().textPrimary.name (),
                    Theme::tokens ().hoverBg.name (),
                    Theme::accentColor ().name ()
                ) );
        auto* tabs = new QHBoxLayout ( picker );
        tabs->setContentsMargins ( 3, 3, 3, 3 );
        tabs->setSpacing ( 2 );
        auto* group = new QButtonGroup ( this );
        auto* plain = button (
            "文字",
            Text,
            "",
            [ this ]
            {
                pages->setCurrentIndex ( 0 );
                refresh ();
            }
        );
        tables = button (
            "表格",
            Box,
            "",
            [ this ]
            {
                pages->setCurrentIndex ( 1 );
                if ( !grid->property ( "sized" ).toBool () )
                {
                    adjustColumns ();
                    grid->setProperty ( "sized", true );
                }
                refresh ();
            }
        );
        tables->setAccessibleName ( "校对表格" );
        for ( auto* tab : { plain, tables } )
        {
            tab->setCheckable ( true );
            group->addButton ( tab );
            tabs->addWidget ( tab );
        }
        plain->setChecked ( true );
        tables->setEnabled ( false );
        top->addWidget ( picker );
        box->addLayout ( top );
        notice->setWordWrap ( true );
        box->addWidget ( notice );
        document->setReadOnly ( true );
        document->setPlaceholderText ( "识别完成后可校对和复制文字" );
        document->setTabStopDistance ( 115 );
        document->document ()->setDocumentMargin ( 8 );
        pages->addWidget ( document );
        auto* table = new QWidget;
        auto* stack = new QVBoxLayout ( table );
        stack->setContentsMargins ( 0, 0, 0, 0 );
        stack->setSpacing ( 8 );
        grid->setSelectionMode ( QAbstractItemView::ContiguousSelection );
        grid->setContextMenuPolicy ( Qt::CustomContextMenu );
        connect ( grid, &QTableWidget::customContextMenuRequested, this, &Review::gridMenu );
        grid->setAccessibleName ( "识别表格" );
        grid->setAlternatingRowColors ( true );
        grid->setStyleSheet ( QString (
            "QTableWidget{background:%1;alternate-background-color:%2;gridline-color:%3;"
            "color:%4;border:1px solid %3;border-radius:9px;padding:3px;"
            "selection-background-color:%5;selection-color:#ffffff;}"
            "QTableWidget::item{padding:2px 6px;}"
            "QHeaderView::section,QTableCornerButton::section{background:%6;color:%7;"
            "border:none;border-right:1px solid %3;border-bottom:1px solid %3;padding:5px;}"
            "QTableWidget QLineEdit{padding:0 4px;border:1px solid %8;border-radius:4px;}"
            "QScrollBar:horizontal{background:transparent;height:8px;border-radius:4px;}"
            "QScrollBar::handle:horizontal{background:%9;min-width:26px;border-radius:4px;}"
            "QScrollBar::add-line:horizontal,QScrollBar::sub-line:horizontal{width:0;}"
        )
                .arg (
                    Theme::tokens ().cardBg.name (),
                    Theme::tokens ().surfaceBg.name (),
                    Theme::tokens ().border.name ( QColor::HexArgb ),
                    Theme::tokens ().textPrimary.name (),
                    Theme::accentColor ().name (),
                    Theme::tokens ().sidebarBg.name (),
                    Theme::tokens ().textSecondary.name (),
                    Theme::accentColor ().name (),
                    Theme::tokens ().borderStrong.name ( QColor::HexArgb )
                ) );
        grid->verticalHeader ()->setDefaultSectionSize ( 36 );
        grid->horizontalHeader ()->setMinimumSectionSize ( 54 );
        grid->horizontalHeader ()->setStretchLastSection ( true );
        grid->setHorizontalScrollMode ( QAbstractItemView::ScrollPerPixel );
        stack->addWidget ( grid, 1 );
        auto* tools = new QHBoxLayout;
        tools->addWidget ( button (
            "插入行",
            Plus,
            "",
            [ this ]
            {
                insert ( false );
            }
        ) );
        tools->addWidget ( button (
            "插入列",
            Plus,
            "",
            [ this ]
            {
                insert ( true );
            }
        ) );
        tools->addStretch ();
        tools->addWidget ( label ( "选中单元格后按 Ctrl+C 复制选区", "hint" ) );
        stack->addLayout ( tools );
        pages->addWidget ( table );
        auto* shortcut = new QShortcut ( QKeySequence::Copy, grid );
        shortcut->setContext ( Qt::WidgetShortcut );
        connect (
            shortcut,
            &QShortcut::activated,
            this,
            [ this ]
            {
                copyResult ( true );
            }
        );
        splitter->setChildrenCollapsible ( false );
        splitter->setHandleWidth ( 9 );
        splitter->addWidget ( original );
        splitter->addWidget ( pages );
        original->hide ();
        box->addWidget ( splitter, 1 );
        auto* bottom = new QHBoxLayout;
        bottom->addWidget ( count );
        bottom->addStretch ();
        bottom->addWidget ( button (
            "关闭",
            Close,
            "",
            [ this ]
            {
                close ();
            }
        ) );
        translate = button (
            "翻译",
            Translate,
            "",
            [ this ]
            {
                translateText ( resultText ( true ), this );
            }
        );
        translate->setObjectName ( "translate" );
        translate->setToolTip ( "翻译选中内容或全文   Ctrl+Q" );
        bottom->addWidget ( translate );
        auto* translateKey = new QShortcut ( QKeySequence ( Qt::CTRL | Qt::Key_Q ), this );
        connect ( translateKey, &QShortcut::activated, translate, &QPushButton::click );
        save = button (
            "导出 Word",
            Save,
            "",
            [ this ]
            {
                exportResult ();
            }
        );
        copy = button (
            "复制文字",
            Copy,
            "primary",
            [ this ]
            {
                copyResult ( false );
            }
        );
        copy->setMinimumWidth ( 118 );
        bottom->addWidget ( save );
        bottom->addWidget ( copy );
        box->addLayout ( bottom );
        connect (
            document,
            &QPlainTextEdit::textChanged,
            this,
            [ this ]
            {
                refresh ();
            }
        );
        refresh ();
    }
    void start ( QImage image )
    {
        original->setImage ( image );
        if ( action == Output::CopyText )
        {
            if ( auto pin = qobject_cast<PinWindow*> ( parentWidget () );
                pin && !pin->textPositions ().isEmpty ()
                && PixProfile::values ().value ( "System.Text Recognition.CopyTextConfirmation" ).toInt () == 4 )
            {
                fill ( pin->textPositions (), {} );
                return;
            }
        }
        const auto exe = tesseractExecutable ();
        if ( exe.isEmpty () )
        {
            notice->setText ( "未找到 Tesseract。请安装 tesseract-ocr 和对应的语言包。" );
            return;
        }
        auto* work = new QFutureWatcher<recognition::Input> ( this );
        connect (
            work,
            &QFutureWatcherBase::finished,
            this,
            [ this, work, exe ]
            {
                auto result = work->result ();
                work->deleteLater ();
                launch ( exe, std::move ( result ) );
            }
        );
        work->setFuture (
            QtConcurrent::run (
                [ image = std::move ( image ) ]
                {
                    return recognition::prepare ( image );
                }
            )
        );
    }
};
} // namespace

void recognize ( QImage image, QWidget* parent, Output action )
{
    if ( action == Output::CopyText
         && PixProfile::values ().value ( "System.Text Recognition.CopyTextConfirmation" ).toInt () == 4 )
    {
        if ( auto pin = qobject_cast<PinWindow*> ( parent ); pin && !pin->selectedText ().isEmpty () )
        {
            qApp->clipboard ()->setText ( pin->selectedText () );
            return;
        }
    }
    auto* review = new Review ( parent, action );
    review->show ();
    review->start ( std::move ( image ) );
}

void recognizeFormula ( QImage image, QWidget* parent )
{
    auto* review = new FormulaReview ( parent );
    review->show ();
    review->start ( std::move ( image ) );
}
