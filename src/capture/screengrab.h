// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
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
