// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include "pintext.h"

namespace recognition
{
using Sheet = QList<QStringList>;
struct Lines
{
    QList<int> rows, columns;
};
struct Input
{
    QByteArray png;
    Lines      lines;
    QSize      size;
};
Input   prepare ( const QImage& source );
Sheet   assemble ( PinWords words, const Lines& lines = {} );
QString tabbed ( const Sheet& sheet );
bool    saveWord ( const QString& path, const QString& text, QString& error );
bool    saveExcel ( const QString& path, const Sheet& sheet, QString& error );
} // namespace recognition
