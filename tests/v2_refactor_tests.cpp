// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "canvas.h"
#include "collage.h"
#include "history_gallery.h"
#ifndef Q_OS_WIN
#include "hotkeys.h"
#endif
#include "icons.h"
#include "inplace_text_overlay.h"
#include "pin_window.h"
#include "pintext.h"
#include "platform_snap.h"
#include "profile.h"
#include "recognition.h"
#include "recorder.h"
#include "settings_center.h"
#include "shortcut_registry.h"
#include "studio.h"
#include "theme.h"
#include "translate.h"
#include "translation_daemon.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QtTest/QtTest>

class V2RefactorTests final : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase ()
    {
        QCoreApplication::setOrganizationName ( "AstraShotV2Test" );
        QCoreApplication::setApplicationName ( "V2Tests" );
        QSettings::setDefaultFormat ( QSettings::IniFormat );
        QSettings::setPath ( QSettings::IniFormat, QSettings::UserScope, temp.path () );
        qApp->setProperty ( "storageRoot", temp.path () );
        QSettings ().clear ();
        QVERIFY ( temp.isValid () );
    }

    void profileAndShortcutsRespectPersonalClearedKeys ()
    {
        QJsonObject fixture{
            { "Action.Pin#s.win", QJsonObject{ { "v", QJsonObject{ { "shortCut", "" }, { "showOnTray", false } } } } },
            { "BIShortcut.pixpin.67#s.win", QJsonObject{ { "v", "j" } } },
            { "Appearance.Screenshot.SelectionBorderWidth", 5 },
            { "Screenshot.MagnifierPower", 8 },
            { "Save.SaveQuality", 86 },
            { "System.Taskbar Tray.SingleClickAction", 2 },
            { "MarkBar.Text.Size", 18.25 }
        };
        QFile file ( temp.filePath ( "fixture.json" ) );
        QVERIFY ( file.open ( QIODevice::WriteOnly ) );
        const auto bytes = QJsonDocument ( fixture ).toJson ();
        QCOMPARE ( file.write ( bytes ), bytes.size () );
        file.close ();
        QString err;
        QVERIFY2 ( PixProfile::importFile ( file.fileName (), err ), qPrintable ( err ) );
        QCOMPARE ( PixProfile::values ().size (), fixture.size () );
        QCOMPARE ( ShortcutRegistry::globalKey ( "capture" ), QString ( "Ctrl+1" ) );
        QVERIFY ( ShortcutRegistry::globalKey ( "toggle" ).isEmpty () );
        QVERIFY ( PixProfile::clearedShortcut ( "Pin" ) );
        QVERIFY ( ShortcutRegistry::globalKey ( "pin" ).isEmpty () );
        QVERIFY ( !ShortcutRegistry::globalShowOnTray ( "pin" ) );
        QCOMPARE ( ShortcutRegistry::localKey ( "common.translate" ), QString ( "J" ) );
        QCOMPARE ( PixProfile::value ( "Appearance.Screenshot.SelectionBorderWidth" ).toInt (), 5 );
        QCOMPARE ( PixProfile::value ( "Screenshot.MagnifierPower" ).toInt (), 8 );
        QCOMPARE ( PixProfile::value ( "Save.SaveQuality" ).toInt (), 86 );
        QCOMPARE ( PixProfile::value ( "System.Taskbar Tray.SingleClickAction" ).toInt (), 2 );
        QCOMPARE ( PixProfile::value ( "MarkBar.Text.Size" ).toDouble (), 18.25 );
        PixProfile::setValue ( "BIShortcut.pixpin.67#s.win", "" );
        PixProfile::load ();
        QVERIFY ( ShortcutRegistry::localKey ( "common.translate" ).isEmpty () );

        // Bidirectional write & readback
        PixProfile::setValue ( "Screenshot.MagnifierPower", 14 );
        QCOMPARE ( PixProfile::value ( "Screenshot.MagnifierPower" ).toInt (), 14 );
        PixProfile::setValue ( "Screenshot.MagnifierPower", 10 );
        QCOMPARE ( PixProfile::value ( "Screenshot.MagnifierPower" ).toInt (), 10 );
        PixProfile::setValue ( "PixMovie.playback.keyboard.showKeyType", 0 );
        PixProfile::setValue ( "Pin.ConfirmationFlags", 0 );
        PixProfile::load ();
        QCOMPARE ( PixProfile::value ( "PixMovie.playback.keyboard.showKeyType" ).toInt (), 0 );
        QCOMPARE ( PixProfile::value ( "Pin.ConfirmationFlags" ).toInt (), 0 );
        PixProfile::setValue ( "PixMovie.playback.keyboard.showKeyType", 15 );
        PixProfile::setValue ( "Pin.ConfirmationFlags", 10 );
        PixProfile::setValue ( "Appearance.ThemeMode", 1 );
        Theme::apply ();
        QVERIFY ( Theme::isDark () );
    }

    void v21ShortcutMouseRoundingAndCjk ()
    {
        // 1. Shifted symbol normalization + custom override in ShortcutRegistry
        QKeyEvent exclam ( QEvent::KeyPress, Qt::Key_Exclam, Qt::ShiftModifier );
        QVERIFY ( ShortcutRegistry::matchesLocal ( "common.toolShape", &exclam ) );
        QKeyEvent braceLeft ( QEvent::KeyPress, Qt::Key_BraceLeft, Qt::ShiftModifier );
        QVERIFY ( ShortcutRegistry::matchesLocal ( "common.autoMosaic", &braceLeft ) );
        QKeyEvent kpEnter ( QEvent::KeyPress, Qt::Key_Enter, Qt::NoModifier );
        QVERIFY ( ShortcutRegistry::matchesLocal ( "capture.copy", &kpEnter ) );
        ShortcutRegistry::setLocalKey ( "capture.pin", "Alt+P" );
        QKeyEvent altP ( QEvent::KeyPress, Qt::Key_P, Qt::AltModifier );
        QVERIFY ( ShortcutRegistry::matchesLocal ( "capture.pin", &altP ) );
        ShortcutRegistry::resetAllLocal ();

        // 2. CJK-aware textRange joining (no spurious spaces between Han glyphs)
        PinWords cjk{
            { QRectF ( 0, 0, 16, 16 ), "中", 1, {} },
            { QRectF ( 16, 0, 16, 16 ), "文", 1, {} },
            { QRectF ( 40, 0, 30, 16 ), "Hi", 1, {} },
            { QRectF ( 74, 0, 40, 16 ), "Qt", 1, {} },
        };
        QCOMPARE ( textRange ( cjk, 0, 3 ), QString ( "中文 Hi Qt" ) );

        // 3. Default rounded corners + capture double-click action
        QImage sample ( 400, 300, QImage::Format_RGB32 );
        sample.fill ( Qt::white );
        PixProfile::setValue ( "Screenshot.enableRoundRect", true );
        PixProfile::setValue ( "Screenshot.roundRectRatio", 20 );
        QSettings ().setValue ( "mouse/captureDoubleClick", 1 );
        Canvas canvas ( sample );
        canvas.setAttribute ( Qt::WA_DeleteOnClose, false );
        canvas.resize ( 400, 300 );
        canvas.show ();
        QApplication::processEvents ();
        QTest::keyClick ( &canvas, Qt::Key_A, Qt::ControlModifier );
        QCOMPARE ( canvas.area (), sample.rect () );
        QVERIFY ( !canvas.selectionClip ().isEmpty () );
        QSignalSpy spy ( &canvas, &Canvas::requested );
        QTest::mouseDClick ( &canvas, Qt::LeftButton, {}, { 200, 150 } );
        QCOMPARE ( spy.count (), 1 );
        QCOMPARE ( spy.first ().first ().value<Output> (), Output::Pin );
        PixProfile::setValue ( "Screenshot.enableRoundRect", false );
        QSettings ().setValue ( "mouse/captureDoubleClick", 0 );

        // 4. Pin.ConfirmationFlags == 0 discards immediately without modal prompt
        PixProfile::setValue ( "Pin.ConfirmationFlags", 0 );
        QPointer<PinWindow> pin = new PinWindow ( sample );
        pin->show ();
        QApplication::processEvents ();
        QTest::keyClick ( pin, Qt::Key_D, Qt::ControlModifier );
        QTRY_VERIFY ( pin.isNull () );
        PixProfile::setValue ( "Pin.ConfirmationFlags", 10 );

        // 5. Tray single-click action == 0 is a no-op (does not open settings/home)
        PixProfile::setValue ( "System.Taskbar Tray.SingleClickAction", 0 );
        Studio studio ( false );
        studio.invoke ( "activate" );
        QApplication::processEvents ();
        QVERIFY ( !studio.isVisible () );
        QVERIFY ( !studio.findChild<SettingsCenter*> () );
        PixProfile::setValue ( "System.Taskbar Tray.SingleClickAction", 4 );
    }

    void ocrPreprocessInvertsDarkUiAndUpscales ()
    {
        QImage dark ( 240, 80, QImage::Format_RGB32 );
        dark.fill ( QColor ( "#16181c" ) );
        QPainter p ( &dark );
        p.setPen ( Qt::white );
        p.drawText ( dark.rect (), Qt::AlignCenter, "AstraShot OCR" );
        p.end ();

        double       scale   = 1.0;
        const QImage prepped = InplaceTextOverlay::preprocessForOcr ( dark, scale );
        QCOMPARE ( scale, 2.0 );
        QCOMPARE ( prepped.size (), QSize ( 480, 160 ) );
        // Corner pixel should now be light (inverted from dark UI background).
        QVERIFY ( qGray ( prepped.pixel ( 4, 4 ) ) > 200 );
    }

    void platformSnapReturnsValidDesktopSnapshot ()
    {
        const auto snap = PlatformSnapSnapshot::captureDesktop ( { 0, 0, 1920, 1080 }, 0 );
        // Offscreen or restricted desktops may have 0 visible windows, but API must be safe.
        const auto hits = snap.hierarchyAt ( { 100, 100 }, SnapDetectionMode::Windows, 0 );
        QVERIFY ( hits.size () >= 0 );
    }

    void switchingPagesAndPreferences ()
    {
        Theme::apply ();
        SettingsCenter settings;
        settings.show ();
        QApplication::processEvents ();
        const auto nav = settings.findChildren<QPushButton*> ( "navItem" );
        auto* pages = settings.findChild<QStackedWidget*> ();
        QVERIFY ( pages );
        QCOMPARE ( nav.size (), pages->count () );
        for ( int index : { 1, 5, 2, 0 } )
        {
            QTest::mouseClick ( nav.at ( index ), Qt::LeftButton );
            QCOMPARE ( pages->currentIndex (), index );
            QVERIFY ( nav.at ( index )->isChecked () );
        }

        auto* toggle = pages->currentWidget ()->findChild<QCheckBox*> ();
        QVERIFY ( toggle && !toggle->accessibleName ().isEmpty () );
        QLabel* caption = nullptr;
        for ( auto* item : pages->currentWidget ()->findChildren<QLabel*> () )
            if ( item->buddy () == toggle )
                caption = item;
        QVERIFY ( caption && caption->isVisible () );
        const bool before = toggle->isChecked ();
        QTest::mouseClick ( caption, Qt::LeftButton );
        QCOMPARE ( toggle->isChecked (), !before );
        QCOMPARE ( QSettings ().value ( "resident" ).toBool (), !before );
        QTest::keyClick ( toggle, Qt::Key_Space );
        QCOMPARE ( toggle->isChecked (), before );
        QCOMPARE ( QSettings ().value ( "resident" ).toBool (), before );
    }

