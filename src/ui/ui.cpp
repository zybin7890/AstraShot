// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "ui.h"

#include "icons.h"
#include "theme.h"

#include <QApplication>
#include <QBasicTimer>
#include <QElapsedTimer>
#include <QGraphicsDropShadowEffect>
#include <QPainter>
#include <QScreen>
#include <QStyleOptionButton>
#include <QStylePainter>
#include <QTimerEvent>

int transitionInterval ( const QWidget* widget )
{
    if ( !widget->isVisible () || !QApplication::isEffectEnabled ( Qt::UI_General )
         || !widget->style ()->styleHint ( QStyle::SH_Widget_Animate, nullptr, widget ) )
        return 0;
    const auto* screen = widget->screen ();
    const qreal hz     = screen ? screen->refreshRate () : 60.;
    return qBound ( 7, qRound ( 1000. / qMax ( 60., hz ) ), 16 );
}

namespace
{
// Only interpolate the styled states of the button under the pointer. The
// native paint device keeps the style's text metrics and subpixel alignment.
class MotionButton final : public QPushButton
{
public:
    using QPushButton::QPushButton;

protected:
    void initStyleOption ( QStyleOptionButton* option ) const override
    {
        QPushButton::initStyleOption ( option );
        if ( !window ()->testAttribute ( Qt::WA_KeyboardFocusChange ) )
            option->state &= ~QStyle::State_HasFocus;
    }

    void paintEvent ( QPaintEvent* event ) override
    {
        QStyleOptionButton opt;
        initStyleOption ( &opt );
        const bool checked             = opt.state.testFlag ( QStyle::State_On );
        const bool hovered             = opt.state.testFlag ( QStyle::State_MouseOver ) && !checked;
        ( checked ? onIcon : offIcon ) = opt.icon;

        if ( !isEnabled () || isDown () || !painted )
            finish ( hovered, checked );
        else if ( hovered != toHover || checked != toChecked )
        {
            const int interval = transitionInterval ( this );
            if ( !interval )
                finish ( hovered, checked );
            else
            {
                fromHover   = hover;
                fromChecked = check;
                toHover     = hovered;
                toChecked   = checked;
                elapsed.start ();
                timer.start ( interval, Qt::PreciseTimer, this );
            }
        }
        painted = true;
        if ( !timer.isActive () )
            return QPushButton::paintEvent ( event );

        const qreal t         = qMin ( 1., qreal ( elapsed.elapsed () ) / duration );
        const qreal remaining = ( 1. - t ) * ( 1. - t );
        hover                 = toHover + ( fromHover - toHover ) * remaining;
        check                 = toChecked + ( fromChecked - toChecked ) * remaining;

        QStylePainter painter ( this );
        opt.state &= ~( QStyle::State_MouseOver | QStyle::State_On );
        opt.state |= QStyle::State_Off;
        opt.icon = offIcon;
        painter.drawControl ( QStyle::CE_PushButton, opt );
        if ( hover > 0. && check < 1. )
        {
            opt.state |= QStyle::State_MouseOver;
            painter.setOpacity ( qMin ( 1., hover / ( 1. - check ) ) );
            painter.drawControl ( QStyle::CE_PushButton, opt );
        }
        if ( check > 0. )
        {
            opt.state &= ~( QStyle::State_MouseOver | QStyle::State_Off );
            opt.state |= QStyle::State_On;
            opt.icon = onIcon;
            painter.setOpacity ( check );
            painter.drawControl ( QStyle::CE_PushButton, opt );
        }
    }

    void timerEvent ( QTimerEvent* e ) override
    {
        if ( !timer.isActive () || e->timerId () != timer.timerId () )
            return QPushButton::timerEvent ( e );
        if ( elapsed.elapsed () >= duration )
            finish ( toHover, toChecked );
        update ();
    }

    bool event ( QEvent* e ) override
    {
        if ( e->type () == QEvent::Hide || e->type () == QEvent::StyleChange || e->type () == QEvent::EnabledChange )
        {
            timer.stop ();
            painted = false;
        }
        return QPushButton::event ( e );
    }

private:
    void finish ( bool hovered, bool checked )
    {
        timer.stop ();
        hover = toHover = hovered;
        check = toChecked = checked;
    }

    static constexpr int duration = 150;
    QBasicTimer          timer;
    QElapsedTimer        elapsed;
    QIcon                onIcon, offIcon;
    qreal                hover = 0., check = 0., fromHover = 0., fromChecked = 0.;
    bool                 painted = false, toHover = false, toChecked = false;
};
} // namespace

QPushButton* button ( const QString& text, QWidget* parent )
{
    auto* b = new MotionButton ( text, parent );
    b->setCursor ( Qt::PointingHandCursor );
    return b;
}

QIcon glyph ( Icon icon, QColor c )
{
    if ( !c.isValid () )
        return Icons::render ( icon, Theme::tokens ().textPrimary );
    // Remap legacy light-mode ink colors automatically when running in dark theme.
    if ( Theme::isDark () )
    {
        if ( c == QColor ( "#263D4A" ) || c == QColor ( "#29434e" ) || c == QColor ( "#193647" )
             || c == QColor ( "#172f40" ) || c == QColor ( "#213747" ) )
            c = Theme::tokens ().textPrimary;
        else if ( c == QColor ( "#09796e" ) || c == QColor ( "#007f75" ) || c == QColor ( "#019489" ) )
            c = Theme::accentColor ();
    }
    return Icons::render ( icon, c );
}

QPushButton* button ( QString text, Icon icon, QString kind, std::function<void ()> fn )
{
    const QColor ink = kind == "primary" ? QColor ( "#ffffff" )
                     : kind == "dangerSoft" ? Theme::tokens ().danger
                                              : Theme::tokens ().textPrimary;
    auto*        b   = button ( text );
    b->setIcon ( glyph ( icon, ink ) );
    b->setIconSize ( QSize ( 17, 17 ) );
    b->setObjectName ( kind );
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
    const int side = qBound ( 30, Theme::toolbarIconSize () + 14, 34 );
    b->setFixedSize ( side, side );
    b->setIconSize ( QSize ( Theme::toolbarIconSize (), Theme::toolbarIconSize () ) );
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
    auto* effect = new QGraphicsDropShadowEffect ( w );
    effect->setOffset ( 0, 4 );
    effect->setColor ( QColor ( 0, 0, 0, Theme::tokens ().dark ? 98 : 49 ) );
    effect->setBlurRadius ( blur );
    w->setGraphicsEffect ( effect );
}

QWidget* strip ( QWidget* parent )
{
    auto* w = new QWidget ( parent );
    w->setObjectName ( "strip" );
    w->setAttribute ( Qt::WA_StyledBackground );
    shadow ( w, 18 );
    return w;
}

void theme ()
{
    Theme::apply ();
}
