// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include "theme.h"
#include "ui.h"
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QPushButton>

class KeyCaptureEdit final : public QWidget
{
    Q_OBJECT
public:
    explicit KeyCaptureEdit (
        const QString& initialPortable = {},
        bool           allowSingleKey  = false,
        QWidget*       parent          = nullptr
    )
        : QWidget ( parent )
        , singleKeyAllowed ( allowSingleKey )
    {
        auto* row = new QHBoxLayout ( this );
        row->setContentsMargins ( 0, 0, 0, 0 );
        row->setSpacing ( 4 );

        field = new QLineEdit ( this );
        field->setReadOnly ( true );
        field->setAlignment ( Qt::AlignCenter );
        field->setPlaceholderText ( "按下快捷键" );
        field->setMinimumWidth ( 146 );
        field->setFixedHeight ( 32 );
        field->setCursor ( Qt::PointingHandCursor );
        field->installEventFilter ( this );
        row->addWidget ( field, 1 );

        clearBtn = button ( "", this );
        clearBtn->setIcon ( glyph ( Close, Theme::tokens ().textSecondary ) );
        clearBtn->setIconSize ( { 16, 16 } );
        clearBtn->setFixedSize ( 28, 30 );
        clearBtn->setAccessibleName ( "清空绑定" );
        clearBtn->setAutoDefault ( false );
        clearBtn->setToolTip ( "清空绑定" );
        clearBtn->setCursor ( Qt::PointingHandCursor );
        clearBtn->setObjectName ( "icon" );
        row->addWidget ( clearBtn );

        setSequence ( initialPortable );
        connect (
            clearBtn,
            &QPushButton::clicked,
            this,
            [ this ]
            {
                setSequence ( {} );
                emit sequenceChanged ( {} );
            }
        );
    }

    QString sequence () const
    {
        return currentPortable;
    }

    void setSequence ( const QString& portable )
    {
        currentPortable = portable.trimmed ();
        if ( currentPortable.isEmpty () )
        {
            field->clear ();
            clearBtn->setEnabled ( false );
        }
        else
        {
            const auto seq = QKeySequence::fromString ( currentPortable, QKeySequence::PortableText );
            field->setText ( seq.isEmpty () ? currentPortable : seq.toString ( QKeySequence::NativeText ) );
            clearBtn->setEnabled ( true );
        }
    }

    void setStatusTipText ( const QString& issue )
    {
        if ( issue.isEmpty () )
        {
            field->setStyleSheet ( QString () );
            field->setToolTip ( "点击后按下按键组合，按 Backspace 清空" );
        }
        else
        {
            field->setStyleSheet ( QString ( "border-color:%1;color:%1;" ).arg ( Theme::tokens ().danger.name () ) );
            field->setToolTip ( issue );
        }
    }

signals:
    void sequenceChanged ( const QString& portable );

protected:
    bool eventFilter ( QObject* watched, QEvent* event ) override
    {
        if ( watched == field && event->type () == QEvent::KeyPress )
        {
            auto*     ke = static_cast<QKeyEvent*> ( event );
            const int k  = ke->key ();
            if ( k == Qt::Key_Tab || k == Qt::Key_Backtab )
                return false;
            if ( k == Qt::Key_Escape )
            {
                field->clearFocus ();
                return true;
            }
            if ( k == Qt::Key_Backspace || k == Qt::Key_Delete )
            {
                setSequence ( {} );
                emit sequenceChanged ( {} );
                return true;
            }
            if ( k == Qt::Key_Control || k == Qt::Key_Shift || k == Qt::Key_Alt || k == Qt::Key_Meta )
                return true;

            const auto mods =
                ke->modifiers () & ( Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier );
            if ( !singleKeyAllowed && !( mods & ( Qt::ControlModifier | Qt::AltModifier ) )
                 && ( k < Qt::Key_F1 || k > Qt::Key_F24 ) )
                return true;

            const QKeySequence seq ( QKeyCombination ( mods, Qt::Key ( k ) ) );
            setSequence ( seq.toString ( QKeySequence::PortableText ) );
            emit sequenceChanged ( currentPortable );
            field->clearFocus ();
            return true;
        }
        return QWidget::eventFilter ( watched, event );
    }

private:
    QLineEdit*   field    = nullptr;
    QPushButton* clearBtn = nullptr;
    QString      currentPortable;
    bool         singleKeyAllowed = false;
};
