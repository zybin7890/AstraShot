#pragma once
#include "imaging.h"
#include "snap.h"
#include "ui.h"

#include <QPainterPath>
#include <QPlainTextEdit>
#include <QRegion>
#include <QWidget>
class QSpinBox;
class SelectionQr;
class QSlider;
class QComboBox;

enum class Output
{
    Copy,
    Save,
    QuickSave,
    Pin,
    OCR,
    Long,
    Record,
    Formula,
    Translate,
    CopyText
};
// Reuse a selection with a fresh screenshot without retaining the pixels.
struct CropRecord
{
    QSize        sourceSize;
    QRect        rect;
    QPainterPath contour;
    int          radius                                 = 0;
    bool         operator== ( const CropRecord& ) const = default;
};
class Canvas final : public QWidget
{
    Q_OBJECT
public:
    explicit Canvas ( QImage image, bool selectAll = false, const QList<CropRecord>& recent = {} );
    CropRecord cropRecord () const
    {
        return { image.size (), selection, cutout, rounding };
    }
    QImage result () const;
    QRect  area () const
    {
        return selection;
    }
    QRect preselection () const
    {
        return selection.isEmpty () ? region : QRect ();
    }
    QSize sourceSize () const
    {
        return image.size ();
    }
    void   setTool ( Tool next );
    bool   copyOnSelect = false;
    QPoint toPixel ( QPointF pos ) const;
signals:
    void requested ( Output action );

protected:
    bool event ( QEvent* ) override;
    void paintEvent ( QPaintEvent* ) override;
    void resizeEvent ( QResizeEvent* ) override;
    void mousePressEvent ( QMouseEvent* ) override;
    void mouseMoveEvent ( QMouseEvent* ) override;
    void mouseReleaseEvent ( QMouseEvent* ) override;
    void mouseDoubleClickEvent ( QMouseEvent* ) override;
    void wheelEvent ( QWheelEvent* ) override;
    void keyPressEvent ( QKeyEvent* ) override;
    void leaveEvent ( QEvent* ) override;
    void keyReleaseEvent ( QKeyEvent* ) override;
    bool eventFilter ( QObject*, QEvent* ) override;

private:
    enum Drag
    {
        Idle,
        Draw,
        Pending,
        Create,
        Move,
        Adjust,
        Slide,
        Pan,
        Relocate,
        ResizeMark,
        TurnMark,
        Trace,
        Compose
    };
    enum class Mode
    {
        Rect,
        Lasso,
        Polygon,
        Multiple
    };
    Mode                       mode = Mode::Rect;
    QPolygonF                  vertices;
    QPainterPath               cutout;
    static inline const QColor accent{ "#019489" };
    QList<CropRecord>          recentCrops;
    int                        recentIndex = -1;
    void                       recallCrop ( bool next );
    QList<QRegion>             pieces, futurePieces;
    bool                       reducing = false;
    int                        rounding = 0;
    QWidget *                  modeBar, *cornerBar;
    QList<QPushButton*>        modeButtons;
    QPushButton *              subtract, *complete, *cornerButton, *recordButton, *scrollButton;
    QSlider*                   radiusSlider;
    QSpinBox*                  cornerEdit;
    void                       buildSelectionTools ();
    void                       positionSelectionTools ();
    void                       chooseMode ( Mode next );
    void                       discardDraft ();
    bool                       pickPoint ( QMouseEvent* e );
    QPointF                    cropVertex ( QPointF pos ) const;
    void                       finishDraft ();
    void                       addPiece ( const QRect& area );
    void                       stepPiece ( bool forward );
    QPainterPath               regionPath () const;
    QPainterPath               selectedPath () const;
    bool                       shaped () const
    {
        return !cutout.isEmpty () || rounding > 0;
    }
    bool canSnap () const
    {
        return mode == Mode::Rect || mode == Mode::Multiple;
    }
    void                drawSelectionDraft ( QPainter& p ) const;
    QImage              image;
    QRect               selection, original;
    SnapIndex           regions;
    bool                snapRequested = false;
    void                ensureRegions ();
    QList<QRect>        levels;
    QRect               region, heldRegion;
    QPointF             cursorLocal;
    bool                pointerHere = false, outerOnly = false, bypassHeld = false;
    int                 wheelSteps = 0;
    void                clearHover ();
    void                hoverAt ( QPointF pos, bool bypass );
    qreal               scale = 1, zoom = 1;
    QPointF             origin, pan, panStart, dragOrigin;
    QPoint              anchor, point;
    Drag                drag  = Idle;
    int                 edges = 0, current = -1;
    Tool                tool = Tool::Select;
    QList<Mark>         marks;
    Mark                preview;
    QList<QList<Mark>>  undoList{ {} }, redoList;
    QWidget *           bar, *options;
    SelectionQr*        qr = nullptr;
    QList<QPushButton*> buttons, colors;
    QList<QWidget*>     dividers;
    QWidget *           palette, *textTools, *shapeTools, *objectTools, *sizeTools;
    QSpinBox *          sizeEdit = nullptr, *radius = nullptr;
    QComboBox*          family;
    QLabel*             sizeTitle;
    QPushButton *       bold, *italic, *underline, *background, *outline, *fill, *rotate, *custom;
    QColor              ink         = "#f24b4e";
    int                 borderWidth = 2, magnification = 10;
    QStringList         swatches;
    QMap<Tool, Mark>    presets;
    int                 handle = -1;
    bool                lens = false, showTools = true, lensEnabled = true;
    QWidget*            textPanel = nullptr;
    QPlainTextEdit*     input     = nullptr;
    int                 editing   = -1;
    QRectF              viewRect ( QRectF r ) const;
    int                 edgeAt ( QPointF pos ) const;
    void                updateLayout ();
    void                positionTools ();
    void                actions ();
    QRect               lensRect () const;
    void                drawLens ( QPainter& p ) const;
    void                commit ();
    void                undo ( bool forward );
    void                addText ( int index = -1 );
    void                finishText ( bool keep );
    void                syncStyle ();
    void                changeStyle ( const std::function<void ( Mark& )>& change );
    void                changeColor ( QColor color );
    void                changeSize ( int value );
    void                duplicate ();
    void                removeCurrent ();
    int                 markAt ( QPointF pos ) const;
    int                 handleAt ( QPointF pos ) const;
    QPointF             handlePos ( const Mark& mark, int id ) const;
    void                drawHandles ( QPainter& p, const Mark& mark ) const;
    void                transformMark ( QPointF pos, bool snap );
    void                turn ( qreal degrees );
    void                setZoom ( qreal level, QPointF center );
};
