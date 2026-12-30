// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#pragma once
#include "recorder.h"

#include <audioclient.h>
#include <QtCore/qt_windows.h>

// The recorder never opens a Windows audio device until the user explicitly
// starts an MP4 recording with a non-silent source.
std::unique_ptr<RecordingAudio> windowsRecordingAudio ();
namespace Wasapi
{
WAVEFORMATEX pcmFormat ();
QByteArray   drain ( IAudioCaptureClient& client, QString& error );
} // namespace Wasapi
