#include "studio.h"
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFontDatabase>
#include <QImage>
#include <QPainter>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

class Pins final:public QObject {
    Q_OBJECT
    static void capture(PinWindow &pin,const QString &name) {
        const QString path=qEnvironmentVariable("ASTRASHOT_TEST_PINS");
        if(!path.isEmpty())QVERIFY(pin.grab().save(QDir(path).filePath(name+".png")));
    }
    static PinWindow *visiblePin() {
        for(auto window:qApp->topLevelWidgets()) {
            auto pin=qobject_cast<PinWindow*>(window);
            if(pin && pin->isVisible())return pin;
        }
        return nullptr;
    }
private slots:
    void parse() {
        auto words=readPinWords(
            "level\tpage_num\tblock_num\tpar_num\tline_num\tword_num\tleft\ttop\twidth\theight\tconf\ttext\n"
            "4\t1\t1\t1\t1\t0\t0\t0\t230\t24\t-1\t\n"
            "5\t1\t1\t1\t1\t1\t5\t2\t28\t16\t94\t冰\n"
            "5\t1\t1\t1\t1\t2\t38\t2\t28\t16\t93\t川\n"
            "5\t1\t1\t1\t2\t1\t3\t19\t60\t16\t96\tNorth\n"
            "5\t1\t1\t1\t2\t2\t70\t19\t50\t16\t94\tBay\n"
            "5\t1\t1\t1\t2\t3\t129\t19\t50\t16\t94\toutside\n",{125,36});
        QCOMPARE(words.size(),4);
        QCOMPARE(textRange(words,3,0),QStringLiteral("冰川\nNorth Bay"));
        QCOMPARE(textRange(words,1,2),QStringLiteral("川\nNorth"));
        QCOMPARE(textRange(words,-1,0),QString());
        QCOMPARE(wordAt(words,{48,9}),1);
        QCOMPARE(wordAt(words,{67,20}),-1);
        QCOMPARE(wordAt(words,{67,20},4),1);
        QCOMPARE(wordAt(words,{67,26},4),3);
    }
    void cardAndRotation() {
        PinWords words;
        QVERIFY(pinColorCard("rgb(280,23,56)",QFont(),&words).isNull());
        auto image=pinColorCard("rgb(10, 131, 120)",QFont(),&words);
        QCOMPARE(image.pixelColor(5,10),QColor("#0a8378"));
        QCOMPARE(words.size(),2);
        QCOMPARE(words.front().text,QStringLiteral("#0A8378"));
        PinWindow pin(image,words);
        pin.setCaption("  渡口  /  湖水色 ");
        pin.show();QTest::qWait(30);
        QCOMPARE(pin.caption(),QStringLiteral("渡口 / 湖水色"));
        QTest::mouseClick(&pin,Qt::LeftButton,{},words[0].bounds.center().toPoint()+QPoint(3,3));
        QCOMPARE(pin.selectedText(),QStringLiteral("#0A8378"));
        QTest::keyClick(&pin,Qt::Key_C,Qt::ControlModifier);
        QCOMPARE(qApp->clipboard()->text(),QStringLiteral("#0A8378"));
        capture(pin,"color");
        QTest::keyClick(&pin,Qt::Key_R);
        auto point=pin.textPositions().at(1).bounds.center().toPoint()+QPoint(3,3);
        QTest::mouseClick(&pin,Qt::LeftButton,{},point);
        QCOMPARE(pin.selectedText(),QStringLiteral("rgb(10, 131, 120)"));
        QTest::keyClick(&pin,Qt::Key_I);
        QVERIFY(pin.selectedText().isEmpty());
        QTest::keyClick(&pin,Qt::Key_L);
        QTest::keyClick(&pin,Qt::Key_Escape);
        QVERIFY(pin.isVisible());
        const auto top=pin.windowFlags().testFlag(Qt::WindowStaysOnTopHint);
        QTest::keyClick(&pin,Qt::Key_T);
        QVERIFY(pin.windowFlags().testFlag(Qt::WindowStaysOnTopHint)!=top);
    }
    void note() {
        PinWords raw;
        const auto input=QStringLiteral("周三  10:00\n\n读书会   North  Bay");
        QVERIFY(!pinNote(input,QFont(),&raw).isNull());
        QCOMPARE(textRange(raw,0,int(raw.size())-1),input);
        PinWords words;
        auto image=pinNote("山谷有风\nNorth Bay 2026",QFont(),&words);
        QCOMPARE(words.size(),7);
        QCOMPARE(textRange(words,0,6),QStringLiteral("山谷有风\nNorth Bay 2026"));
        PinWindow pin(image,words);
        pin.show();QTest::qWait(20);
        auto first=words[4].bounds.center().toPoint()+QPoint(3,3);
        auto second=words[5].bounds.center().toPoint()+QPoint(3,3);
        QTest::mousePress(&pin,Qt::LeftButton,{},first);
        QTest::mouseMove(&pin,second);
        QTest::mouseRelease(&pin,Qt::LeftButton,{},second);
        QCOMPARE(pin.selectedText(),QStringLiteral("North Bay"));
        QTest::mouseDClick(&pin,Qt::LeftButton,{},first);
        QCOMPARE(pin.selectedText(),QStringLiteral("North Bay 2026"));
        capture(pin,"note");
    }
    void switchAndRestore() {
        Studio app(false);app.show();
        qApp->clipboard()->setText("#116D68");
        app.invoke("pin");
        QPointer<PinWindow> one=visiblePin();QVERIFY(one);
        one->setCaption("湖水色");
        qApp->clipboard()->setText("North Bay");
        app.invoke("pin");
        QPointer<PinWindow> two;
        for(auto window:qApp->topLevelWidgets())
            if(auto w=qobject_cast<PinWindow*>(window);w && w!=one && w->isVisible())two=w;
        QVERIFY(two);
        QTest::keyClick(one,Qt::Key_V);
        QVERIFY(!two->isVisible() && one->isVisible());
        QTest::keyClick(one,Qt::Key_V);
        QVERIFY(two->isVisible());
        QTest::keyClick(two,Qt::Key_L);
        one->close();
        QTRY_VERIFY(one.isNull());
        app.activateWindow();QTRY_VERIFY(app.isActiveWindow());
        QTest::keyClick(&app,Qt::Key_3,Qt::ControlModifier);
        QPointer<PinWindow> restored;
        for(auto window:qApp->topLevelWidgets())
            if(auto w=qobject_cast<PinWindow*>(window);w && w!=two && w->isVisible())restored=w;
        QVERIFY(restored);
        QCOMPARE(restored->caption(),QStringLiteral("湖水色"));
        QCOMPARE(restored->textPositions().size(),2);
        app.activateWindow();QTRY_VERIFY(app.isActiveWindow());
        QTest::keyClick(&app,Qt::Key_2,Qt::AltModifier);
        QVERIFY(two->isVisible());
        QTRY_VERIFY(restored.isNull());
        two->close();QTRY_VERIFY(two.isNull());
    }
    void tesseract() {
        if(QStandardPaths::findExecutable("tesseract").isEmpty())QSKIP("requires local tesseract");
        QSettings().setValue("language","eng");
        QImage source(630,175,QImage::Format_RGB32);
        source.fill(Qt::white);
        QPainter p(&source);
        QFont font("DejaVu Sans");font.setPixelSize(53);p.setFont(font);
        p.drawText(40,116,"NORTH BAY 2026");p.end();
        PinWindow pin(source);pin.show();QTest::keyClick(&pin,Qt::Key_I);
        QTRY_VERIFY_WITH_TIMEOUT(pin.textPositions().size()>=3,45000);
        const auto words=pin.textPositions();
        QTest::keyClick(&pin,Qt::Key_A,Qt::ControlModifier);
        QCOMPARE(pin.selectedText(),QStringLiteral("NORTH BAY 2026"));
        QTest::mouseClick(&pin,Qt::LeftButton,{},words[1].bounds.center().toPoint()+QPoint(3,3));
        QCOMPARE(pin.selectedText(),QStringLiteral("BAY"));
        QTest::keyClick(&pin,Qt::Key_C,Qt::ControlModifier);
        QCOMPARE(qApp->clipboard()->text(),QStringLiteral("BAY"));
        capture(pin,"ocr");
    }
};

int main(int argc,char **argv) {
    QApplication app(argc,argv);
    if(app.platformName()!="offscreen")return 2;
    app.setOrganizationName("AstraShotTests");app.setApplicationName("Pins");
    QTemporaryDir temp(QDir::current().absoluteFilePath("pins-XXXXXX"));
    if(!temp.isValid())return 2;
    app.setProperty("storageRoot",temp.path());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
#ifdef Q_OS_WIN
    QFontDatabase::addApplicationFont(qEnvironmentVariable("WINDIR")+"/Fonts/msyh.ttc");
#endif
    theme();Pins cases;
    return QTest::qExec(&cases,argc,argv);
}
#include "pin_tests.moc"
