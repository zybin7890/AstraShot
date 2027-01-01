// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once

#include "platform_snap.h"

// Worker with COM already initialized. Inputs are physical screen pixels;
// output is image-local. No result means the caller should continue with UIA.
QList<ElementSnapResult> browserElementsAt (
    quintptr       handle,
    const QString& windowClass,
    QPoint         screenPt,
    QRect          clipBounds,
    QPoint         imageOrigin,
    int            padding
);
