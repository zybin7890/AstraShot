// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#pragma once
#include "theme.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QWidget>

// PixPin-style borderless inline title bar editor for pins (replaces clunky QInputDialog).
class InlinePinRename final : public QWidget
{
    Q_OBJECT
public:
    explicit InlinePinRename ( const QString& initialTitle, QWidget* parent )
        : QWidget ( parent )
    {
        setAttribute ( Qt::WA_StyledBackground );
        setObjectName ( "inlineRename" );
        setStyleSheet ( QString (
            "#inlineRename{background:rgba(24,27,33,246);border:1px solid %1;border-radius:6px;}"
            "#inlineRename QLineEdit{background:transparent;border:none;color:#eef2f6;padding:3px 6px;font-size:12px;}"
        )
                .arg ( Theme::accentColor ().name () ) );
        auto* row = new QHBoxLayout ( this );
        row->setContentsMargins ( 4, 2, 4, 2 );
        row->setSpacing ( 0 );
        edit = new QLineEdit ( initialTitle, this );
        edit->setPlaceholderText ( "输入标题，留空隐藏，Enter 保存" );
        edit->selectAll ();
        edit->installEventFilter ( this );
        row->addWidget ( edit );
        resize ( qMax ( 168, parent ? parent->width () - 12 : 200 ), 28 );
    }

    void focusEditor ()
    {
        show ();
        raise ();
        edit->setFocus ();
        edit->selectAll ();
    }

signals:
    void committed ( const QString& title );
    void cancelled ();

protected:
    bool eventFilter ( QObject* watched, QEvent* event ) override
    {
        if ( watched == edit && event->type () == QEvent::KeyPress )
        {
            auto* ke = static_cast<QKeyEvent*> ( event );
            if ( ke->key () == Qt::Key_Return || ke->key () == Qt::Key_Enter )
            {
                const QString value = edit->text ().trimmed ();
                setObjectName ( {} );
                hide ();
                emit committed ( value );
                deleteLater ();
                return true;
            }
            if ( ke->key () == Qt::Key_Escape )
            {
                setObjectName ( {} );
                hide ();
                emit cancelled ();
                deleteLater ();
                return true;
            }
        }
        else if ( watched == edit && event->type () == QEvent::FocusOut )
        {
            if ( !isVisible () )
                return false;
            setObjectName ( {} );
            hide ();
            emit cancelled ();
            deleteLater ();
            return false;
        }
        return QWidget::eventFilter ( watched, event );
    }

private:
    QLineEdit* edit = nullptr;
};
