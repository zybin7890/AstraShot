// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QRect>

namespace Background
{
// The mask has one gray byte per source pixel. Zero removes a pixel and 255
// restores the original, including any alpha the source pixel already had.
QImage mask ( const QImage& image, int strength = 50, QColor sample = {} );
QRect  brush ( QImage& mask, QPointF from, QPointF to, int diameter, bool restore );
QImage compose ( const QImage& image, const QImage& mask, QColor backdrop = Qt::transparent );
} // namespace Background
