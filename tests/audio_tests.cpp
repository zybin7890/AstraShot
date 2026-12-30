#include "profile.h"
#include "recorder.h"
#include "ui.h"
#include "video.h"
#ifdef Q_OS_WIN
#include "audio_win.h"
#endif

#include <QApplication>
#include <QComboBox>
#include <QFontDatabase>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMenu>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>
#include <QWheelEvent>

namespace
{
using Source = RecordingAudio::Source;
#ifdef Q_OS_WIN
// The production packet reader receives the same interface as it does from
// WASAPI. No microphone, default endpoint, or loopback session is opened here.
struct Packets final : IAudioCaptureClient
{
    QByteArray                waveform = QByteArray::fromHex ( "3412efcd7856abcd" );
    int                       index    = 0;
    bool                      acquired = false, invalidated = false, malformed = false;
    HRESULT STDMETHODCALLTYPE QueryInterface ( REFIID, void** ) override
    {
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef () override
    {
        return 1;
    }
    ULONG STDMETHODCALLTYPE Release () override
    {
        return 1;
    }
    HRESULT STDMETHODCALLTYPE GetNextPacketSize ( UINT32* n ) override
    {
        if ( invalidated )
            return AUDCLNT_E_DEVICE_INVALIDATED;
        *n = index < 2 ? 2 : 0;
        return acquired ? E_UNEXPECTED : S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetBuffer ( BYTE** bytes, UINT32* n, DWORD* flags, UINT64*, UINT64* ) override
    {
        acquired = true;
        *n       = 2;
        *flags   = index == 1 ? AUDCLNT_BUFFERFLAGS_SILENT : AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY;
        *bytes   = index == 1 || malformed ? nullptr : reinterpret_cast<BYTE*> ( waveform.data () );
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ReleaseBuffer ( UINT32 n ) override
    {
        if ( !acquired || n != 2 )
            return E_UNEXPECTED;
        acquired = false;
        ++index;
        return S_OK;
    }
};
#endif
// Two short bursts of non-musical pseudo-random test noise, one per
// active segment. No hardware, PulseAudio, desktop or media files.
class Signal final : public RecordingAudio
{
    qint64  samples = 0;
    quint32 random  = 0x713962af;

public:
    Source selected    = Source::Silent;
    qint64 maxBackstep = 0;
    bool   active = false, failStart = false, failRead = false, hold = false;
    int    starts = 0, stops = 0, reads = 0, invalid = 0;
    bool   start ( Source s, QString& error ) override
    {
        if ( active || s == Source::Silent )
            ++invalid;
        if ( failStart )
        {
            error = "合成输入不可用";
            return false;
        }
        selected = s;
        active   = true;
        samples  = 0;
        ++starts;
        return true;
    }
    bool awaitingSamples () const override
    {
        return hold;
    }
    QByteArray read ( qint64 ns, QString& error ) override
    {
        if ( !active )
            ++invalid;
        if ( failRead )
        {
            error = "合成输入已断开";
            return {};
        }
        ++reads;
        if ( hold )
            return {};
        const auto end = ns * 48000 / 1000000000LL;
        if ( end < samples )
        {
            maxBackstep = qMax ( maxBackstep, samples - end );
            return {};
        }
        QByteArray data ( ( end - samples ) * 4, '\0' );
        const int  side = ( selected == Source::System ? 0 : 1 ) ^ ( starts == 2 );
        for ( auto i = samples; i < end; ++i )
            if ( i >= 4800 && i < 14400 )
            {
                random ^= random << 13;
                random ^= random >> 17;
                random ^= random << 5;
                qToLittleEndian<qint16> (
                    qint16 ( int ( random % 4801 ) - 2400 ),
                    data.data () + ( i - samples ) * 4 + side * 2
                );
            }
        samples = end;
        return data;
    }
    void stop () override
    {
        if ( active )
        {
            active = false;
            ++stops;
        }
    }
};
QImage picture ( bool green = false )
{
    QImage frame ( 384, 216, QImage::Format_RGB32 );
    frame.fill ( green ? QColor ( "#18a988" ) : QColor ( "#bf6241" ) );
    return frame;
}
QPushButton* buttonNamed ( QWidget& w, QString name )
{
    for ( auto b : w.findChildren<QPushButton*> () )
        if ( b->text () == name )
            return b;
    return nullptr;
}
void view ( QWidget& w, QString name )
{
    qApp->processEvents ();
    QImage im ( w.size (), QImage::Format_RGB32 );
    im.fill ( Qt::white );
    w.render ( &im );
    QVERIFY ( im.save ( name + ".png" ) );
}
QByteArray execute ( const QString& name, const QStringList& args )
{
    QProcess proc;
    proc.start ( name, args );
    if ( !proc.waitForFinished ( 12000 ) || proc.exitCode () != 0 )
    {
        qWarning () << name << proc.errorString () << proc.readAllStandardError ();
        return {};
    }
    return proc.readAllStandardOutput ();
}
QJsonArray tracks ( QString file )
{
    auto json = execute (
        "ffprobe",
        { "-v",
            "error",
            "-show_entries",
            "stream=codec_name,codec_type,sample_rate,channels,duration,nb_frames,avg_frame_rate",
            "-of",
            "json",
            file }
    );
    return QJsonDocument::fromJson ( json ).object ()[ "streams" ].toArray ();
}
void waitFor ( int ms )
{
    QEventLoop loop;
    QTimer::singleShot ( ms, Qt::PreciseTimer, &loop, &QEventLoop::quit );
    loop.exec ();
}
} // namespace

class AudioTests final : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase ()
    {
        QVERIFY ( QDir ().mkpath ( "audio-previews" ) );
        QVERIFY ( QDir::setCurrent ( "audio-previews" ) );
        if ( QStandardPaths::findExecutable ( "ffmpeg" ).isEmpty ()
             || QStandardPaths::findExecutable ( "ffprobe" ).isEmpty () )
            QSKIP ( "FFmpeg and ffprobe required" );
    }
#ifdef Q_OS_WIN
    void windowsPackets ()
    {
        auto fmt = Wasapi::pcmFormat ();
        QCOMPARE ( fmt.nSamplesPerSec, 48000UL );
        QCOMPARE ( fmt.nBlockAlign, 4 );
        QCOMPARE ( fmt.nChannels, 2 );
        QCOMPARE ( fmt.wBitsPerSample, 16 );
        Packets source;
        QString error;
        QCOMPARE ( Wasapi::drain ( source, error ), source.waveform + QByteArray ( 8, 0 ) );
        QVERIFY ( error.isEmpty () && !source.acquired && source.index == 2 );
        QCOMPARE ( Wasapi::drain ( source, error ), QByteArray () );
        QVERIFY ( error.isEmpty () );
        source.invalidated = true;
        QCOMPARE ( Wasapi::drain ( source, error ), QByteArray () );
        QVERIFY ( !error.isEmpty () );
        error.clear ();
        Packets invalid;
        invalid.malformed = true;
        QCOMPARE ( Wasapi::drain ( invalid, error ), QByteArray () );
        QVERIFY ( !error.isEmpty () && !invalid.acquired && invalid.index == 1 );
        auto input = windowsRecordingAudio ();
        QVERIFY ( !input->start ( Source::Silent, error ) );
        input->stop ();
    }
#endif
    void disabledWithoutProvider ()
    {
        Recorder panel (
            {},
            {},
            []
            {
                return picture ();
            }
        );
        auto source = panel.findChild<QComboBox*> ( "videoAudio" );
        QVERIFY ( source && !source->isEnabled () );
        QCOMPARE ( source->currentIndex (), 0 );
    }
    void waitForDevice ()
    {
        auto  fake      = std::make_unique<Signal> ();
        auto* probe     = fake.get ();
        probe->hold     = true;
        int      frames = 0;
        Recorder panel (
            {},
            {},
            [ & ]
            {
                ++frames;
                return picture ();
            },
            std::move ( fake )
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        panel.show ();
        auto* source = panel.findChild<QComboBox*> ( "videoAudio" );
        auto* delay  = panel.findChild<QComboBox*> ( "videoDelay" );
        auto* start  = buttonNamed ( panel, "选择画面" );
        QVERIFY ( source && delay && start );
        source->setCurrentIndex ( 1 );
        delay->setCurrentIndex ( delay->findData ( 0 ) );
        start->click ();
        const int preview = frames;
        start->click ();
        QTRY_VERIFY ( probe->reads > 1 );
        QVERIFY ( !panel.isRecording () );
        QCOMPARE ( frames, preview );
        probe->hold = false;
        QTRY_VERIFY ( panel.isRecording () && frames > preview );
        auto* pause = buttonNamed ( panel, "暂停" );
        QVERIFY ( pause );
        pause->click ();
        QVERIFY ( !probe->active );
        const auto atPause = frames;
        const auto reads   = probe->reads;
        probe->hold        = true;
        pause->click ();
        QTRY_VERIFY ( probe->reads > reads + 1 );
        QVERIFY ( probe->active );
        QCOMPARE ( frames, atPause );
        QSignalSpy ready ( &panel, &Recorder::fileReady );
        panel.stop ();
        QVERIFY ( !probe->active );
        QTRY_COMPARE_WITH_TIMEOUT ( ready.count (), 1, 12000 );
        QCOMPARE ( probe->stops, 2 );
        QCOMPARE ( probe->invalid, 0 );
        QCOMPARE ( frames, atPause );
    }
    void delayedReconnect ()
    {
        auto     fake   = std::make_unique<Signal> ();
        auto*    probe  = fake.get ();
        int      frames = 0;
        Recorder panel (
            {},
            {},
            [ & ]
            {
                ++frames;
                return picture ( probe->starts == 2 );
            },
            std::move ( fake )
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        panel.show ();
        auto* source = panel.findChild<QComboBox*> ( "videoAudio" );
        auto* delay  = panel.findChild<QComboBox*> ( "videoDelay" );
        auto* start  = buttonNamed ( panel, "选择画面" );
        QVERIFY ( source && delay && start );
        source->setCurrentIndex ( 2 );
        delay->setCurrentIndex ( delay->findData ( 0 ) );
        start->click ();
        QSignalSpy ready ( &panel, &Recorder::fileReady );
        double     upper = 0, lower = 0;
        for ( int i = 0; i < 2; ++i )
        {
            const auto before = frames;
            probe->hold       = true;
            start->click ();
            waitFor ( 180 );
            QCOMPARE ( frames, before );
            QVERIFY ( probe->active );
            QElapsedTimer interval;
            interval.start ();
            probe->hold = false;
            QTRY_VERIFY_WITH_TIMEOUT ( frames > before, 1000 );
            const auto firstFrame = interval.nsecsElapsed ();
            waitFor ( 260 );
            auto* pause = buttonNamed ( panel, "暂停" );
            QVERIFY ( pause );
            lower += ( interval.nsecsElapsed () - firstFrame ) / 1.e9;
            pause->click ();
            upper += interval.nsecsElapsed () / 1.e9;
            QVERIFY ( !probe->active );
            start = buttonNamed ( panel, "继续" );
            QVERIFY ( start );
        }

        // A failed third connection must finish the two previous segments
        // without recording any of the wait or leaving the input open.
        const auto atPause = frames;
        probe->hold        = true;
        start->click ();
        waitFor ( 120 );
        probe->failRead = true;
        QTRY_COMPARE_WITH_TIMEOUT ( ready.count (), 1, 12000 );
        QCOMPARE ( frames, atPause );
        QCOMPARE ( probe->starts, 3 );
        QCOMPARE ( probe->stops, 3 );
        QCOMPARE ( probe->invalid, 0 );
        QCOMPARE ( source->currentIndex (), 0 );
        QVERIFY ( !probe->active );
        view ( panel, "reconnect-failed" );
        const auto file = QDir::current ().absoluteFilePath ( "reconnected.mp4" );
        QString    error;
        QVERIFY2 ( panel.saveTo ( file, error ), qPrintable ( error ) );
        const auto media = tracks ( file );
        qInfo () << "max input clock reversal (ms)" << probe->maxBackstep / 48. << "active interval (s)" << lower
                 << upper << media;
        QCOMPARE ( probe->maxBackstep, 0 );
        QCOMPARE ( media.size (), 2 );
        const double duration = media[ 0 ].toObject ()[ "duration" ].toString ().toDouble ();
        QVERIFY ( duration >= lower && duration <= upper + 1. / 20. );
        QCOMPARE ( media[ 1 ].toObject ()[ "codec_name" ].toString (), QString ( "aac" ) );
        QVERIFY ( qAbs ( media[ 1 ].toObject ()[ "duration" ].toString ().toDouble () - duration ) <= 1024. / 48000 );
    }
    void liveAudioSelection ()
    {
        auto     fake  = std::make_unique<Signal> ();
        auto     probe = fake.get ();
        Recorder panel (
            QRect ( 10, 12, 302, 124 ),
            picture ().size (),
            []
            {
                return picture ();
            },
            std::move ( fake )
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        QSignalSpy ready ( &panel, &Recorder::fileReady );
        panel.show ();
        QTRY_VERIFY_WITH_TIMEOUT ( panel.isRecording (), 1000 );
        QCOMPARE ( probe->starts, 0 );
        auto menu = panel.findChild<QPushButton*> ( "recordingAudioInfo" );
        QVERIFY ( menu && menu->isVisible () && menu->menu () );
        QCOMPARE ( menu->menu ()->actions ().size (), 3 );
        waitFor ( 200 );
        menu->menu ()->actions ().at ( 2 )->trigger ();
        QVERIFY ( probe->active && probe->selected == Source::Microphone );
        waitFor ( 400 );
        menu->menu ()->actions ().first ()->trigger ();
        QVERIFY ( !probe->active && panel.isRecording () );
        const int reads = probe->reads;
        waitFor ( 200 );
        QCOMPARE ( reads, probe->reads );
        panel.stop ();
        QTRY_COMPARE_WITH_TIMEOUT ( ready.count (), 1, 12000 );
        const auto file = QDir::current ().absoluteFilePath ( "late-audio.mp4" );
        QString    error;
        QVERIFY2 ( panel.saveTo ( file, error ), qPrintable ( error ) );
        QCOMPARE ( tracks ( file ).size (), 2 );
        const auto pcm = execute ( "ffmpeg", { "-v", "error", "-i", file, "-map", "0:a:0", "-f", "s16le", "pipe:1" } );
        int        first = -1;
        for ( int i = 0; i < pcm.size () / 4; ++i )
            if ( qAbs ( int ( qFromLittleEndian<qint16> ( pcm.constData () + 4 * i + 2 ) ) ) > 500 )
            {
                first = i;
                break;
            }
        QVERIFY ( first > 48000 * .26 && first < 48000 * .50 );
    }
    void explicitChoice_data ()
    {
        QTest::addColumn<int> ( "choice" );
        QTest::newRow ( "system" ) << int ( Source::System );
        QTest::newRow ( "mic" ) << int ( Source::Microphone );
    }
    void explicitChoice ()
    {
        QFETCH ( int, choice );
        const bool monitor      = Source ( choice ) == Source::System;
        const auto previousRate = PixProfile::values ().value ( "PixMovie.record.fps" );
        PixProfile::setValue ( "PixMovie.record.fps", monitor ? 30 : 60, false );
        auto     fake  = std::make_unique<Signal> ();
        auto     probe = fake.get ();
        Recorder panel (
            {},
            {},
            [ probe ]
            {
                return picture ( probe->starts == 2 );
            },
            std::move ( fake )
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        panel.show ();
        qApp->processEvents ();
        auto source = panel.findChild<QComboBox*> ( "videoAudio" );
        PixProfile::setValue ( "PixMovie.record.fps", previousRate, false );
        auto delay = panel.findChild<QComboBox*> ( "videoDelay" );
        auto start = buttonNamed ( panel, "选择画面" );
        QVERIFY ( source && delay && start && source->isEnabled () );
        QVERIFY ( !panel.findChild<QComboBox*> ( "replayFormat" ) );
        QCOMPARE ( source->currentData ().toInt (), 0 );
        QWheelEvent
            scroll ( { 15, 15 }, { 15, 15 }, {}, { 0, -120 }, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false );
        qApp->sendEvent ( source, &scroll );
        QCOMPARE ( source->currentIndex (), 0 );
        if ( monitor )
            view ( panel, "default" );
        delay->setCurrentIndex ( delay->findData ( 0 ) );
        source->setCurrentIndex ( choice );
        start->click ();
        panel.resize ( monitor ? 392 : 516, 548 );
        view ( panel, monitor ? "system" : "mic" );
        QVERIFY ( panel.width () <= ( monitor ? 392 : 516 ) );
        QCOMPARE ( probe->starts, 0 );
        QSignalSpy ready ( &panel, &Recorder::fileReady );
        start->click ();
        QVERIFY ( panel.isRecording () );
        QVERIFY ( probe->active );
        QCOMPARE ( int ( probe->selected ), choice );
        waitFor ( 455 );
        view ( panel, monitor ? "system-on" : "mic-on" );
        auto pause = buttonNamed ( panel, "暂停" );
        QVERIFY ( pause );
        pause->click ();
        QVERIFY ( !probe->active );
        QCOMPARE ( probe->stops, 1 );
        int reads = probe->reads;
        QVERIFY ( reads > 0 );
        waitFor ( 300 );
        QCOMPARE ( probe->reads, reads );
        if ( monitor )
            view ( panel, "paused" );
        pause->click ();
        QVERIFY ( probe->active );
        QCOMPARE ( probe->starts, 2 );
        waitFor ( 460 );
        if ( !monitor )
            pause->click ();
        panel.stop ();
        QVERIFY ( !probe->active );
        QCOMPARE ( probe->stops, 2 );
        reads = probe->reads;
        QCOMPARE ( source->currentIndex (), 0 );
        QTRY_COMPARE_WITH_TIMEOUT ( ready.count (), 1, 15000 );
        QCOMPARE ( probe->reads, reads );
        QCOMPARE ( probe->invalid, 0 );
        const QString file = monitor ? "synthetic-monitor.mp4" : "synthetic-mic.mp4";
        if ( monitor )
            view ( panel, "ready" );
        QString error;
        QVERIFY2 ( panel.saveTo ( QDir::current ().absoluteFilePath ( file ), error ), qPrintable ( error ) );
        auto streams = tracks ( file );
        qInfo () << streams;
        QCOMPARE ( streams.size (), 2 );
        auto v = streams[ 0 ].toObject (), a = streams[ 1 ].toObject ();
        QCOMPARE ( v[ "codec_name" ].toString (), QString ( "h264" ) );
        QCOMPARE ( a[ "codec_name" ].toString (), QString ( "aac" ) );
        QCOMPARE ( a[ "channels" ].toInt (), 2 );
        QCOMPARE ( a[ "sample_rate" ].toString (), QString ( "48000" ) );
        const auto length = v[ "duration" ].toString ().toDouble ();
        QVERIFY ( length > 0.89 && length < 1.14 );
        QVERIFY ( qAbs ( a[ "duration" ].toString ().toDouble () - length ) <= 1024. / 48000 );
        auto pixels = execute (
            "ffmpeg",
            { "-v",
                "error",
                "-i",
                file,
                "-map",
                "0:v:0",
                "-vf",
                "scale=1:1:flags=area",
                "-pix_fmt",
                "rgb24",
                "-f",
                "rawvideo",
                "pipe:1" }
        );
        QCOMPARE ( pixels.size (), v[ "nb_frames" ].toString ().toInt () * 3 );
        int change = 0;
        while ( change * 3 < pixels.size () && uchar ( pixels[ change * 3 ] ) > uchar ( pixels[ change * 3 + 1 ] ) )
            ++change;
        const double boundary = change / ( monitor ? 30. : 60. );
        QVERIFY ( boundary > 0.4 && boundary < 0.65 );
        const auto pcm = execute ( "ffmpeg", { "-v", "error", "-i", file, "-map", "0:a:0", "-f", "s16le", "pipe:1" } );
        QVERIFY ( pcm.size () >= 4 * 48000 * ( length - 0.025 ) );
        double starts[ 2 ] = { -1., -1. };
        for ( int i = 0; i < pcm.size () / 4; ++i )
            for ( int c = 0; c < 2; ++c )
            {
                if ( starts[ c ] < 0
                     && qAbs ( int ( qFromLittleEndian<qint16> ( pcm.constData () + i * 4 + c * 2 ) ) ) > 500 )
                    starts[ c ] = i / 48000.;
            }
        qInfo () << "video transition" << boundary << "audio bursts L/R" << starts[ 0 ] << starts[ 1 ];
        QVERIFY ( qAbs ( starts[ monitor ? 0 : 1 ] - .1 ) < .015 );
        QVERIFY ( qAbs ( starts[ monitor ? 1 : 0 ] - boundary - .1 ) < .05 );
        auto next = buttonNamed ( panel, "再录一段" );
        QVERIFY ( next );
        next->click ();
        QCOMPARE ( source->currentIndex (), 0 );
        start->click ();
        start->click ();
        waitFor ( 230 );
        panel.stop ();
        QTRY_COMPARE_WITH_TIMEOUT ( ready.count (), 2, 12000 );
        QCOMPARE ( probe->starts, 2 );
        const QString silent = monitor ? "silent-after-system.mp4" : "silent-after-mic.mp4";
        QVERIFY ( panel.saveTo ( QDir::current ().absoluteFilePath ( silent ), error ) );
        auto plain = tracks ( silent );
        QCOMPARE ( plain.size (), 1 );
        QCOMPARE ( plain[ 0 ].toObject ()[ "codec_type" ].toString (), QString ( "video" ) );
    }
    void streamedSegment ()
    {
        // Accelerated 3-minute timeline. Only one 20 ms block is held by
        // this producer, even though the PCM file grows to ~33 MiB.
        VideoEncoder encoder ( this );
        QSignalSpy   ready ( &encoder, &VideoEncoder::complete );
        QImage       still ( 128, 72, QImage::Format_RGB32 );
        still.fill ( QColor ( "#197567" ) );
        QString error;
        QVERIFY2 ( encoder.start ( still.rect (), VideoEncoder::Format::Mp4, error, 5, 960 ), qPrintable ( error ) );
        QVERIFY2 ( encoder.enableAudio ( error ), qPrintable ( error ) );
        QVERIFY2 ( encoder.push ( still, error ), qPrintable ( error ) );
        constexpr int seconds = 180;
        Signal        source;
        QVERIFY ( source.start ( Source::System, error ) );
        for ( int i = 1; i <= seconds * 50; ++i )
        {
            const qint64 ns    = i * 20000000LL;
            auto         block = source.read ( ns, error );
            QCOMPARE ( block.size (), 3840 );
            QVERIFY2 ( encoder.appendAudio ( block, ns, error ), qPrintable ( error ) );
        }
        source.stop ();
        encoder.holdUntil ( seconds * 5 );
        encoder.finalize ();
        QTRY_COMPARE_WITH_TIMEOUT ( ready.count (), 1, 30000 );
        QVERIFY2 ( encoder.hasAudio (), qPrintable ( encoder.audioWarning () ) );
        const auto path = QDir::current ().absoluteFilePath ( "three-minutes.mp4" );
        QVERIFY2 ( encoder.save ( path, error ), qPrintable ( error ) );
        const auto info = tracks ( path );
        qInfo () << info;
        QCOMPARE ( info.size (), 2 );
        QCOMPARE ( info.first ().toObject ()[ "nb_frames" ].toString ().toInt (), seconds * 5 );
        for ( const auto& track : info )
            QVERIFY ( qAbs ( track.toObject ()[ "duration" ].toString ().toDouble () - seconds ) < .022 );
    }
    void cancelAndFailure ()
    {
        for ( int mode = 0; mode < 4; ++mode )
        {
            auto fake        = std::make_unique<Signal> ();
            auto probe       = fake.get ();
            probe->failStart = mode == 2;
            probe->failRead  = mode == 3;
            Recorder panel (
                {},
                {},
                []
                {
                    return picture ();
                },
                std::move ( fake )
            );
            panel.setAttribute ( Qt::WA_DeleteOnClose, false );
            panel.show ();
            auto source = panel.findChild<QComboBox*> ( "videoAudio" );
            auto delay  = panel.findChild<QComboBox*> ( "videoDelay" );
            auto start  = buttonNamed ( panel, "选择画面" );
            QVERIFY ( source && delay && start );
            source->setCurrentIndex ( 2 );
            delay->setCurrentIndex ( delay->findData ( mode == 0 ? 3 : 0 ) );
            QSignalSpy ready ( &panel, &Recorder::fileReady );
            start->click ();
            start->click ();
            if ( mode < 2 )
            {
                waitFor ( 120 );
                QCOMPARE ( probe->starts, mode );
                panel.reject ();
                QVERIFY ( !panel.isRecording () );
                QCOMPARE ( source->currentIndex (), 0 );
                QCOMPARE ( probe->stops, mode );
                auto reads = probe->reads;
                waitFor ( 100 );
                QCOMPARE ( probe->reads, reads );
                QCOMPARE ( ready.count (), 0 );
            }
            else if ( mode == 2 )
            {
                QVERIFY ( !panel.isRecording () );
                QCOMPARE ( source->currentIndex (), 0 );
                QCOMPARE ( ready.count (), 0 );
            }
            else
            {
                QTRY_COMPARE_WITH_TIMEOUT ( ready.count (), 1, 12000 );
                QCOMPARE ( probe->stops, 1 );
                QCOMPARE ( source->currentIndex (), 0 );
                view ( panel, "source-failed" );
                QString    error;
                const auto file = QDir::current ().absoluteFilePath ( "interrupted.mp4" );
                QVERIFY2 ( panel.saveTo ( file, error ), qPrintable ( error ) );
                QCOMPARE ( tracks ( file ).size (), 1 );
            }
            QVERIFY ( !probe->active );
            QCOMPARE ( probe->invalid, 0 );
        }
    }
};

int main ( int argc, char** argv )
{
    QApplication app ( argc, argv );
    if ( app.platformName () != "offscreen" )
        return 2;
    app.setOrganizationName ( "AstraShotTests" );
    app.setApplicationName ( "Audio" );
    QTemporaryDir temp ( QDir::current ().absoluteFilePath ( "audio-XXXXXX" ) );
    if ( !temp.isValid () )
        return 2;
    app.setProperty ( "storageRoot", temp.path () );
    QSettings::setDefaultFormat ( QSettings::IniFormat );
    QSettings::setPath ( QSettings::IniFormat, QSettings::UserScope, temp.path () );
#ifdef Q_OS_WIN
    QFontDatabase::addApplicationFont ( qEnvironmentVariable ( "WINDIR" ) + "/Fonts/msyh.ttc" );
    QFontDatabase::addApplicationFont ( qEnvironmentVariable ( "WINDIR" ) + "/Fonts/msyhbd.ttc" );
#endif
    theme ();
    AudioTests tests;
    return QTest::qExec ( &tests, argc, argv );
}
#include "audio_tests.moc"
