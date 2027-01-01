// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "icons.h"

#include "theme.h"

#include <QHash>
#include <QIconEngine>
#include <QMutex>
#include <QMutexLocker>
#include <QPainter>
#include <QPixmap>
#include <QSvgRenderer>

namespace
{
QString iconMarkup ( Icon shape, const QColor& stroke )
{
    const QString c    = stroke.name ( QColor::HexRgb );
    const QString w    = "1.8";
    const QString head = QString (
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' "
        "stroke='%1' stroke-width='%2' stroke-linecap='round' stroke-linejoin='round'>"
    )
                             .arg ( c, w );
    const QString tail = "</svg>";

    QString body;
    switch ( shape )
    {
    case Logo:
        return QString (
            "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'>"
            "<rect x='2' y='2' width='20' height='20' rx='5' fill='%1'/>"
            "<path d='M7 10V7h3M14 7h3v3M17 14v3h-3M10 17H7v-3' fill='none' stroke='#ffffff' stroke-width='2' "
            "stroke-linecap='round' stroke-linejoin='round'/>"
            "<circle cx='12' cy='12' r='2.2' fill='#ffffff'/>"
            "</svg>"
        )
            .arg ( Theme::accentColor ().name ( QColor::HexRgb ) );
    case Focus:
        body =
            "<path d='M4 8V6a2 2 0 0 1 2-2h2M16 4h2a2 2 0 0 1 2 2v2M20 16v2a2 2 0 0 1-2 2h-2M8 20H6a2 2 0 0 1-2-2v-2'/>"
            "<circle cx='12' cy='12' r='3'/>";
        break;
    case Select:
        body = "<path d='M5 4l5.5 16 2.5-6.5L19.5 11 5 4z'/><path d='M13.5 13.5L19 19'/>";
        break;
    case Box:
        body = "<rect x='4' y='5' width='16' height='14' rx='2'/>";
        break;
    case Oval:
        body = "<ellipse cx='12' cy='12' rx='8.5' ry='6.5'/>";
        break;
    case Line:
        body = "<path d='M5 19L19 5'/>";
        break;
    case Arrow:
        body = "<path d='M5 19L19 5'/><path d='M10 5h9v9'/>";
        break;
    case Index:
        body = "<circle cx='12' cy='12' r='8.5'/><path d='M10.5 9.8L12.3 8.5v7'/><path d='M10.3 15.5h4'/>";
        break;
    case Pen:
        body = "<path d='M16.5 3.5a2.1 2.1 0 0 1 3 3L8 18l-4 1 1-4L16.5 3.5z'/><path d='M14 6l4 4'/>";
        break;
    case Highlight:
        body = "<path d='M9 15l-2 2H4l2-3 9.5-9.5a2.1 2.1 0 0 1 3 3L9 15z'/><path d='M4 20h16'/>";
        break;
    case Mosaic:
        body = QString (
            "<rect x='4' y='4' width='5' height='5' rx='1' fill='%1' stroke='none'/>"
            "<rect x='15' y='4' width='5' height='5' rx='1' fill='%1' stroke='none' opacity='0.45'/>"
            "<rect x='9.5' y='9.5' width='5' height='5' rx='1' fill='%1' stroke='none'/>"
            "<rect x='4' y='15' width='5' height='5' rx='1' fill='%1' stroke='none' opacity='0.45'/>"
            "<rect x='15' y='15' width='5' height='5' rx='1' fill='%1' stroke='none'/>"
            "<rect x='9.5' y='4' width='5' height='5' rx='1' fill='%1' stroke='none' opacity='0.25'/>"
            "<rect x='4' y='9.5' width='5' height='5' rx='1' fill='%1' stroke='none' opacity='0.25'/>"
            "<rect x='15' y='9.5' width='5' height='5' rx='1' fill='%1' stroke='none' opacity='0.25'/>"
            "<rect x='9.5' y='15' width='5' height='5' rx='1' fill='%1' stroke='none' opacity='0.25'/>"
        )
                   .arg ( c );
        break;
    case Blur:
        body = "<circle cx='12' cy='12' r='8' stroke-dasharray='2.5 2.5'/>"
               "<circle cx='12' cy='12' r='4' opacity='0.65'/>"
               "<circle cx='12' cy='12' r='1.3' fill='"
             + c + "' stroke='none'/>";
        break;
    case Text:
        body = "<path d='M5 7V5h14v2M12 5v14M9 19h6'/>";
        break;
    case Spotlight:
        body = "<circle cx='12' cy='12' r='8.5' stroke-dasharray='3 2'/><circle cx='12' cy='12' r='4'/>";
        break;
    case Undo:
        body = "<path d='M9 6L4 11l5 5'/><path d='M4 11h10a5 5 0 0 1 5 5v2'/>";
        break;
    case Redo:
        body = "<path d='M15 6l5 5-5 5'/><path d='M20 11H10a5 5 0 0 0-5 5v2'/>";
        break;
    case Scan:
        body =
            "<path d='M4 8V6a2 2 0 0 1 2-2h2M16 4h2a2 2 0 0 1 2 2v2M20 16v2a2 2 0 0 1-2 2h-2M8 20H6a2 2 0 0 1-2-2v-2'/>"
            "<path d='M8.5 16l3.5-8 3.5 8M9.8 13.5h4.4'/>";
        break;
    case Join:
        body = "<rect x='6' y='3.5' width='12' height='17' rx='2'/><path d='M12 7v10M9.5 9.5L12 7l2.5 2.5M9.5 14.5L12 "
               "17l2.5-2.5'/>";
        break;
    case Pin:
        body = "<path d='M14.5 3.5l6 6M15.5 4.5L10 10l-3 1-1 1 6 6 1-1 1-3 5.5-5.5M9 15l-5.5 5.5'/>";
        break;
    case Save:
        body = "<path d='M12 4v11M7.5 11.5L12 16l4.5-4.5'/><path d='M4 17v1a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-1'/>";
        break;
    case Close:
        body = "<path d='M6 6l12 12M18 6L6 18'/>";
        break;
    case Check:
        body = "<path d='M4.5 12.5l5 5 10-11'/>";
        break;
    case Copy:
        body = "<rect x='8' y='8' width='12' height='12' rx='2'/><path d='M16 8V6a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v8a2 2 "
               "0 0 0 2 2h2'/>";
        break;
    case Open:
        body = "<path d='M3 16V6a2 2 0 0 1 2-2h4l2.5 3H18a2 2 0 0 1 2 2v1H8a2 2 0 0 0-2 1.5L4 18'/>"
               "<path d='M19 10h1.5a1 1 0 0 1 1 1.3l-2 7.2a2 2 0 0 1-2 1.5H5a2 2 0 0 1-2-2v-3'/>";
        break;
    case FolderIcon:
        body = "<path d='M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V7z'/>";
        break;
    case Settings:
        body = "<circle cx='12' cy='12' r='3'/>"
               "<path d='M19.4 15a1.6 1.6 0 0 0 .3 1.8l.1.1a2 2 0 1 1-2.8 2.8l-.1-.1a1.6 1.6 0 0 0-1.8-.3 1.6 1.6 0 0 "
               "0-1 1.5V21a2 2 0 1 1-4 0v-.1a1.6 1.6 0 0 0-1-1.5 1.6 1.6 0 0 0-1.8.3l-.1.1a2 2 0 1 1-2.8-2.8l.1-.1a1.6 "
               "1.6 0 0 0 .3-1.8 1.6 1.6 0 0 0-1.5-1H3a2 2 0 1 1 0-4h.1a1.6 1.6 0 0 0 1.5-1 1.6 1.6 0 0 "
               "0-.3-1.8l-.1-.1a2 2 0 1 1 2.8-2.8l.1.1a1.6 1.6 0 0 0 1.8.3H9a1.6 1.6 0 0 0 1-1.5V3a2 2 0 1 1 4 "
               "0v.1a1.6 1.6 0 0 0 1 1.5 1.6 1.6 0 0 0 1.8-.3l.1-.1a2 2 0 1 1 2.8 2.8l-.1.1a1.6 1.6 0 0 0-.3 "
               "1.8V9c.2.7.8 1.2 1.5 1.2H21a2 2 0 1 1 0 4h-.1a1.6 1.6 0 0 0-1.5 1z'/>";
        break;
    case Trash:
        body = "<path d='M4 7h16M9 7V4.5A1.5 1.5 0 0 1 10.5 3h3A1.5 1.5 0 0 1 15 4.5V7'/><path d='M6 7l1 12.5a2 2 0 0 "
               "0 2 1.8h6a2 2 0 0 0 2-1.8L18 7M10 11v6M14 11v6'/>";
        break;
    case More:
        body = QString (
            "<circle cx='5.5' cy='12' r='1.7' fill='%1' stroke='none'/>"
            "<circle cx='12' cy='12' r='1.7' fill='%1' stroke='none'/>"
            "<circle cx='18.5' cy='12' r='1.7' fill='%1' stroke='none'/>"
        )
                   .arg ( c );
        break;
    case History:
        body = "<path d='M3.5 12a8.5 8.5 0 1 0 2.5-6L3.5 8.5'/><path d='M3.5 3.5v5h5M12 7.5V12l3 2'/>";
        break;
    case Timer:
        body = "<circle cx='12' cy='13.5' r='7.5'/><path d='M12 9.5v4l2.5 2M9.5 3h5M17.5 6.5l1.5-1.5'/>";
        break;
    case Lock:
        body = "<rect x='5' y='11' width='14' height='9.5' rx='2'/><path d='M8 11V8a4 4 0 0 1 8 0v3'/>";
        break;
    case Unlock:
        body = "<rect x='5' y='11' width='14' height='9.5' rx='2'/><path d='M8 11V8a4 4 0 0 1 7.6-1.7'/>";
        break;
    case Plus:
        body = "<path d='M12 5v14M5 12h14'/>";
        break;
    case Minus:
        body = "<path d='M5 12h14'/>";
        break;
    case Back:
        body = "<path d='M15 5l-7 7 7 7'/>";
        break;
    case Eye:
        body = "<path d='M2.5 12s3.5-6.5 9.5-6.5S21.5 12 21.5 12s-3.5 6.5-9.5 6.5S2.5 12 2.5 12z'/><circle cx='12' "
               "cy='12' r='2.8'/>";
        break;
    case Image:
        body = "<rect x='3.5' y='4.5' width='17' height='15' rx='2'/><circle cx='9' cy='9.5' r='1.7'/><path d='M4 "
               "17l5-4.5 3.5 3 3-2.5 4.5 4'/>";
        break;
    case Palette:
        body = "<path d='M12 3a9 9 0 1 0 0 18 2 2 0 0 0 1.6-3.2c-.5-.7-.1-1.8.8-1.8H17a4 4 0 0 0 0-8 9 9 0 0 0-5-5z'/>"
               "<circle cx='8' cy='11' r='1' fill='"
             + c
             + "' stroke='none'/>"
               "<circle cx='10.5' cy='7.8' r='1' fill='"
             + c
             + "' stroke='none'/>"
               "<circle cx='14.8' cy='8.3' r='1' fill='"
             + c + "' stroke='none'/>";
        break;
    case Rotate:
        body = "<path d='M20 12a8 8 0 1 1-2.3-5.7L20 8.5'/><path d='M20 4v4.5h-4.5'/>";
        break;
    case Record:
        body = QString ( "<circle cx='12' cy='12' r='8.5'/><circle cx='12' cy='12' r='3.6' fill='%1' stroke='none'/>" )
                   .arg ( c );
        break;
    case Pause:
        body = QString (
            "<rect x='6.5' y='5' width='3.8' height='14' rx='1' fill='%1' stroke='none'/>"
            "<rect x='13.7' y='5' width='3.8' height='14' rx='1' fill='%1' stroke='none'/>"
        )
                   .arg ( c );
        break;
    case Resume:
        body = QString ( "<path d='M7 4.8l12 7.2-12 7.2V4.8z' fill='%1' stroke='none'/>" ).arg ( c );
        break;
    case Stop:
        body = QString ( "<rect x='6' y='6' width='12' height='12' rx='2' fill='%1' stroke='none'/>" ).arg ( c );
        break;
    case Translate:
        body = "<path d='M3.5 6.5h9M8 4v2.5M6 6.5c.8 4.2 3.2 6.8 6.5 8M10.5 6.5C9.6 10.6 7.3 13 4 14.5'/>"
               "<path d='M13.5 20l3.7-9 3.7 9M14.7 17.2h5'/>";
        break;
    case Exchange:
        body = "<path d='M4 8.5h16M16.5 5l3.5 3.5-3.5 3.5M20 15.5H4M7.5 12L4 15.5 7.5 19'/>";
        break;
    case Formula:
        body = "<path d='M14.5 4.5h-1.8a2.2 2.2 0 0 0-2.2 2.2l-1.5 11a2.2 2.2 0 0 1-2.2 1.8H5'/>"
               "<path d='M7.5 10.5h6M15.5 12.5l4.5 5M20 12.5l-4.5 5'/>";
        break;
    case FreeSelect:
        body = "<path d='M6 15.5c-2.5-2-2.2-7.5 1.8-9.5 4.5-2.2 11.5-.8 12.2 4.2.5 3.8-3 6.3-6.8 6.3-2.5 0-4.2 1.3-4.2 "
               "3'/>"
               "<circle cx='9' cy='19.5' r='1.5'/>";
        break;
    case PolygonSelect:
        body = "<path d='M5 15l3-10 11 3-3 11L5 15z'/>";
        break;
    case RegionsSelect:
        body = "<rect x='3.5' y='4.5' width='11' height='9.5' rx='1.5'/>"
               "<path d='M10 17.5h1.5V19a1.5 1.5 0 0 0 1.5 1.5h6a1.5 1.5 0 0 0 1.5-1.5v-8a1.5 1.5 0 0 0-1.5-1.5H17'/>";
        break;
    case RoundCorners:
        body = "<path d='M4 19V11a7 7 0 0 1 7-7h8'/><circle cx='12' cy='12' r='1.8'/>";
        break;
    case QrScan:
        body = "<rect x='4' y='4' width='6' height='6' rx='1'/><rect x='14' y='4' width='6' height='6' rx='1'/>"
               "<rect x='4' y='14' width='6' height='6' rx='1'/><path d='M14 14h2.5v2.5H14zM18 14h2v2M14 18.5h2v1.5M18 "
               "18h2v2h-2'/>";
        break;
    case PrivacyIcon:
        body =
            "<path d='M4 8V6a2 2 0 0 1 2-2h2M16 4h2a2 2 0 0 1 2 2v2M20 16v2a2 2 0 0 1-2 2h-2M8 20H6a2 2 0 0 1-2-2v-2'/>"
            "<rect x='8' y='8' width='3.2' height='3.2' rx='0.6' fill='"
            + c
            + "' stroke='none'/>"
              "<rect x='12.8' y='12.8' width='3.2' height='3.2' rx='0.6' fill='"
            + c
            + "' stroke='none'/>"
              "<rect x='12.8' y='8' width='3.2' height='3.2' rx='0.6' fill='"
            + c
            + "' stroke='none' opacity='0.4'/>"
              "<rect x='8' y='12.8' width='3.2' height='3.2' rx='0.6' fill='"
            + c + "' stroke='none' opacity='0.4'/>";
        break;
    case LiveIcon:
        body = "<rect x='3.5' y='4.5' width='17' height='12' rx='2'/><path d='M8.5 20h7M12 16.5V20'/>"
               "<circle cx='17' cy='8' r='1.8' fill='#ef4444' stroke='none'/>";
        break;
    case Chevron:
        body = "<path d='M6 9l6 6 6-6'/>";
        break;
    case EraseInk:
        body = "<path d='M4.5 15.5l7.5-8a2 2 0 0 1 2.8 0l4.7 4.7a2 2 0 0 1 0 2.8L15 19.5H8.5l-4-4z'/><path d='M10 "
               "19.5h10'/>";
        break;
    case ZoomGlass:
        body = "<circle cx='10.5' cy='10.5' r='6.5'/><path d='M15.5 15.5L20 20M8 10.5h5M10.5 8v5'/>";
        break;
    case TableIcon:
        body = "<rect x='3.5' y='4.5' width='17' height='15' rx='2'/><path d='M3.5 9.5h17M3.5 14.5h17M9.5 9.5v10M15 "
               "9.5v10'/>";
        break;
    case WatermarkIcon:
        body = "<path d='M12 3.5l7 7a7 7 0 1 1-14 0l7-7z' opacity='0.9'/>";
        break;
    case CutoutIcon:
        body = "<circle cx='9' cy='9' r='5'/><path d='M13.5 13.5L20 20M15 10l5-5M15 15l5-5' stroke-dasharray='2 2'/>";
        break;
    case KeyboardIcon:
        body =
            "<rect x='2.5' y='6' width='19' height='12' rx='2'/><path d='M6 10h1M9.5 10h1M13 10h1M16.5 10h1M6 14h12'/>";
        break;
    case MouseIcon:
        body = "<rect x='6.5' y='3' width='11' height='18' rx='5.5'/><path d='M12 7v4'/>";
        break;
    case SystemIcon:
        body = "<path d='M4 7h10M18 7h2M4 12h4M12 12h8M4 17h12M20 17h0'/>"
               "<circle cx='16' cy='7' r='2'/><circle cx='10' cy='12' r='2'/><circle cx='18' cy='17' r='2'/>";
        break;
    case InfoIcon:
        body = "<circle cx='12' cy='12' r='9'/><path d='M12 11v5M12 8h.01'/>";
        break;
    case ImportExportIcon:
        body = "<path d='M7 4v12M3.5 12.5L7 16l3.5-3.5M17 20V8M13.5 11.5L17 8l3.5 3.5'/>";
        break;
    case PrintIcon:
        body = "<path d='M7 8V4h10v4M6 17H4.5A1.5 1.5 0 0 1 3 15.5v-5A2 2 0 0 1 5 8.5h14a2 2 0 0 1 2 2v5a1.5 1.5 0 0 "
               "1-1.5 1.5H18'/>"
               "<rect x='7' y='14' width='10' height='6' rx='1'/>";
        break;
    case GlobalKeyIcon:
        body = "<rect x='3.5' y='3.5' width='7' height='7' rx='1.5'/><rect x='13.5' y='3.5' width='7' height='7' "
               "rx='1.5'/>"
               "<rect x='3.5' y='13.5' width='7' height='7' rx='1.5'/><rect x='13.5' y='13.5' width='7' height='7' "
               "rx='1.5'/>";
        break;
    case CheckCircle:
        body = QString (
            "<circle cx='12' cy='12' r='9' fill='%1' stroke='none'/>"
            "<path d='M8 12.3l2.7 2.7 5.3-5.6' stroke='#ffffff' stroke-width='2.1'/>"
        )
                   .arg ( c );
        break;
    case CloseCircle:
        body = QString (
            "<circle cx='12' cy='12' r='9' fill='%1' stroke='none'/>"
            "<path d='M9 9l6 6M15 9l-6 6' stroke='#ffffff' stroke-width='2.1'/>"
        )
                   .arg ( c );
        break;
    }
    return head + body + tail;
}

QMutex                  g_cacheMutex;
QHash<QString, QPixmap> g_pixmapCache;

// Rasterise once at the requested physical size. Keeping semantic colours
// live also updates existing buttons when preferences switch theme.
class VectorIcon final : public QIconEngine
{
public:
    VectorIcon ( Icon icon, QColor ink )
        : shape ( icon ), color ( ink )
    {
        const auto& p = Theme::tokens ();
        if ( !ink.isValid () || ink == p.textPrimary )
            role = Primary;
        else if ( ink == p.textSecondary )
            role = Secondary;
        else if ( ink == p.accentInk )
            role = Accent;
        else if ( ink == p.danger )
            role = Danger;
    }

