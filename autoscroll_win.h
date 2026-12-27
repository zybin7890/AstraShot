#pragma once
#include "scrolljoin.h"

class QScreen;

class AutoScroll final
{
public:
    void reset ();
    bool tick (
        QScreen*           screen,
        QSize              capturedSize,
        QRect              crop,
        bool               horizontal,
        ScrollJoin::Result match,
        int                lastDelta,
        qint64             elapsedMs
    );

private:
    friend class AutoScrollTests;
    struct Target
    {
        quintptr foreground = 0, window = 0;
        quint32  process = 0;
    };
    Target locked;
    qint64 started = -1, changed = -1;
    int    steps = 0, distance = 0, pixelsPerStep = 0;

    // Negative stops, zero waits, positive gives the next single message's notch count.
    int advance ( Target hit, int extent, ScrollJoin::Result match, int lastDelta, qint64 now );
};
