// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include "icons.h"

#include <functional>
#include <QBoxLayout>
#include <QColor>
#include <QIcon>
#include <QLabel>
#include <QPushButton>

QIcon        glyph ( Icon shape, QColor color = QColor () );
int          transitionInterval ( const QWidget* widget );
QPushButton* button ( const QString& text, QWidget* parent = nullptr );
QPushButton* button ( QString text, Icon shape, QString kind, std::function<void ()> onClick );
QPushButton* actionButton ( Icon shape, QString tip, std::function<void ()> onClick, bool primary = false );
QLabel*      label ( QString text, QString kind = "body" );
void         shadow ( QWidget* widget, int blur = 20 );
void         theme ();
QWidget*     strip ( QWidget* parent );
