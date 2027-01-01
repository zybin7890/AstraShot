// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "privacy.h"
#include "toolprocess.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QPainter>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

namespace
{
QImage squareCode ()
{
    // Same public test fixture as qr_tests, packed in reading order.
    const auto bits =
        QByteArray::fromBase64 ( "/hv8F1BuoLt1tdunrsEVB/qv4BcAgq53J2GVxZV7yOV6EYBec/ig0EdvuglN0kkumbcEws/rEQA=" );
    QImage code ( 145, 145, QImage::Format_RGB32 );
    code.fill ( Qt::white );
    QPainter p ( &code );
    for ( int i = 0; i < 441; ++i )
        if ( uchar ( bits.at ( i / 8 ) ) & ( 0x80 >> ( i % 8 ) ) )
            p.fillRect ( ( i % 21 + 4 ) * 5, ( i / 21 + 4 ) * 5, 5, 5, Qt::black );
    return code;
}

void drawAvatar ( QPainter& p, QPoint pos, QColor base )
{
    p.save ();
    p.translate ( pos );
    p.setRenderHint ( QPainter::Antialiasing );
    p.setPen ( Qt::NoPen );
    p.setBrush ( base );
    p.drawEllipse ( QRect ( 0, 0, 72, 72 ) );
    p.setBrush ( Qt::white );
    p.drawEllipse ( QRect ( 24, 15, 24, 24 ) );
    p.drawRoundedRect ( QRect ( 16, 43, 40, 15 ), 6, 6 );
    p.restore ();
}

QList<PrivacyTarget> collect ( const QImage& image, QString name )
{
    const QString dir = qEnvironmentVariable ( "ASTRASHOT_PRIVACY_SHOTS" );
    if ( !dir.isEmpty () )
        image.save ( QDir ( dir ).filePath ( name + ".png" ) );
    PrivacyScan   job;
    QSignalSpy    spy ( &job, &PrivacyScan::finished );
    QElapsedTimer clock;
    clock.start ();
    job.start ( image );
    if ( !spy.wait ( 30000 ) )
    {
        QTest::qFail ( "scan timed out", __FILE__, __LINE__ );
        return {};
    }
    const auto list    = spy.first ().first ().value<QList<PrivacyTarget>> ();
    const auto warning = spy.first ().last ().toString ();
    qInfo () << name << image.size () << clock.elapsed () << "ms" << list.size () << "targets" << warning;
    if ( !dir.isEmpty () )
    {
        auto overlay = image;
        overlay.setDevicePixelRatio ( 1 );
        QPainter p ( &overlay );
        for ( const auto& target : list )
        {
            p.setPen ( QPen ( target.active ? QColor ( "#de3041" ) : QColor ( "#219b88" ), 2 ) );
            p.drawRect ( target.rect );
            qInfo () << int ( target.kind ) << target.rect << target.group << target.active;
        }
        p.end ();
        overlay.save ( QDir ( dir ).filePath ( name + "-regions.png" ) );
    }
    return list;
}

QList<PrivacyTarget> ofKind ( const QList<PrivacyTarget>& list, PrivacyKind kind )
{
    QList<PrivacyTarget> filtered;
    for ( const auto& item : list )
        if ( item.kind == kind )
            filtered.append ( item );
    return filtered;
}
} // namespace

