// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QImage>

class QScreen;
namespace ScreenGrab
{
// Physical pixels in the Windows virtual desktop, including negative origins.
QRect geometry ( QScreen* screen );
// An empty image indicates that the caller should use its normal Qt backend.
QImage read ( const QRect& desktopPixels );
} // namespace ScreenGrab
