#pragma once
#include "canvas.h"
#include "pintext.h"
#include <QDialog>
#include <QSpinBox>
#include <QScrollArea>
#include <functional>
class ScrollPage;
class QStackedLayout;
class QProcess;

class PinWindow final : public QWidget {
    Q_OBJECT
public:
    explicit PinWindow(QImage frame,PinWords words={});
    qreal zoomLevel() const {return zoom;}
    bool isLocked() const {return locked;}
    QString selectedText() const;
    PinWords textPositions() const {return words;}
    QString caption() const {return title;}
    void setCaption(QString text);
signals:
    void action(Output request,QImage image);
    void edit(QImage image);
    void closing(QImage image);
    void cycle(int direction);
    void isolate();
protected:
    void paintEvent(QPaintEvent *) override;
    void closeEvent(QCloseEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void enterEvent(QEnterEvent *) override;
    void leaveEvent(QEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    bool focusNextPrevChild(bool forward) override;
private:
    QImage image;
    qreal zoom=1,alpha=1;
    bool locked=false,moving=false;
    QPoint offset;
    QWidget *tools;
    QPushButton *lock,*identify;
    PinWords words;
    bool textMode=false,selecting=false;
    int anchor=-1,extent=-1;
    QProcess *recognizer=nullptr;
    QString title;
    QRectF imageRect() const;
    int hitWord(QPointF pos,double tolerance=5) const;
    void setTextMode(bool value);
    void toggleText();
    void cancelRecognition();
    void pinTop();
    void rename();
    void hint(const QString &text);
    void setZoom(double v);
    void setAlpha(double v);
    void toggle();
    void rotate();
    void menu(QPoint pos);
};

class LongWindow final : public QDialog {
    Q_OBJECT
public:
    explicit LongWindow(QImage first={},QRect region={},QSize full={},std::function<QImage()> provider={});
    bool autoActive() const;
    void finishScroll();
    void reject() override;
    void append(QImage image);
    void captured(const QImage &image);
    QImage result() const;
signals:
    void captureNext();
    void scrollStatus(QString status);
    void edit(QImage image);
    void action(Output request,QImage image);
protected:
    void changeEvent(QEvent *event) override;
private:
    QStackedLayout *pages=nullptr;
    ScrollPage *automatic=nullptr;
    QImage joined;
    QList<QImage> frames;
    QList<int> seams;
    QRect region;
    QSize full;
    QScrollArea *scroll;
    QLabel *preview,*info,*status;
    QPushButton *undo,*done,*copy,*save;
    QSpinBox *overlap;
    void refresh();
    void import();
};
void recognize(QImage image,QWidget *parent=nullptr);
QStringList selectImages(QWidget *parent,bool many);
bool saveAs(QWidget *parent,const QImage &image,bool quick);
