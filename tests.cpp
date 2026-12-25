#include "studio.h"
#include "recorder.h"
#include <QComboBox>
#include <QJsonArray>
#include <QPointer>
#include "profile.h"
#include <QJsonDocument>
#include <QClipboard>
#include <QFontDatabase>
#include <QPlainTextEdit>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

namespace {
QImage specimen(int width=1440,int height=960) {
    QImage frame(width,height,QImage::Format_ARGB32_Premultiplied);
    frame.fill(QColor("#e8edf2"));
    QPainter p(&frame);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(width/1440.,height/960.);
    QLinearGradient g(120,100,1280,680);
    g.setColorAt(0,QColor("#154c61"));g.setColorAt(1,QColor("#13746f"));
    p.setPen(Qt::NoPen);p.setBrush(g);
    p.drawRoundedRect(190,135,1060,580,32,32);
    p.setBrush(QColor("#fff3bb"));p.drawEllipse(895,230,145,145);
    p.setBrush(QColor("#4c9888"));
    p.drawPolygon(QPolygonF{{300,610},{720,345},{890,445},{1080,320},{1250,459},{1250,645},{300,645}});
    p.setBrush(QColor("#287475"));
    p.drawPolygon(QPolygonF{{190,475},{550,392},{830,552},{1150,408},{1250,465},{1250,644},{190,644}});
    p.setBrush(QColor("#fffef8"));p.drawRoundedRect(190,559,1060,156,28,28);p.drawRect(190,559,1060,48);
    QFont f=qApp->font();f.setPixelSize(56);f.setBold(true);p.setFont(f);
    p.setPen(Qt::white);p.drawText(267,300,"NORTH RIDGE");
    f.setPixelSize(22);f.setBold(false);p.setFont(f);
    p.drawText(270,348,"WALKING NOTES    /    26  DEC");
    p.setPen(QColor("#22415a"));
    p.drawText(266,627,"山脊露营地          08:30     —     11:20");
    p.drawText(266,668,"距离  6.8 km       海拔  1,960 m");
    p.setBrush(QColor("#127467"));p.setPen(Qt::NoPen);p.drawRoundedRect(954,602,220,65,17,17);
    p.setPen(Qt::white);p.drawText(1015,644,"查看路线");
    return frame;
}
void view(QWidget &w,QString title) {
    qApp->processEvents();
    QImage out(w.size(),QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    w.render(&out);
    QVERIFY(out.save(title+".png"));
}
void drag(Canvas &c,QPoint from,QPoint to) {
    QTest::mousePress(&c,Qt::LeftButton,Qt::NoModifier,from);
    QTest::mouseMove(&c,(from+to)/2);
    QTest::mouseRelease(&c,Qt::LeftButton,Qt::NoModifier,to);
}
QPushButton *findButton(QWidget &root,QString tip) {
    for(auto b:root.findChildren<QPushButton*>())
        if(b->toolTip().startsWith(tip) || b->text().startsWith(tip)) return b;
    return nullptr;
}
}

class Offline final: public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QCOMPARE(qApp->platformName(),QString("offscreen"));
        QVERIFY(QDir().mkpath("previews"));
        QVERIFY(QDir::setCurrent("previews"));
    }
    void exactLocalCoordinates() {
        Canvas canvas(specimen());
        canvas.resize(960,640);
        canvas.show();
        auto send=[&](QEvent::Type event,QPointF local) {
            auto button=event==QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
            auto held=event==QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
            QMouseEvent mouse(event,local,canvas.mapToGlobal(local),button,held,Qt::NoModifier);
            qApp->sendEvent(&canvas,&mouse);
        };
        for (int direction=0;direction<4;++direction) {
            const QPointF first(direction&1?839.:80.,direction&2?511.:64.);
            const QPointF last(direction&1?80.:839.,direction&2?64.:511.);
            send(QEvent::MouseButtonPress,first);
            send(QEvent::MouseMove,(first+last)/2);
            send(QEvent::MouseButtonRelease,last);
            QCOMPARE(canvas.area(),QRect(120,96,1139,671));
            QCOMPARE(canvas.area().bottomRight(),QPoint(1258,766));
            QTest::mouseClick(&canvas,Qt::RightButton,Qt::NoModifier,{300,300});
            QVERIFY(canvas.area().isEmpty());
        }
        // Fractional logical positions straddling one source-pixel boundary.
        QCOMPARE(canvas.toPixel({80.66,64.66}),QPoint(120,96));
        QCOMPARE(canvas.toPixel({80.67,64.67}),QPoint(121,97));
    }
    void selectionAndUndo() {
        auto source=specimen();
        source.setDevicePixelRatio(1.5);
        Canvas c(source);
        c.resize(960,640);c.show();
        QMouseEvent hover(QEvent::MouseMove,QPointF(330,222),QPointF(330,222),
                          Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        qApp->sendEvent(&c,&hover);
        view(c,"lens");
        drag(c,{80,64},{839,511});
        QCOMPARE(c.area(),QRect(120,96,1139,671));
        QCOMPARE(c.toPixel({100,150}),QPoint(150,225));
        drag(c,{839,300},{855,300});
        QCOMPARE(c.area().width(),1163);
        drag(c,{440,220},{450,230});
        QCOMPARE(c.area().topLeft(),QPoint(135,111));
        QTest::keyClick(&c,Qt::Key_Right);
        QCOMPARE(c.area().left(),136);
        auto raw=c.result();
        QCOMPARE(raw.size(),c.area().size());
        QCOMPARE(raw.devicePixelRatio(),1.0);
        QCOMPARE(raw.pixel(500,140),source.pixel(c.area().topLeft()+QPoint(500,140)));
        auto arrow=findButton(c,"箭头");
        QVERIFY(arrow);
        QTest::mouseClick(arrow,Qt::LeftButton);
        drag(c,{512,295},{674,398});
        auto drawing=c.result();
        QVERIFY(drawing!=raw);
        QTest::keyClick(&c,Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(c.result(),raw);
        QTest::keyClick(&c,Qt::Key_Y,Qt::ControlModifier);
        QCOMPARE(c.result(),drawing);
        QTest::keyClick(&c,Qt::Key_1,Qt::ShiftModifier);
        drag(c,{625,389},{794,456});
        c.setTool(Tool::Index);
        QTest::mouseClick(&c,Qt::LeftButton,Qt::NoModifier,{602,420});
        view(c,"editor");
        QSignalSpy spy(&c,&Canvas::requested);
        QTest::keyClick(&c,Qt::Key_T,Qt::ControlModifier);
        QCOMPARE(spy.count(),1);
        QCOMPARE(spy.first().first().value<Output>(),Output::Pin);
        QTest::keyClick(&c,Qt::Key_Space);
        QVERIFY(!arrow->isVisible());
    }
    void tools() {
        Canvas c(specimen(960,640),true);
        c.resize(960,640);c.show();
        for (auto tool:{Tool::Box,Tool::Oval,Tool::Line,Tool::Arrow,Tool::Index,Tool::Pen,
                       Tool::Highlight,Tool::Mosaic,Tool::Spotlight,Tool::Text}) {
            c.setTool(tool);
            auto before=c.result();
            drag(c,{560,110},{745,295});
            if(tool==Tool::Text) {
                auto input=c.findChild<QPlainTextEdit*>("annotationText");
                QVERIFY(input && input->isVisible());
                input->setPlainText("图像标注");
                view(c,"text");
                QTest::keyClick(input,Qt::Key_Return);
                QVERIFY(!input->isVisible());
            }
            QVERIFY2(c.result()!=before,qPrintable(QString("tool %1").arg(int(tool))));
            QTest::keyClick(&c,Qt::Key_Z,Qt::ControlModifier);
            QCOMPARE(c.result(),before);
        }
    }
    void refineAndSample() {
        auto frame=specimen(960,640);
        Canvas c(frame,true);c.setAttribute(Qt::WA_DeleteOnClose,false);
        c.resize(960,640);c.show();
        c.setTool(Tool::Box);
        drag(c,{140,140},{300,270});
        c.setTool(Tool::Select);
        drag(c,{140,200},{190,210});
        QVERIFY(c.result().pixelColor(190,210).red()>190);
        auto blue=findButton(c,"#2887EF");QVERIFY(blue && blue->isVisible());
        QTest::mouseClick(blue,Qt::LeftButton);
        QVERIFY(c.result().pixelColor(190,210).blue()>190);
        QTest::keyClick(&c,Qt::Key_Delete);
        QCOMPARE(c.result(),frame);
        QTest::mouseMove(&c,{214,145});
        QTest::keyClick(&c,Qt::Key_C);
        QCOMPARE(qApp->clipboard()->text(),frame.pixelColor(214,145).name().toUpper());
        QVERIFY(!c.isVisible());
    }
    void stitching() {
        QImage pattern(320,1000,QImage::Format_ARGB32_Premultiplied);
        QRandomGenerator rng(4523);
        for(int y=0;y<pattern.height();++y) for(int x=0;x<pattern.width();++x)
            pattern.setPixel(x,y,rng.generate()|0xff000000);
        auto a=pattern.copy(0,0,320,540),b=pattern.copy(0,378,320,622);
        QCOMPARE(overlapRows(a,b),162);
        QCOMPARE(stitch(a,b,162),pattern);
        QCOMPARE(overlapRows(a,a),540);
        QVERIFY(stitch(a,b,-1).isNull());
        LongWindow joined(a,QRect(0,378,320,622),pattern.size());
        joined.captured(pattern);
        QCOMPARE(joined.result(),pattern);
        auto adjust=joined.findChild<QSpinBox*>();
        QVERIFY(adjust);
        adjust->setValue(100);
        QCOMPARE(joined.result().height(),1062);
        auto undo=findButton(joined,"移除末段");QVERIFY(undo);
        undo->click();QCOMPARE(joined.result(),a);
        auto page=specimen(960,640);
        LongWindow preview(page.copy(0,0,960,460));
        preview.append(page.copy(0,320,960,320));
        preview.show();view(preview,"stitch");
    }
    void pinTools() {
        PinWindow pin(specimen(540,360));
        pin.show();
        auto z=pin.zoomLevel();
        auto wheel=[&](auto mods){
            QWheelEvent e({110,120},{110,120},{},{0,-120},Qt::NoButton,mods,Qt::NoScrollPhase,false);
            qApp->sendEvent(&pin,&e);
        };
        QTest::keyClick(&pin,Qt::Key_L);
        QVERIFY(pin.isLocked());wheel(Qt::NoModifier);QCOMPARE(pin.zoomLevel(),z);
        QTest::keyClick(&pin,Qt::Key_L);wheel(Qt::NoModifier);QVERIFY(pin.zoomLevel()<z);
        wheel(Qt::ControlModifier);
        auto pix=pin.grab().toImage();
        QVERIFY(pix.pixelColor(pix.rect().center()).alpha()<255);
        QSignalSpy spy(&pin,&PinWindow::action);
        QTest::keyClick(&pin,Qt::Key_C,Qt::ControlModifier);QCOMPARE(spy.count(),1);
        QTest::keyClick(&pin,Qt::Key_R);QVERIFY(pin.height()>pin.width());
    }
    void historyAndExport() {
        QSettings prefs;
        prefs.setValue("history",2);
        prefs.setValue("folder",QDir::currentPath());
        auto frame=specimen(720,480);
        QVERIFY(remember(frame));QVERIFY(remember(frame.copy(80,42,560,338)));
        QVERIFY(remember(frame.copy(90,67,500,270)));
        QCOMPARE(historyFiles().size(),2);
        auto path=QDir::current().absoluteFilePath("saved.png");
        QString error;
        QVERIFY(writePicture(frame,path,error));
        QCOMPARE(loadPicture(path).convertToFormat(frame.format()),frame);
        QVERIFY(saveAs(nullptr,frame,true));
        Studio studio(false);
        studio.show();view(studio,"home");
        auto copy=findButton(studio,"复制");
        QVERIFY(copy);copy->click();QVERIFY(!qApp->clipboard()->image().isNull());
        auto erase=findButton(studio,"从历史中移除");
        QVERIFY(erase);erase->click();QCOMPARE(historyFiles().size(),1);
        trimHistory(0);
        prefs.setValue("history",0);
        QVERIFY(remember(frame));QVERIFY(historyFiles().isEmpty());
    }
    void preferences() {
        QSettings().setValue("folder",QDir::currentPath());
        Studio studio(false);
        studio.show();
        auto settings=findButton(studio,"偏好设置");
        QVERIFY(settings);
        bool changed=false;
        QTimer::singleShot(0,&studio,[&]{
            auto dlg=qobject_cast<QDialog*>(qApp->activeModalWidget());
            if(!dlg) return;
            view(*dlg,"settings");
            auto values=dlg->findChildren<QSpinBox*>();
            auto apply=findButton(*dlg,"保存设置");
            if(values.size()!=3 || !apply) {dlg->reject();return;}
            values.first()->setValue(7);
            changed=true;
            apply->click();
        });
        settings->click();
        QVERIFY(changed);
        QCOMPARE(QSettings().value("delay").toInt(),7);
    }
    void migratePixPin() {
        QString root=qApp->property("storageRoot").toString();
        QFile raw(root+"/preferences.json");
        QVERIFY(raw.open(QIODevice::WriteOnly));
        QJsonObject fixture;
        auto put=[&](QString key,QJsonValue value){fixture.insert(key,QJsonObject{{"v",value}});};
        put("MarkBar.Arrow.PenWidth",7);
        put("MarkBar.Geometry.PenWidth",6);
        put("MarkBar.Common.Color","ff056789");
        put("Action.Pin#s.win",QJsonObject{{"showOnTray",true},{"script","unused"}});
        put("Save.AutoSave.enable",true);
        put("Save.AutoSave.saveTypes",127);
        put("Save.AutoSave.autoCleanupEnabled",true);
        put("Save.SaveQuality",97);
        put("Screenshot.SaveAndCopy",true);
        put("Screenshot.Long Screenshot.AutoCrop",true);
        put("unrelated","ignore");
        raw.write(QJsonDocument(fixture).toJson());
        raw.close();
        QString error;
        QVERIFY2(PixProfile::importFile(raw.fileName(),error),qPrintable(error));
        PixProfile::load();
        const auto stored=QJsonDocument(PixProfile::values()).toJson();
        QVERIFY(!stored.contains("unused") && !stored.contains("ignore"));
        QVERIFY(PixProfile::copyAfterSave());
        auto source=specimen(720,480);
        Canvas c(source,true);
        c.resize(720,480);c.show();
        c.setTool(Tool::Box);
        drag(c,{150,110},{390,220});
        auto output=c.result();
        QCOMPARE(output.pixelColor(152,157),QColor("#056789"));
        QCOMPARE(output.pixelColor(154,157),source.pixelColor(154,157));
        auto folder=root+"/exports";
        QSettings().setValue("folder",folder);
        qApp->clipboard()->clear();
        QVERIFY(saveAs(nullptr,output,true));
        QCOMPARE(qApp->clipboard()->image().convertToFormat(output.format()),output);
        QVERIFY(PixProfile::autoSave(output,error));
        QDir saves(root+"/AstraShot/AutoSave");
        auto saved=saves.entryList({"AstraShot-Auto-*.png"},QDir::Files);
        QCOMPARE(saved.size(),1);
        QCOMPARE(loadPicture(saves.filePath(saved.first())).convertToFormat(output.format()),output);
        QFile old(saves.filePath(saved.first())),other(saves.filePath("keep.png"));
        QVERIFY(old.open(QIODevice::ReadWrite));
        QVERIFY(other.open(QIODevice::ReadWrite));
        for(auto file:{&old,&other}) {
            QVERIFY(file->setFileTime(QDateTime::currentDateTime().addDays(-8),QFileDevice::FileModificationTime));
            file->close();
        }
        QVERIFY(PixProfile::autoSave(output,error));
        QVERIFY(!old.exists());QVERIFY(other.exists());
        QImage rows(100,500,QImage::Format_ARGB32_Premultiplied);
        for(int y=0;y<500;++y) for(int x=0;x<100;++x) rows.setPixel(x,y,qRgb(y%251,y/2,(y*97+x)%255));
        LongWindow join(rows.copy(0,0,100,300));
        join.captured(rows.copy(0,200,100,300));
        QCOMPARE(join.result(),rows);
        join.captured(rows.copy(0,140,100,300));
        QCOMPARE(join.result(),rows.copy(0,0,100,440));
        QVERIFY(raw.open(QIODevice::WriteOnly|QIODevice::Truncate));
        raw.write("{}");raw.close();
        QVERIFY(!PixProfile::importFile(raw.fileName(),error));
        PixProfile::load();
        QCOMPARE(QJsonDocument(PixProfile::values()).toJson(),stored);
        QVERIFY(QFile::remove(PixProfile::filePath()));
        PixProfile::load();
    }
    void shortClips_data() {
        QTest::addColumn<int>("format");
        QTest::addColumn<QString>("ext");
        QTest::newRow("silent-mp4")<<0<<QString("mp4");
        QTest::newRow("silent-gif")<<1<<QString("gif");
    }
    void shortClips() {
        QFETCH(int,format);
        QFETCH(QString,ext);
        if(QStandardPaths::findExecutable("ffmpeg").isEmpty() || QStandardPaths::findExecutable("ffprobe").isEmpty())
            QSKIP("FFmpeg and ffprobe needed for synthetic video checks");
        const auto art=specimen(640,420);
        int n=0;
        Recorder dialog(QRect(32,38,576,345),art.size(),[&]{
            QImage frame=art;
            QPainter p(&frame);
            p.setPen(Qt::NoPen);p.setBrush(QColor("#ff654d"));
            p.drawEllipse(QPoint(115+(n++*17)%400,172),24,24);
            p.end();
            return frame;
        });
        dialog.setAttribute(Qt::WA_DeleteOnClose,false);
        dialog.show();
        qApp->processEvents();
        auto type=dialog.findChild<QComboBox*>("videoFormat");
        auto delay=dialog.findChild<QComboBox*>("videoDelay");
        QVERIFY(type && delay);
        type->setCurrentIndex(format);delay->setCurrentIndex(2);
        auto start=findButton(dialog,"选择画面");
        QVERIFY(start);
        start->click();
        auto region=dialog.findChild<RegionPreview*>();
        QVERIFY(region && region->isVisible());
        QCOMPARE(region->area(),QRect(32,38,576,345));
        auto initial=region->area();
        const auto middle=region->rect().center();
        QTest::mousePress(region,Qt::LeftButton,Qt::NoModifier,middle-QPoint(84,52));
        QTest::mouseRelease(region,Qt::LeftButton,Qt::NoModifier,middle+QPoint(84,52));
        QVERIFY(initial.contains(region->area()));
        QVERIFY(region->area().width()<initial.width());
        region->reset(art,initial);
        view(dialog,"record-"+ext);
        QSignalSpy done(&dialog,&Recorder::fileReady);
        start->click();
        QVERIFY(dialog.isRecording());
        QTRY_VERIFY_WITH_TIMEOUT(n>=6,3500);
        auto pause=findButton(dialog,"暂停");
        QVERIFY(pause && pause->isVisible());
        pause->click();
        auto paused=n;
        QTest::qWait(240);
        QCOMPARE(n,paused);
        if(!format) view(dialog,"record-paused");
        pause->click();
        QTRY_VERIFY_WITH_TIMEOUT(n>=paused+9,3500);
        start->click();
        QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,8000);
        const int afterStop=n;
        QVERIFY(!dialog.isRecording());
        const auto path=QDir::current().absoluteFilePath("synthetic."+ext);
        QString error;
        QVERIFY2(dialog.saveTo(path,error),qPrintable(error));
        QVERIFY(QFileInfo(path).size()>100);
        QCOMPARE(afterStop,n);
        QProcess probe;
        probe.start("ffprobe",{"-v","error","-show_entries","stream=codec_name,codec_type,width,height,nb_frames,duration",
            "-of","json",path});
        QVERIFY(probe.waitForFinished(8000));
        QCOMPARE(probe.exitCode(),0);
        auto tracks=QJsonDocument::fromJson(probe.readAllStandardOutput()).object()["streams"].toArray();
        QCOMPARE(tracks.size(),1);
        auto v=tracks.at(0).toObject();
        qInfo()<<v;
        QCOMPARE(v["codec_type"].toString(),QString("video"));
        QCOMPARE(v["codec_name"].toString(),format?QString("gif"):QString("h264"));
        QCOMPARE(v["width"].toInt(),576);
        QCOMPARE(v["height"].toInt(),format?345:346);
        QVERIFY(v["nb_frames"].toString().toInt()>=14);
        QVERIFY(v["duration"].toString().toDouble()>0.6);
    }
    void countdownAndStop() {
        if(QStandardPaths::findExecutable("ffmpeg").isEmpty()) QSKIP("FFmpeg unavailable");
        auto art=specimen(320,200);
        int reads=0;
        Recorder panel({}, {},[&]{++reads;return art;});
        panel.setAttribute(Qt::WA_DeleteOnClose,false);
        panel.show();
        auto start=findButton(panel,"选择画面");
        QVERIFY(start);
        view(panel,"record-start");
        start->click();
        QSignalSpy ready(&panel,&Recorder::fileReady);
        start->click();
        QTest::qWait(120);
        QCOMPARE(reads,1);
        QVERIFY(!panel.isRecording());
        QTRY_VERIFY_WITH_TIMEOUT(panel.isRecording() && reads>=3,5000);
        panel.stop();
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(),1,8000);
        view(panel,"record-ready");
        QString error;
        QVERIFY(!panel.saveTo(QDir::current().filePath("missing-folder/video.mp4"),error));
        QVERIFY(!error.isEmpty());
        QVERIFY(panel.saveTo(QDir(qApp->property("storageRoot").toString()).filePath("retry.mp4"),error));
    }
    void cancelVideo() {
        if(QStandardPaths::findExecutable("ffmpeg").isEmpty()) QSKIP("FFmpeg unavailable");
        for(bool duringCountdown:{true,false}) {
            QImage frame=specimen(320,200);
            int samples=0;
            QPointer<Recorder> dialog=new Recorder({}, {},[&]{++samples;return frame;});
            dialog->show();
            auto delay=dialog->findChild<QComboBox*>("videoDelay");
            delay->setCurrentIndex(duringCountdown?0:2);
            auto start=findButton(*dialog,"选择画面");
            QVERIFY(start);
            start->click();start->click();
            if(duringCountdown) {
                QVERIFY(!dialog->isRecording());
                QCOMPARE(samples,1);
            } else {
                QTRY_VERIFY_WITH_TIMEOUT(samples>2,2000);
            }
            QSignalSpy ready(dialog,&Recorder::fileReady);
            auto cancel=findButton(*dialog,"取消");
            QVERIFY(cancel);
            cancel->click();
            QTRY_VERIFY_WITH_TIMEOUT(dialog.isNull(),2000);
            QCOMPARE(ready.count(),0);
        }
    }
    void localOcr() {
        if(QStandardPaths::findExecutable("tesseract").isEmpty()) QSKIP("Tesseract unavailable");
        QImage sample(820,200,QImage::Format_RGB32);sample.fill(Qt::white);
        QPainter p(&sample);QFont f=qApp->font();f.setPixelSize(59);p.setFont(f);
        p.setPen(Qt::black);p.drawText(30,75,"本地文字识别");p.drawText(30,159,"SCREEN TEST 2026");p.end();
        QWidget host;
        recognize(sample,&host);
        auto edit=host.findChild<QPlainTextEdit*>();
        QVERIFY(edit);
        QTRY_VERIFY_WITH_TIMEOUT(!edit->toPlainText().isEmpty(),15000);
        auto result=edit->toPlainText().remove(' ');
        qInfo()<<result;
        QVERIFY(result.contains("TEST2026"));
        QVERIFY(result.contains("文字"));
    }
};

int main(int argc,char **argv) {
    QApplication app(argc,argv);
    app.setApplicationName("TestShot");app.setOrganizationName("TestSuite");
    QTemporaryDir temp(QDir::current().absoluteFilePath("offline-XXXXXX"));
    if(!temp.isValid())return 2;
    app.setProperty("storageRoot",temp.path());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
#ifdef Q_OS_WIN
    qputenv("QT_QPA_FONTDIR",temp.path().toUtf8());
    const QString systemFonts=qEnvironmentVariable("WINDIR")+"/Fonts/";
    QFontDatabase::addApplicationFont(systemFonts+"msyh.ttc");
    QFontDatabase::addApplicationFont(systemFonts+"msyhbd.ttc");
#endif
    theme();
    Offline tests;
    return QTest::qExec(&tests,argc,argv);
}
#include "tests.moc"
