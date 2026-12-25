#include "windows.h"
#include "scrollpage.h"
#include <QStackedLayout>
#include "profile.h"
#include "capture.h"
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QProcess>
#include <QScreen>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QTextDocumentFragment>
#include <QToolTip>
#include <QWindow>
#include <cmath>

QStringList selectImages(QWidget *parent,bool many) {
    auto filter=QString("图片 (*.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff);;所有文件 (*)");
    if (many) return QFileDialog::getOpenFileNames(parent,"按从上到下的顺序选择图片",{},filter);
    auto path=QFileDialog::getOpenFileName(parent,"打开图片",{},filter);
    return path.isEmpty()?QStringList{}:QStringList{path};
}

bool saveAs(QWidget *parent,const QImage &image,bool quick) {
    QDir dir(QSettings().value("folder",QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString());
    auto path=dir.absoluteFilePath("AstraShot_"+QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz")+".png");
    if (quick) {
        if (!dir.mkpath(".")) {QMessageBox::warning(parent,"无法创建图片目录",dir.absolutePath());return false;}
    } else {
        QString format;
        path=QFileDialog::getSaveFileName(parent,"保存图片",path,"PNG (*.png);;JPEG (*.jpg *.jpeg)",&format);
        if(path.isEmpty()) return false;
        if(QFileInfo(path).suffix().isEmpty()) path+=format.startsWith("JPEG")?".jpg":".png";
    }
    QString error;
    if(writePicture(image,path,error)) {
        if(PixProfile::copyAfterSave()) qApp->clipboard()->setImage(image);
        return true;
    }
    QMessageBox::warning(parent,"无法保存图片",error);
    return false;
}

PinWindow::PinWindow(QImage frame):image(std::move(frame)) {
    setWindowTitle("AstraShot · 贴图");
    setWindowFlags(Qt::Window|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_DeleteOnClose);
    setCursor(Qt::OpenHandCursor);
    tools=strip(this);
    auto row=new QHBoxLayout(tools);
    row->setContentsMargins(4,4,4,4);row->setSpacing(0);
    lock=actionButton(Lock,"锁定位置  L",[this]{toggle();});
    row->addWidget(lock);
    row->addWidget(actionButton(More,"更多操作",[this]{menu(tools->mapToGlobal(QPoint(0,tools->height())));}));
    row->addWidget(actionButton(Close,"关闭贴图  Esc",[this]{close();}));
    tools->adjustSize();tools->hide();
    auto fit=screen()->availableGeometry().size()*0.8;
    setZoom(qMin(1.,qMin(double(fit.width())/image.width(),double(fit.height())/image.height())));
    setAlpha(QSettings().value("opacity",100).toInt()/100.);
}
void PinWindow::setZoom(double v) {
    zoom=qBound(0.02,v,qMin(8.,16000./qMax(image.width(),image.height())));
    auto center=geometry().center();
    resize((image.size()*zoom+QSize(6,6)).expandedTo(QSize(44,36)));
    if(isVisible()) move(center-rect().center());
    tools->move(width()-tools->width()-7,7);
    update();
}
void PinWindow::setAlpha(double v) {
    alpha=qBound(.15,v,1.);
    // Apply in the backing store too on Wayland where window opacity is unsupported.
    update();
}
void PinWindow::toggle() {
    locked=!locked;
    lock->setIcon(glyph(locked?Unlock:Lock));
    lock->setToolTip(locked?"解锁位置  L":"锁定位置  L");
    setCursor(locked?Qt::ArrowCursor:Qt::OpenHandCursor);
    update();
}
void PinWindow::rotate() {
    image=image.transformed(QTransform().rotate(90));
    setZoom(zoom);
}
void PinWindow::closeEvent(QCloseEvent *event) {
    emit closing(image);
    QWidget::closeEvent(event);
}
void PinWindow::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
    p.setOpacity(alpha);
    QRectF r=QRectF(rect()).adjusted(2,2,-2,-2);
    QPainterPath mask;
    mask.addRoundedRect(r,9,9);
    p.setClipPath(mask);
    p.fillPath(mask,QColor(255,255,255,35));
    QSizeF target=QSizeF(image.size())*zoom;
    p.drawImage(QRectF(r.center()-QPointF(target.width()/2,target.height()/2),target),image);
    p.setClipping(false);
    p.setPen(QPen(locked ? QColor("#00bd9f"):QColor(205,226,231,223),2));
    p.drawPath(mask);
}
void PinWindow::enterEvent(QEnterEvent *) {
    if(width()>tools->width()+12 && height()>tools->height()+15) tools->show();
}
void PinWindow::leaveEvent(QEvent *) {tools->hide();}
void PinWindow::mousePressEvent(QMouseEvent *e) {
    if (locked || e->button()!=Qt::LeftButton) return;
    offset=e->position().toPoint();
    moving=true;
    setCursor(Qt::ClosedHandCursor);
}
void PinWindow::mouseMoveEvent(QMouseEvent *e) {
    if (!moving || locked || !(e->buttons()&Qt::LeftButton)) return;
    if(windowHandle() && windowHandle()->startSystemMove()) {moving=false;setCursor(Qt::OpenHandCursor);}
    else move(e->globalPosition().toPoint()-offset);
}
void PinWindow::mouseReleaseEvent(QMouseEvent *) {
    moving=false;
    if(!locked) setCursor(Qt::OpenHandCursor);
}
void PinWindow::mouseDoubleClickEvent(QMouseEvent *e) {if(e->button()==Qt::LeftButton && !locked) close();}
void PinWindow::wheelEvent(QWheelEvent *e) {
    if(locked) return;
    auto ticks=e->angleDelta().y()/120.;
    if(e->modifiers()&(Qt::ControlModifier|Qt::ShiftModifier)) setAlpha(alpha+ticks*.05);
    else setZoom(zoom*std::pow(1.10,ticks));
    QToolTip::showText(e->globalPosition().toPoint(),QString("缩放 %1%    不透明度 %2%").arg(qRound(zoom*100)).arg(qRound(alpha*100)),this,{},850);
}
void PinWindow::keyPressEvent(QKeyEvent *e) {
    if(e->matches(QKeySequence::Copy)) emit action(Output::Copy,image);
    else if(e->matches(QKeySequence::Save)) emit action(Output::Save,image);
    else if(e->key()==Qt::Key_Escape) close();
    else if(e->key()==Qt::Key_L) toggle();
    else if(e->key()==Qt::Key_E) emit action(Output::OCR,image);
    else if(!locked && e->key()==Qt::Key_0) setZoom(1);
    else if(!locked && e->key()==Qt::Key_R) rotate();
}
void PinWindow::menu(QPoint pos) {
    QMenu popup(this);
    popup.addAction("复制图片    Ctrl+C",[this]{emit action(Output::Copy,image);});
    popup.addAction("另存为        Ctrl+S",[this]{emit action(Output::Save,image);});
    popup.addAction("编辑标注",[this]{emit edit(image);});
    popup.addAction("文字识别    E",[this]{emit action(Output::OCR,image);});
    popup.addSeparator();
    popup.addAction(locked?"解锁位置    L":"锁定位置    L",[this]{toggle();});
    popup.addAction("实际大小    0",[this]{setZoom(1);})->setEnabled(!locked);
    popup.addAction("顺时针旋转    R",[this]{rotate();})->setEnabled(!locked);
    auto opacity=popup.addMenu("不透明度    Ctrl+滚轮");
    for(int n:{100,90,75,50,25}) opacity->addAction(QString::number(n)+"%",[this,n]{setAlpha(n/100.);});
    popup.addSeparator();
    popup.addAction("关闭贴图    Esc",[this]{close();});
    popup.exec(pos);
}
void PinWindow::contextMenuEvent(QContextMenuEvent *e) {menu(e->globalPos());}
LongWindow::LongWindow(QImage first,QRect selection,QSize size,std::function<QImage()> provider):region(selection),full(size) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle("AstraShot · 长截图");
    setWindowFlag(Qt::WindowMinimizeButtonHint);
    resize(848,635);
    pages=new QStackedLayout(this);
    auto manualPage=new QWidget;
    pages->addWidget(manualPage);
    automatic=new ScrollPage(this,std::move(provider));
    pages->addWidget(automatic);
    connect(automatic,&ScrollPage::back,this,[this]{
        pages->setCurrentIndex(0);
        setWindowTitle("AstraShot · 长截图");
        emit scrollStatus({});
    });
    connect(automatic,&ScrollPage::statusChanged,this,[this](const QString &status){
        setWindowTitle(status+" · AstraShot");
        emit scrollStatus(status);
    });
    connect(automatic,&ScrollPage::save,this,[this](const QImage &image){emit action(Output::Save,image);});
    connect(automatic,&ScrollPage::copy,this,[this](const QImage &image){emit action(Output::Copy,image);});
    connect(automatic,&ScrollPage::edit,this,[this](const QImage &image){emit edit(image);close();});
    auto layout=new QHBoxLayout(manualPage);
    layout->setContentsMargins(20,20,20,20);
    layout->setSpacing(20);
    scroll=new QScrollArea;
    scroll->setAlignment(Qt::AlignHCenter|Qt::AlignTop);
    scroll->setStyleSheet("QScrollArea{background:#e0e8ee;border-radius:14px;}");
    preview=label("添加图像后可在这里预览接缝","muted");
    preview->setAlignment(Qt::AlignCenter);
    preview->resize(370,360);
    scroll->setWidget(preview);
    layout->addWidget(scroll,1);
    auto panel=new QWidget;
    panel->setFixedWidth(258);
    auto side=new QVBoxLayout(panel);
    side->setSpacing(10);
    layout->addWidget(panel);
    side->addWidget(label("长截图","title"));
    info=label("按顺序拼接同宽图片","muted");
    side->addWidget(info);
    side->addWidget(button("滚动自动拼接",Join,"primary",[this]{
        pages->setCurrentWidget(automatic);
        automatic->enter(region,full);
    }));
    auto help=label("自动模式只需选择一次画面，随后自行滚动。也可逐屏采集或添加同宽图片。","muted");
    help->setWordWrap(true);
    side->addWidget(help);
    side->addWidget(button("截下一屏   ·   3 秒",Focus,"",[this]{emit captureNext();}));
    side->addWidget(button("从文件添加",Open,"",[this]{import();}));
    auto row=new QHBoxLayout;
    row->addWidget(label("末段重叠"));
    overlap=new QSpinBox;
    overlap->setObjectName("manualOverlap");
    overlap->setSuffix(" px");
    row->addWidget(overlap);
    side->addLayout(row);
    connect(overlap,&QSpinBox::valueChanged,this,[this](int value){
        if (seams.isEmpty()) return;
        seams.last()=value;
        refresh();
    });
    status=label("","muted");status->setWordWrap(true);
    side->addWidget(status);
    undo=button("移除末段",Undo,"",[this]{
        if(frames.isEmpty()) return;
        frames.removeLast();
        if(!seams.isEmpty()) seams.removeLast();
        refresh();
    });
    side->addWidget(undo);
    side->addStretch();
    auto out=new QHBoxLayout;
    copy=button("复制",Copy,"",[this]{emit action(Output::Copy,joined);});
    save=button("保存",Save,"",[this]{emit action(Output::Save,joined);});
    out->addWidget(copy);out->addWidget(save);side->addLayout(out);
    done=button("继续标注",Pen,"primary",[this]{emit edit(joined);close();});
    side->addWidget(done);
    if(!first.isNull()) append(first);else refresh();
}
QImage LongWindow::result() const {
    return pages->currentWidget()==automatic?automatic->result():joined;
}
bool LongWindow::autoActive() const {return automatic && automatic->inProgress();}
void LongWindow::finishScroll() {automatic->stop();}
void LongWindow::changeEvent(QEvent *event) {
    QDialog::changeEvent(event);
    if(event->type()==QEvent::WindowStateChange && automatic && automatic->running() && !isMinimized()
       && (static_cast<QWindowStateChangeEvent*>(event)->oldState()&Qt::WindowMinimized))
        automatic->pause();
}
void LongWindow::reject() {automatic->leave();QDialog::reject();}
void LongWindow::import() {
    const auto paths=selectImages(this,true);
    for (const auto &file:paths) append(loadPicture(file));
}
void LongWindow::captured(const QImage &image) {
    const QImage next=!region.isEmpty() && image.size()==full ? image.copy(region) : image;
    // Crop a backward scroll only if the whole new viewport already occurs
    // in the stitched result. Never shorten an ambiguous partial match.
    if(PixProfile::values().value("Screenshot.Long Screenshot.AutoCrop").toBool() &&
       frames.size()>=2 && !joined.isNull() && frames.constLast().size()==next.size()) {
        int match=overlapRows(next,frames.constLast());
        int back=next.height()-match;
        int added=next.height()-seams.last();
        int top=joined.height()-next.height()-back;
        if(match>0 && back>0 && back<=added && top>=0 &&
           joined.copy(0,top,next.width(),next.height())==next.convertToFormat(joined.format())) {
            if(back==added) {
                frames.removeLast();
                seams.removeLast();
            } else {
                frames.last()=next;
                seams.last()+=back;
            }
            refresh();
            status->setText("已按回滚位置裁剪末段。");
            return;
        }
    }
    append(next);
}
void LongWindow::append(QImage image) {
    if (image.isNull() || (!frames.isEmpty() && image.width()!=frames.first().width())) {
        status->setText("无法添加。请确认图片可读取，且各段宽度相同。");return;
    }
    if (!frames.isEmpty()) {
        int rows=overlapRows(frames.constLast(),image);
        seams<<rows;
    }
    frames<<image;
    refresh();
}
void LongWindow::refresh() {
    joined=frames.isEmpty()?QImage():frames.constFirst();
    for(int i=1;i<frames.size();++i) {
        joined=stitch(joined,frames.at(i),seams[i-1]);
        if(joined.isNull()) break;
    }
    QSignalBlocker blocked(overlap);
    overlap->setEnabled(!seams.isEmpty());
    overlap->setMaximum(seams.isEmpty()?0:qMin(frames.last().height(),frames[frames.size()-2].height()));
    overlap->setValue(seams.isEmpty()?0:seams.last());
    undo->setEnabled(!frames.isEmpty());
    for (auto *b:{done,copy,save}) b->setEnabled(!joined.isNull());
    status->setText("");
    if (joined.isNull()) {
        preview->setText("等待图像");
        info->setText("按顺序拼接同宽图片");
        if(!frames.isEmpty()) status->setText("长图超过 32,000 行或 9,000 万像素，请移除末段或减小选区。");
        return;
    }
    info->setText(QString("%1 段    ·    %2 × %3 px").arg(frames.size()).arg(joined.width()).arg(joined.height()));
    if(!seams.isEmpty()) {
        if(seams.last()==0) status->setText("当前为直接拼接，可手动增加重叠。");
        else if(seams.last()==frames.last().height()) status->setText("末段可能重复，请检查预览。");
        else status->setText("已合并重叠区域，可调整末段接缝。");
    }
    auto scaled=joined.scaled(QSize(424,30000),Qt::KeepAspectRatio,Qt::SmoothTransformation);
    preview->setPixmap(QPixmap::fromImage(scaled));
    preview->resize(scaled.size());
    auto seamPos=qRound((joined.height()-frames.last().height()+overlap->value())*double(scaled.height())/joined.height());
    QTimer::singleShot(0,this,[this,seamPos]{scroll->verticalScrollBar()->setValue(seamPos-scroll->height()/2);});
}

