// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "windows.h"
#include "recognition.h"
#include "translate.h"
#include "ui.h"
#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QMouseEvent>
#include <QPainter>
#include <QMenu>
#include <QPlainTextEdit>
#include <QProcess>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTextDocumentFragment>
#include <QWheelEvent>
#include <QtConcurrent/QtConcurrentRun>
#include <cmath>

namespace {
class Original final : public QWidget {
    QImage image;
    QPointF offset, press;
    qreal zoom=1;
    QRectF area() const {return QRectF(rect()).adjusted(8,8,-8,-8);}
    QSizeF scaled() const {return QSizeF(image.size()).scaled(area().size(),Qt::KeepAspectRatio)*zoom;}
    void constrain() {
        const auto extra=(scaled()-area().size())*.5;
        const auto x=qMax(0.,extra.width()),y=qMax(0.,extra.height());
        offset={qBound(-x,offset.x(),x),qBound(-y,offset.y(),y)};
    }
    void magnify(QPointF anchor,qreal factor) {
        const qreal next=qBound(1.,factor,12.);
        const auto relative=anchor-area().center();
        offset=relative-(relative-offset)*(next/zoom);
        zoom=next;constrain();update();
        setCursor(zoom>1?Qt::OpenHandCursor:Qt::ArrowCursor);
    }
public:
    explicit Original() {
        setMinimumHeight(64);
        setObjectName("referenceImage");
        setAccessibleName("原图对照");
        setToolTip("滚轮缩放，拖动查看细节，双击放大或还原");
    }
    void setImage(const QImage &source) {image=source;offset={};zoom=1;update();}
    void wheelEvent(QWheelEvent *e) override {
        auto delta=e->angleDelta().y();
        if(!delta)delta=e->pixelDelta().y()*2;
        if(!delta)return e->ignore();
        magnify(e->position(),zoom*std::pow(1.25,delta/120.));
        e->accept();
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        if(e->button()==Qt::LeftButton)magnify(e->position(),zoom>1?1.:3.);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if(e->button()==Qt::LeftButton && zoom>1) {
            press=e->position()-offset;
            setCursor(Qt::ClosedHandCursor);
        }
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(e->buttons().testFlag(Qt::LeftButton) && cursor().shape()==Qt::ClosedHandCursor) {
            offset=e->position()-press;constrain();update();
        }
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if(e->button()==Qt::LeftButton)setCursor(zoom>1?Qt::OpenHandCursor:Qt::ArrowCursor);
    }
    void resizeEvent(QResizeEvent *) override {if(!image.isNull())constrain();}
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QColor("#d1dfe5"));
        painter.setBrush(Qt::white);
        painter.drawRoundedRect(QRectF(rect()).adjusted(.5,.5,-.5,-.5),11,11);
        if (image.isNull() || area().isEmpty()) return;
        painter.setClipRect(area());
        QRectF target(QPointF(),scaled());
        target.moveCenter(area().center()+offset);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(target,image);
    }
};

class Review final : public QDialog {
    Original *original = new Original;
    QSplitter *splitter = new QSplitter(Qt::Vertical);
    QStackedWidget *pages = new QStackedWidget;
    QPlainTextEdit *document = new QPlainTextEdit;
    QTableWidget *grid = new QTableWidget;
    QLabel *notice = label("正在本机识别…","muted");
    QLabel *count = label({},"muted");
    QPushButton *copy;
    QPushButton *save;
    QPushButton *tables;
    QPushButton *translate;
    QString language=QSettings().value("language","chi_sim+eng").toString();
    bool loaded=false;

