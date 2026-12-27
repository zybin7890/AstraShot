#include "ui.h"

#include "profile.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QGraphicsDropShadowEffect>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QProxyStyle>

QIcon glyph ( Icon icon, QColor c )
{
    QPixmap pm ( 96, 96 );
    pm.fill ( Qt::transparent );
    QPainter p ( &pm );
    p.scale ( 4, 4 );
    p.setRenderHint ( QPainter::Antialiasing );
    p.setPen ( QPen ( c, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
    auto stroke = [ & ] ( QPolygonF points )
    {
        p.drawPolyline ( points );
    };
    auto circle = [ & ] ( int x, int y, int r )
    {
        p.drawEllipse ( QPoint ( x, y ), r, r );
    };
    auto corners = [ & ]
    {
        for ( int i = 0; i < 4; ++i )
        {
            stroke ( { { 3, 8 }, { 3, 4 }, { 4, 3 }, { 8, 3 } } );
            p.translate ( 24, 0 );
            p.rotate ( 90 );
        }
    };
    switch ( icon )
    {
    case Logo:
        return QIcon ( ":/astrashot.png" );
    case Record:
        circle ( 12, 12, 9 );
        p.setBrush ( c );
        circle ( 12, 12, 4 );
        break;
    case Pause:
        p.setBrush ( c );
        p.drawRoundedRect ( 6, 5, 3, 14, 1, 1 );
        p.drawRoundedRect ( 15, 5, 3, 14, 1, 1 );
        break;
    case Resume:
        p.setBrush ( c );
        p.drawPolygon ( QPolygonF{ { 7, 4 }, { 19, 12 }, { 7, 20 } } );
        break;
    case Stop:
        p.setBrush ( c );
        p.drawRoundedRect ( 5, 5, 14, 14, 3, 3 );
        break;
    case Focus:
        corners ();
        circle ( 12, 12, 4 );
        break;
    case Select:
        stroke ( { { 4, 3 }, { 9, 21 }, { 12, 14 }, { 20, 11 }, { 4, 3 } } );
        p.drawLine ( 13, 14, 20, 21 );
        break;
    case Box:
        p.drawRoundedRect ( QRectF ( 3, 5, 18, 14 ), 2, 2 );
        break;
    case FreeSelect:
    {
        QPainterPath rope;
        rope.moveTo ( 7, 16 );
        rope.cubicTo ( -2, 12, 5, 3, 13, 4 );
        rope.cubicTo ( 23, 4, 24, 14, 15, 16 );
        rope.cubicTo ( 6, 19, 4, 12, 8, 12 );
        rope.cubicTo ( 13, 12, 13, 21, 5, 21 );
        p.drawPath ( rope );
        break;
    }
    case PolygonSelect:
        stroke ( { { 4, 16 }, { 7, 4 }, { 20, 8 }, { 17, 20 }, { 4, 16 } } );
        p.setBrush ( c );
        for ( auto point : { QPoint ( 4, 16 ), QPoint ( 7, 4 ), QPoint ( 20, 8 ), QPoint ( 17, 20 ) } )
            p.drawEllipse ( point, 1, 1 );
        break;
    case RegionsSelect:
        p.drawRoundedRect ( QRectF ( 3, 4, 13, 11 ), 2, 2 );
        stroke ( { { 9, 18 }, { 9, 20 }, { 20, 20 }, { 21, 19 }, { 21, 9 }, { 19, 9 } } );
        break;
    case RoundCorners:
    {
        QPainterPath corner;
        corner.moveTo ( 4, 20 );
        corner.lineTo ( 4, 12 );
        corner.quadTo ( 4, 4, 12, 4 );
        corner.lineTo ( 20, 4 );
        corner.lineTo ( 20, 20 );
        corner.closeSubpath ();
        p.drawPath ( corner );
        p.setBrush ( c );
        p.drawEllipse ( QPointF ( 11.5, 11.5 ), 1.3, 1.3 );
        break;
    }
    case Oval:
        p.drawEllipse ( QRectF ( 3, 5, 18, 14 ) );
        break;
    case Line:
        p.drawLine ( 5, 19, 19, 5 );
        break;
    case Arrow:
        stroke ( { { 4, 20 }, { 19, 5 }, { 8, 5 } } );
        p.drawLine ( 19, 5, 19, 16 );
        break;
    case Exchange:
        stroke ( { { 4, 8 }, { 20, 8 }, { 16, 4 } } );
        stroke ( { { 20, 16 }, { 4, 16 }, { 8, 20 } } );
        break;
    case Translate:
    {
        p.drawLine ( 2, 6, 14, 6 );
        p.drawLine ( 8, 3, 8, 6 );
        QPainterPath s;
        s.moveTo ( 12, 6 );
        s.quadTo ( 10, 13, 3, 16 );
        s.moveTo ( 5, 9 );
        s.quadTo ( 7, 13, 11, 14 );
        p.drawPath ( s );
        stroke ( { { 12, 21 }, { 17, 10 }, { 22, 21 } } );
        p.drawLine ( 14, 17, 20, 17 );
        break;
    }
    case Index:
        circle ( 12, 12, 9 );
        stroke ( { { 10, 10 }, { 12, 8 }, { 12, 16 } } );
        break;
    case Pen:
        stroke ( { { 3, 21 }, { 8, 20 }, { 21, 7 }, { 17, 3 }, { 4, 16 }, { 3, 21 } } );
        p.drawLine ( 14, 6, 18, 10 );
        break;
    case Highlight:
        stroke ( { { 7, 17 }, { 5, 14 }, { 16, 3 }, { 21, 8 }, { 10, 19 }, { 7, 17 }, { 4, 19 } } );
        p.drawLine ( 3, 21, 20, 21 );
        break;
    case Mosaic:
        p.setPen ( Qt::NoPen );
        p.setBrush ( c );
        for ( int i = 0; i < 9; ++i )
        {
            p.setOpacity ( i % 2 ? .4 : 1. );
            p.drawRoundedRect ( QRectF ( 3 + i % 3 * 6.2, 3 + i / 3 * 6.2, 5.5, 5.5 ), 1, 1 );
        }
        break;
    case Blur:
    {
        QRadialGradient mist ( 12, 12, 11 );
        mist.setColorAt ( 0, c );
        c.setAlpha ( 0 );
        mist.setColorAt ( 1, c );
        p.setPen ( Qt::NoPen );
        p.setBrush ( mist );
        circle ( 12, 12, 11 );
        break;
    }
    case Text:
        stroke ( { { 5, 8 }, { 5, 5 }, { 19, 5 }, { 19, 8 } } );
        p.drawLine ( 12, 5, 12, 19 );
        p.drawLine ( 9, 19, 15, 19 );
        break;
    case Spotlight:
        circle ( 12, 12, 5 );
        circle ( 12, 12, 9 );
        break;
    case Redo:
        p.translate ( 24, 0 );
        p.scale ( -1, 1 );
        [[fallthrough]];
    case Undo:
    {
        stroke ( { { 9, 5 }, { 4, 10 }, { 9, 15 } } );
        QPainterPath arc;
        arc.moveTo ( 4, 10 );
        arc.lineTo ( 12, 10 );
        arc.quadTo ( 20, 10, 20, 19 );
        p.drawPath ( arc );
        break;
    }
    case QrScan:
        for ( auto origin : { QPoint ( 3, 3 ), QPoint ( 14, 3 ), QPoint ( 3, 14 ) } )
            p.drawRoundedRect ( QRect ( origin, QSize ( 7, 7 ) ), 1, 1 );
        stroke ( { { 14, 17 }, { 14, 14 }, { 17, 14 } } );
        stroke ( { { 17, 21 }, { 17, 18 }, { 21, 18 }, { 21, 14 } } );
        p.drawPoint ( 21, 21 );
        p.drawPoint ( 14, 21 );
        break;
    case Scan:
        corners ();
        p.drawLine ( 7, 10, 17, 10 );
        p.drawLine ( 7, 14, 14, 14 );
        break;
    case Formula:
        p.drawLine ( 3, 13, 6, 13 );
        p.drawLine ( 6, 13, 9, 20 );
        p.drawLine ( 9, 20, 13, 4 );
        p.drawLine ( 13, 4, 22, 4 );
        p.drawLine ( 14, 11, 20, 17 );
        p.drawLine ( 14, 17, 20, 11 );
        break;
    case Join:
        p.drawRoundedRect ( QRectF ( 5, 2, 14, 20 ), 2, 2 );
        p.drawLine ( 3, 12, 21, 12 );
        stroke ( { { 10, 8 }, { 12, 6 }, { 14, 8 } } );
        stroke ( { { 10, 16 }, { 12, 18 }, { 14, 16 } } );
        break;
    case Pin:
        stroke (
            { { 12, 3 }, { 21, 12 }, { 18, 11 }, { 14, 15 }, { 14, 19 }, { 5, 10 }, { 9, 10 }, { 13, 6 }, { 12, 3 } }
        );
        p.drawLine ( 4, 20, 9, 15 );
        break;
    case Save:
        stroke ( { { 5, 15 }, { 5, 20 }, { 19, 20 }, { 19, 15 } } );
        p.drawLine ( 12, 3, 12, 15 );
        stroke ( { { 7, 10 }, { 12, 15 }, { 17, 10 } } );
        break;
    case Close:
        p.drawLine ( 6, 6, 18, 18 );
        p.drawLine ( 6, 18, 18, 6 );
        break;
    case Check:
        stroke ( { { 4, 12 }, { 10, 18 }, { 20, 6 } } );
        break;
    case Copy:
        p.drawRoundedRect ( QRectF ( 8, 8, 13, 13 ), 3, 3 );
        stroke ( { { 15, 5 }, { 15, 3 }, { 3, 3 }, { 3, 15 }, { 5, 15 } } );
        break;
    case Open:
        stroke (
            { { 3, 18 },
                { 3, 5 },
                { 10, 5 },
                { 12, 8 },
                { 20, 8 },
                { 20, 10 },
                { 6, 10 },
                { 3, 19 },
                { 19, 19 },
                { 22, 10 },
                { 20, 10 } }
        );
        break;
    case Settings:
        circle ( 12, 12, 7 );
        circle ( 12, 12, 3 );
        p.translate ( 12, 12 );
        for ( int i = 0; i < 8; ++i )
        {
            p.drawLine ( 0, 8, 0, 9 );
            p.rotate ( 45 );
        }
        break;
    case Trash:
        stroke ( { { 5, 6 }, { 6, 20 }, { 18, 20 }, { 19, 6 } } );
        p.drawLine ( 3, 6, 21, 6 );
        p.drawLine ( 9, 3, 15, 3 );
        p.drawLine ( 10, 10, 10, 16 );
        p.drawLine ( 14, 10, 14, 16 );
        break;
    case More:
        p.setBrush ( c );
        for ( int x : { 5, 12, 19 } )
            circle ( x, 12, 1 );
        break;
    case History:
        circle ( 12, 12, 9 );
        stroke ( { { 12, 7 }, { 12, 12 }, { 16, 14 } } );
        break;
    case Timer:
        circle ( 12, 14, 8 );
        p.drawLine ( 10, 2, 14, 2 );
        p.drawLine ( 12, 14, 15, 10 );
        break;
    case Lock:
    case Unlock:
        p.drawRoundedRect ( QRectF ( 5, 10, 14, 11 ), 3, 3 );
        p.drawArc ( QRectF ( 8, 3, 8, 12 ), 0, 180 * 16 );
        p.drawLine ( 8, 9, 8, 11 );
        if ( icon == Lock )
            p.drawLine ( 16, 8, 16, 11 );
        p.drawLine ( 12, 14, 12, 17 );
        break;
    case Plus:
        p.drawLine ( 12, 5, 12, 19 );
        [[fallthrough]];
    case Minus:
        p.drawLine ( 5, 12, 19, 12 );
        break;
    case Rotate:
        p.drawArc ( QRectF ( 4, 4, 16, 16 ), 80 * 16, 275 * 16 );
        stroke ( { { 14, 2 }, { 10, 4 }, { 14, 8 } } );
        break;
    default:
        p.drawRoundedRect ( QRectF ( 3, 4, 18, 16 ), 3, 3 );
        circle ( 9, 10, 2 );
        stroke ( { { 4, 18 }, { 10, 14 }, { 13, 16 }, { 17, 12 }, { 21, 16 } } );
        break;
    }
    p.end ();
    QIcon result ( pm );
    result.addPixmap ( pm, QIcon::Active );
    return result;
}

QPushButton* button ( QString text, Icon icon, QString kind, std::function<void ()> fn )
{
    auto* b = new QPushButton ( glyph ( icon, kind == "primary" ? "#ffffff" : "#29434e" ), text );
    b->setIconSize ( QSize ( 19, 19 ) );
    b->setObjectName ( kind );
    b->setCursor ( Qt::PointingHandCursor );
    b->setAutoDefault ( false );
    QObject::connect ( b, &QPushButton::clicked, b, std::move ( fn ) );
    return b;
}
QPushButton* actionButton ( Icon icon, QString tip, std::function<void ()> fn, bool primary )
{
    auto* b = button ( "", icon, primary ? "primary" : "icon", std::move ( fn ) );
    b->setToolTip ( tip );
    b->setAccessibleName ( tip );
    b->setFocusPolicy ( Qt::NoFocus );
    b->setFixedSize ( 34, 34 );
    return b;
}
QLabel* label ( QString text, QString kind )
{
    auto* l = new QLabel ( text );
    l->setTextFormat ( Qt::PlainText );
    l->setObjectName ( kind );
    return l;
}
void shadow ( QWidget* w, int blur )
{
    auto effect = new QGraphicsDropShadowEffect ( w );
    effect->setOffset ( 0, 4 );
    effect->setColor ( QColor ( 14, 37, 51, 60 ) );
    effect->setBlurRadius ( blur );
    w->setGraphicsEffect ( effect );
}
QWidget* strip ( QWidget* parent )
{
    auto w = new QWidget ( parent );
    w->setObjectName ( "strip" );
    w->setAttribute ( Qt::WA_StyledBackground );
    shadow ( w );
    return w;
}

namespace
{
class DialogStyle final : public QProxyStyle
{
public:
    DialogStyle ()
        : QProxyStyle ( "Fusion" )
    {
    }

    void polish ( QWidget* widget ) override
    {
        QProxyStyle::polish ( widget );
        auto* action = qobject_cast<QPushButton*> ( widget );
        auto* row    = action ? qobject_cast<QDialogButtonBox*> ( action->parentWidget () ) : nullptr;
        if ( !row )
            return;

        // Only decorate Qt's stock actions. Keep the application's own controls and dialog labels intact.
        const auto role    = row->standardButton ( action );
        const bool primary = role == QDialogButtonBox::Ok || role == QDialogButtonBox::Yes
                          || role == QDialogButtonBox::Save || role == QDialogButtonBox::Open;
        if ( !primary && role != QDialogButtonBox::No && role != QDialogButtonBox::Cancel
             && role != QDialogButtonBox::Close )
            return;
        auto icon = primary ? Check : Close;
        if ( role == QDialogButtonBox::Save )
            icon = Save;
        if ( role == QDialogButtonBox::Open )
            icon = Open;
        action->setProperty ( "shotPrimary", primary );
        action->setIcon ( glyph ( icon, primary ? "#ffffff" : "#193647" ) );
        action->setIconSize ( { 17, 17 } );
        action->setMinimumSize ( 96, 32 );
        action->setCursor ( Qt::PointingHandCursor );
        if ( qobject_cast<QMessageBox*> ( row->window () ) )
        {
            if ( role == QDialogButtonBox::Ok )
                action->setText ( "确定" );
            else if ( role == QDialogButtonBox::Yes )
                action->setText ( "是(&Y)" );
            else if ( role == QDialogButtonBox::No )
                action->setText ( "否(&N)" );
        }
    }
};
} // namespace

void theme ()
{
    qApp->setStyle ( new DialogStyle );
    QFont      f        = qApp->font ();
    const auto families = QFontDatabase::families ();
    for ( const auto& family : QStringList{ "Noto Sans CJK SC", "Microsoft YaHei UI", "Microsoft YaHei", "Noto Sans" } )
    {
        if ( families.contains ( family ) )
        {
            f.setFamily ( family );
            break;
        }
    }
    auto preferred = PixProfile::values ().value ( "Appearance.ThemeFont#s.win" ).toString ();
    if ( preferred == "微软雅黑" )
        preferred = "Microsoft YaHei";
    if ( !preferred.isEmpty () && families.contains ( preferred ) )
        f.setFamily ( preferred );
    f.setPixelSize ( 14 );
    qApp->setFont ( f );
    auto pal = qApp->palette ();
    pal.setColor ( QPalette::Window, QColor ( "#f4f7f9" ) );
    pal.setColor ( QPalette::Base, Qt::white );
    pal.setColor ( QPalette::Text, QColor ( "#172f40" ) );
    pal.setColor ( QPalette::WindowText, QColor ( "#172f40" ) );
    pal.setColor ( QPalette::ButtonText, QColor ( "#172f40" ) );
    pal.setColor ( QPalette::Button, Qt::white );
    pal.setColor ( QPalette::Highlight, QColor ( "#00887f" ) );
    pal.setColor ( QPalette::HighlightedText, Qt::white );
    qApp->setPalette ( pal );
    qApp->setStyleSheet ( R"(
QDialog,QWidget#home {background:#f4f7f9;}
QInputDialog#pinName {background:white;}
QInputDialog#pinName QLineEdit {padding:4px 10px;border-radius:8px;}
QInputDialog#pinName QLineEdit:focus {border-color:#00887f;}
QLabel {background:transparent;color:#213747;}
QLabel#title {font-weight:700;font-size:22px;}
QLabel#section {font-weight:600;font-size:16px;}
QLabel#muted {font-size:13px;color:#536b7b;}
QLabel#hint {font-size:12px;color:#607588;}
QLabel#badge {font-size:12px;color:#02776d;background:#dbf5ed;border-radius:8px;padding:4px 10px;}
QWidget#strip,QFrame#card {background:white;border:1px solid #dbe4e9;border-radius:15px;}
QPushButton {border:1px solid #dae3e8;background:white;border-radius:10px;padding:9px 14px;color:#193647;}
QPushButton:hover {border-color:#99d5cc;background:#eefaf7;}
QPushButton:pressed {background:#ccefe8;}
QPushButton#icon {background:transparent;border:none;border-radius:9px;padding:0;}
QPushButton#icon:hover {background:#e8f1f3;}
QPushButton#icon:checked {background:#aef1df;}
QPushButton#primary {color:white;background:#007f75;border:none;padding:8px;font-weight:600;}
QPushButton#primary:hover {background:#00685e;}
QDialogButtonBox QPushButton[shotPrimary] {padding:3px 10px;border-radius:8px;}
QDialogButtonBox QPushButton[shotPrimary="true"] {background:#007f75;border-color:#007f75;color:white;font-weight:600;}
QDialogButtonBox QPushButton[shotPrimary="true"]:hover {background:#00685e;border-color:#00685e;}
QDialogButtonBox QPushButton[shotPrimary="true"]:pressed {background:#00574f;border-color:#00574f;}
QDialogButtonBox QPushButton[shotPrimary]:focus {border-color:#46bfaf;}
QPushButton:disabled,QPushButton#primary:disabled,QDialogButtonBox QPushButton[shotPrimary]:disabled {color:#8b9ca5;background:#eff3f5;border-color:#dae3e8;}
QMenu {color:#213747;background:white;border:1px solid #d5e2e6;padding:6px;border-radius:10px;}
QMenu::item {padding:8px 24px 8px 12px;border-radius:6px;}
QMenu::item:selected {background:#d9f5ee;color:#075950;}
QMenu::separator {background:#e1eaed;height:1px;margin:4px 6px;}
QLineEdit,QPlainTextEdit,QComboBox,QSpinBox {background:white;color:#193647;border:1px solid #cfdee4;border-radius:9px;padding:7px;}
QToolTip {background:#153444;color:white;border:none;padding:5px 8px;}
QScrollArea {border:none;background:transparent;}
QScrollBar:vertical {background:transparent;width:9px;}
QScrollBar::handle:vertical {background:#c4d4dc;min-height:26px;border-radius:4px;}
QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical {height:0;}
)" );
}
