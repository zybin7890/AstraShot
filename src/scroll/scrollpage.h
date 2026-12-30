#pragma once
#include "scrolljoin.h"
#ifdef Q_OS_WIN
#include "autoscroll_win.h"

#include <QElapsedTimer>
#endif

#include <functional>
#include <memory>
#include <QTimer>
#include <QWidget>

class ScreenStream;
class RegionPreview;
class QScrollArea;
class QHBoxLayout;
class QVBoxLayout;
class QStackedWidget;
class QSpinBox;
class QCheckBox;
class QLabel;
class QPushButton;

QVBoxLayout* stitchControls ( QHBoxLayout* layout, int width );

class StitchDirection final : public QWidget
{
public:
    StitchDirection ( const QString& id, std::function<void ( StitchAxis )> changed );
    void select ( StitchAxis axis );

private:
    QPushButton *vertical, *horizontal;
};

class StitchPreview final : public QWidget
{
public:
    StitchPreview ( QScrollArea* area, const QList<StitchBand>& content, bool live );
    void display ( QSize canvas, StitchAxis axis );

protected:
    void paintEvent ( QPaintEvent* event ) override;
    bool eventFilter ( QObject* object, QEvent* event ) override;

private:
    QScrollArea*             area;
    const QList<StitchBand>& content;
    const bool               live;
    QSize                    canvas;
    StitchAxis               axis;
    QTimer                   follow;
    void                     fit ();
};

class ScrollPage final : public QWidget
{
    Q_OBJECT
public:
    using Source = std::function<QImage ()>;
    explicit ScrollPage ( QWidget* parent, Source simulated = {} );
    ~ScrollPage () override;
    void   enter ( QRect previous, QSize size, StitchAxis direction, bool cropReverse, QImage frozen = {} );
    void   leave ();
    bool   inProgress () const;
    bool   running () const;
    QImage result () const;
    void   trimAtViewport ( bool before );
    bool   hasResult () const
    {
        return state == Review && join.sections () > 0;
    }
public slots:
    void pause ();
    void stop ();
signals:
    void back ();
    void save ( QImage image );
    void copy ( QImage image );
    void edit ( QImage image );
    void statusChanged ( QString text );

private:
    enum State
    {
        Dormant,
        Requesting,
        Selecting,
        Live,
        Paused,
        Review
    };
    State                    state = Dormant;
    ScrollJoin               join;
    Source                   simulated;
    QTimer                   timer;
    ScreenStream*            source = nullptr;
    QImage                   first;
    QImage                   frozen;
    bool                     quick = false;
    std::unique_ptr<QWidget> ribbon;
    QLabel*                  ribbonStatus = nullptr;
    void                     showRibbon ();
    void                     revealReview ();
    QImage                   reverseViewport;
    bool                     completed = false;
#ifdef Q_OS_WIN
    AutoScroll    wheel;
    QElapsedTimer wheelClock;
    QCheckBox*    autoWheel;
    bool          driving = false;
    void          drive ( ScrollJoin::Result match );
#endif
    StitchAxis       chosen;
    qint64           previousKey = 0;
    bool             repeated    = false;
    int              idleFrames  = 0;
    void             finishMotion ();
    QRect            previous, crop;
    QString          scrollWarning;
    QSize            original, frameSize;
    QStackedWidget*  view;
    RegionPreview*   picker;
    QScrollArea*     scroll;
    StitchPreview*   image;
    StitchDirection* direction;
    QLabel *         title, *badge, *summary, *help, *message;
    QWidget *        geometryBox, *commands, *directionBox;
    QSpinBox *       x, *y, *w, *h;
    QCheckBox *      minimize, *autoCrop;
    QPushButton *    primary, *secondary, *undo, *restart, *manual;
    void             request ();
    void             prepare ( QImage frame );
    void             release ();
    void             start ();
    void             sample ();
    void             refreshPreview ();
    void             output ( void ( ScrollPage::*operation ) ( QImage ) );
    void             updateState ( State next );
    void             changeCrop ( QRect area );
    void             returnToManual ();
    void             interrupted ( QString reason );
};