class PrivacyTests final : public QObject
{
    Q_OBJECT
    QTemporaryDir tmp;

private slots:
    void initTestCase ()
    {
        QVERIFY ( tmp.isValid () );
#ifdef Q_OS_WIN
        // Offscreen Qt can skip TTC files and fall back to a symbol font for the OCR fixtures.
        const auto fontPath = qEnvironmentVariable ( "WINDIR", "C:/Windows" ) + "/Fonts/msyh.ttc";
        if ( QFontDatabase::addApplicationFont ( fontPath ) >= 0 )
            qApp->setFont ( QFont ( "Microsoft YaHei" ) );
#endif
        QCoreApplication::setOrganizationName ( "AstraTests" );
        QCoreApplication::setApplicationName ( "Privacy" );
        QSettings::setDefaultFormat ( QSettings::IniFormat );
        QSettings::setPath ( QSettings::IniFormat, QSettings::UserScope, tmp.path () );
        QSettings::setPath ( QSettings::IniFormat, QSettings::SystemScope, tmp.path () );
        QSettings ().setValue ( "language", "chi_sim+eng" );
    }
    void empty ()
    {
        PrivacyScan job;
        QSignalSpy  spy ( &job, &PrivacyScan::finished );
        job.start ( {} );
        QVERIFY ( spy.wait ( 3000 ) );
        QVERIFY ( !job.running () );
        QVERIFY ( !spy.first ().last ().toString ().isEmpty () );
    }
    void cancelledAndReplaced ()
    {
        PrivacyScan job;
        QSignalSpy  spy ( &job, &PrivacyScan::finished );
        QImage      image ( 1200, 800, QImage::Format_RGB32 );
        image.fill ( Qt::white );
        job.start ( image );
        QVERIFY ( job.running () );
        job.cancel ();
        QVERIFY ( !job.running () );
        job.start ( image );
        job.start ( squareCode () );
        QVERIFY ( spy.wait ( 10000 ) );
        QCOMPARE ( spy.size (), 1 );
        const auto targets = spy.first ().first ().value<QList<PrivacyTarget>> ();
        QCOMPARE ( targets.size (), 1 );
        QCOMPARE ( targets.first ().kind, PrivacyKind::Qr );
        QVERIFY ( targets.first ().active );
        QVERIFY ( targets.first ().rect.contains ( QRect ( 20, 20, 105, 105 ) ) );
    }
    void sample_data ()
    {
        QTest::addColumn<bool> ( "dark" );
        QTest::addColumn<int> ( "factor" );
        QTest::newRow ( "day" ) << false << 1;
        QTest::newRow ( "highDpi" ) << true << 2;
    }
    void sample ()
    {
        if ( tesseractExecutable ().isEmpty () )
            QSKIP ( "Requires the local OCR component" );
        QFETCH ( bool, dark );
        QFETCH ( int, factor );
        QImage image ( 960 * factor, 620 * factor, QImage::Format_RGB32 );
        image.fill ( dark ? QColor ( "#16191d" ) : Qt::white );
        image.setDevicePixelRatio ( factor );
        QPainter p ( &image );
        QFont    font = qApp->font ();
        font.setPixelSize ( 30 );
        p.setFont ( font );
        p.setPen ( dark ? Qt::white : QColor ( "#1b252d" ) );
        drawAvatar ( p, { 22, 24 }, "#126cac" );
        drawAvatar ( p, { 22, 152 }, "#126cac" );
        p.drawText ( 116, 52, "Northlake" );
        p.drawText ( 116, 99, "Email: alice@example.org" );
        p.drawText ( 116, 180, "Northlake" );
        p.drawText ( 116, 227, "Phone: 138 0012 3456" );
        p.drawText ( 28, 308, "13800123456" );
        p.drawText ( 28, 369, "IP: 192.0.2.42" );
        p.drawText ( 28, 430, "https://example.org/docs?id=42" );
        p.drawText ( 28, 502, "Order 2025-06-12    80532" );
        p.drawText ( 28, 562, "Order 2025-06-13    80533" );
        p.drawImage ( QPoint ( 760, 348 ), squareCode () );
        const auto metrics = p.fontMetrics ();
        p.end ();
        const auto list = collect ( image, QTest::currentDataTag () );
        for ( const auto& hit : list )
        {
            QVERIFY ( image.rect ().contains ( hit.rect ) );
            QVERIFY ( hit.group > 0 );
            QCOMPARE ( hit.active, hit.kind != PrivacyKind::Text );
            if ( hit.active )
                QVERIFY ( hit.rect.top () < 465 * factor );
        }
        const auto phones = ofKind ( list, PrivacyKind::Phone );
        QCOMPARE ( phones.size (), 2 );
        QCOMPARE ( phones.first ().group, phones.last ().group );
        const auto names = ofKind ( list, PrivacyKind::Nickname );
        QCOMPARE ( names.size (), 2 );
        QCOMPARE ( names.first ().group, names.last ().group );
        const auto faces = ofKind ( list, PrivacyKind::Avatar );
        QCOMPARE ( faces.size (), 2 );
        QCOMPARE ( faces.first ().group, faces.last ().group );
        QCOMPARE ( ofKind ( list, PrivacyKind::Email ).size (), 1 );
        QCOMPARE ( ofKind ( list, PrivacyKind::Url ).size (), 1 );
        QCOMPARE ( ofKind ( list, PrivacyKind::Ip ).size (), 1 );
        QCOMPARE ( ofKind ( list, PrivacyKind::Qr ).size (), 1 );
        QVERIFY ( ofKind ( list, PrivacyKind::Text ).size () >= 2 );
        const auto contains = [ & ] ( PrivacyKind kind, QPoint origin, QString prefix, QString secret )
        {
            origin.rx () += metrics.horizontalAdvance ( prefix );
            const auto ink  = metrics.tightBoundingRect ( secret ).translated ( origin ).adjusted ( 1, 1, -1, -1 );
            const auto area = QTransform::fromScale ( factor, factor ).mapRect ( ink );
            for ( const auto& hit : list )
                if ( hit.kind == kind && hit.rect.contains ( area ) )
                    return true;
            return false;
        };
        QVERIFY ( contains ( PrivacyKind::Email, { 116, 99 }, "Email: ", "alice@example.org" ) );
        QVERIFY ( contains ( PrivacyKind::Phone, { 116, 227 }, "Phone: ", "138 0012 3456" ) );
        QVERIFY ( contains ( PrivacyKind::Phone, { 28, 308 }, "", "13800123456" ) );
        QVERIFY ( contains ( PrivacyKind::Ip, { 28, 369 }, "IP: ", "192.0.2.42" ) );
        QVERIFY ( contains ( PrivacyKind::Url, { 28, 430 }, "", "https://example.org/docs?id=42" ) );
    }
    void transparentText_data ()
    {
        QTest::addColumn<bool> ( "light" );
        QTest::newRow ( "blackOnTransparent" ) << false;
        QTest::newRow ( "whiteOnTransparent" ) << true;
    }
    void transparentText ()
    {
        if ( tesseractExecutable ().isEmpty () )
            QSKIP ( "Requires the local OCR component" );
        QFETCH ( bool, light );
        QImage image ( 720, 220, QImage::Format_ARGB32_Premultiplied );
        image.fill ( Qt::transparent );
        QPainter p ( &image );
        auto     font = qApp->font ();
        font.setPixelSize ( 30 );
        p.setFont ( font );
        p.setPen ( light ? Qt::white : Qt::black );
        p.drawText ( 30, 53, "Email: alice@example.org" );
        p.drawText ( 30, 115, "Phone: 138 0012 3456" );
        p.drawText ( 30, 177, "Order 2025-06-12    80532" );
        p.end ();
        const auto file = tmp.filePath ( "transparent.png" );
        QVERIFY ( image.save ( file ) );
        const QImage loaded ( file );
        QVERIFY ( loaded.hasAlphaChannel () );
        const auto hits = collect ( loaded, QTest::currentDataTag () );
        QCOMPARE ( ofKind ( hits, PrivacyKind::Phone ).size (), 1 );
        QCOMPARE ( ofKind ( hits, PrivacyKind::Email ).size (), 1 );
        for ( const auto& hit : hits )
            if ( hit.active )
                QVERIFY ( hit.rect.bottom () < 140 );
    }
    void mixedChinese ()
    {
        if ( tesseractExecutable ().isEmpty () )
            QSKIP ( "Requires the local OCR component" );
        QImage image ( 700, 572, QImage::Format_RGB32 );
        image.fill ( Qt::white );
        QPainter p ( &image );
        QFont    font ( "Microsoft YaHei" );
        font.setPixelSize ( 22 );
        p.setFont ( font );
        p.setPen ( QColor ( "#162734" ) );
        const QStringList rows = {
            "昵称：海风",
            "手机：+86 138-0012-3456",
            "邮箱：test.name+news@example.com",
            "网址：www.example.com/docs/help",
            "网络地址：203.0.113.7",
            "今天 10:20   订单号 230198070000001",
            "联系人：李小明",
            "座机：010-55550189",
            "客户电话：15900003456",
            "访问 https://example.org/ 可查看详情",
            "联系方式：alice@example.org",
            "版本号 1.2.3.4 允许使用。"
        };
        for ( int i = 0; i < rows.size (); ++i )
            p.drawText ( 22, 44 * ( i + 1 ), rows[ i ] );
        p.end ();
        const auto               list     = collect ( image, "mixedChinese" );
        const QList<PrivacyKind> expected = {
            PrivacyKind::Nickname,
            PrivacyKind::Phone,
            PrivacyKind::Email,
            PrivacyKind::Url,
            PrivacyKind::Ip,
            PrivacyKind::Text,
            PrivacyKind::Nickname,
            PrivacyKind::Phone,
            PrivacyKind::Phone,
            PrivacyKind::Url,
            PrivacyKind::Email,
            PrivacyKind::Text
        };
        QList<PrivacyKind> actual ( rows.size (), PrivacyKind::Text );
        for ( const auto& hit : list )
        {
            if ( !hit.active )
                continue;
            const int row = qRound ( ( hit.rect.center ().y () + 8 ) / 44. ) - 1;
            QVERIFY ( row >= 0 && row < rows.size () );
            QCOMPARE ( actual.at ( row ), PrivacyKind::Text );
            actual[ row ] = hit.kind;
        }
        QCOMPARE ( actual, expected );
    }
    void negative ()
    {
        QImage image ( 782, 324, QImage::Format_RGB32 );
        image.fill ( Qt::white );
        QPainter painter ( &image );
        QFont    font = qApp->font ();
        font.setPixelSize ( 30 );
        painter.setFont ( font );
        painter.drawText ( 42, 70, "Order 12000000001" );
        painter.drawText ( 42, 135, "Invalid IP: 314.0.0.1" );
        painter.drawText ( 42, 200, "Report 2024-02-21   15:07" );
        painter.fillRect ( 56, 230, 62, 62, Qt::blue );
        painter.end ();
        const auto list = collect ( image, "negative" );
        for ( const auto& item : list )
            QVERIFY ( !item.active );
    }
};

QTEST_MAIN ( PrivacyTests )
#include "privacy_tests.moc"
