// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "audio_win.h"

#include <mmdeviceapi.h>
#include <wrl/client.h>

namespace
{
using Microsoft::WRL::ComPtr;
constexpr WORD  frameBytes = 4;
constexpr DWORD sampleRate = 48000;

QString reason ( HRESULT result )
{
    if ( result == E_ACCESSDENIED )
        return "无法访问所选设备，请检查 Windows 声音与麦克风权限。";
    if ( result == AUDCLNT_E_DEVICE_INVALIDATED || result == HRESULT_FROM_WIN32 ( ERROR_NOT_FOUND ) )
        return "所选声音设备已断开或不可用。";
    if ( result == AUDCLNT_E_DEVICE_IN_USE )
        return "所选声音设备正由其他程序独占。";
    if ( result == AUDCLNT_E_UNSUPPORTED_FORMAT )
        return "当前声音设备不支持录制所需的音频格式。";
    return QString ( "Windows 声音设备错误（0x%1）。" ).arg ( quint32 ( result ), 8, 16, QChar ( '0' ) );
}

class WasapiInput final : public RecordingAudio
{
    ComPtr<IAudioClient>        client;
    ComPtr<IAudioCaptureClient> capture;
    bool                        initialized = false;
    bool                        started     = false;
    bool                        microphone  = false;
    qint64                      lastPacket  = 0;

public:
    ~WasapiInput () override
    {
        stop ();
    }
    bool start ( Source kind, QString& error ) override
    {
        stop ();
        if ( kind != Source::System && kind != Source::Microphone )
        {
            error = "没有选择录音来源。";
            return false;
        }
        // Keep COM and all buffer calls on the same thread as the recorder timer.
        auto result = CoInitializeEx ( nullptr, COINIT_APARTMENTTHREADED );
        initialized = SUCCEEDED ( result );
        if ( !initialized && result != RPC_E_CHANGED_MODE )
        {
            error = reason ( result );
            return false;
        }
        microphone = kind == Source::Microphone;
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IMMDevice>           endpoint;
        result = CoCreateInstance (
            __uuidof ( MMDeviceEnumerator ),
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS ( devices.GetAddressOf () )
        );
        if ( SUCCEEDED ( result ) )
            result = devices->GetDefaultAudioEndpoint ( microphone ? eCapture : eRender, eConsole, &endpoint );
        if ( SUCCEEDED ( result ) )
            result = endpoint->Activate (
                __uuidof ( IAudioClient ),
                CLSCTX_INPROC_SERVER,
                nullptr,
                reinterpret_cast<void**> ( client.GetAddressOf () )
            );
        auto  format = Wasapi::pcmFormat ();
        DWORD flags  = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        if ( !microphone )
            flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
        if ( SUCCEEDED ( result ) )
            result = client->Initialize ( AUDCLNT_SHAREMODE_SHARED, flags, 2000000, 0, &format, nullptr );
        if ( SUCCEEDED ( result ) )
            result = client->GetService ( IID_PPV_ARGS ( capture.GetAddressOf () ) );
        if ( SUCCEEDED ( result ) )
            result = client->Start ();
        if ( FAILED ( result ) )
        {
            error = reason ( result );
            return false;
        }
        started    = true;
        lastPacket = 0;
        return true;
    }
    QByteArray read ( qint64 segmentNs, QString& error ) override
    {
        if ( !started )
            return {};
        auto bytes = Wasapi::drain ( *capture.Get (), error );
        if ( !bytes.isEmpty () )
            lastPacket = segmentNs;
        // A render endpoint does not have to deliver packets while no application
        // is playing. VideoEncoder fills such gaps using the recording timeline.
        if ( microphone && segmentNs - lastPacket > 4000000000LL && error.isEmpty () )
            error = "未收到麦克风数据，请检查设备和权限。";
        return bytes;
    }
    void stop () override
    {
        if ( started )
            client->Stop ();
        started = false;
        capture.Reset ();
        client.Reset ();
        if ( initialized )
            CoUninitialize ();
        initialized = false;
    }
};
} // namespace

WAVEFORMATEX Wasapi::pcmFormat ()
{
    return WAVEFORMATEX{ WAVE_FORMAT_PCM, 2, sampleRate, sampleRate * frameBytes, frameBytes, 16, 0 };
}

QByteArray Wasapi::drain ( IAudioCaptureClient& client, QString& error )
{
    QByteArray result;
    while ( result.size () < sampleRate * frameBytes )
    {
        UINT32  frames = 0;
        HRESULT code   = client.GetNextPacketSize ( &frames );
        if ( FAILED ( code ) )
        {
            error = reason ( code );
            break;
        }
        if ( frames == 0 )
            break;
        BYTE* bytes = nullptr;
        DWORD flags = 0;
        code        = client.GetBuffer ( &bytes, &frames, &flags, nullptr, nullptr );
        if ( code == AUDCLNT_S_BUFFER_EMPTY )
            break;
        if ( FAILED ( code ) )
        {
            error = reason ( code );
            break;
        }
        if ( !frames || frames > sampleRate || ( !bytes && !( flags & AUDCLNT_BUFFERFLAGS_SILENT ) ) )
            error = "声音数据包无效，录制已停止。";
        else if ( flags & AUDCLNT_BUFFERFLAGS_SILENT )
            result.append ( qsizetype ( frames ) * frameBytes, '\0' );
        else
            result.append ( reinterpret_cast<const char*> ( bytes ), qsizetype ( frames ) * frameBytes );
        code = client.ReleaseBuffer ( frames );
        if ( FAILED ( code ) )
            error = reason ( code );
        if ( !error.isEmpty () )
            break;
    }
    return result;
}

std::unique_ptr<RecordingAudio> windowsRecordingAudio ()
{
    return std::make_unique<WasapiInput> ();
}
