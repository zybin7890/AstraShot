#pragma once
#include "cursorlayer.h"
#include "imaging.h"
#include "platform_snap.h"
#include "snap.h"
#include "ui.h"

#include <QElapsedTimer>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPointer>
#include <QRegion>
#include <QTimer>
#include <QWidget>
class QSpinBox;
class SelectionQr;
class QSlider;
class QComboBox;
class PrivacyEditor;
class InplaceTextOverlay;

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
    CopyText,
    Table,
    Print,
    WindowPin,
    ApplyPin,
    Edit,
    Collage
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
    void        setTool ( Tool next );
    static bool isAnnotationKey ( int key );
    void        startPrivacy ();
    void        startCutout ();
    void        startWatermark ();
    void        startInplaceText ( bool translate );
    void        finishWebLink ();
    void        setPlatformSnap ( PlatformSnapSnapshot snapshot );
    void        setCapturedCursor ( CursorLayer value )
    {
        pointer = std::move ( value );
    }
    void         setPinEditor ( const QList<Mark>& initial, const QPainterPath& clip = {} );
    QPainterPath selectionClip () const
    {
        return selectedPath ().translated ( -selection.topLeft () );
    }
    QImage cleanCrop () const
    {
        return renderArea ( image, selection, {}, selectedPath () );
    }
    QList<Mark> annotations () const
    {
        return marks;
    }
    bool editingPin () const
    {
        return pinEditor;
    }
    QImage sourceRegion ( const QRect& area ) const
    {
        return image.copy ( area.intersected ( image.rect () ) );
    }
    // Quick actions are applied to the exact native-pixel selection on release.
    Output onSelect = Output::Edit;
    QPoint toPixel ( QPointF pos ) const;
