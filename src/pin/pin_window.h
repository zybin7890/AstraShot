#pragma once
#include "canvas.h"
#include "pintext.h"

#include <functional>
#include <QDialog>
#include <QElapsedTimer>
#include <QPointer>
#include <QScrollArea>
#include <QSpinBox>
class ScrollPage;
class StitchPreview;
class StitchDirection;
class QCheckBox;
class QStackedLayout;
class QProcess;
class QPrinter;
class DynamicPin;
class WindowPin;
class QMenu;
class QVariantAnimation;

bool printPicture ( QPrinter& printer, const QImage& image );

struct PinLayers
{
    QImage       base;
    QList<Mark>  marks;
    QPainterPath clip;
    bool         hidden = false;
};

struct PinView
{
    QPoint      position;
    qreal       zoom = 1, alpha = 1, detail = 1;
    QPointF     focus;
    QSize       tile;
    bool        thumbnail = false, text = false, top = true;
    QString     note, html;
    QByteArray  animation;
    int         frame   = 0;
    double      speed   = 1.;
    bool        playing = true;
    bool        shadow  = false;
    PinLayers   layers;
    bool        locked = false;
    QStringList files;
};

class PinWindow final : public QWidget
{
    Q_OBJECT
public:
    explicit PinWindow ( QImage frame, PinWords words = {} );
    qreal zoomLevel () const
    {
        return thumbnail ? detail : zoom;
    }
    bool isLocked () const
    {
        return locked || groupLocked;
    }
    bool isThumbnail () const
    {
        return thumbnail;
    }
    bool passesInput () const
    {
        return passing;
    }
    int groupId () const
    {
        return group;
    }
    QColor groupColor () const
    {
        return border;
    }
    void     assignGroup ( int id, const QString& name, QColor color, bool freeze );
    void     stopPassing ();
    PinView  view () const;
    void     restoreView ( const PinView& view );
    QIcon    previewIcon () const;
    QString  selectedText () const;
    PinWords textPositions () const
    {
        return words;
    }
    QString caption () const
    {
        return title;
    }
    void setCaption ( QString text );
    void setNote ( const QString& text, const QString& markup );
    bool matchesClipboard ( const QImage& frame, const QString& text, const QString& markup ) const;
    void notifyDuplicate ();
    void setFiles ( const QStringList& paths );
    bool isFilePin () const
    {
        return !files.isEmpty ();
    }
    void setAnimation ( DynamicPin* source );
    void setWindowSource ( WindowPin* source );
    void retainLayers ( const Canvas& canvas );
    bool isAnimated () const
    {
        return animation != nullptr;
    }
    bool isLive () const
    {
        return stream != nullptr;
    }
    bool isSelectedPin () const
    {
        return selectedPin;
    }
    void selectPin ( bool value )
    {
        selectedPin = value;
        update ();
    }
    void replaced ( bool discard )
    {
        discardOnClose = discard;
        close ();
    }
    void togglePassing ()
    {
        if ( passing )
            stopPassing ();
        else
            beginPassing ();
    }
    QImage displayedImage () const
    {
        return image;
    }
signals:
    void action ( Output request, QImage image );
    void closing ( QImage image );
    void cycle ( int direction );
    void isolate ();
    void groups ();
    void newGroup ();
    void choosePins ( bool all, bool control );
    void moveSelection ( QPoint delta );
    void hideSelection ();
    void restore ();
    void settingsRequested ();
    void pasteRequested ();
    void replaceRequested ();
    void statusChanged ();
    void locateFileRequested ( QString path );

protected:
    void showEvent ( QShowEvent* ) override;
    void hideEvent ( QHideEvent* ) override;
    void paintEvent ( QPaintEvent* ) override;
    void closeEvent ( QCloseEvent* ) override;
    void mousePressEvent ( QMouseEvent* ) override;
    void mouseMoveEvent ( QMouseEvent* ) override;
    void mouseReleaseEvent ( QMouseEvent* ) override;
    void mouseDoubleClickEvent ( QMouseEvent* ) override;
    void wheelEvent ( QWheelEvent* ) override;
    void keyPressEvent ( QKeyEvent* ) override;
    void enterEvent ( QEnterEvent* ) override;
    void leaveEvent ( QEvent* ) override;
    void contextMenuEvent ( QContextMenuEvent* ) override;
    bool focusNextPrevChild ( bool forward ) override;

private:
    QStringList        files;
    int                hoveredFile = -1;
    int                fileAt ( QPointF point ) const;
    void               drawFileHover ( QPainter& painter ) const;
    bool               handleFileKey ( QKeyEvent* e );
    void               fileMenu ( QPoint global );
    void               openFile ( int index, bool locate );
    void               copyFiles ( int index, bool pathsOnly );
    PinLayers          layers, originalLayers;
    QPointer<Canvas>   pinCanvas;
    void               beginEdit ( bool privacy = false );
    void               toggleMarks ();
    DynamicPin*        animation = nullptr;
    WindowPin*         stream    = nullptr;
    QImage             liveFrame;
    QTransform         orientation;
    QPushButton*       editButton = nullptr;
    QString            streamMessage;
    bool               withShadow = false;
    void               updateMediaButton ();
    void               displayFrame ( QImage frame );
    bool               handleMediaKey ( QKeyEvent* e );
    void               adjustLive ( int key );
    void               addMediaActions ( QMenu& menu );
    void               addStaticActions ( QMenu& menu );
    void               copyAnimation ();
    void               saveAnimation ( bool quick );
    void               freezeFrame ();
    void               drawMediaStatus ( QPainter& painter ) const;
    void               toggleShadow ();
    QString            note, html;
    void               copyNote ( bool formatted );
    QImage             image, originalImage;
    PinWords           originalWords;
    qreal              zoom = 1, alpha = 1;
    bool               locked = false, moving = false, groupLocked = false, selectedPin = false;
    bool               discardOnClose = false;
    void               discardPin ();
    int                group     = 0;
    QColor             border    = "#3b82f6";
    QString            groupName = "默认分组";
    bool               thumbnail = false, framing = false, panning = false, passing = false;
    QPointF            focus, dragStart, dragEnd, panStart;
    QSize              tile;
    QSizeF             tileSource;
    qreal              resetZoom = 1, resetAlpha = 1;
    QElapsedTimer      shakeClock;
    QPoint             shakePeak;
    int                shakeDirection = 0, shakeTurns = 0;
    QVariantAnimation* feedback = nullptr;
    QPoint             feedbackOrigin;
    void               stopFeedback ();
    bool               shakeAt ( QPoint point );
    void               zoomAt ( qreal target, QPointF point, bool atPointer );
    qreal              detail = 1, passAlpha = .5;
    QPointer<QDialog>  recovery;
    void               refreshSize ( bool center = true );
    void               clampFocus ();
    void               toggleThumbnail ( QPointF center = {} );
    void               beginPassing ();
    void               updateLock ();
    QRectF             contentRect () const;
    QPoint             offset;
    QWidget*           tools;
    QPushButton *      lock, *identify;
    PinWords           words;
    bool               textMode = false, selecting = false;
    int                anchor = -1, extent = -1;
    QProcess*          recognizer = nullptr;
    QString            title;
    QRectF             imageRect () const;
    int                hitWord ( QPointF pos, double tolerance = 5 ) const;
    void               setTextMode ( bool value );
    void               toggleText ();
    void               cancelRecognition ();
    void               pinTop ();
    void               rename ();
    void               hint ( const QString& text );
    void               setZoom ( double v );
    void               setAlpha ( double v );
    void               toggle ();
    void               rotate ( int angle = 90 );
    void               transformImage ( const QTransform& transform );
    void               adjustImage ( int key );
    void               menu ( QPoint pos );
};