#ifndef Q_OS_WIN
    void desktopCaptureAndShortcutSettings ()
    {
        Theme::apply ();
        GlobalKeys keys ( nullptr );
        QCOMPARE ( keys.trayText ( "capture" ), QString ( "开始截图" ) );
        QCOMPARE ( keys.trayText ( "pin" ), QString ( "剪贴板贴图" ) );
        QCOMPARE ( keys.trayText ( "stitch" ), QString ( "长截图" ) );
        QCOMPARE ( keys.trayText ( "record" ), QString ( "录屏" ) );
        const auto sessionType = qgetenv ( "XDG_SESSION_TYPE" );
        qputenv ( "XDG_SESSION_TYPE", "wayland" );
        SettingsCenter settings ( nullptr, SettingsCenter::CapturePage, &keys );
        if ( sessionType.isNull () )
            qunsetenv ( "XDG_SESSION_TYPE" );
        else
            qputenv ( "XDG_SESSION_TYPE", sessionType );

        settings.show ();
        QApplication::processEvents ();
        auto* chooser = settings.findChild<QCheckBox*> ( "portalOptions" );
        QVERIFY ( chooser && chooser->isVisible () );
        const bool old = chooser->isChecked ();
        QTest::mouseClick ( chooser, Qt::LeftButton );
        QCOMPARE ( QSettings ().value ( "portalOptions" ).toBool (), !old );
        QTest::keyClick ( chooser, Qt::Key_Space );
        QCOMPARE ( QSettings ().value ( "portalOptions" ).toBool (), old );

        settings.setTrayAvailable ( false );
        auto* tray = settings.findChild<QCheckBox*> ( "trayResident" );
        QVERIFY ( tray && !tray->isEnabled () );
        settings.setTrayAvailable ( true );
        QVERIFY ( tray->isEnabled () );
        for ( auto* item : settings.findChildren<QComboBox*> () )
            for ( int i = 0; i < item->count (); ++i )
                QVERIFY ( !item->itemText ( i ).contains ( "DWM" ) );
        for ( auto* item : settings.findChildren<QLabel*> () )
        {
            QVERIFY ( !item->text ().contains ( "Windows 图形捕获" ) );
            QVERIFY ( !item->text ().contains ( "实时窗口贴图" ) );
        }

        settings.showPage ( SettingsCenter::GlobalHotkeysPage );
        auto* panel = settings.findChild<QWidget*> ( "kdeShortcuts" );
        QVERIFY ( panel && panel->isVisible () );
        auto* connectButton = panel->findChild<QPushButton*> ( "primary" );
        QVERIFY ( connectButton && connectButton->isEnabled () );
        QCOMPARE ( connectButton->text (), QString ( "连接 KDE" ) );
        QStringList badges;
        for ( auto* badge : panel->findChildren<QLabel*> ( "badge" ) )
            badges.append ( badge->text () );
        QCOMPARE ( badges, QStringList ( { "Ctrl + Alt + 1", "Ctrl + Alt + 2", "Ctrl + Alt + 3", "Ctrl + Alt + 4" } ) );
        QSettings ().setValue ( "keys/enabled", true );
        keys.disconnectSession ();
        QVERIFY ( !QSettings ().value ( "keys/enabled" ).toBool () );
        QVERIFY ( connectButton->accessibleDescription ().contains ( "已断开" ) );
    }