    QIconEngine* clone () const override
    {
        return new VectorIcon ( *this );
    }

    void paint ( QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State ) override
    {
        const auto image = renderAt ( rect.size (), painter->device ()->devicePixelRatioF (), mode );
        painter->drawPixmap ( rect, image );
    }

    QPixmap pixmap ( const QSize& size, QIcon::Mode mode, QIcon::State ) override
    {
        return renderAt ( size, 1., mode );
    }

    QPixmap scaledPixmap ( const QSize& size, QIcon::Mode mode, QIcon::State, qreal scale ) override
    {
#if QT_VERSION < QT_VERSION_CHECK( 6, 8, 0 )
        return renderAt ( size / scale, scale, mode );
#else
        return renderAt ( size, scale, mode );
#endif
    }

private:
    enum Role { Literal, Primary, Secondary, Accent, Danger };
    Icon shape;
    QColor color;
    Role role = Literal;

    QPixmap renderAt ( QSize size, qreal scale, QIcon::Mode mode ) const
    {
        const auto& p = Theme::tokens ();
        const auto ink = mode == QIcon::Disabled ? p.textMuted
                       : role == Primary ? p.textPrimary
                       : role == Secondary ? p.textSecondary
                       : role == Accent ? p.accentInk
                       : role == Danger ? p.danger
                                        : color;
        return Icons::pixmap ( shape, size, scale, ink );
    }
};
} // namespace