signals:
    void requested ( Output action );
    void pinEditingFinished ();
    void webLinkOpened ();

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
        Erase,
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
    Mode mode = Mode::Rect;
    struct FrameState
    {
        QRect              area;
        QPainterPath       clip;
        int                radius = 0, cropIndex = -1;
        QList<QList<Mark>> undo, redo;
        qreal              zoom = 1;
        QPointF            pan;
    };
    QMap<int, FrameState>      edits;
    QStringList                archivedShots;
    QImage                     initialShot, withoutPointer;
    CursorLayer                pointer;
    int                        shotIndex       = -1;
    quint64                    frameId         = 0;
    bool                       refreshing      = false;
    QPushButton*               windowPinButton = nullptr;
    void                       changeShot ( int direction );
    void                       toggleCursor ();
    void                       startRefresh ();
    void                       endRefresh ();
    void                       renewFrame ();
    QPolygonF                  vertices;
    QPolygonF                  linePoints;
    QPointF                    lineEnd;
    bool                       movingLens = false;
    QComboBox*                 lineStyle  = nullptr;
    QComboBox*                 lensShape  = nullptr;
    QPushButton *              lensMarks = nullptr, *lensLink = nullptr;
    void                       addExtraTools ( QHBoxLayout* row );
    void                       openExtras ();
    void                       buildToolGroups ();
    void                       syncToolGroups ();
    void                       toggleEraser ();
    QList<QPushButton*>        toolGroups;
    QList<Tool>                groupTools;
    QPushButton*               eraseTool = nullptr;
    void                       finishLine ( bool accept );
    QPointF                    linePoint ( QMouseEvent* event ) const;
    void                       drawLinePreview ( QPainter& painter ) const;
    QPainterPath               cutout;
    static inline const QColor accent{ "#3b82f6" };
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
    void                       applyDefaultRounding ();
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
    void                         drawSelectionDraft ( QPainter& p ) const;
    QImage                       image;
    QRect                        selection, original;
    SnapIndex                    regions;
    PlatformSnapSnapshot         platformSnap;
    SnapDetectionMode            detectMode     = SnapDetectionMode::Elements;
    int                          elementPadding = 0;
    QHash<QRect, QString>        regionRoles;
    QPointer<InplaceTextOverlay> textOverlay;
    bool                         snapRequested = false;
    void                         ensureRegions ();
    QList<QRect>                 levels;
    QRect                        region, heldRegion;
    // Only the hover presentation interpolates. Selection always uses region.
    QTimer                   hoverFrame, controlSample;
    QElapsedTimer            hoverClock;
    QRectF                   hoverStart, hoverVisual;
    QList<ElementSnapResult> controls;
    QPoint                   sampledAt{ -1, -1 };
    quintptr                 controlWindow    = 0;
    quint64                  hoverEpoch       = 0;
    bool                     queryingControls = false;
    void                     queryControls ();
    void                     targetHover ( QRect target );
    void                     animateHover ();
    QRectF                   hoverBox () const;
    QPointF                  cursorLocal;
    bool                     pointerHere = false, outerOnly = false, bypassHeld = false;
    bool                     editExisting = true;
    bool                     fromScreen   = false;
    bool                     pinEditor    = false;
    PrivacyEditor*           privacy      = nullptr;
    bool                     eraser       = false;
    bool                     shiftTap = false, rgb = false, relative = false;
    int                      maxPenWidth = 150;
    int                      wheelSteps  = 0;
    void                     clearHover ();
    void                     hoverAt ( QPointF pos, bool bypass );
    qreal                    scale = 1, zoom = 1;
    QPointF                  origin, pan, panStart, dragOrigin;
    QPoint                   anchor, point;
    Drag                     drag  = Idle;
    int                      edges = 0, current = -1;
    Tool                     tool = Tool::Select;
    QList<Mark>              marks;
    Mark                     preview;
    QList<QList<Mark>>       undoList{ {} }, redoList;
    QWidget *                bar, *options;
    SelectionQr*             qr = nullptr;
    QList<QPushButton*>      buttons, colors;
    QList<QWidget*>          dividers;
    QWidget *                palette, *textTools, *shapeTools, *objectTools, *sizeTools;
    QSpinBox *               sizeEdit = nullptr, *radius = nullptr;
    QComboBox*               family;
    QLabel*                  sizeTitle;
    QPushButton *            bold, *italic, *underline, *background, *outline, *fill, *rotate, *custom;
    QColor                   ink         = "#f24b4e";
    int                      borderWidth = 2, magnification = 10;
    QStringList              swatches;
    QMap<Tool, Mark>         presets;
    int                      handle = -1;
    bool                     lens = false, showTools = true, lensEnabled = true;
    QWidget*                 textPanel = nullptr;
    QPlainTextEdit*          input     = nullptr;
    int                      editing   = -1;
    QRectF                   viewRect ( QRectF r ) const;
    int                      edgeAt ( QPointF pos ) const;
    void                     updateLayout ();
    void                     positionTools ();
    QString                  toolPreference () const;
    Tool                     rememberedTool () const;
    void                     actions ();
    QRect                    lensRect () const;
    QString                  sampleText () const;
    QPoint                   samplePoint () const;
    void                     drawLens ( QPainter& p ) const;
    void                     commit ();
    void                     undo ( bool forward );
    void                     addText ( int index = -1 );
    void                     finishText ( bool keep );
    void                     syncStyle ();
    void                     changeStyle ( const std::function<void ( Mark& )>& change );
    void                     changeColor ( QColor color );
    void                     changeSize ( int value );
    void                     duplicate ();
    void                     removeCurrent ();
    int                      markAt ( QPointF pos ) const;
    void                     eraseAt ( QPointF pos );
    int                      handleAt ( QPointF pos ) const;
    QPointF                  handlePos ( const Mark& mark, int id ) const;
    void                     drawHandles ( QPainter& p, const Mark& mark ) const;
    void                     transformMark ( QPointF pos, bool snap );
    void                     turn ( qreal degrees );
    void                     setZoom ( qreal level, QPointF center );
};
