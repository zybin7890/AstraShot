#include "autoscroll_win.h"

#include <QtTest>

// Synthetic observations only. No HWND is created, queried or sent a message.
class AutoScrollTests final : public QObject
{
    Q_OBJECT
    using Target = AutoScroll::Target;
    static constexpr Target page{ 100, 110, 121 };

private slots:
    void adaptAfterSettling ()
    {
        AutoScroll scroll;
        auto       frame = [ & ] ( int ms, ScrollJoin::Result result, int delta = 0 )
        {
            return scroll.advance ( page, 900, result, delta, ms );
        };
        QCOMPARE ( frame ( 0, ScrollJoin::First ), 0 );
        QCOMPARE ( frame ( 80, ScrollJoin::Duplicate ), 0 );
        QCOMPARE ( frame ( 160, ScrollJoin::Duplicate ), 1 );
        // A duplicate immediately after posting is not acknowledgement.
        QCOMPARE ( frame ( 200, ScrollJoin::Duplicate ), 0 );
        QCOMPARE ( frame ( 240, ScrollJoin::Waiting ), 0 );
        QCOMPARE ( frame ( 280, ScrollJoin::Appended, 90 ), 0 );
        QCOMPARE ( frame ( 320, ScrollJoin::Duplicate ), 0 );
        QCOMPARE ( frame ( 360, ScrollJoin::Duplicate ), 2 );
        QCOMPARE ( frame ( 400, ScrollJoin::Appended, 180 ), 0 );
        QCOMPARE ( frame ( 480, ScrollJoin::Duplicate ), 3 );
        // Multiple motion samples from one burst must be added before estimating speed.
        QCOMPARE ( frame ( 520, ScrollJoin::Appended, 270 ), 0 );
        QCOMPARE ( frame ( 560, ScrollJoin::Waiting ), 0 );
        QCOMPARE ( frame ( 600, ScrollJoin::Appended, 360 ), 0 );
        QCOMPARE ( frame ( 720, ScrollJoin::Duplicate ), 0 );
        QCOMPARE ( frame ( 760, ScrollJoin::Duplicate ), 1 );
    }
    void shortCrop ()
    {
        AutoScroll scroll;
        QCOMPARE ( scroll.advance ( page, 160, ScrollJoin::First, 0, 0 ), 0 );
        QCOMPARE ( scroll.advance ( page, 160, ScrollJoin::Duplicate, 0, 160 ), 1 );
        QCOMPARE ( scroll.advance ( page, 160, ScrollJoin::Appended, 90, 240 ), 0 );
        QCOMPARE ( scroll.advance ( page, 160, ScrollJoin::Duplicate, 90, 320 ), 0 );
        QCOMPARE ( scroll.advance ( page, 160, ScrollJoin::Duplicate, 90, 360 ), 1 );
    }
    void pauseWithoutRetargeting ()
    {
        AutoScroll scroll;
        // An ineligible window (including our own UI) does not bind a target.
        const Target outside{ page.foreground, 0, 0 };
        const Target sibling{ page.foreground, 111, page.process };
        const Target elsewhere{ 200, 210, 221 };
        QCOMPARE ( scroll.advance ( { 55, 0, 0 }, 500, ScrollJoin::First, 0, 0 ), 0 );
        QCOMPARE ( scroll.advance ( outside, 500, ScrollJoin::Duplicate, 0, 5000 ), 0 );
        QCOMPARE ( scroll.advance ( page, 500, ScrollJoin::Duplicate, 0, 5100 ), 0 );
        QCOMPARE ( scroll.advance ( page, 500, ScrollJoin::Duplicate, 0, 5260 ), 1 );
        QCOMPARE ( scroll.advance ( outside, 500, ScrollJoin::Appended, 150, 5340 ), 0 );
        QCOMPARE ( scroll.advance ( sibling, 500, ScrollJoin::Duplicate, 0, 9200 ), 0 );
        QCOMPARE ( scroll.advance ( page, 500, ScrollJoin::Duplicate, 0, 9400 ), 0 );
        QCOMPARE ( scroll.advance ( page, 500, ScrollJoin::Duplicate, 0, 9520 ), 1 );
        QCOMPARE ( scroll.advance ( elsewhere, 500, ScrollJoin::Duplicate, 0, 9560 ), -1 );
        scroll.reset ();
        QCOMPARE ( scroll.advance ( elsewhere, 500, ScrollJoin::First, 0, 0 ), 0 );
        QCOMPARE ( scroll.advance ( elsewhere, 500, ScrollJoin::Duplicate, 0, 160 ), 1 );
        QCOMPARE ( scroll.advance ( { 200, 210, 999 }, 500, ScrollJoin::Duplicate, 0, 240 ), -1 );
    }
    void endOfPage ()
    {
        AutoScroll scroll;
        QCOMPARE ( scroll.advance ( page, 600, ScrollJoin::First, 0, 0 ), 0 );
        QCOMPARE ( scroll.advance ( page, 600, ScrollJoin::Duplicate, 0, 160 ), 1 );
        for ( int ms = 240; ms < 1460; ms += 80 )
            QCOMPARE ( scroll.advance ( page, 600, ScrollJoin::Duplicate, 0, ms ), 0 );
        QCOMPARE ( scroll.advance ( page, 600, ScrollJoin::Duplicate, 0, 1520 ), -1 );
        scroll.reset ();
        QCOMPARE ( scroll.advance ( page, 600, ScrollJoin::Waiting, 0, 0 ), 0 );
        QCOMPARE ( scroll.advance ( page, 600, ScrollJoin::Waiting, 0, 1400 ), -1 );
    }
    void invalidFrame ()
    {
        for (
            auto result :
            { ScrollJoin::Uncertain, ScrollJoin::Reverse, ScrollJoin::Cropped, ScrollJoin::Resized, ScrollJoin::Limit }
        )
        {
            AutoScroll scroll;
            QCOMPARE ( scroll.advance ( page, 360, ScrollJoin::First, 0, 0 ), 0 );
            QCOMPARE ( scroll.advance ( page, 360, ScrollJoin::Duplicate, 0, 160 ), 1 );
            QCOMPARE ( scroll.advance ( page, 360, result, 0, 200 ), -1 );
        }
        AutoScroll scroll;
        QCOMPARE ( scroll.advance ( page, 360, ScrollJoin::Appended, 0, 40 ), -1 );
        QCOMPARE ( scroll.advance ( page, 360, ScrollJoin::Appended, 360, 40 ), -1 );
    }
};

QTEST_GUILESS_MAIN ( AutoScrollTests )
#include "autoscroll_tests.moc"