namespace Icons
{
QPixmap pixmap ( Icon shape, const QSize& logicalSize, qreal dpr, const QColor& color )
{
    const QColor  resolved = color.isValid () ? color : Theme::tokens ().textPrimary;
    const qreal   safeDpr  = dpr > 0.5 ? dpr : 1.0;
    const QString key      = QString ( "%1|%2x%3|%4|%5" )
                                 .arg ( int ( shape ) )
                                 .arg ( logicalSize.width () )
                                 .arg ( logicalSize.height () )
                                 .arg ( int ( safeDpr * 100 ) )
                                 .arg ( resolved.rgba (), 0, 16 );
    {
        QMutexLocker lock ( &g_cacheMutex );
        if ( auto it = g_pixmapCache.constFind ( key ); it != g_pixmapCache.cend () )
            return *it;
    }

    const QSize phys (
        qMax ( 1, qRound ( logicalSize.width () * safeDpr ) ),
        qMax ( 1, qRound ( logicalSize.height () * safeDpr ) )
    );
    QPixmap pm ( phys );
    pm.fill ( Qt::transparent );
    pm.setDevicePixelRatio ( safeDpr );

    const QByteArray svgData = iconMarkup ( shape, resolved ).toUtf8 ();
    QSvgRenderer     renderer ( svgData );
    QPainter         p ( &pm );
    p.setRenderHint ( QPainter::Antialiasing, true );
    p.setRenderHint ( QPainter::SmoothPixmapTransform, true );
    renderer.render ( &p, QRectF ( QPointF ( 0, 0 ), QSizeF ( logicalSize ) ) );
    p.end ();

    QMutexLocker lock ( &g_cacheMutex );
    g_pixmapCache.insert ( key, pm );
    return pm;
}

QIcon render ( Icon shape, const QColor& color )
{
    return QIcon ( new VectorIcon ( shape, color ) );
}

QIcon svg ( const QString& name, const QColor& color )
{
    static const QHash<QString, Icon> map = {
        { "focus", Focus },
        { "timer", Timer },
        { "copy", Copy },
        { "pin", Pin },
        { "undo", Undo },
        { "exchange", Exchange },
        { "close", Close },
        { "eye", Eye },
        { "open", Open },
        { "regions", RegionsSelect },
        { "select", Select },
        { "pause", Pause },
        { "collage", Join },
        { "join", Join },
        { "scan", Scan },
        { "translate", Translate },
        { "formula", Formula },
        { "table", TableIcon },
        { "record", Record },
        { "settings", Settings },
        { "history", History },
    };
    return render ( map.value ( name, Focus ), color );
}

void clearCache ()
{
    QMutexLocker lock ( &g_cacheMutex );
    g_pixmapCache.clear ();
}
} // namespace Icons