void recognize(QImage image,QWidget *parent) {
    auto window=new QDialog(parent);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->setWindowTitle("AstraShot · 文字识别");
    window->resize(610,440);
    auto box=new QVBoxLayout(window);
    box->setContentsMargins(22,22,22,22);
    box->setSpacing(12);
    auto language=QSettings().value("language","chi_sim+eng").toString();
    box->addWidget(label("文字识别","title"));
    auto status=label("正在本机识别    ·    "+language,"muted");
    status->setWordWrap(true);
    box->addWidget(status);
    auto text=new QPlainTextEdit;
    text->setPlaceholderText("识别完成后可校对和复制文字");
    box->addWidget(text);
    auto row=new QHBoxLayout;row->addStretch();
    row->addWidget(button("关闭",Close,"",[window]{window->close();}));
    auto copy=button("复制文字",Copy,"primary",[text,status]{
        auto range=text->textCursor();
        qApp->clipboard()->setText(range.hasSelection()?range.selection().toPlainText():text->toPlainText());
        status->setText("已复制到剪贴板");
    });
    copy->setEnabled(false);
    QObject::connect(text,&QPlainTextEdit::textChanged,window,[copy,text]{copy->setEnabled(!text->toPlainText().isEmpty());});
    row->addWidget(copy);
    box->addLayout(row);
    window->show();
    auto exe=QStandardPaths::findExecutable("tesseract");
    if (exe.isEmpty()) {
        status->setText("未找到 Tesseract。请安装 tesseract-ocr、tesseract-ocr-chi-sim 和 tesseract-ocr-eng。");return;
    }
    auto process=new QProcess(window);
    QObject::connect(window,&QDialog::finished,process,[process]{if(process->state()!=QProcess::NotRunning) process->kill();});
    QObject::connect(process,&QProcess::errorOccurred,window,[status,process]{status->setText("识别进程异常。"+process->errorString());});
    QObject::connect(process,&QProcess::finished,window,[process,text,status,language](int code,QProcess::ExitStatus state) {
        if(code!=0 || state!=QProcess::NormalExit) {
            status->setText("识别失败，请检查已安装的语言包。");
            text->setPlainText(QString::fromUtf8(process->readAllStandardError()).trimmed());
            return;
        }
        auto plain=QString::fromUtf8(process->readAllStandardOutput()).trimmed();
        text->setPlainText(plain);
        status->setText(plain.isEmpty()?"未检测到文字，请缩小选区后重试。":QString("本地识别完成    ·    %1    ·    %2 字符").arg(language).arg(plain.size()));
    });
    QBuffer input;
    input.open(QIODevice::WriteOnly);
    if(!image.save(&input,"PNG")) {status->setText("无法准备识别图像。");return;}
    process->start(exe,{"stdin","stdout","-l",language,"--psm","6"});
    process->write(input.data());
    process->closeWriteChannel();
}
