#pragma once
#include "imaging.h"

// One page-sized live frame plus committed, non-overlapping strips. The full
// canvas is assembled only for export. No resampling enters the result.
class ScrollJoin
{
public:
    enum Result
    {
        Waiting,
        First,
        Appended,
        Duplicate,
        Reverse,
        Cropped,
        Uncertain,
        Resized,
        Limit
    };
    ScrollJoin ( StitchAxis axis = {}, bool autoCrop = false )
        : axis ( axis )
        , autoCrop ( autoCrop )
    {
    }
    bool   seed ( const QImage& selection );
    Result observe ( const QImage& frame );
    Result finishPending ();
    void   clearPending ();
    bool   undo ();
    bool   trimAtViewport ( bool before, const QImage& reverse );
    bool   canUndo () const
    {
        return !history.isEmpty ();
    }
    int sections () const
    {
        return int ( bands.size () );
    }
    QSize size () const
    {
        return bands.isEmpty () ? QSize () : axis.size ( extent, axis.span ( bands.last ().source.size () ) );
    }
    int height () const
    {
        return qMax ( 0, size ().height () );
    }
    int width () const
    {
        return qMax ( 0, size ().width () );
    }
    StitchAxis orientation () const
    {
        return axis;
    }
    const QList<StitchBand>& content () const
    {
        return bands;
    }
    int lastDelta () const
    {
        return history.isEmpty () ? 0 : history.last ().delta;
    }
    QImage image ( int tail = 0 ) const
    {
        return stitch ( bands, axis, size (), tail );
    }

private:
    enum class Sample
    {
        Stable,
        Moving,
        Last
    };
    struct Undo
    {
        StitchBand previous;
        int        delta;
    };
    StitchAxis        axis;
    bool              autoCrop = false;
    QList<StitchBand> bands;
    QList<Undo>       history;
    QImage            pending;
    int               extent  = 0;
    bool              settled = false;
    Result            accept ( const QImage& next, Sample sample = Sample::Stable );
    Result            rewind ( const QImage& next, int distance );
};
