#include "profile.h"
#include "recorder.h"
#include "ui.h"
#include "videoreplay.h"

#include <cmath>
#include <QCheckBox>
#include <QComboBox>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMediaPlayer>
#include <QMenu>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QSignalSpy>
#include <QSlider>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtEndian>
#include <QTest>

namespace
{
QByteArray run ( QString tool, QStringList args )
{
    QProcess process;
    process.start ( QStandardPaths::findExecutable ( tool ), args );
    if ( !process.waitForFinished ( 25000 ) || process.exitCode () != 0 )
    {
        qWarning () << process.readAllStandardError ();
        return {};
    }
    return process.readAllStandardOutput ();
}
double strength ( const QByteArray& pcm, int frequency )
{
    double    sine = 0, cosine = 0;
    const int n = qMin ( 24000, int ( pcm.size () / 2 ) );
    if ( !n )
        return 0;
    for ( int i = 0; i < n; ++i )
    {
        const int    sample = qFromLittleEndian<qint16> ( pcm.constData () + 2 * i );
        const double angle  = 6.283185307 * i * frequency / 48000.0;
        sine += sample * std::sin ( angle );
        cosine += sample * std::cos ( angle );
    }
    return 2.0 * std::hypot ( sine, cosine ) / n;
}
QByteArray decodeAudio ( const QString& file, int channel = 0 )
{
    return run (
        "ffmpeg",
        { "-v",
            "error",
            "-i",
            file,
            "-map",
            "0:a:" + QString::number ( channel ),
            "-ac",
            "1",
            "-ar",
            "48000",
            "-f",
            "s16le",
            "pipe:1" }
    );
}
QImage decodeFrame ( const QString& file, QString at )
{
    return QImage::fromData ( run (
        "ffmpeg",
        { "-v", "error", "-ss", at, "-i", file, "-frames:v", "1", "-c:v", "png", "-f", "image2pipe", "pipe:1" }
    ) );
}
const QJsonObject preferences{
    { "PixMovie.playback.audio.system.gain", 90 },
    { "PixMovie.playback.audio.system.muted", true },
    { "PixMovie.playback.audio.microphone.muted", true },
    { "PixMovie.playback.progress.enable", true },
    { "PixMovie.playback.keyboard.fontColor", "ffffdd22" },
    { "PixMovie.playback.keyboard.showKeyType", 15 }
};
} // namespace