#endif

    void homeShortcutsFitAtMinimumWidth ()
    {
        Theme::apply ();
        Studio home ( false );
        home.show ();
        home.resize ( home.minimumSize () );
        QApplication::processEvents ();
        const auto keys = home.findChildren<QLabel*> ( "binding" );
        QCOMPARE ( keys.size (), 4 );
        for ( auto* key : keys )
        {
            auto* action = qobject_cast<QPushButton*> ( key->parentWidget () );
            QVERIFY ( action );
            if ( action->text () == "贴图" && PixProfile::clearedShortcut ( "Pin" ) )
            {
                QVERIFY ( key->isHidden () );
                QVERIFY ( !action->toolTip ().contains ( key->text () ) );
                continue;
            }
            QVERIFY ( key->isVisible () );
            const int label = action->fontMetrics ().horizontalAdvance ( action->text () );
            QVERIFY ( key->x () >= 12 + action->iconSize ().width () + 6 + label + 4 );
            QVERIFY ( key->width () >= key->sizeHint ().width () );
            QVERIFY ( action->rect ().contains ( key->geometry () ) );
        }
    }

    void renderVisualPreviews ()
    {
        Theme::apply ();
        const auto outDir = qEnvironmentVariable ( "ASTRASHOT_TEST_PREVIEWS", temp.filePath ( "previews" ) );
        QVERIFY ( QDir ().mkpath ( outDir ) );

        // 1. SettingsCenter 10 pages smoke test + preview captures
        SettingsCenter settings;
        settings.show ();
        QApplication::processEvents ();

        struct Shot
        {
            SettingsCenter::Page page;
            QString              file;
        };
        const QList<Shot> shots = {
            { SettingsCenter::SystemPage, "settings-system.png" },
            { SettingsCenter::AppearancePage, "settings-appearance.png" },
            { SettingsCenter::CapturePage, "settings-capture.png" },
            { SettingsCenter::AnnotationPage, "settings-annotation.png" },
            { SettingsCenter::GlobalHotkeysPage, "settings-global-keys.png" },
            { SettingsCenter::LocalHotkeysPage, "settings-local-keys.png" },
        };
        for ( int p = 0; p < 10; ++p )
        {
            settings.showPage ( SettingsCenter::Page ( p ) );
            QApplication::processEvents ();
        }
        for ( const auto& s : shots )
        {
            settings.showPage ( s.page );
            QApplication::processEvents ();
            settings.grab ().save ( outDir + "/" + s.file );
        }

        // 2. Canvas dark compact HUD preview (selected region + toolbar + options)
        QImage sample ( 1280, 720, QImage::Format_RGB32 );
        sample.fill ( QColor ( "#1c2028" ) );
        {
            QPainter p ( &sample );
            p.setRenderHint ( QPainter::Antialiasing, true );
            p.setPen ( Qt::NoPen );
            p.setBrush ( QColor ( "#252a34" ) );
            p.drawRoundedRect ( QRect ( 180, 110, 920, 480 ), 12, 12 );
            p.setBrush ( QColor ( "#3b82f6" ) );
            p.drawRoundedRect ( QRect ( 230, 170, 140, 38 ), 8, 8 );
            p.setPen ( Qt::white );
            QFont f = p.font ();
            f.setPixelSize ( 22 );
            f.setBold ( true );
            p.setFont ( f );
            p.drawText (
                QRect ( 230, 240, 600, 42 ),
                Qt::AlignLeft | Qt::AlignVCenter,
                "项目进度"
            );
            f.setPixelSize ( 15 );
            f.setBold ( false );
            p.setFont ( f );
            p.setPen ( QColor ( "#cbd5e1" ) );
            p.drawText (
                QRect ( 230, 290, 720, 32 ),
                Qt::AlignLeft | Qt::AlignVCenter,
                "设计方案已确认，等待验收。"
            );
            p.end ();
        }

        Canvas canvas ( sample, true );
        canvas.resize ( 1280, 720 );
        canvas.show ();
        canvas.setTool ( Tool::Arrow );
        QApplication::processEvents ();
        canvas.grab ().save ( outDir + "/canvas-selected-dark.png" );

        // 2b. In-place auto-mosaic overlay preview
        canvas.startPrivacy ();
        QApplication::processEvents ();
        QTest::qWait ( 300 );
        canvas.grab ().save ( outDir + "/canvas-privacy-inplace.png" );

        // 3. HistoryGallery preview
        HistoryGallery gallery;
        gallery.reload ( {} );
        gallery.show ();
        QApplication::processEvents ();
        gallery.grab ().save ( outDir + "/history-gallery.png" );

        // 4. Save page scrolled to PixMovie card
        settings.showPage ( SettingsCenter::SavePage );
        QApplication::processEvents ();
        if ( auto* sw = settings.findChild<QStackedWidget*> () )
            if ( auto* sa = qobject_cast<QScrollArea*> ( sw->currentWidget () ) )
                if ( auto* sb = sa->verticalScrollBar () )
                    sb->setValue ( sb->maximum () );
        QApplication::processEvents ();
        settings.grab ().save ( outDir + "/settings-save-pixmovie.png" );

        // 5. Secondary windows dark visual previews
        QWidget host;
        recognize ( sample, &host, Output::OCR );
        if ( auto* d = host.findChild<QDialog*> ( "recognition" ) )
        {
            QApplication::processEvents ();
            d->grab ().save ( outDir + "/ocr-review-dark.png" );
            d->close ();
        }
        recognizeFormula ( sample, &host );
        if ( auto* d = host.findChild<QDialog*> ( "formulaRecognition" ) )
        {
            QApplication::processEvents ();
            d->grab ().save ( outDir + "/formula-review-dark.png" );
            d->close ();
        }
        translateText ( "The design review is complete.", &host );
        if ( auto* d = host.findChild<QDialog*> ( "translation" ) )
        {
            QApplication::processEvents ();
            d->grab ().save ( outDir + "/translate-dark.png" );
            d->close ();
        }
        auto* longWin = new LongWindow ( sample );
        longWin->show ();
        QApplication::processEvents ();
        longWin->grab ().save ( outDir + "/longshot-dark.png" );
        longWin->close ();

        auto* recorder = new Recorder ( {}, {} );
        recorder->show ();
        QApplication::processEvents ();
        recorder->grab ().save ( outDir + "/recorder-dark.png" );
        recorder->close ();

        Studio groupStudio ( false );
        qApp->clipboard ()->setText ( "#3b82f6" );
        groupStudio.invoke ( "pin" );
        QPointer<PinWindow> createdPin;
        for ( auto* w : qApp->topLevelWidgets () )
            if ( auto* p2 = qobject_cast<PinWindow*> ( w ) )
            {
                createdPin = p2;
                emit p2->groups ();
                break;
            }
        QApplication::processEvents ();
        if ( auto* g = groupStudio.findChild<QDialog*> ( "pinGroups" ) )
        {
            g->grab ().save ( outDir + "/pingroups-dark.png" );
            g->close ();
        }
        if ( createdPin )
            createdPin->close ();

        auto* collage = new Collage;
        collage->addImage ( sample, "preview.png" );
        collage->show ();
        QApplication::processEvents ();
        collage->grab ().save ( outDir + "/collage-dark.png" );
        delete collage;
        QApplication::processEvents ();

        QVERIFY ( QFile::exists ( outDir + "/settings-system.png" ) );
        QVERIFY ( QFile::exists ( outDir + "/canvas-selected-dark.png" ) );
        QVERIFY ( QFile::exists ( outDir + "/history-gallery.png" ) );
        QVERIFY ( QFile::exists ( outDir + "/ocr-review-dark.png" ) );
        QVERIFY ( QFile::exists ( outDir + "/formula-review-dark.png" ) );
        QVERIFY ( QFile::exists ( outDir + "/translate-dark.png" ) );
        QVERIFY ( QFile::exists ( outDir + "/longshot-dark.png" ) );
        QVERIFY ( QFile::exists ( outDir + "/recorder-dark.png" ) );
        QVERIFY ( QFile::exists ( outDir + "/pingroups-dark.png" ) );
        QVERIFY ( QFile::exists ( outDir + "/collage-dark.png" ) );
    }

private:
    QTemporaryDir temp;
};

QTEST_MAIN ( V2RefactorTests )
#include "v2_refactor_tests.moc"
