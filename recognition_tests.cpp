// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "recognition.h"
#include "windows.h"
#include "ui.h"
#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QPainter>
#include <QPlainTextEdit>
#include <QSettings>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QWheelEvent>

using namespace recognition;

class RecognitionTest final : public QObject {
    Q_OBJECT
    PinWords table() {
        PinWords words;
        auto add=[&](int x,int y,int width,const QString &text) {
            words.append({QRectF(x,y,width,20), text, int(words.size())+1, {}});
        };
        add(26,30,40,"编号");add(212,30,48,"名称");add(390,30,45,"数量");
        add(27,90,40,"001");add(212,90,40,"Blue");add(262,91,32,"Sky");add(415,88,18,"12");
        add(27,151,39,"002");add(402,150,18,"7");
        return words;
    }
    const Sheet expected={{"编号","名称","数量"},{"001","Blue Sky","12"},{"002","","7"}};
private slots:
    void spacing() {
        auto input=table();
        std::reverse(input.begin(),input.end());
        QCOMPARE(assemble(input),expected);
        QCOMPARE(tabbed(expected),QString("编号\t名称\t数量\n001\tBlue Sky\t12\n002\t\t7"));
        QCOMPARE(tabbed({{"A\nB","x\"y"}}),QString("\"A\nB\"\t\"x\"\"y\""));
        QCOMPARE(assemble({{QRectF(25,40,30,23),"标题",1,{}}}),Sheet({{"标题"}}));
        QCOMPARE(assemble({}).size(),0);
    }
    void rules() {
        for (bool dark : {false,true}) {
            QImage sample(500,200,QImage::Format_RGB32);
            sample.fill(Qt::white);
            QPainter p(&sample);
            for (int x:{8,191,360,490}) p.drawLine(x,10,x,190);
            for (int y:{10,70,130,190}) p.drawLine(8,y,490,y);
            p.fillRect(QRect(22,24,7,19),Qt::black);
            p.end();
            if (dark) sample.invertPixels();
            const auto input=prepare(sample);
            QCOMPARE(input.lines.rows,QList<int>({10,70,130,190}));
            QCOMPARE(input.lines.columns,QList<int>({8,191,360,490}));
            auto plain=QImage::fromData(input.png);
            QCOMPARE(plain.pixelColor(191,23),QColor(Qt::white));
            QCOMPARE(plain.pixelColor(24,27),QColor(Qt::black));
            QCOMPARE(assemble(table(),input.lines), expected);
            auto more=input.lines;
            more.rows.append(250);
            more.columns.prepend(-50);
            auto grid=assemble(table(),more);
            QCOMPARE(grid.size(),4);QCOMPARE(grid[2].size(),4);
            QCOMPARE(grid[3][3],QString());QCOMPARE(grid[1][1],QString("001"));
        }
    }
    void documents() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        auto path=qEnvironmentVariable("ASTRASHOT_TEST_DOCUMENTS",temporary.path());
        const auto dir=QDir(path);
        QVERIFY(dir.exists());
        QString error;
        auto book=dir.filePath("识别表格.xlsx");
        auto doc=dir.filePath("识别文字.docx");
        const QString example="本地识别   A & B\n\n保留 <标签> 🏔\t结束";
        Sheet sheet=expected;
        sheet.append({"003","  <标签> & 🏔  ","=4+2"});
        sheet.append({"004","A\nB","@a"});
        QVERIFY2(saveWord(doc,example,error),qPrintable(error));
        QVERIFY2(saveExcel(book,sheet,error),qPrintable(error));
        auto read=[](const QString &file){
            QFile f(file);
            if (!f.open(QIODevice::ReadOnly)) return QByteArray();
            return f.readAll();
        };
        const auto bytes=read(book);
        QVERIFY(bytes.startsWith("PK\x03\x04"));
        QVERIFY(bytes.contains("xl/worksheets/sheet1.xml"));
        QVERIFY(!bytes.contains("<f>"));
        QVERIFY(read(doc).contains("&lt;"));
        QVERIFY(!saveExcel(book,{{"a","b"},{"c"}},error));
        QVERIFY(!saveExcel(book,{{QString(32768,'a')}},error));
        QCOMPARE(read(book),bytes);
        auto wide=Sheet(1,QStringList(29,QString()));
        wide.first()[28]="末列";
        auto file=dir.filePath("宽表.xlsx");
        QVERIFY(saveExcel(file,wide,error));
        QVERIFY(read(file).contains("AC1"));
    }
    void localTable() {
        if (QStandardPaths::findExecutable("tesseract").isEmpty()) QSKIP("requires local Tesseract");
        if (qApp->platformName()!="offscreen" && qEnvironmentVariable("USER")!="astratest")
            QSKIP("clipboard test requires the isolated desktop");
        QTemporaryDir prefs;
        QVERIFY(prefs.isValid());
        qApp->setOrganizationName("AstraShotTests");
        qApp->setApplicationName("Recognition");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,prefs.path());
        theme();
        QImage sample(1180,440,QImage::Format_RGB32);
        sample.fill(Qt::white);
        QPainter p(&sample);
        QFont font=qApp->font();font.setPixelSize(45);p.setFont(font);
        p.setPen(QPen(QColor("#637581"),2));
        const QList<int> x={12,370,795,1167};
        for (int edge:x) p.drawLine(edge,12,edge,428);
        for (int y=12;y<=428;y+=104) p.drawLine(12,y,1167,y);
        p.setPen(QColor("#182832"));
        Sheet values={{"编号","品名","数量"},{"2035","钢笔","18"},{"2046","文件盒","23"},{"2069","夹子","75"}};
        for (int r=0;r<values.size();++r)
            for (int c=0;c<3;++c) p.drawText(x[c]+42,80+r*104,values[r][c]);
        p.end();
        auto save=[](const QImage &image,const QString &name) {
            auto root=qEnvironmentVariable("ASTRASHOT_OCR_SHOTS");
            if (!root.isEmpty()) QVERIFY(image.save(QDir(root).filePath(name+".png")));
        };
        save(sample,"source");
        QWidget host;
        recognize(sample,&host);
        auto *review=host.findChild<QDialog*>("recognition");
        QVERIFY(review);
        auto *grid=review->findChild<QTableWidget*>();
        auto *edit=review->findChild<QPlainTextEdit*>();
        QVERIFY(grid && edit);
        QTRY_VERIFY_WITH_TIMEOUT(!edit->toPlainText().isEmpty(),30000);
        qInfo()<<edit->toPlainText();
        auto select=[review](const QString &name) {
            for (auto *b:review->findChildren<QPushButton*>())
                if (b->text()==name && b->isVisible() && b->isEnabled()) {
                    QTest::mouseClick(b,Qt::LeftButton);return true;
                }
            return false;
        };
        save(review->grab().toImage(),"text");
        QVERIFY(select("表格"));
        QCOMPARE(grid->rowCount(),4);QCOMPARE(grid->columnCount(),3);
        QCoreApplication::processEvents();
        save(review->grab().toImage(),"grid");
        QVERIFY(select("对照原图"));
        QCoreApplication::processEvents();
        save(review->grab().toImage(),"compare");
        auto *ref=review->findChild<QWidget*>("referenceImage");
        QVERIFY(ref && ref->isVisible());
        const auto fit=ref->grab().toImage();
        const auto center=ref->rect().center();
        QWheelEvent wheel(center,ref->mapToGlobal(center),{},{0,480},Qt::NoButton,
                          Qt::NoModifier,Qt::NoScrollPhase,false);
        QCoreApplication::sendEvent(ref,&wheel);
        const auto enlarged=ref->grab().toImage();
        QVERIFY(enlarged!=fit);
        QTest::mousePress(ref,Qt::LeftButton,{},center);
        QTest::mouseMove(ref,center+QPoint(0,34));
        QTest::mouseRelease(ref,Qt::LeftButton,{},center+QPoint(0,34));
        QVERIFY(ref->grab().toImage()!=enlarged);
        save(review->grab().toImage(),"magnified");
        QTest::mouseDClick(ref,Qt::LeftButton,{},center);
        QCOMPARE(ref->grab().toImage(),fit);
        if(grid->viewport()->width()>500)QVERIFY(!grid->horizontalScrollBar()->isVisible());
        QVERIFY(select("对照原图"));
        QVERIFY(grid->item(1,0));QCOMPARE(grid->item(1,0)->text(),QString("2035"));
        QVERIFY(grid->item(3,2));QCOMPARE(grid->item(3,2)->text(),QString("75"));
        grid->setCurrentCell(2,2);
        QTest::keyClick(grid,Qt::Key_F2);
        auto *cell=QApplication::focusWidget();
        QVERIFY(cell && cell!=grid);
        QTest::keyClick(cell,Qt::Key_A,Qt::ControlModifier);
        QTest::keyClicks(cell,"007");
        QTest::keyClick(cell,Qt::Key_Return);
        QTRY_VERIFY(grid->item(2,2));
        QTRY_COMPARE(grid->item(2,2)->text(),QString("007"));
        QVERIFY(select("复制表格"));
        auto lines=qApp->clipboard()->text().split('\n');
        QCOMPARE(lines.size(),4);
        QCOMPARE(lines[2].section('\t',2,2),QString("007"));
        QVERIFY(select("文字"));
        edit->appendPlainText("校对完成");
        QVERIFY(select("表格"));
        QCOMPARE(grid->item(2,2)->text(),QString("007"));
        QVERIFY(select("插入列"));QCOMPARE(grid->columnCount(),4);
        QVERIFY(select("插入行"));QCOMPARE(grid->rowCount(),5);
        review->resize(570,390);
        QCoreApplication::processEvents();
        save(review->grab().toImage(),"narrow");
        QVERIFY(select("文字"));
        QVERIFY(edit->toPlainText().endsWith("校对完成"));
        review->close();
    }
};
QTEST_MAIN(RecognitionTest)
#include "recognition_tests.moc"