class ReplayTests final : public QObject
{
    Q_OBJECT
    QTemporaryDir temp;
    QString       source;
private slots:
    void initTestCase ()
    {
        if ( QGuiApplication::platformName () != "offscreen" )
            QSKIP ( "Run with -platform offscreen" );
        QCoreApplication::setOrganizationName ( "AstraShotTests" );
        QCoreApplication::setApplicationName ( "RecordingExport" );
        QSettings::setDefaultFormat ( QSettings::IniFormat );
        QSettings::setPath ( QSettings::IniFormat, QSettings::UserScope, temp.path () );
        qApp->setProperty ( "storageRoot", temp.path () );
        theme ();
        QVERIFY ( temp.isValid () );
        if ( QStandardPaths::findExecutable ( "ffmpeg" ).isEmpty ()
             || QStandardPaths::findExecutable ( "ffprobe" ).isEmpty () )
            QSKIP ( "Requires ffmpeg and ffprobe" );
        source = temp.filePath ( "双音轨 sample.mp4" );
        run (
            "ffmpeg",
            { "-nostdin",
                "-v",
                "error",
                "-f",
                "lavfi",
                "-i",
                "color=c=0x273749:s=480x260:r=20:d=2",
                "-f",
                "lavfi",
                "-i",
                "sine=f=440:r=48000:d=2",
                "-f",
                "lavfi",
                "-i",
                "sine=f=1300:r=48000:d=2",
                "-map",
                "0:v",
                "-map",
                "1:a",
                "-map",
                "2:a",
                "-c:v",
                "libx264",
                "-c:a",
                "aac",
                source }
        );
        QVERIFY ( QFileInfo ( source ).size () > 4096 );
    }
    void mutedAndOverlay ()
    {
        VideoReplay replay;
        replay.resize ( 645, 466 );
        replay.show ();
        replay.open ( source, VideoReplay::Tracks::LocalFile, preferences );
        QTRY_VERIFY_WITH_TIMEOUT ( replay.ready (), 6000 );
        const auto players = replay.findChildren<QMediaPlayer*> ();
        QCOMPARE ( players.size (), 2 );
        QTRY_COMPARE_WITH_TIMEOUT ( players[ 1 ]->activeAudioTrack (), 1, 4000 );
        QCOMPARE ( players[ 0 ]->activeAudioTrack (), 0 );
        const auto system     = replay.findChild<QCheckBox*> ( "systemMuted" );
        const auto microphone = replay.findChild<QCheckBox*> ( "microphoneMuted" );
        const auto volume     = replay.findChild<QSlider*> ( "systemGain" );
        const auto seek       = replay.findChild<QSlider*> ( "replayTime" );
        const auto play       = replay.findChild<QPushButton*> ( "replayPlay" );
        QVERIFY ( system && microphone && volume && seek && play );
        QCOMPARE ( volume->value (), 90 );
        QVERIFY ( system->isChecked () && microphone->isChecked () );
        play->click ();
        QTRY_VERIFY_WITH_TIMEOUT ( seek->value () >= 100, 3200 );
        replay.pause ();
        if ( QGuiApplication::platformName () == "offscreen" )
            for ( auto player : replay.findChildren<QMediaPlayer*> () )
                QVERIFY ( !player->audioOutput () );
        seek->setValue ( 500 );
        auto key = replay.findChild<QLineEdit*> ( "captionKey" );
        auto add = replay.findChild<QPushButton*> ( "captionAdd" );
        QVERIFY ( key && add );
        key->setText ( "Ctrl+S" );
        add->click ();
        if ( const auto folder = qEnvironmentVariable ( "ASTRASHOT_REPLAY_SHOTS" ); !folder.isEmpty () )
        {
            QTest::qWait ( 90 );
            replay.grab ().save ( QDir ( folder ).filePath ( "replay.png" ) );
        }
        const auto out = temp.filePath ( "silent.mp4" );
        QString    error;
        QVERIFY2 ( replay.exportTo ( out, error ), qPrintable ( error ) );
        QCOMPARE (
            run ( "ffprobe", { "-v", "error", "-show_entries", "stream=codec_type", "-of", "csv=p=0", out } )
                .trimmed (),
            "video"
        );
        const auto before = decodeFrame ( out, "0.2" );
        const auto after  = decodeFrame ( out, "1" );
        QCOMPARE ( after.size (), QSize ( 480, 260 ) );
        QCOMPARE ( before.size (), after.size () );
        auto yellow = [] ( const QImage& image )
        {
            int found = 0;
            for ( int y = 174; y < 256; ++y )
                for ( int x = 120; x < 360; ++x )
                {
                    const auto c = image.pixelColor ( x, y );
                    if ( c.red () > 150 && c.green () > 130 && c.blue () < 120 )
                        ++found;
                }
            return found;
        };
        if ( const auto folder = qEnvironmentVariable ( "ASTRASHOT_REPLAY_SHOTS" ); !folder.isEmpty () )
        {
            before.save ( QDir ( folder ).filePath ( "before.png" ) );
            after.save ( QDir ( folder ).filePath ( "after.png" ) );
        }
        QCOMPARE ( yellow ( before ), 0 );
        QVERIFY ( yellow ( after ) > 32 );
        QVERIFY ( before.pixelColor ( 120, 259 ).green () < 100 );
        QVERIFY ( after.pixelColor ( 120, 259 ).green () > 110 );
        QVERIFY ( after.pixelColor ( 345, 259 ).green () < 100 );
    }
    void mix ()
    {
        VideoReplay replay;
        replay.open ( source, VideoReplay::Tracks::LocalFile, preferences );
        QTRY_VERIFY_WITH_TIMEOUT ( replay.ready (), 6000 );
        auto system     = replay.findChild<QCheckBox*> ( "systemMuted" );
        auto microphone = replay.findChild<QCheckBox*> ( "microphoneMuted" );
        auto gain       = replay.findChild<QSlider*> ( "microphoneGain" );
        auto progress   = replay.findChild<QCheckBox*> ( "replayProgress" );
        QVERIFY ( system && microphone && gain && progress );
        progress->setChecked ( false );
        system->setChecked ( false );
        auto    out = temp.filePath ( "system.mp4" );
        QString error;
        QVERIFY2 ( replay.exportTo ( out, error ), qPrintable ( error ) );
        const double base1 = strength ( decodeAudio ( source, 0 ), 440 );
        const double base2 = strength ( decodeAudio ( source, 1 ), 1300 );
        QVERIFY ( base1 > 2000 && base2 > 2000 );
        auto audio = decodeAudio ( out );
        auto s     = strength ( audio, 440 ) / base1;
        auto m     = strength ( audio, 1300 ) / base2;
        qInfo () << "system and microphone exported levels, solo" << s << m;
        QVERIFY ( qAbs ( s - 0.9 ) < 0.03 && m < 0.01 );
        microphone->setChecked ( false );
        gain->setValue ( 35 );
        out = temp.filePath ( "mix.mp4" );
        QVERIFY2 ( replay.exportTo ( out, error ), qPrintable ( error ) );
        audio = decodeAudio ( out );
        s     = strength ( audio, 440 ) / base1;
        m     = strength ( audio, 1300 ) / base2;
        qInfo () << "system and microphone exported levels, mixed" << s << m;
        QVERIFY ( qAbs ( s - 0.9 ) < 0.03 && qAbs ( m - 0.35 ) < 0.03 );
        auto swap = replay.findChild<QPushButton*> ( "swapTracks" );
        QVERIFY ( swap );
        swap->click ();
        out = temp.filePath ( "swapped.mp4" );
        QVERIFY2 ( replay.exportTo ( out, error ), qPrintable ( error ) );
        audio                           = decodeAudio ( out );
        const double switchedSystem     = strength ( audio, 440 ) / base1;
        const double switchedMicrophone = strength ( audio, 1300 ) / base2;
        QVERIFY ( qAbs ( switchedSystem - .35 ) < .03 && qAbs ( switchedMicrophone - .9 ) < .03 );
        QVERIFY ( !replay.exportTo ( source, error ) );
        QVERIFY ( strength ( decodeAudio ( source, 1 ), 1300 ) > 2000 );
    }
    void singleAndSilent ()
    {
        const auto microphone = temp.filePath ( "voice.mp4" );
        run ( "ffmpeg", { "-v", "error", "-i", source, "-map", "0:v", "-map", "0:a:1", "-c", "copy", microphone } );
        VideoReplay panel;
        panel.open ( microphone, VideoReplay::Tracks::Microphone, preferences );
        QTRY_VERIFY_WITH_TIMEOUT ( panel.ready (), 6000 );
        auto system = panel.findChild<QCheckBox*> ( "systemMuted" );
        auto mic    = panel.findChild<QCheckBox*> ( "microphoneMuted" );
        QVERIFY ( system && mic && !system->isEnabled () && mic->isEnabled () && mic->isChecked () );
        auto progress = panel.findChild<QCheckBox*> ( "replayProgress" );
        QVERIFY ( progress );
        progress->setChecked ( false );
        QVERIFY ( panel.needsExport () );
        mic->setChecked ( false );
        QVERIFY ( !panel.needsExport () );
        const auto silent = temp.filePath ( "silent-only.mp4" );
        run ( "ffmpeg", { "-v", "error", "-i", source, "-an", "-c:v", "copy", silent } );
        panel.open ( silent, VideoReplay::Tracks::Silent, {} );
        QTRY_VERIFY_WITH_TIMEOUT ( panel.ready (), 6000 );
        QVERIFY ( !system->isEnabled () && !mic->isEnabled () && !panel.needsExport () );
    }
    void keyStyles ()
    {
        VideoReplay replay;
        replay.open ( source, VideoReplay::Tracks::LocalFile, preferences );
        QTRY_VERIFY_WITH_TIMEOUT ( replay.ready (), 6000 );
        auto key    = replay.findChild<QLineEdit*> ( "captionKey" );
        auto add    = replay.findChild<QPushButton*> ( "captionAdd" );
        auto seek   = replay.findChild<QSlider*> ( "replayTime" );
        auto styles = replay.findChild<QPushButton*> ( "captionStyle" );
        QVERIFY ( key && add && seek && styles && styles->menu () );
        const auto        actions = styles->menu ()->actions ();
        const QStringList values{ "A", "Shift", "Ctrl+Z", "F1" };
        for ( int i = 0; i < 4; ++i )
        {
            QVERIFY ( actions[ i ]->isChecked () );
            actions[ i ]->setChecked ( i == 2 || i == 3 );
            seek->setValue ( 100 + i * 300 );
            key->setText ( values[ i ] );
            add->click ();
            QVERIFY ( key->text ().isEmpty () );
        }
        const auto out = temp.filePath ( "types.mp4" );
        QString    error;
        QVERIFY2 ( replay.exportTo ( out, error ), qPrintable ( error ) );
        for ( const auto& offset : { "0.25", "0.55", "0.85", "1.20", "1.90" } )
        {
            const auto frame = decodeFrame ( out, offset );
            QVERIFY ( !frame.isNull () );
            int bright = 0;
            for ( int y = 190; y < 250; ++y )
                for ( int x = 172; x < 308; ++x )
                    if ( frame.pixelColor ( x, y ).red () > 148 )
                        ++bright;
            QCOMPARE ( bright > 10, QString ( offset ).toDouble () >= .7 );
        }
    }
    void importedFormats ()
    {
        VideoReplay replay;
        auto        format = replay.findChild<QComboBox*> ( "replayFormat" );
        QVERIFY ( format );
        const QStringList names{ "mp4", "gif", "apng", "webp" };
        for ( int n = 0; n < names.size (); ++n )
        {
            auto inputPrefs = preferences;
            inputPrefs.insert ( "PixMovie.playback.encodeFormat", n );
            replay.open ( source, VideoReplay::Tracks::LocalFile, inputPrefs );
            QTRY_VERIFY_WITH_TIMEOUT ( replay.ready (), 6000 );
            QCOMPARE ( format->currentData ().toInt (), n );
            const auto ext = names.at ( n );
            QCOMPARE ( replay.suffix (), ext );
            const auto path = temp.filePath ( "animation." + ext );
            QString    error;
            QVERIFY2 ( replay.exportTo ( path, error ), qPrintable ( error ) );
            QFile input ( path );
            QVERIFY ( input.open ( QIODevice::ReadOnly ) );
            const auto raw = input.readAll ();
            if ( n == 0 )
                QVERIFY ( raw.mid ( 4, 4 ) == "ftyp" && !decodeFrame ( path, "1.1" ).isNull () );
            else if ( n == 2 )
                QVERIFY ( raw.startsWith ( "\x89PNG" ) && raw.contains ( "acTL" ) && raw.count ( "fcTL" ) > 10 );
            else if ( n == 3 )
                QVERIFY ( raw.startsWith ( "RIFF" ) && raw.mid ( 8, 4 ) == "WEBP" && raw.count ( "ANMF" ) > 10 );
            else
                QVERIFY ( raw.startsWith ( "GIF89a" ) && QImageReader ( path ).imageCount () > 10 );
            qInfo () << n << ext << raw.size () << "bytes";
        }
        replay.open ( source, VideoReplay::Tracks::LocalFile, { { "PixMovie.playback.encodeFormat", 8 } } );
        QTRY_VERIFY_WITH_TIMEOUT ( replay.ready (), 6000 );
        QCOMPARE ( replay.suffix (), "mp4" );
    }
    void selectedRegionStartsImmediately ()
    {
        QImage frame ( 1280, 720, QImage::Format_RGB32 );
        frame.fill ( Qt::red );
        const QRect region ( 96, 80, 640, 360 );
        {
            QPainter p ( &frame );
            p.fillRect ( region, QColor ( "#20b45b" ) );
        }
        PixProfile::setValue ( "Save.QuickRecording.enable", true, false );
        PixProfile::setValue ( "PixMovie.record.fps", 30, false );
        Recorder recorder (
            region,
            frame.size (),
            [ frame ]
            {
                return frame;
            }
        );
        PixProfile::setValue ( "Save.QuickRecording.enable", false, false );
        recorder.setAttribute ( Qt::WA_DeleteOnClose, false );
        QSignalSpy ready ( &recorder, &Recorder::fileReady );
        QVERIFY ( !recorder.isVisible () );
        QElapsedTimer elapsed;
        elapsed.start ();
        recorder.startSelection ();
        qInfo () << "Selected source to first encoded frame, synthetic ms" << elapsed.elapsed ();
        QVERIFY ( recorder.isRecording () && recorder.isVisible () );
        QVERIFY ( recorder.testAttribute ( Qt::WA_ShowWithoutActivating ) );
        QVERIFY ( !recorder.findChild<RegionPreview*> ()->isVisible () );
        for ( auto combo : recorder.findChildren<QComboBox*> () )
            QVERIFY ( !combo->isVisible () );
        const auto bounds   = recorder.screen ()->geometry ();
        const auto selected = QRectF (
            bounds.x () + bounds.width () * 96. / 1280,
            bounds.y () + bounds.height () * 80. / 720,
            bounds.width () / 2.,
            bounds.height () / 2.
        )
                                  .toAlignedRect ();
        QVERIFY ( recorder.isMinimized () || !selected.intersects ( recorder.frameGeometry () ) );
        QTest::qWait ( 670 );
        recorder.stop ();
        QTRY_COMPARE_WITH_TIMEOUT ( ready.count (), 1, 12000 );
        auto replay = recorder.findChild<VideoReplay*> ();
        QVERIFY ( replay && replay->ready () && replay->isVisible () );
        auto format = replay->findChild<QComboBox*> ( "replayFormat" );
        auto rate   = replay->findChild<QComboBox*> ( "replayRate" );
        auto edge   = replay->findChild<QComboBox*> ( "replayEdge" );
        QVERIFY ( format && format->isVisible () && rate && rate->isVisible () && edge && edge->isVisible () );
        QVERIFY ( !replay->needsExport () );
        rate->setCurrentIndex ( rate->findData ( 12 ) );
        edge->setCurrentIndex ( edge->findData ( 320 ) );
        QVERIFY ( replay->needsExport () );
        const auto file = temp.filePath ( "after-recording.mp4" );
        QString    error;
        QVERIFY2 ( recorder.saveTo ( file, error ), qPrintable ( error ) );
        auto json =
            QJsonDocument::fromJson ( run ( "ffprobe", { "-v", "error", "-show_streams", "-of", "json", file } ) );
        const auto streams = json.object ().value ( "streams" ).toArray ();
        QCOMPARE ( streams.size (), 1 );
        const auto info = streams.first ().toObject ();
        QCOMPARE ( info.value ( "width" ).toInt (), 320 );
        QCOMPARE ( info.value ( "height" ).toInt (), 180 );
        QCOMPARE ( info.value ( "avg_frame_rate" ).toString (), "12/1" );
        const auto decoded = decodeFrame ( file, "0.2" );
        QVERIFY ( !decoded.isNull () && decoded.pixelColor ( 3, 3 ).green () > 140 );
    }
    void changedSizeNeedsNewSelection ()
    {
        QImage frame ( 640, 360, QImage::Format_RGB32 );
        frame.fill ( Qt::blue );
        Recorder recorder (
            QRect ( 30, 42, 220, 180 ),
            QSize ( 800, 500 ),
            [ frame ]
            {
                return frame;
            }
        );
        recorder.setAttribute ( Qt::WA_DeleteOnClose, false );
        recorder.startSelection ();
        QTRY_VERIFY_WITH_TIMEOUT ( recorder.findChild<RegionPreview*> ()->isVisible (), 1000 );
        QVERIFY ( !recorder.isRecording () );
        QCOMPARE ( recorder.findChild<RegionPreview*> ()->area (), frame.rect () );
    }
    void unavailableSourceRestoresControls ()
    {
        Recorder recorder (
            QRect ( 30, 42, 220, 180 ),
            QSize ( 800, 500 ),
            []
            {
                return QImage ();
            }
        );
        recorder.setAttribute ( Qt::WA_DeleteOnClose, false );
        recorder.startSelection ();
        QVERIFY ( !recorder.isRecording () && recorder.isVisible () && !recorder.isMinimized () );
        auto start = recorder.findChild<QPushButton*> ( "primary" );
        QVERIFY ( start && start->isVisible () && start->isEnabled () );
        QCOMPARE ( start->text (), "选择画面" );
    }
    void normalRecording ()
    {
        QImage frame ( 420, 220, QImage::Format_RGB32 );
        frame.fill ( QColor ( "#183654" ) );
        Recorder recorder (
            {},
            {},
            [ frame ]
            {
                return frame;
            }
        );
        recorder.setAttribute ( Qt::WA_DeleteOnClose, false );
        recorder.show ();
        auto mode    = recorder.findChild<QComboBox*> ( "recordMode" );
        auto toolbar = recorder.findChild<QComboBox*> ( "recordToolbar" );
        auto delay   = recorder.findChild<QComboBox*> ( "videoDelay" );
        auto start   = recorder.findChild<QPushButton*> ( "primary" );
        QVERIFY ( mode && toolbar && delay && start );
        QCOMPARE ( toolbar->count (), 3 );
        toolbar->setCurrentIndex ( toolbar->findData ( "hide" ) );
        mode->setCurrentIndex ( 0 );
        delay->setCurrentIndex ( delay->findData ( 0 ) );
        QSignalSpy done ( &recorder, &Recorder::fileReady );
        start->click ();
        recorder.resize ( 392, 540 );
        QCoreApplication::processEvents ();
        QVERIFY ( recorder.width () <= 392 );
        for ( auto combo : recorder.findChildren<QComboBox*> () )
            QVERIFY (
                combo->isVisible ()
                && combo->width () >= combo->fontMetrics ().horizontalAdvance ( combo->currentText () ) + 28
            );
        start->click ();
        QVERIFY ( recorder.isRecording () );
        QTest::qWait ( 590 );
        recorder.stop ();
        QTRY_COMPARE_WITH_TIMEOUT ( done.count (), 1, 12000 );
        auto replay = recorder.findChild<VideoReplay*> ();
        QVERIFY ( replay && replay->isVisible () && replay->ready () );
        replay->findChild<QCheckBox*> ( "replayProgress" )->setChecked ( true );
        QTest::qWait ( 90 );
        if ( const auto folder = qEnvironmentVariable ( "ASTRASHOT_REPLAY_SHOTS" ); !folder.isEmpty () )
            recorder.grab ().save ( QDir ( folder ).filePath ( "embedded.png" ) );
        QString    error;
        const auto path = temp.filePath ( "embedded.mp4" );
        QVERIFY2 ( recorder.saveTo ( path, error ), qPrintable ( error ) );
        const auto after = decodeFrame ( path, "0.4" );
        QCOMPARE ( after.size (), frame.size () );
        QVERIFY ( after.pixelColor ( 32, 219 ).green () > 110 );
    }
};
QTEST_MAIN ( ReplayTests )
#include "videoreplay_tests.moc"