    bool tableMode() const {return pages->currentIndex()==1;}
    void refresh() {
        const bool table=tableMode();
        count->setText(table ? QString("%1 行   %2 列").arg(grid->rowCount()).arg(grid->columnCount())
                             : QString("%1 字符").arg(document->document()->characterCount()-1));
        copy->setText(table ? "复制表格" : "复制文字");
        save->setText(table ? "导出 Excel" : "导出 Word");
        bool ready=loaded && (table ? grid->rowCount()>0 : !document->document()->isEmpty());
        copy->setEnabled(ready);
        save->setEnabled(ready);
        translate->setEnabled(ready);
        if (loaded) notice->setText(table ? "双击编辑单元格。文字和表格可分别校对。" :
                                             "可在下方校对文字，或选中一段复制。");
    }
    recognition::Sheet cells(bool selection) const {
        const auto ranges=grid->selectedRanges();
        const bool some=selection && !ranges.isEmpty();
        const auto area=some ? ranges.constFirst() :
            QTableWidgetSelectionRange(0,0,grid->rowCount()-1,grid->columnCount()-1);
        recognition::Sheet result;
        for (int r=area.topRow();r<=area.bottomRow();++r) {
            QStringList row;
            for (int c=area.leftColumn();c<=area.rightColumn();++c) {
                const auto item=grid->item(r,c);
                row.append(item ? item->text() : QString());
            }
            result.append(row);
        }
        return result;
    }
    QString resultText(bool selection) const {
        if (!loaded) return {};
        const auto cursor=document->textCursor();
        return tableMode() ? recognition::tabbed(cells(selection)) :
            cursor.hasSelection() ? cursor.selection().toPlainText() : document->toPlainText();
    }
    void copyResult(bool selection) {
        const auto text=resultText(selection);
        if (text.isEmpty()) return;
        qApp->clipboard()->setText(text);
        notice->setText("已复制到剪贴板");
    }
    void exportResult() {
        const bool table=tableMode();
        const auto suffix=table ? QString(".xlsx") : QString(".docx");
        auto dir=QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        const auto base="AstraShot_"+QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
        QFileDialog dialog(this,table ? "导出 Excel 表格" : "导出 Word 文档",dir);
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setDefaultSuffix(suffix.mid(1));
        dialog.setNameFilter(table ? "Excel 工作簿 (*.xlsx)" : "Word 文档 (*.docx)");
        dialog.selectFile(base+suffix);
        if (dialog.exec()!=QDialog::Accepted || dialog.selectedFiles().isEmpty()) return;
        const auto path=dialog.selectedFiles().constFirst();
        if (!path.endsWith(suffix,Qt::CaseInsensitive)) {
            notice->setText("请使用 "+suffix+" 扩展名。");return;
        }
        QString error;
        bool ok=table ? recognition::saveExcel(path,cells(false),error)
                      : recognition::saveWord(path,document->toPlainText(),error);
        notice->setText(ok ? "已保存 "+QFileInfo(path).fileName() : "导出失败，"+error);
    }
    void insert(bool horizontal) {
        if (grid->columnCount()+horizontal>128 || grid->rowCount()+!horizontal>4096 ||
            (grid->columnCount()+horizontal)*(grid->rowCount()+!horizontal)>120000) {
            notice->setText("表格较大，请缩小选区后再试。");return;
        }
        int r=grid->currentRow(), c=grid->currentColumn();
        if (horizontal) {
            c=c<0 ? grid->columnCount() : c+1;
            grid->insertColumn(c);
        } else {
            r=r<0 ? grid->rowCount() : r+1;
            grid->insertRow(r);
        }
        grid->setCurrentCell(qMax(0,r),qMax(0,c));
        refresh();
    }
    void gridMenu(QPoint position) {
        auto index=grid->indexAt(position);
        if (!index.isValid()) return;
        if (!grid->selectionModel()->isSelected(index)) grid->setCurrentIndex(index);
        QMenu menu(this);
        menu.addAction("复制选区",this,[this]{copyResult(true);});
        menu.addSeparator();
        menu.addAction("在下方插入行",this,[this]{insert(false);});
        menu.addAction("在右边插入列",this,[this]{insert(true);});
        menu.addSeparator();
        menu.addAction("删除本行",this,[this,index] {
            grid->removeRow(index.row());refresh();
        })->setEnabled(grid->rowCount()>1);
        menu.addAction("删除本列",this,[this,index] {
            grid->removeColumn(index.column());refresh();
        })->setEnabled(grid->columnCount()>1);
        menu.exec(grid->viewport()->mapToGlobal(position));
    }
    void adjustColumns() {
        if (grid->columnCount()<1) return;
        // A vertical scrollbar can appear later when the reference is opened.
        const auto *bar=grid->verticalScrollBar();
        const int width=grid->viewport()->width()-(bar->isVisible()?0:bar->sizeHint().width());
        const int unit=qMax(104,(width-2)/grid->columnCount());
        // Measure the last column before Qt stretches it to the viewport.
        grid->horizontalHeader()->setStretchLastSection(false);
        grid->resizeColumnsToContents();
        for (int i=0;i<grid->columnCount();++i)
            grid->setColumnWidth(i,qBound(unit,grid->columnWidth(i)+18,qMax(unit,340)));
        grid->horizontalHeader()->setStretchLastSection(true);
    }
    void fill(const PinWords &words, const recognition::Lines &rules) {
        const auto data=recognition::assemble(words,rules);
        if (!data.isEmpty()) {
            grid->setUpdatesEnabled(false);
            grid->setColumnCount(int(data.first().size()));
            grid->setRowCount(int(data.size()));
            for (int r=0;r<data.size();++r)
                for (int c=0;c<data[r].size();++c)
                    if (!data[r][c].isEmpty()) grid->setItem(r,c,new QTableWidgetItem(data[r][c]));
            grid->setUpdatesEnabled(true);
        }
        loaded=true;
        tables->setEnabled(!data.isEmpty());
        document->setReadOnly(false);
        document->setPlainText(!data.isEmpty() && data.first().size()>1 ?
            recognition::tabbed(data) : textRange(words,0,int(words.size())-1));
        refresh();
        if (words.isEmpty()) notice->setText("未检测到文字，请缩小选区后再试。");
        else if (data.isEmpty()) notice->setText("已保留文字。表格较大，可分区识别。");
    }
    void launch(const QString &engine, recognition::Input input, QSize size) {
        if (input.png.isEmpty()) {notice->setText("无法读取这张图片。");return;}
        auto process=new QProcess(this);
        connect(this,&QDialog::finished,process,[process] {
            if (process->state()!=QProcess::NotRunning) process->kill();
        });
        connect(process,&QProcess::errorOccurred,this,[this,process] {
            notice->setText("无法运行识别器。"+process->errorString());
        });
        connect(process,&QProcess::finished,this,[this,process,size,rules=input.lines](int code,QProcess::ExitStatus state) {
            if (code || state!=QProcess::NormalExit) {
                notice->setText("识别失败，请确认已安装所选语言包。");
                notice->setToolTip(QString::fromUtf8(process->readAllStandardError()).trimmed());
            } else {
                fill(readPinWords(process->readAllStandardOutput(),size),rules);
            }
            process->deleteLater();
        });
        process->start(engine,{"stdin","stdout","-l",language,"--psm","6","tsv"});
        process->write(input.png);
        process->closeWriteChannel();
    }
public:
    explicit Review(QWidget *parent) : QDialog(parent) {
        setWindowTitle("AstraShot · 文字识别");
        setAttribute(Qt::WA_DeleteOnClose);
        setObjectName("recognition");
        resize(766,580);
        auto *box=new QVBoxLayout(this);
        box->setContentsMargins(22,20,22,20);
        box->setSpacing(12);
        auto *top=new QHBoxLayout;
        top->addWidget(label("文字识别","title"));
        top->addSpacing(5);
        top->addWidget(label("本机处理","badge"));
        top->addStretch();
        auto *compare=button("对照原图",Eye,"",[this]{
            const bool show=original->isHidden();
            original->setVisible(show);
            if (show) splitter->setSizes({splitter->height()/3,splitter->height()*2/3});
        });
        compare->setCheckable(true);
        compare->setStyleSheet("QPushButton{padding:6px 10px;}QPushButton:checked{color:#00675f;background:#d6f2ec;border-color:#9dd8ce;}");
        top->addWidget(compare);
        top->addSpacing(4);
        auto *picker=new QWidget;
        picker->setObjectName("picker");
        picker->setStyleSheet(R"(
            QWidget#picker {background:#e3ebef;border-radius:11px;}
            QPushButton {background:transparent;color:#486471;padding:5px 14px;border:none;border-radius:8px;}
            QPushButton:hover {color:#00766f;}
            QPushButton:checked {background:white;color:#006e67;font-weight:600;}
        )");
        auto *tabs=new QHBoxLayout(picker);
        tabs->setContentsMargins(3,3,3,3);
        tabs->setSpacing(2);
        auto *group=new QButtonGroup(this);
        auto *plain=button("文字",Text,"",[this]{pages->setCurrentIndex(0);refresh();});
        tables=button("表格",Box,"",[this]{
            pages->setCurrentIndex(1);
            if (!grid->property("sized").toBool()) {
                adjustColumns();grid->setProperty("sized",true);
            }
            refresh();
        });
        tables->setAccessibleName("校对表格");
        for (auto *tab:{plain,tables}) {
            tab->setCheckable(true);
            group->addButton(tab);tabs->addWidget(tab);
        }
        plain->setChecked(true);
        tables->setEnabled(false);
        top->addWidget(picker);
        box->addLayout(top);
        notice->setWordWrap(true);
        box->addWidget(notice);
        document->setReadOnly(true);
        document->setPlaceholderText("识别完成后可校对和复制文字");
        document->setTabStopDistance(115);
        document->document()->setDocumentMargin(8);
        pages->addWidget(document);
        auto *table=new QWidget;
        auto *stack=new QVBoxLayout(table);
        stack->setContentsMargins(0,0,0,0);stack->setSpacing(8);
        grid->setSelectionMode(QAbstractItemView::ContiguousSelection);
        grid->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(grid,&QTableWidget::customContextMenuRequested,this,&Review::gridMenu);
        grid->setAccessibleName("识别表格");
        grid->setAlternatingRowColors(true);
        grid->setStyleSheet(R"(
            QTableWidget {background:white;alternate-background-color:#f8fbfc;gridline-color:#dfe9ed;
              color:#193647;border:1px solid #d1dfe5;border-radius:11px;padding:4px;
              selection-background-color:#d5f2ed;selection-color:#07574e;}
            QTableWidget::item {padding:2px 6px;}
            QHeaderView::section,QTableCornerButton::section {background:#eef4f6;color:#516d7b;
              border:none;border-right:1px solid #dde7eb;border-bottom:1px solid #dde7eb;padding:5px;}
            QTableWidget QLineEdit {padding:0 4px;border:1px solid #007f75;border-radius:4px;}
            QScrollBar:horizontal {background:#f1f5f7;height:10px;border-radius:5px;}
            QScrollBar::handle:horizontal {background:#becfd7;min-width:26px;border-radius:5px;}
            QScrollBar::add-line:horizontal,QScrollBar::sub-line:horizontal {width:0;}
        )");
        grid->verticalHeader()->setDefaultSectionSize(36);
        grid->horizontalHeader()->setMinimumSectionSize(54);
        grid->horizontalHeader()->setStretchLastSection(true);
        grid->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        stack->addWidget(grid,1);
        auto *tools=new QHBoxLayout;
        tools->addWidget(button("插入行",Plus,"",[this]{insert(false);}));
        tools->addWidget(button("插入列",Plus,"",[this]{insert(true);}));
        tools->addStretch();
        tools->addWidget(label("选中单元格后按 Ctrl+C 复制选区","hint"));
        stack->addLayout(tools);
        pages->addWidget(table);
        auto *shortcut=new QShortcut(QKeySequence::Copy,grid);
        shortcut->setContext(Qt::WidgetShortcut);
        connect(shortcut,&QShortcut::activated,this,[this]{copyResult(true);});
        splitter->setChildrenCollapsible(false);
        splitter->setHandleWidth(9);
        splitter->addWidget(original);
        splitter->addWidget(pages);
        original->hide();
        box->addWidget(splitter,1);
        auto *bottom=new QHBoxLayout;
        bottom->addWidget(count);bottom->addStretch();
        bottom->addWidget(button("关闭",Close,"",[this]{close();}));
        translate=button("翻译",Translate,"",[this]{translateText(resultText(true),this);});
        translate->setObjectName("translate");
        translate->setToolTip("翻译选中内容或全文   Ctrl+Q");
        bottom->addWidget(translate);
        auto *translateKey=new QShortcut(QKeySequence(Qt::CTRL|Qt::Key_Q),this);
        connect(translateKey,&QShortcut::activated,translate,&QPushButton::click);
        save=button("导出 Word",Save,"",[this]{exportResult();});
        copy=button("复制文字",Copy,"primary",[this]{copyResult(false);});
        copy->setMinimumWidth(118);
        bottom->addWidget(save);bottom->addWidget(copy);
        box->addLayout(bottom);
        connect(document,&QPlainTextEdit::textChanged,this,[this]{refresh();});
        refresh();
    }
    void start(QImage image) {
        original->setImage(image);
        const auto exe=QStandardPaths::findExecutable("tesseract");
        if (exe.isEmpty()) {
            notice->setText("未找到 Tesseract。请安装 tesseract-ocr 和对应的语言包。");return;
        }
        auto *work=new QFutureWatcher<recognition::Input>(this);
        connect(work,&QFutureWatcherBase::finished,this,[this,work,exe,size=image.size()] {
            auto result=work->result();
            work->deleteLater();
            launch(exe,std::move(result),size);
        });
        work->setFuture(QtConcurrent::run([image=std::move(image)]{return recognition::prepare(image);}));
    }
};
}

void recognize(QImage image,QWidget *parent) {
    auto *review=new Review(parent);
    review->show();
    review->start(std::move(image));
}
