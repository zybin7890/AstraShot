#pragma once
#include "imaging.h"
#include "ui.h"
#include <QWidget>
#include <QPlainTextEdit>

enum class Output { Copy, Save, QuickSave, Pin, OCR, Long, Record };
class Canvas final : public QWidget {
    Q_OBJECT
public:
    explicit Canvas(QImage image,bool selectAll=false);
    QImage result() const { return renderArea(image,selection,marks); }
    QRect area() const { return selection; }
    QSize sourceSize() const { return image.size(); }
    void setTool(Tool next);
    bool copyOnSelect=false;
    QPoint toPixel(QPointF pos) const;
signals:
    void requested(Output action);
protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void leaveEvent(QEvent *) override;
    void keyReleaseEvent(QKeyEvent *) override;
    bool eventFilter(QObject *,QEvent *) override;
private:
    enum Drag { Idle, Draw, Create, Move, Adjust, Pan, Relocate };
    QImage image;
    QRect selection,original;
    qreal scale=1,zoom=1;
    QPointF origin,pan,panStart;
    QPoint anchor,point;
    Drag drag=Idle;
    int edges=0,current=-1;
    Tool tool=Tool::Select;
    QList<Mark> marks;
    Mark preview;
    QList<QList<Mark>> undoList{{}},redoList;
    QWidget *bar,*options;
    QList<QPushButton*> buttons,colors,widths;
    QColor ink="#f24b4e";
    int weight=3,borderWidth=2,magnification=10;
    QStringList swatches;
    QMap<Tool,int> penWidths;
    bool customizedText=false;
    bool lens=false,showTools=true,lensEnabled=true;
    QWidget *textPanel=nullptr;
    QPlainTextEdit *input=nullptr;
    int editing=-1;
    QRectF viewRect(QRectF r) const;
    int edgeAt(QPointF pos) const;
    void updateLayout();
    void positionTools();
    void actions();
    void drawLens(QPainter &p) const;
    void commit();
    void undo(bool forward);
    void addText(int index=-1);
    void finishText(bool keep);
    void applyStyle();
    void setZoom(qreal level,QPointF center);
};