class LongWindow final : public QDialog
{
    Q_OBJECT
public:
    explicit LongWindow (
        QImage                   first    = {},
        QRect                    region   = {},
        QSize                    full     = {},
        std::function<QImage ()> provider = {}
    );
    bool   autoActive () const;
    bool   startFromSelection ();
    void   finishScroll ();
    void   reject () override;
    void   append ( QImage image );
    void   captured ( const QImage& image );
    QImage result () const;
signals:
    void captureNext ();
    void scrollStatus ( QString status );
    void edit ( QImage image );
    void action ( Output request, QImage image );

protected:
    void changeEvent ( QEvent* event ) override;

private:
    QStackedLayout*   pages     = nullptr;
    ScrollPage*       automatic = nullptr;
    StitchAxis        axis;
    QSize             canvas;
    QList<StitchBand> frames;
    QRect             region;
    QSize             full;
    QScrollArea*      scroll;
    StitchPreview*    preview;
    StitchDirection*  direction;
    QCheckBox*        autoCrop;
    QLabel *          info, *status, *directions;
    QPushButton *     undo, *done, *copy, *save, *less, *more;
    QSpinBox*         overlap;
    void              refresh ();
    void              send ( bool annotate, Output action = Output::Copy );
    bool              rollback ( const QImage& next );
    void              import ();
};
void        recognize ( QImage image, QWidget* parent = nullptr, Output action = Output::OCR );
void        recognizeFormula ( QImage image, QWidget* parent = nullptr );
QStringList selectImages ( QWidget* parent, bool many, bool horizontal = false );
bool        saveAs ( QWidget* parent, const QImage& image, bool quick );
