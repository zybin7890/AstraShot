#pragma once
#include "canvas.h"
#include "pintext.h"

#include <functional>
#include <QDialog>
#include <QPointer>
#include <QScrollArea>
#include <QSpinBox>
class ScrollPage;
class StitchPreview;
class StitchDirection;
class QCheckBox;
class QStackedLayout;
class QProcess;

struct PinView
{
    QPoint  position;
    qreal   zoom = 1, alpha = 1, detail = 1;
    QPointF focus;
    QSize   tile;
    bool    thumbnail = false, text = false, top = true;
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
signals:
    void action ( Output request, QImage image );
    void edit ( QImage image );
    void closing ( QImage image );
    void cycle ( int direction );
    void isolate ();
    void groups ();
    void restore ();
    void statusChanged ();

protected:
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
    QImage            image;
    qreal             zoom = 1, alpha = 1;
    bool              locked = false, moving = false, groupLocked = false;
    int               group     = 0;
    QColor            border    = "#00877d";
    QString           groupName = "默认分组";
    bool              thumbnail = false, framing = false, panning = false, passing = false;
    QPointF           focus, dragStart, dragEnd, panStart;
    QSize             tile;
    qreal             detail = 1, passAlpha = .5;
    QPointer<QDialog> recovery;
    void              refreshSize ();
    void              clampFocus ();
    void              toggleThumbnail ( QPointF center = {} );
    void              beginPassing ();
    void              updateLock ();
    QRectF            contentRect () const;
    QPoint            offset;
    QWidget*          tools;
    QPushButton *     lock, *identify;
    PinWords          words;
    bool              textMode = false, selecting = false;
    int               anchor = -1, extent = -1;
    QProcess*         recognizer = nullptr;
    QString           title;
    QRectF            imageRect () const;
    int               hitWord ( QPointF pos, double tolerance = 5 ) const;
    void              setTextMode ( bool value );
    void              toggleText ();
    void              cancelRecognition ();
    void              pinTop ();
    void              rename ();
    void              hint ( const QString& text );
    void              setZoom ( double v );
    void              setAlpha ( double v );
    void              toggle ();
    void              rotate ( int angle = 90 );
    void              menu ( QPoint pos );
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
